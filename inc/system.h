// System setup shared by cachesim_multi (src/main.cc) and embedders such as the Sniper memory manager:
// command-line / YAML options, policy-dependent global settings, hierarchy construction and end-of-run
// policy statistics. Trace handling, the core scheduler and the per-level stats layout stay in main.cc.
#pragma once

#include <string>
#include <vector>
#include "cachesim.h"
#include "core.h"
#include "pin_input.h"

namespace cachesim_system {

// Every option CLI11 binds that is not a cachesim:: / PerformanceModel global.
struct Options {
    std::string tracename;
    TraceFormat trace_format = TraceFormat::CHAMPSIM;
    uint64_t llc_num_sets = 0;
    uint64_t llc_num_ways = 0;
    uint64_t num_iters = 1;
    uint32_t num_cores = 1;
    std::vector<std::string> core_traces;
    std::vector<uint32_t> core_apps;
    ReplacementPolicy replacement_policy = ReplacementPolicy::LRU;
    InsertionPolicy insertion_policy = InsertionPolicy::EXCLUSIVE;
    bool dump_config = false;
    PinConfig pin_cfg;
    SchedulerKind scheduler = SchedulerKind::MIN_CLOCK;
    uint64_t check_invariants = 0;
    std::string l1_amoeba_record, l1_amoeba_oracle;
};

// The hierarchy: per_core[c] = core c's private levels, then the shared LLC (the same object in every view).
struct Hierarchy {
    std::vector<std::vector<BaseCache*>> per_core;
    BaseCache* llc = nullptr;
    SparsityPredictor* predictor = nullptr;
};

// Register every option (and the YAML --config loader) on app. Bound to o and to the simulator globals.
void add_options(CLI::App& app, Options& o);

// After parsing: policy-dependent globals (dueling, iso-area, dropBlocks, ghost cache, ...), the timing model
// and DRAM. Returns false (message on stderr) on an invalid combination.
bool configure(Options& o);

// Build the caches, cachesim::PROTOCOL, cachesim::core_private and cachesim::all_caches. tracename is used by
// trace-driven policies (GRASP, P-OPT). Returns false (message on stderr) on failure.
bool build_hierarchy(Options& o, Hierarchy& h);

// Policy-specific statistics printed after the per-level stats (predictor, HRU/PHRU/..., Amoeba);
// print_pc_hub_stats, --l1-amoeba-record and the ghost cache line are left to the caller (they print after).
void print_policy_stats(const Options& o, const Hierarchy& h);

// Free every core's private levels, the LLC and the predictor.
void free_hierarchy(Hierarchy& h);

}  // namespace cachesim_system
