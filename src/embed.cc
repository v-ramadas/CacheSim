// CacheSim as an embedded memory hierarchy (inc/cachesim_embed.h): options and hierarchy from inc/system.h,
// one access_multi_level call per data access, statistics into a file at the end.
//
// Threads: the embedder calls access() from one host thread per core, concurrently. Locks (spin locks):
//   core lock c  - core c's private caches. An L1D hit that needs nothing else (l1_hit_fast) runs under it alone.
//   global lock  - everything else (LLC, DRAM model, coherence directory, statistics). A full access takes the global
//                  lock, then its core lock; inside access_multi_level, OtherCoresGuard regions also take the other
//                  cores' locks (ascending) while they read / change those cores' private caches.
// Order: global -> own core -> other cores (ascending); a fast path holds only its own core lock, so no cycles.
// CACHESIM_EMBED_FAST=0 in the environment disables the fast path (every access is a full one).
#include "cachesim_embed.h"

#include <fcntl.h>
#include <unistd.h>
#include <cstdio>
#include <sstream>
#include <atomic>
#include <memory>
#include <cstdlib>
#include "system.h"
#include "popt_hooks.h"
#include "popt_replacement_policy.h"

namespace {

// Test-and-test-and-set spin lock, one per cache line.
struct alignas(64) SpinLock {
    std::atomic<bool> held{false};
    void lock() {
        for (;;) {
            if (!held.exchange(true, std::memory_order_acquire))
                return;
            while (held.load(std::memory_order_relaxed))
                __builtin_ia32_pause();
        }
    }
    void unlock() { held.store(false, std::memory_order_release); }
};

struct alignas(64) PerCore {
    SpinLock lock;                 // this core's private caches (and the fields below)
    Packet access, eviction, fill, invalidation;
    uint64_t instructions = 0;     // retired, as last reported by the embedder
    uint64_t instructions_counted = 0;   // ... of which added to cachesim::instCount (under the global lock)
    uint64_t fast_cycles = 0;      // L1D lookups of fast hits not yet added to the global cycle count
    uint64_t accesses = 0, fast_hits = 0;
    std::vector<uint64_t> misses;  // per level: accesses that missed it
};

cachesim_system::Options opts;
cachesim_system::Hierarchy hier;
std::unique_ptr<PerCore[]> cores;
uint32_t ncores = 0;
SpinLock global_lock;
bool fast_path = true;

// OtherCoresGuard hooks: take / release every other core's lock (ascending). Reentrant per thread.
thread_local int others_depth = 0;
void lock_others(uint32_t core) {
    if (others_depth++ > 0) return;
    for (uint32_t c = 0; c < ncores; ++c)
        if (c != core) cores[c].lock.lock();
}
void unlock_others(uint32_t core) {
    if (--others_depth > 0) return;
    for (uint32_t c = ncores; c-- > 0;)
        if (c != core) cores[c].lock.unlock();
}
std::string stats_file;
bool ready = false;

// Send stdout to stats_file (appending) while CacheSim prints its setup / statistics.
struct StdoutToFile {
    int saved = -1;
    explicit StdoutToFile(const std::string& path) {
        if (path.empty()) return;
        std::fflush(stdout);
        int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd < 0) return;
        saved = ::dup(STDOUT_FILENO);
        ::dup2(fd, STDOUT_FILENO);
        ::close(fd);
    }
    ~StdoutToFile() {
        if (saved < 0) return;
        std::fflush(stdout);
        ::dup2(saved, STDOUT_FILENO);
        ::close(saved);
    }
};

bool trace_only(ReplacementPolicy p) {
    return p == ReplacementPolicy::Belady || p == ReplacementPolicy::GRASP ||
           (p == ReplacementPolicy::POPT && !POPT::hooks) || p == ReplacementPolicy::HubOracle;
}

}  // namespace

namespace cachesim_embed {

static bool init_impl(const std::string& args, uint32_t num_cores, const std::string& stats_path, std::string& err) {
    if (ready) { err = "cachesim_embed::init called twice"; return false; }
    stats_file = stats_path;
    if (!stats_file.empty()) {   // start the file afresh
        if (FILE* f = std::fopen(stats_file.c_str(), "w")) std::fclose(f);
    }
    StdoutToFile redirect(stats_file);
    std::vector<std::string> words{"cachesim_embed"};
    std::istringstream in(args);
    for (std::string w; in >> w;) words.push_back(w);
    std::vector<char*> argv;
    for (auto& w : words) argv.push_back(w.data());

    CLI::App app{"CacheSim (embedded)"};
    cachesim_system::add_options(app, opts);
    try {
        app.parse((int)argv.size(), argv.data());
    } catch (const CLI::ParseError& e) {
        err = std::string("CacheSim options: ") + e.what();
        return false;
    }
    if (trace_only(opts.replacement_policy) || cachesim::L1_AMOEBA) {
        err = "CacheSim: belady, grasp, popt (without --popt-hooks), hub_oracle and --l1-amoeba need trace files; "
              "not available embedded";
        return false;
    }
    opts.num_cores = num_cores;
    opts.core_apps.assign(num_cores, 0);       // threads of one program share addresses
    opts.trace_format = TraceFormat::PIN;      // live input (no trace files)
    opts.tracename = "embedded";
    if (cachesim::PSEL_HYSTERESIS == UINT64_MAX)
        cachesim::PSEL_HYSTERESIS = cachesim::PSEL_MAX / 8;
    if (!cachesim_system::configure(opts)) { err = "CacheSim: invalid configuration (see " + stats_file + ")"; return false; }
    if (!cachesim_system::build_hierarchy(opts, hier)) { err = "CacheSim: cannot build the hierarchy (see " + stats_file + ")"; return false; }
    ncores = num_cores;
    cores.reset(new PerCore[num_cores]);
    for (uint32_t c = 0; c < num_cores; ++c)
        cores[c].misses.assign(hier.per_core[c].size(), 0);
    cachesim::LOCK_OTHER_CORES = lock_others;
    cachesim::UNLOCK_OTHER_CORES = unlock_others;
    cachesim::PC_HUB_STATS = false;   // no node degrees here; a global map every access would update
    if (const char* f = std::getenv("CACHESIM_EMBED_FAST"))
        fast_path = std::string(f) != "0";
    fmt::print("Embedded: {} cores, CacheSim clock period {} fs, fast L1D hits {}, args: {}\n", num_cores,
               PerformanceModel::periodFs(), fast_path ? "on" : "off", args);
    ready = true;
    return true;
}

bool init(const char* args, uint32_t num_cores, const char* stats_path, char* err, size_t err_size) {
    std::string e;
    bool ok = init_impl(args ? args : "", num_cores, stats_path ? stats_path : "", e);
    if (!ok && err && err_size) std::snprintf(err, err_size, "%s", e.c_str());
    return ok;
}

uint64_t period_fs() { return PerformanceModel::periodFs(); }

int num_levels() { return hier.per_core.empty() ? 0 : (int)hier.per_core[0].size(); }

uint64_t access(uint32_t core, uint64_t address, uint64_t pc, bool is_write, uint64_t now_fs, uint64_t core_instructions,
                int* served_by) {
    PerCore& pc_state = cores[core];
    auto& view = hier.per_core[core];
    const uint64_t paddr = translate(address, 0), ppc = translate(pc, 0);
    // Fast path: an L1D hit that needs only this core's caches. Latency 0 (the L1D lookup is the embedder's).
    if (fast_path) {
        pc_state.lock.lock();
        if (l1_hit_fast(view, &pc_state.access, paddr, ppc, !is_write, core)) {
            if (core_instructions > pc_state.instructions)
                pc_state.instructions = core_instructions;
            ++pc_state.fast_cycles;   // processCPU's 1 cycle, added to the global count at the next full access
            ++pc_state.accesses;
            ++pc_state.fast_hits;
            pc_state.lock.unlock();
            if (served_by) *served_by = 0;
            return 0;
        }
        pc_state.lock.unlock();
    }
    // Full access: global lock, then this core's lock (other cores' locks inside OtherCoresGuard regions).
    global_lock.lock();
    pc_state.lock.lock();
    if (core_instructions > pc_state.instructions)
        pc_state.instructions = core_instructions;
    // Instruction-based epochs (dueling) and MPKI: this core's instructions so far, and its fast hits' cycles.
    cachesim::instCount += pc_state.instructions - pc_state.instructions_counted;
    pc_state.instructions_counted = pc_state.instructions;
    PerformanceModel::addCycles(pc_state.fast_cycles);
    pc_state.fast_cycles = 0;
    const uint64_t period = PerformanceModel::periodFs();
    const uint64_t issue = now_fs / period;
    // The embedder's core model accounts for instruction execution: charge only the 1-cycle L1D lookup, which
    // access_multi_level folds into the issue time (an L1D hit completes at the issue time).
    cachesim::ISSUE_INSTRUCTIONS = 1;
    int hit_at = access_multi_level(view, &pc_state.access, &pc_state.eviction, &pc_state.fill,
                                    &pc_state.invalidation, hier.predictor, paddr, ppc,
                                    !is_write, UINT64_MAX, 0, 0.0f, issue, core);
    const uint64_t done = pc_state.access.event_time;
    ++pc_state.accesses;
    if (served_by) *served_by = hit_at;
    for (int i = 0; i < hit_at && i < (int)pc_state.misses.size(); ++i)
        ++pc_state.misses[i];
    pc_state.lock.unlock();
    global_lock.unlock();
    // The L1D lookup (1 cycle) belongs to the embedder's load pipeline, as with Sniper's fast_nehalem (L1 hit
    // latency 0): return the time beyond it, so an L1D hit is 0 and a miss is the lower levels' time.
    const uint64_t l1 = PerformanceModel::l1LookupCycles();
    return done > issue + l1 ? (done - issue - l1) * period : 0;
}

void user(uint32_t core, uint64_t cmd, uint64_t value) {
    if (!ready || !POPT_HOOK_IS(cmd)) return;
    // Addresses are translated as access() translates them (application 0: unchanged).
    if (cmd == POPT_HOOK_ARRAY_BASE) value = translate(value, 0);
    global_lock.lock();
    if (cmd == POPT_HOOK_INDEX) {   // once per vertex: no output, so no stdout redirect
        POPT::hook(core, cmd, value);
    } else {
        StdoutToFile redirect(stats_file);   // hook-mode messages (matrix built) go to the stats file
        POPT::hook(core, cmd, value);
    }
    global_lock.unlock();
}

void finish() {
    if (!ready) return;
    ready = false;
    StdoutToFile redirect(stats_file);
    uint64_t total_instructions = 0, fast_hits = 0, accesses = 0;
    for (uint32_t c = 0; c < ncores; ++c) {   // fold what fast hits left per core
        total_instructions += cores[c].instructions;
        cachesim::instCount += cores[c].instructions - cores[c].instructions_counted;
        cores[c].instructions_counted = cores[c].instructions;
        PerformanceModel::addCycles(cores[c].fast_cycles);
        cores[c].fast_cycles = 0;
        fast_hits += cores[c].fast_hits;
        accesses += cores[c].accesses;
    }
    // Per-level stats in cachesim_multi's order: core 0's L1D, the LLC (all cores' instructions), core 0's middle
    // levels, then the other cores' private levels.
    auto print_private = [&](uint32_t c, bool l1_only, bool skip_l1) {
        const auto& view = hier.per_core[c];
        for (size_t i = 0; i + 1 < view.size(); ++i)
            if ((i == 0 || !l1_only) && (i != 0 || !skip_l1))
                view[i]->print_stats(cores[c].instructions, "embedded");
    };
    print_private(0, true, false);
    hier.llc->print_stats(cachesim::instCount, fmt::format("({} cores)", ncores));
    print_private(0, false, true);
    for (uint32_t c = 1; c < ncores; ++c)
        print_private(c, false, false);
    PerformanceModel::printDramStats();
    for (uint32_t c = 0; c < ncores; ++c) {
        const auto& view = hier.per_core[c];
        fmt::print("Core {}: instructions {} accesses {}", c, cores[c].instructions, cores[c].accesses);
        for (size_t i = 0; i < view.size(); ++i)
            fmt::print(" | {} misses {} MPKI {:.6f}", view[i]->get_name(), cores[c].misses[i],
                       cores[c].instructions ? 1000.0 * cores[c].misses[i] / cores[c].instructions : 0.0);
        fmt::print("\n");
    }
    if (cachesim::PROTOCOL && ncores > 1) {
        const auto& c = cachesim::coh;
        fmt::print("System: coherence {} (unbounded snoop filter): cache-to-cache reads {} writes {} | downgrades {} | "
                   "upgrades {} | invalidated copies {} | shared victims dropped {} | violations {}\n",
                   cachesim::PROTOCOL->name(), c.c2c_reads, c.c2c_writes, c.downgrades, c.upgrades, c.invalidated_copies,
                   c.shared_victims_dropped, c.violations);
    }
    fmt::print("System: LLC dirty evictions: full-line {} | partial-line {} | line-writeback {} (siblings cleaned {})\n",
               cachesim::llc_wb_full, cachesim::llc_wb_partial, cachesim::LLC_LINE_WRITEBACK ? "on" : "off",
               cachesim::llc_wb_siblings_cleaned);
    const auto& o = cachesim::llc_order;
    fmt::print("System: instructions {} | LLC arrival order: demand accesses {} | out of time order {} ({:.2f}%) | "
               "late by mean {:.1f} max {} cycles\n", total_instructions, o.accesses, o.out_of_order,
               o.accesses ? 100.0 * o.out_of_order / o.accesses : 0.0,
               o.out_of_order ? (double)o.late_sum / o.out_of_order : 0.0, o.late_max);
    fmt::print("Embedded: accesses {} | fast L1D hits {} ({:.2f}%)\n", accesses, fast_hits,
               accesses ? 100.0 * fast_hits / accesses : 0.0);
    cachesim_system::print_policy_stats(opts, hier);
    if (cachesim::USE_GHOST_CACHE)
        fmt::print("Ghost cache: capacity {} inserts {} lookups {} hits {} evictions {} rejected {}\n",
            cachesim::ghostCache.capacity(), cachesim::ghostCache.debug_insert_count,
            cachesim::ghostCache.debug_lookup_count, cachesim::ghostCache.debug_hit_count,
            cachesim::ghostCache.debug_eviction_count, cachesim::ghostCache.debug_insert_rejected_count);
    cachesim_system::free_hierarchy(hier);
}

}  // namespace cachesim_embed
