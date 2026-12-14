#include "popt_replacement_policy.h"
#include "popt_hooks.h"
#include "popt_matrix_build.h"
#include "trace_file.h"
#include "tracer.h"
#include "defs.h"
#include <fmt/core.h>
#include <cstring>
#include <cmath>
#include <fstream>
#include <map>
#include <unistd.h>
#include <cstdlib>
#include "performance_model.h"

bool POPT::load(const std::string& path, bool with_matrix) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    Header h{};
    f.read(reinterpret_cast<char*>(&h), sizeof(h));
    if (!f || std::memcmp(h.magic, "POPTRM3", 8) != 0) {   // POPTRM2 (127 sub-epochs) files must be rebuilt
        fmt::print(stderr, "POPT: {} is not a version-3 Rereference Matrix (rebuild with tools/popt_matrix.cc)\n", path);
        return false;
    }
    std::vector<int32_t> check(h.num_check);
    f.read(reinterpret_cast<char*>(check.data()), h.num_check * sizeof(int32_t));
    std::vector<uint64_t> st(h.num_epochs * h.num_sub + 1);
    f.read(reinterpret_cast<char*>(st.data()), st.size() * sizeof(uint64_t));
    if (with_matrix) {
        matrix.resize(h.num_epochs * h.num_lines);
        f.read(reinterpret_cast<char*>(matrix.data()), matrix.size());
    }
    if (!f) {
        fmt::print(stderr, "POPT: truncated matrix file {}\n", path);
        return false;
    }
    hdr = h;
    starts = std::move(st);
    // Keep the check list for setup() in the matrix vector's place only when not loading the matrix.
    if (!with_matrix) {
        matrix.assign(reinterpret_cast<uint8_t*>(check.data()), reinterpret_cast<uint8_t*>(check.data() + check.size()));
    }
    return true;
}

static std::string exe_dir() {
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return ".";
    buf[n] = 0;
    std::string p(buf);
    return p.substr(0, p.find_last_of('/'));
}

bool POPT::setup(const std::string& trace_path) {
    // <G>.<order> from the trace name (<dir>/<G>.<order>.xz)
    std::string base = trace_path.substr(trace_path.find_last_of('/') + 1);
    for (const char* ext : {".xz", ".gz", ".txt"})
        if (base.size() > strlen(ext) && base.compare(base.size() - strlen(ext), strlen(ext), ext) == 0)
            base.resize(base.size() - strlen(ext));
    std::vector<std::string> dirs;
    if (!matrix_dir.empty()) dirs.push_back(matrix_dir);
    dirs.push_back("data/popt");
    dirs.push_back(exe_dir() + "/../data/popt");
    // Variants (as the HPCA'21 code): in-neighbour traversal (pull PageRank: the plain matrix) and out-neighbour
    // traversal (.out: cc_sv's hook pass); the one whose neighbour prefix matches the trace's gathers is used. Other
    // traversals (sssp, bc, bfs, Afforest cc) use the transpose mode (src/popt_push.cc). The matrix line is the LLC block: <G>.<order>[.variant].popt for 64B, [.variant].l<N>.popt for N-byte
    // blocks (tools/popt_matrix.cc --line-size N).
    std::string plain, out;
    const uint64_t want_ls = cachesim::BLOCK_SIZE;
    const std::string tag = want_ls == CACHELINE_SIZE ? "" : ".l" + std::to_string(want_ls);
    // Any alignment offset serves for detection (the check prefix does not depend on it); the matrix for the
    // trace's offset is loaded once irregData's address is known (load_aligned below).
    auto any_offset = [&](const std::string& stem) -> std::string {
        if (std::ifstream(stem + ".popt")) return stem + ".popt";
        for (uint64_t a = 1; a < want_ls; a++)
            if (std::ifstream(stem + ".a" + std::to_string(a) + ".popt")) return stem + ".a" + std::to_string(a) + ".popt";
        return "";
    };
    for (const auto& d : dirs) {
        std::string p = d + "/" + base;
        if (plain.empty()) plain = any_offset(p + tag);
        if (out.empty()) out = any_offset(p + ".out" + tag);
    }
    bool found = !(plain.empty() && out.empty());
    if (!found && setup_push(trace_path, base)) return true;
    if (!found) {
        // Not preprocessed: like the reference code with no matrix registered, run the baseline policy.
        fmt::print("POPT: inactive - no Rereference Matrix {0}[.out]{1}.popt in --popt-matrix-dir, data/popt "
                   "or <bin>/../data/popt; running SRRIP with no reserved ways\n", base, tag);
        return true;
    }
    auto read_check = [&](const std::string& path, std::vector<int32_t>& chk) {
        if (path.empty() || !load(path, false)) return false;
        if (hdr.line_size != want_ls) {
            fmt::print(stderr, "POPT: {} has {}B matrix lines, expected {}B\n", path, hdr.line_size, want_ls);
            return false;
        }
        if (hdr.elem_size != elem_size && hdr.elem_size != 0) {
            fmt::print(stderr, "POPT: {} elem_size {} != --popt-elem-size {}\n", path, hdr.elem_size, elem_size);
            return false;
        }
        chk.assign(hdr.num_check, 0);
        std::memcpy(chk.data(), matrix.data(), hdr.num_check * sizeof(int32_t));
        matrix.clear();
        return true;
    };
    std::vector<int32_t> check_in, check_out;
    bool have_in = read_check(plain, check_in);
    bool have_out = read_check(out, check_out);
    if (!have_in && !have_out) return false;

    // Prescan: reads per PC (+ the first num_check read addresses), writes per PC with their address range.
    struct PcInfo {
        uint64_t reads = 0, writes = 0, wmin = UINT64_MAX, wmax = 0; std::vector<uint64_t> first;
        uint64_t first_idx = UINT64_MAX, prev = 0, stride = 0; bool stride_ok = true;   // destination-stream detection
    };
    uint64_t line_idx = 0;
    std::map<uint64_t, PcInfo> pcs;
    TraceFile trace(trace_path);
    if (!trace.is_open()) {
        fmt::print(stderr, "POPT: cannot read trace {}\n", trace_path);
        return false;
    }
    std::string line;
    char action[16];
    uint64_t inst, pc, addr;
    while (trace.getline(line)) {
        line_idx++;
        if (!parse_instructions_access(line, inst, pc, action, addr)) continue;
        auto& p = pcs[pc];
        uint64_t n_before = p.reads + p.writes;
        if (n_before == 0) p.first_idx = line_idx;
        else if (n_before == 1) { p.stride = addr - p.prev; p.stride_ok = addr > p.prev; }
        else if (p.stride_ok && addr - p.prev != p.stride) p.stride_ok = false;
        p.prev = addr;
        if (strcmp(action, "Read") == 0) {
            p.reads++;
            if (p.first.size() < hdr.num_check) p.first.push_back(addr);
        } else {
            p.writes++;
            p.wmin = std::min(p.wmin, addr);
            p.wmax = std::max(p.wmax, addr);
        }
    }
    // Gather PC: num_arcs reads (a few fewer allowed: older traces lose the last gathers at the ROI end marker)
    // whose first accesses are irreg_base + elem_size * neighbour, in traversal order - tried against the
    // in-neighbour prefix, then the out-neighbour prefix.
    constexpr uint64_t kRoiSlack = 16;
    gather_reads = 0;
    auto detect = [&](const std::vector<int32_t>& check) {
        for (const auto& [p, info] : pcs) {
            if (info.reads > hdr.num_arcs || info.reads + kRoiSlack < hdr.num_arcs) continue;
            if (check.empty() || info.first.size() < check.size()) continue;
            uint64_t b = info.first[0] - elem_size * (uint64_t)check[0];
            bool ok = true;
            for (uint64_t i = 0; i < check.size() && ok; i++)
                ok = info.first[i] == b + elem_size * (uint64_t)check[i];
            if (ok && info.reads > gather_reads) { gather_pc = p; irreg_base = b; gather_reads = info.reads; }
        }
        return irreg_base != 0;
    };
    bool via_out = false;
    if (!(have_in && detect(check_in)) && have_out && detect(check_out)) via_out = true;
    if (irreg_base && gather_reads != hdr.num_arcs)
        fmt::print("POPT: warning: gather PC has {} reads, {} fewer than the graph's {} arcs (truncated at the ROI end)\n",
            gather_reads, hdr.num_arcs - gather_reads, hdr.num_arcs);
    // Not a vertex-ordered pull traversal of this graph: the transpose mode (runtime-ordered kernels, bfs).
    if (!irreg_base) {
        hdr = Header{};
        if (setup_push(trace_path, base)) return true;
    }
    if (!irreg_base) {
        // No traversal in this trace that a matrix describes (a kernel P-OPT does not apply to, or a different graph /
        // vertex order): run the baseline policy.
        fmt::print("POPT: inactive - no read PC in {} follows a matrix's gather sequence ({} arcs, first {} neighbours); "
                   "running SRRIP with no reserved ways\n", trace_path, hdr.num_arcs, hdr.num_check);
        hdr = Header{};
        return true;
    }
    irreg_bound = irreg_base + hdr.num_nodes * elem_size;
    // The HPCA'21 code allocates irregData block-aligned, so each cache block is one matrix line. Our traces' arrays
    // may start B bytes into a block: use the matrix whose lines follow that block grid (popt_matrix --align-offset B).
    const uint64_t align = irreg_base % want_ls;
    std::string loaded;
    auto load_aligned = [&](const std::string& path) {
        std::string stem = path.substr(0, path.size() - strlen(".popt"));
        auto a = stem.rfind(".a");
        if (a != std::string::npos && a + 2 < stem.size() &&
            stem.find_first_not_of("0123456789", a + 2) == std::string::npos) stem.resize(a);
        std::string p = stem + (align ? ".a" + std::to_string(align) : "") + ".popt";
        if (!std::ifstream(p)) {
            fmt::print(stderr, "POPT: irregData starts {}B into a {}B block; build {} with tools/popt_matrix.cc "
                       "--align-offset {} (plus the variant's flags{})\n", align, want_ls, p, align,
                       want_ls != CACHELINE_SIZE ? " and --line-size " + std::to_string(want_ls) : std::string());
            return false;
        }
        if (!load(p, true)) return false;
        if (hdr.align_offset != align) {
            fmt::print(stderr, "POPT: {} has align_offset {}, the trace needs {}\n", p, hdr.align_offset, align);
            return false;
        }
        loaded = p;
        return true;
    };
    // Destination stream: one access per vertex (a few fewer allowed at an ROI end), constant positive stride,
    // starting before the first gather; the earliest such PC.
    uint64_t gather_first = pcs[gather_pc].first_idx, best_first = UINT64_MAX;
    for (const auto& [p, info] : pcs) {
        uint64_t n = info.reads + info.writes;
        if (p == gather_pc || n > hdr.num_nodes || n + kRoiSlack < hdr.num_nodes || !info.stride_ok) continue;
        if (info.first_idx > gather_first || info.first_idx >= best_first) continue;
        best_first = info.first_idx; dst_pc = p; dst_total = n;
    }
    if (dst_pc)
        fmt::print("POPT: destination stream PC {:#x} ({} accesses, stride {}B) sets currDstID; gathers cross-check it\n",
            dst_pc, dst_total, pcs[dst_pc].stride);
    else
        fmt::print("POPT: warning: no per-destination stream found; currDstID follows the gather count (sub-epoch "
                   "granularity, lags across destinations without in-edges)\n");
    if (align)
        fmt::print("POPT: irregData starts at {:#x}, {}B into a {}B block: matrix lines follow the block grid "
                   "(align_offset {})\n", irreg_base, align, want_ls, align);
    if (!load_aligned(via_out ? out : plain)) return false;
    const std::string& chosen = loaded;
    active = true;
    block = 0;
    gathers = 0;
    cur_col = &matrix[0];
    nxt_col = hdr.num_epochs > 1 ? &matrix[hdr.num_lines] : nullptr;
    stat_streamed_lines = 2 * ((hdr.num_lines + 63) / 64);   // the first two columns
    fmt::print("POPT: matrix {} | {} vertices, {} arcs, {} x {}B irregData lines of {}B | {} epochs of {} vertices, {} sub-epochs of {} | "
               "gather PC {:#x}, irregData {:#x}..{:#x}{}\n",
        chosen, hdr.num_nodes, hdr.num_arcs, hdr.num_lines, hdr.elem_size, hdr.line_size, hdr.num_epochs, hdr.epoch_size, hdr.num_sub,
        hdr.sub_size, gather_pc, irreg_base, irreg_bound, "");
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// Hook mode (inc/popt_hooks.h)

void POPT::hook_fatal(const std::string& msg) {
    fmt::print(stderr, "POPT hooks: {}\n", msg);
    std::fflush(stdout);
    std::exit(1);
}

bool POPT::setup_hooks() {
    if (graph_file.empty()) {
        fmt::print(stderr, "popt --popt-hooks needs --popt-graph <graph>.sg (the kernel's input)\n");
        return false;
    }
    if (elem_size == 0 || cachesim::BLOCK_SIZE % elem_size != 0) {
        fmt::print(stderr, "popt: --popt-elem-size {} must divide the {}B block\n", elem_size, cachesim::BLOCK_SIZE);
        return false;
    }
    if (!load_graph(graph_file)) return false;
    constexpr uint64_t kEpochs = 256, kSub = 128;   // as the HPCA'21 code
    const uint64_t n = g_n, per_line = cachesim::BLOCK_SIZE / elem_size;
    hdr = Header{};
    std::memcpy(hdr.magic, "POPTHK", 7);
    hdr.num_nodes = n; hdr.num_arcs = g_m; hdr.elem_size = elem_size; hdr.line_size = cachesim::BLOCK_SIZE;
    hdr.num_epochs = kEpochs; hdr.num_sub = kSub;
    hdr.epoch_size = (n + kEpochs - 1) / kEpochs; hdr.sub_size = (hdr.epoch_size + kSub - 1) / kSub;
    // The array's offset inside a block is known only at run time: reserve for the largest column (one extra line).
    hdr.num_lines = (n + per_line - 1) / per_line + 1;
    active = true;
    fmt::print("POPT hooks: graph {} | {} vertices, {} arcs | {}B elements, {}B matrix lines, {} epochs of {} vertices, "
               "{} sub-epochs of {} | matrix built at the kernel's first POPT_HOOK_WINDOW\n",
        graph_file, n, g_m, elem_size, hdr.line_size, hdr.num_epochs, hdr.epoch_size, hdr.num_sub, hdr.sub_size);
    return true;
}

void POPT::hook_build() {
    if (irreg_base == 0 || hook_bytes == 0)
        hook_fatal("POPT_HOOK_WINDOW before POPT_HOOK_ARRAY_BASE / POPT_HOOK_ARRAY_BYTES");
    if (hook_bytes != g_n * elem_size)
        hook_fatal(fmt::format("the kernel's array is {} bytes; the graph's {} vertices x {}B elements are {} bytes "
                               "(wrong --popt-graph or --popt-elem-size?)", hook_bytes, g_n, elem_size, g_n * elem_size));
    const uint64_t line = cachesim::BLOCK_SIZE, per_line = line / elem_size;
    const uint64_t align = irreg_base % line;
    if (align % elem_size != 0)
        hook_fatal(fmt::format("array at {:#x} is not {}B-aligned", irreg_base, elem_size));
    const uint64_t off_v = align / elem_size;
    const int d = (g_directed && hook_csr == 1) ? 1 : 0;   // undirected graphs have one CSR for both directions
    const uint64_t lines = (g_n + off_v + per_line - 1) / per_line;
    if (lines > hdr.num_lines) hook_fatal("matrix larger than its reservation");   // cannot happen (one spare line)
    popt_build_matrix(g_n, g_off[d].data(), g_nb[d].data(), hdr.num_epochs, hdr.num_sub, hdr.epoch_size, hdr.sub_size,
                      per_line, off_v, lines, matrix);
    hdr.num_lines = lines;
    hdr.align_offset = align;
    irreg_bound = irreg_base + hook_bytes;
    hook_built = true;
    fmt::print("POPT hooks: matrix built | irregData {:#x}..{:#x} ({}B into a {}B block), {} lines, CSR: {}\n",
        irreg_base, irreg_bound, align, line, lines, !g_directed ? "undirected" : d == 1 ? "in-neighbours" : "out-neighbours");
}

void POPT::hook(uint32_t core, uint64_t cmd, uint64_t value) {
    if (!hooks || !active) return;
    switch (cmd) {
    case POPT_HOOK_ARRAY_BASE:
        if (value != irreg_base) { irreg_base = value; hook_built = false; }   // re-sent each iteration: rebuild on change only
        break;
    case POPT_HOOK_ARRAY_BYTES:
        if (value != hook_bytes) { hook_bytes = value; hook_built = false; }
        break;
    case POPT_HOOK_ELEM_SIZE:
        if (value != elem_size)
            hook_fatal(fmt::format("the kernel's elements are {}B, --popt-elem-size is {}", value, elem_size));
        break;
    case POPT_HOOK_CSR:
        if (value > 1) hook_fatal(fmt::format("POPT_HOOK_CSR {} (0: out-neighbours, 1: in-neighbours)", value));
        if (value != hook_csr) { hook_csr = value; hook_built = false; }
        break;
    case POPT_HOOK_WINDOW:
        if (value) {
            // A traversal starts: epoch 0's columns are pinned (and streamed in).
            if (!hook_built) hook_build();
            stat_windows++;
            block = 0;
            cur_col = &matrix[0];
            nxt_col = hdr.num_epochs > 1 ? &matrix[hdr.num_lines] : nullptr;
            const uint64_t cols = hdr.num_epochs > 1 ? 2 : 1;
            stat_streamed_lines += cols * ((hdr.num_lines + 63) / 64);
            stream_columns(cols);
            in_window = true;
        } else {
            in_window = false;
        }
        break;
    case POPT_HOOK_INDEX:
        // The HPCA'21 code keeps an index per thread and reads thread 0's at every replacement.
        if (core != 0) { stat_hook_index_other++; break; }
        stat_hook_index++;
        if (in_window && value < hdr.num_nodes) {
            uint64_t e = value / hdr.epoch_size;
            set_block(e * hdr.num_sub + (value - e * hdr.epoch_size) / hdr.sub_size);
        }
        break;
    default:
        hook_fatal(fmt::format("unknown command {:#x}", cmd));
    }
}

void POPT::stream_columns(uint64_t columns) {
    // One DRAM access latency (tRCD + tCAS) plus the bytes at peak bandwidth
    // (data rate x channel width x channels), in CPU cycles.
    double cpu_mhz = PerformanceModel::getParam("cpu_frequency");
    double mem_mhz = PerformanceModel::getParam("memory_frequency");
    double bytes_per_us = (double)PerformanceModel::getParam("memory_data_rate") * PerformanceModel::getParam("memory_channel_width")
                        * std::max<uint64_t>(1, PerformanceModel::getParam("memory_channels"));   // MT/s x B = B/us
    if (cpu_mhz <= 0 || mem_mhz <= 0 || bytes_per_us <= 0) return;
    uint64_t latency = (uint64_t)((PerformanceModel::getParam("memory_tRCD") + PerformanceModel::getParam("memory_tCAS")) * cpu_mhz / mem_mhz);
    uint64_t transfer = (uint64_t)std::ceil(columns * hdr.num_lines * cpu_mhz / bytes_per_us);
    // Hook mode (embedded): as the HPCA'21 code, streaming costs reserved capacity only; the cycles are reported, not
    // charged (CacheSim's own cycle count does not reach the embedder's timing anyway).
    if (!hooks) PerformanceModel::addCycles(latency + transfer);
    stat_stream_cycles += latency + transfer;
}

void POPT::set_block(uint64_t new_block) {
    // Advance only (destinations ascend); stream a column at every epoch boundary crossed.
    if (new_block <= block) return;
    for (uint64_t e = block / hdr.num_sub; e < new_block / hdr.num_sub; e++) enter_epoch(e + 1);
    block = new_block;
}

void POPT::enter_epoch(uint64_t epoch) {
    // The pinned next column becomes current; column epoch+1 is streamed into the freed reserved space.
    stat_epochs++;
    cur_col = &matrix[epoch * hdr.num_lines];
    if (epoch + 1 < hdr.num_epochs) {
        nxt_col = &matrix[(epoch + 1) * hdr.num_lines];
        stat_streamed_lines += (hdr.num_lines + 63) / 64;
        stream_columns(1);
    } else {
        nxt_col = nullptr;
    }
}

uint64_t POPT::find_next_ref(uint64_t line_id, std::vector<uint64_t>* reads) {
    // Algorithm 2, with the current sub-epoch known directly from the gather count. reads collects the pinned
    // columns' 64B blocks touched (current column: block line_id/64; next column: tagged with bit 63).
    if (reads) reads->push_back(line_id / 64);
    uint8_t cur = cur_col[line_id];
    if (cur & 0x80) return cur & 0x7F;
    uint64_t curr_sub = block % hdr.num_sub;
    if (curr_sub <= (uint64_t)(cur & 0x7F)) return 0;
    if (nxt_col == nullptr) return 127;               // last epoch: no further reference this traversal
    if (reads) reads->push_back((line_id / 64) | (1ULL << 63));
    uint8_t nxt = nxt_col[line_id];
    return (nxt & 0x80) ? std::min<uint64_t>(1 + (nxt & 0x7F), 127) : 1;   // 127 = none (sentinel), as the reference code
}

uint64_t POPT::next_ref_of(uint64_t addr, std::vector<uint64_t>* reads) const {
    // As the HPCA'21 code (findVtxID + findRereferenceVal): the block's first element gives the vertex, and the
    // vertex's matrix line (hdr.line_size bytes of irregData from irreg_base) gives the next reference.
    // Block-aligned matrix lines (align_offset): each cache block is one matrix line, counted from the block holding
    // irregData's first element - in the HPCA'21 setup (aligned arrays) exactly findVtxID's line.
    return find_next_ref(std::min<uint64_t>((addr - (irreg_base - hdr.align_offset)) / hdr.line_size, hdr.num_lines - 1), reads);
}

void POPT::charge_engine(uint64_t dram_cycles, bool writeback) {
    if (pending_reads == 0) return;
    // One extra read of the reserved ways in the bank the request is already at: the bank cycle time, not a
    // load-to-use latency. The paper's Table I has bank cycle 7 vs load-to-use 21 cycles; the same 1/3 ratio is
    // applied to our llc_latency (20 -> 7 cycles). Reads are pipelined (paper V-C), so they add up per read.
    uint64_t per_read = (PerformanceModel::getParam("llc_latency") + 2) / 3;
    uint64_t engine = pending_reads * per_read;
    uint64_t exposed = writeback ? 0 : (engine > dram_cycles ? engine - dram_cycles : 0);
    PerformanceModel::addCycles(exposed);
    stat_engine_cycles += engine;
    stat_exposed_cycles += exposed;
    (writeback ? stat_replacements_wb : dram_cycles ? stat_replacements_dram : stat_replacements_nodram)++;
    pending_reads = 0;
}

uint64_t POPT::reserved_ways(uint64_t num_sets, uint64_t line_size) {
    uint64_t way_bytes = num_sets * line_size;
    return (2 * hdr.num_lines + way_bytes - 1) / way_bytes;
}

void POPT::print_stats() {
    if (!active) {
        fmt::print("POPT inactive (no matching Rereference Matrix): SRRIP, no reserved ways\n");
        return;
    }
    if (push_mode) { push_print_stats(); return; }
    uint64_t tot = stat_evict_stream + stat_evict_opt;
    if (hooks) {
        fmt::print("POPT (hooks) evictions {} | non-irregData first {} ({:.2f}%) | farthest next-ref {} ({:.2f}%), of which "
                   "SRRIP tie-break {} | next-ref at OPT evictions 0:{} 1:{} 2-126:{} 127+:{}\n",
            tot, stat_evict_stream, tot ? 100.0 * stat_evict_stream / tot : 0.0, stat_evict_opt,
            tot ? 100.0 * stat_evict_opt / tot : 0.0, stat_evict_tie,
            stat_ref_hist[0], stat_ref_hist[1], stat_ref_hist[2], stat_ref_hist[3]);
        fmt::print("POPT (hooks) windows {} | core-0 indexes {} (others ignored: {}) | epochs entered {} | evictions "
                   "outside the window (SRRIP) {} | Rereference Matrix lines streamed {} ({:.2f} MB) = {} stop-the-world "
                   "cycles, not charged | next-ref engine block reads {}\n",
            stat_windows, stat_hook_index, stat_hook_index_other, stat_epochs, stat_evict_outside, stat_streamed_lines,
            stat_streamed_lines * 64.0 / (1 << 20), stat_stream_cycles, stat_matrix_reads);
        return;
    }
    fmt::print("POPT evictions {} | non-irregData first {} ({:.2f}%) | farthest next-ref {} ({:.2f}%), of which SRRIP tie-break {} | "
               "next-ref at OPT evictions 0:{} 1:{} 2-126:{} 127+:{}\n",
        tot, stat_evict_stream, tot ? 100.0 * stat_evict_stream / tot : 0.0, stat_evict_opt,
        tot ? 100.0 * stat_evict_opt / tot : 0.0, stat_evict_tie,
        stat_ref_hist[0], stat_ref_hist[1], stat_ref_hist[2], stat_ref_hist[3]);
    fmt::print("POPT gathers {} of {} arcs | epochs entered {} | Rereference Matrix lines streamed {} ({:.2f} MB) = {} "
               "stop-the-world cycles\n", gathers, hdr.num_arcs, stat_epochs, stat_streamed_lines,
        stat_streamed_lines * 64.0 / (1 << 20), stat_stream_cycles);
    uint64_t reps = stat_replacements_dram + stat_replacements_nodram;
    fmt::print("POPT currDstID: destination stream {} ({} of {} vertices) | gathers in a different (epoch, sub-epoch) "
               "than the destination stream: {} | evictions outside the pull loop (SRRIP): {}\n",
        dst_pc ? fmt::format("{:#x}", dst_pc) : std::string("none (gather count)"), dst_count, hdr.num_nodes,
        stat_block_mismatch, stat_evict_outside);
    fmt::print("POPT next-ref engine: {} pinned-column block reads ({:.2f} per OPT replacement) = {} cycles, {} exposed "
               "| accesses with OPT replacements: {} on writeback fills (off the critical path), {} demand fills with a "
               "DRAM fetch, {} without\n",
        stat_matrix_reads, stat_evict_opt ? (double)stat_matrix_reads / stat_evict_opt : 0.0, stat_engine_cycles,
        stat_exposed_cycles, stat_replacements_wb, stat_replacements_dram, stat_replacements_nodram);
    (void)reps;
}

void POPT::fill_update(uint64_t way_idx, uint64_t block_idx, PacketPtr packet, bool was_accessed) {
    SRRIP::fill_update(way_idx, block_idx, packet, was_accessed);
    line_addr[way_idx] = align_address(packet->address, cachesim::BLOCK_SIZE);
}

uint64_t POPT::get_eviction_candidate(bool is_low_priority) {
    if (push_mode) return push_eviction_candidate();
    // Outside the pull loop P-OPT is off: plain SRRIP (the reserved ways stay reserved).
    if (!in_window) {
        stat_evict_outside++;
        return SRRIP::get_eviction_candidate(is_low_priority);
    }
    // Data outside irregData (streaming) goes first: the first such way. Empty ways (line_addr UINT64_MAX, e.g. ones
    // just evicted while a 64B fill makes room for several sub-64B blocks) are never candidates.
    for (uint64_t way = 0; way < num_ways; way++) {
        if (line_addr[way] != UINT64_MAX && !is_irreg(line_addr[way])) {
            stat_evict_stream++;
            return way;
        }
    }
    // All irregData: farthest next reference from the pinned columns.
    std::vector<uint64_t> dist(num_ways), reads;
    uint64_t max_dist = 0;
    for (uint64_t way = 0; way < num_ways; way++) {
        if (line_addr[way] == UINT64_MAX) continue;
        dist[way] = next_ref_of(line_addr[way], &reads);
        max_dist = std::max(max_dist, dist[way]);
    }
    // Distinct pinned-column blocks read by the next-ref engine for this replacement.
    std::sort(reads.begin(), reads.end());
    uint64_t distinct = std::unique(reads.begin(), reads.end()) - reads.begin();
    pending_reads += distinct;
    stat_matrix_reads += distinct;
    stat_evict_opt++;
    stat_ref_hist[max_dist == 0 ? 0 : max_dist == 1 ? 1 : max_dist < 127 ? 2 : 3]++;
    for (uint64_t way = 0; way < num_ways; way++)
        if (line_addr[way] == UINT64_MAX) dist[way] = UINT64_MAX;   // never matches max_dist below
    if (std::count(dist.begin(), dist.end(), max_dist) > 1) stat_evict_tie++;
    // Ties, exactly as the HPCA'21 code (llc.cpp getReplacementIndex): the first tied way at the distant RRPV, else the
    // first way with the farthest next reference. Only when every way's next reference is 0 (the code's max loop
    // leaves evictionWay unset) are the tied ways aged until one reaches the distant RRPV.
    for (uint64_t way = 0; way < num_ways; way++)
        if (dist[way] == max_dist && counter[way] >= maxRRPV)
            return way;
    if (max_dist > 0)
        for (uint64_t way = 0; way < num_ways; way++)
            if (dist[way] == max_dist)
                return way;
    while (true) {
        for (uint64_t way = 0; way < num_ways; way++)
            if (dist[way] == max_dist && counter[way] < maxRRPV)
                counter[way]++;
        for (uint64_t way = 0; way < num_ways; way++)
            if (dist[way] == max_dist && counter[way] >= maxRRPV)
                return way;
    }
}

void POPT::evict(uint64_t way_idx) {
    SRRIP::evict(way_idx);
    line_addr[way_idx] = UINT64_MAX;
}
