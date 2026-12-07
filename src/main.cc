#include <algorithm>
#include "cachesim.h"
#include "yaml_config.h"
#include "core.h"
#include "pin_input.h"
#include "system.h"

int main(int argc, char** argv) {

    CLI::App app{"CacheSim"};
    cachesim_system::Options o;
    cachesim_system::add_options(app, o);

    CLI11_PARSE(app, argc, argv);
    if (o.dump_config) {
        std::cout << app.config_to_str(true, false);
        return 0;
    }
    // Live Pin input: core c simulates application thread c; there are no trace files.
    if (o.trace_format == TraceFormat::PIN) {
        if (!o.core_traces.empty() || !o.tracename.empty()) {
            fmt::print(stderr, "--trace-format pin runs the program (--pin-cmd): give no --trace / --traces\n");
            return 1;
        }
        if (o.num_iters != 1) {
            fmt::print(stderr, "--trace-format pin: a live run is one pass (--iters 1)\n");
            return 1;
        }
        for (uint32_t c = 0; c < o.num_cores; ++c)
            o.core_traces.push_back(fmt::format("pin:t{}", c));
    }
    // Trace per core: --traces (by core id, 'none' = idle), or --trace on core 0.
    if (!o.core_traces.empty() && !o.tracename.empty()) {
        fmt::print(stderr, "Give either --trace (core 0) or --traces (one per core), not both\n");
        return 1;
    }
    if (o.core_traces.empty() && !o.tracename.empty())
        o.core_traces = {o.tracename};
    if (o.core_traces.size() > o.num_cores) {
        fmt::print(stderr, "{} traces for {} cores (--num-cores)\n", o.core_traces.size(), o.num_cores);
        return 1;
    }
    o.core_traces.resize(o.num_cores, "none");
    std::vector<uint32_t> active_cores;
    for (uint32_t c = 0; c < o.num_cores; ++c) {
        if (o.core_traces[c] == "none" || o.core_traces[c] == "-" || o.core_traces[c].empty()) {
            o.core_traces[c].clear();
            continue;
        }
        if (o.trace_format == TraceFormat::PIN) {}
        else if (FILE* f = std::fopen(o.core_traces[c].c_str(), "r")) std::fclose(f);
        else {
            fmt::print(stderr, "core {}: trace '{}' does not exist\n", c, o.core_traces[c]);
            return 1;
        }
        active_cores.push_back(c);
    }
    if (active_cores.empty()) {
        fmt::print(stderr, "No trace: pass --trace, or --traces / 'traces' in the --config YAML\n");
        return 1;
    }
    if (o.trace_format == TraceFormat::PIN && (o.replacement_policy == ReplacementPolicy::POPT || o.replacement_policy == ReplacementPolicy::GRASP ||
                                             o.replacement_policy == ReplacementPolicy::Belady)) {
        fmt::print(stderr, "popt, belady and grasp read the trace file ahead of the run: not available with --trace-format pin\n");
        return 1;
    }
    if (active_cores.size() > 1 && (o.replacement_policy == ReplacementPolicy::POPT || o.replacement_policy == ReplacementPolicy::GRASP ||
                                    o.replacement_policy == ReplacementPolicy::Belady || cachesim::L1_AMOEBA)) {
        fmt::print(stderr, "popt, belady, grasp and --l1-amoeba are built from one trace (its future, hub map or L1 history); "
                           "run them with a single active core\n");
        return 1;
    }
    // Application id per core: given, or active cores numbered 0, 1, 2, ... (separate programs).
    if (o.core_apps.size() > o.num_cores) {
        fmt::print(stderr, "{} core_apps for {} cores (--num-cores)\n", o.core_apps.size(), o.num_cores);
        return 1;
    }
    if (o.core_apps.empty()) {
        o.core_apps.assign(o.num_cores, 0);
        for (size_t i = 0; i < active_cores.size(); ++i)
            o.core_apps[active_cores[i]] = static_cast<uint32_t>(i);
    }
    o.core_apps.resize(o.num_cores, 0);
    for (uint32_t c = 0; c < o.num_cores; ++c)
        if (o.core_apps[c] >= (1u << (64 - APP_SHIFT))) {
            fmt::print(stderr, "core {}: application id {} does not fit in {} bits\n", c, o.core_apps[c], 64 - APP_SHIFT);
            return 1;
        }
    if (active_cores.size() == 1 && o.core_apps[active_cores.front()] != 0 &&
        (o.replacement_policy == ReplacementPolicy::POPT || o.replacement_policy == ReplacementPolicy::GRASP ||
         o.replacement_policy == ReplacementPolicy::Belady)) {
        fmt::print(stderr, "popt, belady and grasp work on the trace's own addresses: give the active core application id 0\n");
        return 1;
    }
    // The first active core's trace names the run (P-OPT/Belady/GRASP setup and the LLC stats header).
    const uint32_t active_core = active_cores.front();
    o.tracename = o.core_traces[active_core];
    if (o.num_cores > 1)
        for (uint32_t c = 0; c < o.num_cores; ++c)
            fmt::print("System: {} cores; core {} runs {}\n", o.num_cores, c,
                       o.core_traces[c].empty() ? std::string("nothing (idle)") : fmt::format("{} (app {})", o.core_traces[c], o.core_apps[c]));
    if (!cachesim_system::configure(o))
        return 1;
    cachesim_system::Hierarchy h;
    if (!cachesim_system::build_hierarchy(o, h))
        return 1;
    auto& per_core = h.per_core;
    SparsityPredictor* predictor = h.predictor;
    std::vector<Core> cores;
    for (uint32_t c = 0; c < o.num_cores; ++c)
        cores.emplace_back(c, o.core_traces[c], o.trace_format, per_core[c], predictor, o.num_iters, o.core_apps[c]);
    std::vector<BaseCache*>& cache = cores[active_core].caches();

    std::map<uint64_t, uint64_t> page_count;
    if (o.replacement_policy == ReplacementPolicy::Belady) {
        // MIN needs the future. 64B blocks: the trace's per-64B NextReuse (carried with each line) is exact. Smaller
        // blocks: per-word next uses are not in the trace, so build the 8B next-use oracle (instruction traces).
        Belady::block_size = cachesim::BLOCK_SIZE;
        if (o.trace_format == TraceFormat::INSTRUCTIONS && cachesim::BLOCK_SIZE < CACHELINE_SIZE && !Belady::prescan(o.tracename)) {
            fmt::print(stderr, "Belady: cannot read trace {} for the next-use oracle\n", o.tracename);
            return 1;
        }
    }
    // Each core reads its trace and issues to its view of the hierarchy; run_cores interleaves them.
    if (o.trace_format == TraceFormat::PIN && !pin_input::start(o.pin_cfg, o.num_cores, argv[0]))
        return 1;
    InvariantStats invariants;
    const ScheduleStats sched = run_cores(cores, o.check_invariants, &invariants, o.scheduler);
    if (!sched.error.empty()) {
        fmt::print(stderr, "{}\n", sched.error);
        pin_input::abort();
        return 1;
    }
    if (o.trace_format == TraceFormat::PIN)
        pin_input::finish();

    // Print the first active core's L1D, then the LLC, then its middle level (L2), so the LLC stays the
    // 2nd stats block - every results parser takes the 2nd MPKI line as the LLC. Then the other active
    // cores' private levels. A private level's MPKI is per its core's instructions; the LLC's is per all
    // cores' instructions. Idle cores' caches print nothing.
    std::vector<std::string> level_names;   // print_pc_hub_stats prints after the caches are deleted
    for (auto c: cache) level_names.push_back(c->get_name());
    BaseCache* shared = cache.back();
    auto print_private = [&](const Core& core, bool l1_only, bool skip_l1) {
        const auto& view = per_core[core.id()];
        for (size_t i = 0; i + 1 < view.size(); ++i)
            if ((i == 0 || !l1_only) && (i != 0 || !skip_l1))
                view[i]->print_stats(core.instructions(), core.trace());
    };
    const Core& first = cores[active_core];
    if (cache.size() > 1) {
        print_private(first, true, false);
        shared->print_stats(cachesim::instCount, active_cores.size() == 1 ? o.tracename : fmt::format("({} cores)", active_cores.size()));
        print_private(first, false, true);
    } else {
        shared->print_stats(cachesim::instCount, o.tracename);
    }
    for (uint32_t c : active_cores)
        if (c != active_core && cache.size() > 1)
            print_private(cores[c], false, false);
    PerformanceModel::printDramStats();
    if (o.num_cores > 1) {
        uint64_t end = 0;
        for (const auto& core : cores) {
            core.print_stats();
            end = std::max(end, core.cycles());
        }
        if (cachesim::PROTOCOL) {
            const auto& c = cachesim::coh;
            fmt::print("System: coherence {} (unbounded snoop filter): cache-to-cache reads {} writes {} | downgrades {} | "
                       "upgrades {} | invalidated copies {} | shared victims dropped {} | violations {}\n",
                       cachesim::PROTOCOL->name(), c.c2c_reads, c.c2c_writes, c.downgrades, c.upgrades, c.invalidated_copies,
                       c.shared_victims_dropped, c.violations);
            fmt::print("System: coherence push-to-sharers candidates: reads filled from LLC/memory while other cores hold the line {} | "
                       "sharer copies that would be filled {} | words pushed {}\n", c.push_fills, c.push_sharers, c.push_words);
            fmt::print("System: coherence ownership hand-over: read fills with dirty words: reader became owner {} | "
                       "written back on fill {}\n", c.dirty_fills_owned, c.dirty_fills_cleaned);
            fmt::print("System: coherence drops: words {} | not held elsewhere {} (re-fetched from DRAM {}) | count above every "
                       "survivor {} (merged into survivors; hub signal kept {})\n",
                       c.drop_words, c.drop_orphan_words, c.orphan_refetches, c.drop_count_higher, c.drop_hub_lost);
        }
        fmt::print("System: demand misses served by DRAM {} | of which another core's private cache held the word {} ({:.2f}%)\n",
                   cachesim::memory_misses, cachesim::memory_misses_held_elsewhere,
                   cachesim::memory_misses ? 100.0 * cachesim::memory_misses_held_elsewhere / cachesim::memory_misses : 0.0);
        const auto& o = cachesim::llc_order;
        fmt::print("System: LLC arrival order: demand accesses {} | out of time order {} ({:.2f}%) | late by mean {:.1f} "
                   "max {} cycles\n", o.accesses, o.out_of_order, o.accesses ? 100.0 * o.out_of_order / o.accesses : 0.0,
                   o.out_of_order ? (double)o.late_sum / o.out_of_order : 0.0, o.late_max);
        fmt::print("System: cycles {} (latest core clock) | schedule steps {} switches {} max clock skew {} cycles "
                   "mean {:.1f} | barriers {}\n", end, sched.steps, sched.switches, sched.max_skew, sched.mean_skew(),
                   sched.barriers);
    }
    fmt::print("System: LLC dirty evictions: full-line {} | partial-line {} | line-writeback {} (siblings cleaned {})\n",
               cachesim::llc_wb_full, cachesim::llc_wb_partial, cachesim::LLC_LINE_WRITEBACK ? "on" : "off",
               cachesim::llc_wb_siblings_cleaned);
    if (cachesim::llc_occ_samples) {
        // mean share of LLC capacity (8B words) per (PC, class, reused), largest first; then per class
        const double cap = (double)cachesim::llc_occ_capacity;
        static const char* cn[3] = {"regular", "hub", "non-hub"};
        std::vector<std::pair<uint64_t, std::tuple<uint64_t, uint8_t, uint8_t>>> v;
        uint64_t by_cls[3][2] = {{0, 0}, {0, 0}, {0, 0}}, used = 0;
        for (const auto& [k, n] : cachesim::llc_occ) {
            v.push_back({n, k});
            by_cls[std::get<1>(k)][std::get<2>(k)] += n;
            used += n;
        }
        std::sort(v.rbegin(), v.rend());
        fmt::print("LLC occupancy: {} samples every {} instructions | valid {:.2f}% of capacity\n",
                   cachesim::llc_occ_samples, cachesim::LLC_OCC_PERIOD, 100.0 * used / cap);
        for (int c = 0; c < 3; c++)
            fmt::print("LLC occupancy class {}: reused {:.2f}% | not reused {:.2f}%\n", cn[c],
                       100.0 * by_cls[c][1] / cap, 100.0 * by_cls[c][0] / cap);
        for (size_t i = 0; i < v.size() && i < 20; i++) {
            const auto& [n, k] = v[i];
            fmt::print("LLC occupancy PC {:#x} {} {}: {:.2f}%\n", std::get<0>(k), cn[std::get<1>(k)],
                       std::get<2>(k) ? "reused" : "not-reused", 100.0 * n / cap);
        }
        // sub-line LLC: resident 8B pieces per 64B line, by the classes of the line's blocks
        static const char* ln[4] = {"regular", "hub", "non-hub", "hub+non-hub"};
        uint64_t nlines_all = 0;
        for (int c = 0; c < 4; c++) for (int k = 1; k <= 8; k++) nlines_all += cachesim::llc_occ_lines[c][k];
        if (nlines_all) {
            for (int c = 0; c < 4; c++) {
                uint64_t n = 0, pieces = 0;
                for (int k = 1; k <= 8; k++) { n += cachesim::llc_occ_lines[c][k]; pieces += k * cachesim::llc_occ_lines[c][k]; }
                if (!n) continue;
                fmt::print("LLC lines {}: {:.2f}% of capacity in {:.1f} lines/sample, mean pieces {:.2f} | pieces 1..8:", ln[c],
                           100.0 * pieces / cap, (double)n / cachesim::llc_occ_samples, (double)pieces / n);
                for (int k = 1; k <= 8; k++) fmt::print(" {:.1f}%", 100.0 * cachesim::llc_occ_lines[c][k] / n);
                fmt::print("\n");
            }
        }
    }
    cachesim_system::print_policy_stats(o, h);
    print_pc_hub_stats(level_names, PC_HUB_TOP_N);
    if (cachesim::L1_AMOEBA && !o.l1_amoeba_record.empty() && !Set::save_l1_record(o.l1_amoeba_record))
        fmt::print(stderr, "--l1-amoeba-record: cannot write '{}'\n", o.l1_amoeba_record);
    if (cachesim::USE_GHOST_CACHE)
        fmt::print("Ghost cache: capacity {} inserts {} lookups {} hits {} evictions {} rejected {}\n",
            cachesim::ghostCache.capacity(), cachesim::ghostCache.debug_insert_count,
            cachesim::ghostCache.debug_lookup_count, cachesim::ghostCache.debug_hit_count,
            cachesim::ghostCache.debug_eviction_count, cachesim::ghostCache.debug_insert_rejected_count);

    if (o.check_invariants)
        fmt::print("Invariants: checks {} | largest count in a check: words held twice in one cache {} | in a private "
                   "level and the LLC {} | in two levels of one core {} | in several cores' private levels {}{}\n",
                   invariants.checks, invariants.max.dup_in_cache, invariants.max.private_and_llc,
                   invariants.max.l1_and_l2, invariants.max.cross_core,
                   (cachesim::AMOEBA || cachesim::L1_AMOEBA) ? " (skipped: Amoeba sets)" : "");
    if (o.check_invariants && cachesim::PROTOCOL && o.num_cores > 1)
        fmt::print("Invariants: coherence {}: largest count in a check (lines): without a state {} | exclusive while another "
                   "core holds the line {} | dirty while another core holds the line {} | dirty in a non-owning state {}\n",
                   cachesim::PROTOCOL->name(), invariants.max.coh_no_state, invariants.max.coh_exclusive_shared,
                   invariants.max.coh_dirty_shared, invariants.max.coh_dirty_state);
    cachesim_system::free_hierarchy(h);
    cache.clear();
    return 0;
}
