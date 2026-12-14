// System setup shared by cachesim_multi and embedders (see inc/system.h). Moved verbatim from src/main.cc.
#include "system.h"
#include "yaml_config.h"

namespace cachesim_system {

void add_options(CLI::App& app, Options& o) {
    app.option_defaults()->always_capture_default();
    app.config_formatter(std::make_shared<yaml_config::YamlConfig>());
    app.set_config("--config", "", "YAML system config (configs/default.yaml); command-line flags override it. "
                   "A legacy timing-only .cfg (cpu_frequency: 4000 ...) is accepted too", true);
    app.add_flag("--dump-config", o.dump_config, "Print the effective configuration (file + flags) as YAML and exit");
    app.add_option("--trace", o.tracename, "Path to input trace file, run on core 0 (YAML: trace)")->expected(1)->check(CLI::ExistingFile);
    app.add_option("--num-cores", o.num_cores, "Number of cores; each has a unique id 0..N-1 and private L1D (and L2), and all share the LLC (YAML: num_cores)")->check(CLI::Range(1u, 256u));
    app.add_option("--core-apps", o.core_apps, "Application (address space) id per core, by core id (YAML: core_apps). Cores with the same id share addresses, as threads of one program; default: active cores get 0, 1, 2, ... in core order, i.e. separate programs. A single active core is app 0, whose addresses are unchanged");
    app.add_option("--traces", o.core_traces, "Trace per core, by core id; 'none' = idle core (YAML: traces). Replaces --trace. Currently at most one core may run a trace");
    app.add_option("--trace-format", o.trace_format, "Trace format")->transform(CLI::CheckedTransformer(std::map<std::string, TraceFormat>{
        {"champsim", TraceFormat::CHAMPSIM},
        {"instructions", TraceFormat::INSTRUCTIONS},
        {"pin", TraceFormat::PIN},
    }))->transform(yaml_config::keep_text("trace-format"))->default_str("champsim");
    app.add_option("--num-cache-sets", o.llc_num_sets, "Number of sets in cache (YAML: llc.sets)")->required();
    app.add_option("--num-cache-ways", o.llc_num_ways, "Number of ways in cache (YAML: llc.ways)")->required();
    app.add_option("--cache-block-size", cachesim::BLOCK_SIZE, "Cache block size");

    app.add_option("--replacement-policy", o.replacement_policy, "Cache replacement policy")->transform(CLI::CheckedTransformer(std::map<std::string, ReplacementPolicy>{
        {"lru", ReplacementPolicy::LRU},
        {"hru", ReplacementPolicy::HRU},
        {"hrupp", ReplacementPolicy::HRUpp},
        {"phru", ReplacementPolicy::PHRU},
        {"phrupp", ReplacementPolicy::PHRUpp},
        {"hub_oracle", ReplacementPolicy::HubOracle},
        {"srrip", ReplacementPolicy::SRRIP},
        {"drrip", ReplacementPolicy::DRRIP},
        {"prrip", ReplacementPolicy::PRRIP},
        {"ship_pc", ReplacementPolicy::SHIPPC},
        {"ship_mem", ReplacementPolicy::SHIPMem},
        {"belady", ReplacementPolicy::Belady},
        {"hsrrip", ReplacementPolicy::HSRRIP},
        {"hawkeye", ReplacementPolicy::Hawkeye},
        {"hub_hawkeye", ReplacementPolicy::HubHawkeye},
        {"grasp", ReplacementPolicy::GRASP},
        {"popt", ReplacementPolicy::POPT},
        {"amoeba", ReplacementPolicy::Amoeba}
    }))->transform(yaml_config::keep_text("replacement-policy"))->default_str("lru");
    app.add_option("--insertion-policy", o.insertion_policy, "Cache insertion policy")->transform(CLI::CheckedTransformer(std::map<std::string, InsertionPolicy>{
        {"exclusive", InsertionPolicy::EXCLUSIVE},
    }))->transform(yaml_config::keep_text("insertion-policy"))->default_str("exclusive");
    app.add_flag("--debug", cachesim::DEBUG_ALL, "Enable debug mode");
    app.add_flag("--debug-llc", cachesim::LLC_DEBUG, "Enable debug mode");
    app.add_flag("--debug-l1", cachesim::L1_DEBUG, "Enable debug mode");
    app.add_flag("--debug-replacement-policy", cachesim::REPLACEMENT_POLICY_DEBUG, "Enable debug mode");
    app.add_flag("--no-iso-area", cachesim::NO_ISO_AREA, "Give a smaller-block LLC 64/block-size times the ways instead of sizing it iso-area with the 64B LLC (iso-area is the default for every policy except hrupp and phrupp, which never are)");
    app.add_option("--debug-start", cachesim::START_DEBUG, "Start debugging here");
    app.add_option("--debug-end", cachesim::END_DEBUG, "End debugging here");
    app.add_option("--iters", o.num_iters, "Number of iterations");
    app.add_option("--pin-cmd", o.pin_cfg.cmd, "--trace-format pin: program and arguments to run under Pin, e.g. \"/path/gapbs/pr_spmv_omp -f g.sg -n 1 -i 1\" (YAML: pin.cmd)");
    app.add_option("--pin-roi", o.pin_cfg.roi, "--trace-format pin: ROI marker offsets from _init, \"<start>,<end>\" (as in pin/pin/scripts/gen_traces.sh), or \"magic\": the program's Sniper ROI magic instructions (sim_api.h SimRoiStart/SimRoiEnd, e.g. gapbs_magic/) (YAML: pin.roi)");
    app.add_option("--pin-root", o.pin_cfg.pin_root, "--trace-format pin: Pin kit directory (default $PIN_ROOT) (YAML: pin.root)");
    app.add_option("--pin-tool", o.pin_cfg.tool, "--trace-format pin: pintool (default ../pin/pin/obj-intel64/gap_roi_tracer_mt.so beside CacheSim) (YAML: pin.tool)");
    app.add_option("--pin-bmk", o.pin_cfg.bmk, "--trace-format pin: image the tracer instruments, a substring of its path (default: the program) (YAML: pin.bmk)");
    app.add_option("--pin-tool-args", o.pin_cfg.tool_args, "--trace-format pin: extra tracer knobs, e.g. \"-roiOnce 1\" (YAML: pin.tool_args)");
    app.add_option("--pin-dir", o.pin_cfg.dir, "--trace-format pin: directory for the FIFOs and the program's output (default: a temporary one, removed after a clean run) (YAML: pin.dir)");
    app.add_option("--pin-dump", o.pin_cfg.dump, "--trace-format pin: also save the received records as DIR/trace.t<c>.log, replayable with --trace-format instructions (YAML: pin.dump)");
    app.add_flag("--pin-aslr", o.pin_cfg.aslr, "--trace-format pin: keep address-space randomization for the program (default: off, for reproducible runs) (YAML: pin.aslr)");
    app.add_option("--warmup-instructions", cachesim::WARMUP_INSTRUCTIONS, "Warmup instruction count");
    app.add_flag("--gen-stats", cachesim::GEN_STATS, "Disable iso-area mode");
    app.add_flag("--enable-predictor", cachesim::ENABLE_PREDICTOR, "Enable predictor (not implemented)");
    app.add_flag("--detailed-dram", performance::DETAILED_DRAM, "Enable detailed DRAM timing model");
    app.add_flag("--set-dueling", cachesim::SET_DUELING, "Enable set dueling");
    app.add_option("--rrpv-bits", cachesim::RRPV_BITS, "Bits of the re-reference counter of SRRIP and the policies built on it (HSRRIP, DRRIP, SHiP, GRASP, P-OPT): maxRRPV = 2^bits - 1 (default 2; at least 2, HSRRIP inserts at maxRRPV-2)")->check(CLI::Range(2, 8));
    app.add_option("--num-duels", cachesim::NUM_DUELS, "Max Value of PSEL");
    app.add_option("--psel-max", cachesim::PSEL_MAX, "Max Value of PSEL");
    app.add_option("--psel-threshold", cachesim::PSEL_THRESHOLD, "PSEL Threshold value");
    app.add_option("--psel-hysteresis", cachesim::PSEL_HYSTERESIS, "PSEL mode: break down only below threshold - H, merge back only at or above threshold + H (default psel-max / 8; 0 = plain threshold)");
    app.add_option("--dueling-period", cachesim::DUELING_PERIOD, "Hard cap (instructions) on set dueling before a winner is forced");
    app.add_option("--dueling-mode", cachesim::DUELING_MODE, "Set-dueling decision mechanism: psel (original, live-checked PSEL threshold), ztest (cumulative+windowed conditional-binomial z-test on miss counts), or ztest-ratio (same, but a two-proportion z-test on miss rates)")->transform(CLI::CheckedTransformer(std::map<std::string, DuelingMode>{
        {"psel", DuelingMode::PSEL},
        {"ztest", DuelingMode::ZTEST},
        {"ztest-ratio", DuelingMode::ZTEST_RATIO},
    }))->transform(yaml_config::keep_text("dueling-mode"))->default_str("psel");
    app.add_option("--conf-epoch", cachesim::CONF_EPOCH, "Instructions between set-dueling confidence checkpoints");
    app.add_option("--conf-max", cachesim::CONF_MAX, "Consecutive agreeing checkpoints required to lock a set-dueling winner");
    app.add_option("--conf-margin", cachesim::CONF_MARGIN, "Distance from the PSEL midpoint required for a checkpoint to count as confident (unused by the current decision rule, kept for compatibility)");
    app.add_option("--z-threshold", cachesim::Z_THRESHOLD, "Two-proportion z-score required (cumulative Leader64 vs Leader8 miss rate) for a checkpoint to count as confidently favoring breakdown (ztest mode only)");
    app.add_option("--window-size", cachesim::Z_WINDOW_SIZE, "Number of recent checkpoints used for the windowed z-test (ztest mode only)");
    app.add_option("--window-z-threshold", cachesim::WINDOW_Z_THRESHOLD, "Two-proportion z-score required over the recent window for a checkpoint to count as confidently favoring breakdown (ztest mode only)");
    app.add_flag("--log-dueling-metrics", cachesim::LOG_DUELING_METRICS, "Print a METRIC,... CSV line every conf-epoch instructions with PSEL, cache MPKI, and cumulative/windowed Leader64 vs Leader8 miss rates");
    app.add_flag("--use-ghost-cache", cachesim::USE_GHOST_CACHE, "Enable a small ghost cache that catches lines evicted from the LLC, so PHRU/PHRUpp can detect a line evicted too early via a fast re-miss instead of relying only on block_serviced_from_llc");
    app.add_option("--ghost-cache-size", cachesim::GHOST_CACHE_SIZE, "Ghost cache capacity in entries (only used if --use-ghost-cache is set)");
    app.add_flag("--debug-ghost-cache", cachesim::GHOST_CACHE_DEBUG, "Print a line for every ghost cache insert/lookup/eviction (only used if --use-ghost-cache is set)");
    app.add_option("--ghost-cache-min-serviced", cachesim::GHOST_CACHE_MIN_SERVICED, "A line is only inserted into the ghost cache on LLC eviction if serviced_from_llc exceeds this (only used if --use-ghost-cache is set); default 1 (i.e. requires serviced_from_llc > 1)");
    app.add_option("--l1-sets", cachesim::L1_NUM_SETS, "L1D sets (default 128)");
    app.add_option("--l1-ways", cachesim::L1_NUM_WAYS, "L1D ways, each a 64B line with 8B sectors (default 16 -> 128KB; it prints as sets x ways x 8B)");
    app.add_flag("--l2", cachesim::L2_ENABLED, "Add a sectored L2 (64B lines, 8B sectors, LRU) between L1D and LLC; exclusive like the rest of the hierarchy");
    app.add_option("--l2-sets", cachesim::L2_NUM_SETS, "L2 sets (only used with --l2; default 1024)");
    app.add_option("--l2-ways", cachesim::L2_NUM_WAYS, "L2 ways, each a 64B line (only used with --l2; default 16 -> 1MB)");
    app.add_option("--tag-bdi-bases", cachesim::TAG_BDI_BASES, "Base+Delta LLC tag compression: base tags per set (default 8; 0 = off, uncompressed 51-bit tags). Applies to iso-area 8B sets");
    app.add_option("--tag-bdi-delta", cachesim::TAG_BDI_DELTA, "Base+Delta tag compression: signed delta bits per block (default 10)");
    app.add_flag("--tag-bdi-unconstrained", cachesim::TAG_BDI_UNCONSTRAINED, "Base+Delta tags: keep a tag that fits no base in full (step 2, capacity-only bound) instead of replacing the base with the fewest users");
    // DRAM model (memory.*, queue_model.*): Sniper's constant DRAM model and queue models; see inc/sniper_dram.h.
    auto& sc = PerformanceModel::sniper_cfg;
    app.add_option("--dram-model", PerformanceModel::dram_model, "DRAM timing: simple (default: the original formula, no queue, no writebacks) or sniper (Sniper's constant model + queue + 64B writebacks; with --detailed-dram our bank/row latency + Sniper's queue) (YAML: memory.model)")->transform(CLI::CheckedTransformer(std::map<std::string, PerformanceModel::DramModel>{
        {"sniper", PerformanceModel::DramModel::SNIPER},
        {"simple", PerformanceModel::DramModel::SIMPLE},
    }))->transform(yaml_config::keep_text("dram-model"))->default_str("simple");
    app.add_option("--dram-latency", sc.latency_ns, "Sniper DRAM: fixed access latency in ns (perf_model/dram/latency) (YAML: memory.latency_ns)");
    app.add_option("--dram-bandwidth", sc.per_controller_bandwidth, "Sniper DRAM: GB/s per controller (perf_model/dram/per_controller_bandwidth) (YAML: memory.per_controller_bandwidth)");
    app.add_option("--dram-controllers", sc.num_controllers, "Sniper DRAM: number of controllers, -1 = one every controllers_interleaving cores (perf_model/dram/num_controllers) (YAML: memory.num_controllers)");
    app.add_option("--dram-controllers-interleaving", sc.controllers_interleaving, "Sniper DRAM: with -1 controllers, one controller every N cores, 0 = every core (perf_model/dram/controllers_interleaving) (YAML: memory.controllers_interleaving)");
    app.add_option("--dram-home-lookup-param", sc.home_lookup_param, "Sniper DRAM: addresses interleave across controllers every 2^N bytes (perf_model/dram_directory/home_lookup_param) (YAML: memory.home_lookup_param)");
    app.add_option("--dram-queue-model", sc.queue_type, "Sniper DRAM queue model: history_list, windowed_mg1, basic, contention (perf_model/dram/queue_model/type) (YAML: memory.queue_model)")->check(CLI::IsMember({"history_list", "windowed_mg1", "basic", "contention"}));
    app.add_option("--dram-queue-enabled", sc.queue_enabled, "Sniper DRAM: model queueing (perf_model/dram/queue_model/enabled) (YAML: memory.queue_enabled)");
    app.add_option("--queue-history-max-list", sc.history_max_list_size, "history_list: free intervals kept (queue_model/history_list/max_list_size) (YAML: queue_model.history_list.max_list_size)");
    app.add_option("--queue-history-analytical", sc.history_analytical, "history_list: use the average delay for requests older than every kept interval (queue_model/history_list/analytical_model_enabled) (YAML: queue_model.history_list.analytical_model_enabled)");
    app.add_option("--queue-mg1-window", sc.mg1_window_ns, "windowed_mg1: window in ns (queue_model/windowed_mg1/window_size) (YAML: queue_model.windowed_mg1.window_size)");
    app.add_option("--queue-basic-ma-enabled", sc.basic_ma_enabled, "basic: moving average of arrival times (queue_model/basic/moving_avg_enabled) (YAML: queue_model.basic.moving_avg_enabled)");
    app.add_option("--queue-basic-ma-window", sc.basic_ma_window, "basic: moving average window (queue_model/basic/moving_avg_window_size) (YAML: queue_model.basic.moving_avg_window_size)");
    app.add_option("--queue-basic-ma-type", sc.basic_ma_type, "basic: arithmetic_mean, geometric_mean or median (queue_model/basic/moving_avg_type) (YAML: queue_model.basic.moving_avg_type)")->check(CLI::IsMember({"arithmetic_mean", "geometric_mean", "median"}));
    app.add_option("--scheduler", o.scheduler, "Multicore: which core steps next - min_clock (default: the core with the smallest clock, lowest id on ties; LLC accesses then arrive in time order) or round_robin_skip (the next core in id order whose clock is not ahead of the current one) (YAML: scheduler)")->transform(CLI::CheckedTransformer(std::map<std::string, SchedulerKind>{
        {"round_robin_skip", SchedulerKind::ROUND_ROBIN_SKIP},
        {"min_clock", SchedulerKind::MIN_CLOCK},
    }))->transform(yaml_config::keep_text("scheduler"))->default_str("min_clock");
    app.add_option("--check-invariants", o.check_invariants, "Check hierarchy invariants every N schedule steps and at the end (0 = off): words held twice in one cache, in a private level and the LLC, in two levels of one core, or in two cores' private levels; prints the first violation of each kind and a summary (YAML: debug.check_invariants)");
    app.add_option("--coherence", cachesim::COHERENCE, "Multicore coherence protocol among private caches (coherence.h): mesi (default), msi or none; unbounded exact directory beside the exclusive LLC (YAML: coherence.protocol)")->transform(CLI::CheckedTransformer(std::map<std::string, coh::Kind>{
        {"msi", coh::Kind::MSI},
        {"mesi", coh::Kind::MESI},
        {"none", coh::Kind::NONE},
    }))->transform(yaml_config::keep_text("coherence"))->default_str("mesi");
    app.add_flag("--serviced-from-c2c,!--no-serviced-from-c2c", cachesim::SERVICED_FROM_C2C, "Coherence: a cache-to-cache transfer adds 1 to the serviced_from_llc counts (the demanded word's and the line's; PHRU's hub signal, SRRIP's reuse insertion) in the new and the source copy, as an LLC hit does - no separate counter; on by default, --no-serviced-from-c2c blocks every such increment (YAML: coherence.serviced_from_c2c: true|false)")->default_str("true");
    app.add_option("--snoop-cycles", cachesim::SNOOP_CYCLES, "Coherence: cycles for a remote private-cache access (cache-to-cache transfer, invalidation, downgrade); 0 = l1d_latency (YAML: coherence.snoop_cycles)");
    app.add_flag("--llc-line-writeback", cachesim::LLC_LINE_WRITEBACK, "Evicting a dirty sub-line (8B) LLC block writes back its line's other dirty blocks in the same set in the same 64B write and marks them clean (they stay cached); off: one 64B write per dirty block (YAML: memory.llc_line_writeback)");
    app.add_option("--llc-occupancy-sample", cachesim::LLC_OCC_PERIOD, "Diagnostic: every N instructions (all cores), count the LLC's resident 8B words by inserting PC, data class (hubs.py labels: regular/hub/non-hub) and whether the block was reused in the LLC; prints the mean share of capacity at the end; 0 = off (YAML: debug.llc_occupancy_sample)");
    app.add_flag("--shared-llc-history", cachesim::SHARED_LLC_HISTORY, "Diagnostic: copies of a block in different cores' private caches share their LLC round-trip count (PHRU's hub signal) when inserted into the LLC; no effect with one core (YAML: debug.shared_llc_history)");
    app.add_flag("--debug-schedule", Core::debug_schedule, "Print a SCHED line for every core step, barrier arrival and release (multicore)");
    app.add_flag("--debug-timing", cachesim::DEBUG_TIMING, "Print each demand access's event time at every level it looks up, at memory, and when its data is back (TIME lines)");
    app.add_flag("--debug-tag-bdi", cachesim::DEBUG_TAG_BDI, "Print every Base+Delta tag encode, lookup, release and base replacement (LLC)");
    app.add_option("--amoeba-insert", cachesim::AMOEBA_INSERT, "amoeba: words of an L1D victim to store as one block - span (first to last touched word, default), line (whole line)")->transform(CLI::CheckedTransformer(std::map<std::string, AmoebaInsert>{
        {"span", AmoebaInsert::SPAN},
        {"line", AmoebaInsert::LINE},
    }))->transform(yaml_config::keep_text("amoeba-insert"))->default_str("span");
    app.add_option("--amoeba-words", cachesim::AMOEBA_WORDS, "amoeba (debug): words per set, overriding the iso-area / naive size");
    app.add_flag("--amoeba-free-tags", cachesim::AMOEBA_FREE_TAGS, "amoeba (debug): blocks take no tag word, only their data words");
    app.add_flag("--l1-amoeba", cachesim::L1_AMOEBA, "cachesim_multi: make the L1D an Amoeba-Cache (8B words, iso-area with the 64B L1D); a miss fetches the words the line used in its previous L1 residency (the whole line on its first touch), the rest of the line is dropped. Not with --l2, set dueling or an amoeba LLC");
    app.add_option("--l1-amoeba-fetch", cachesim::L1_AMOEBA_FETCH, "--l1-amoeba: what a miss fetches around the demanded word - history (span used in the line's previous L1 residency, default), line (whole line), oracle (span recorded for this residency, needs --l1-amoeba-oracle)")->transform(CLI::CheckedTransformer(std::map<std::string, L1AmoebaFetch>{
        {"history", L1AmoebaFetch::HISTORY},
        {"line", L1AmoebaFetch::LINE},
        {"oracle", L1AmoebaFetch::ORACLE},
    }))->transform(yaml_config::keep_text("l1-amoeba-fetch"))->default_str("history");
    app.add_flag("--l1-amoeba-keep-llc", cachesim::L1_AMOEBA_KEEP_LLC, "--l1-amoeba: words of a line the L1D does not take stay in / go into the LLC as a partial line instead of being dropped (breaks line-level exclusivity)");
    app.add_option("--l1-amoeba-record", o.l1_amoeba_record, "--l1-amoeba: write every L1 residency's used-word mask per line to this file (input for --l1-amoeba-oracle)");
    app.add_option("--l1-amoeba-oracle", o.l1_amoeba_oracle, "--l1-amoeba-fetch oracle: per-residency used-word masks recorded by --l1-amoeba-record");
    app.add_option("--popt-elem-size", POPT::elem_size, "popt: bytes per element of the irregularly accessed array (default 4; must match the matrix)");
    app.add_option("--popt-graph-dir", POPT::graph_dir, "popt: directory with <G>.<order>.sg or <G>/<G>.<order>.sg, for kernels P-OPT handles with matrices built from the graph (sssp, bc, bfs, cc); also searched: ../gapbs_traces/inputs/<G>, <bin>/../../gapbs_traces/inputs/<G>");
    app.add_flag("--popt-hooks", POPT::hooks, "popt: take the irregular array, the pull-loop window and the clock (currDstID) from the kernel's hooks (inc/popt_hooks.h; Sniper SimUser magic via cachesim_embed::user) instead of inferring them from the trace; needs --popt-graph");
    app.add_option("--popt-graph", POPT::graph_file, "popt --popt-hooks: the kernel's input graph (.sg); the Rereference Matrix is built from it in memory");
    app.add_option("--popt-matrix-dir", POPT::matrix_dir, "popt: directory holding <G>.<order>[.wd].popt Rereference Matrices (tools/popt_matrix.cc); also searched: data/popt, <bin>/../data/popt");
    yaml_config::add_timing_options(app);
    // An option or flag given more than once takes the last value instead of failing the parse, so a caller can
    // append overrides to a base command line (Sniper cs_*.cfg args + flex run.sh cs="..."). List options
    // (--traces, --core-apps, ...) are unchanged: they keep every value.
    for (CLI::Option* opt : app.get_options())
        if (opt->get_items_expected_max() <= 1)
            opt->multi_option_policy(CLI::MultiOptionPolicy::TakeLast);
}

bool configure(Options& o) {
    if (cachesim::PSEL_HYSTERESIS == UINT64_MAX)
        cachesim::PSEL_HYSTERESIS = cachesim::PSEL_MAX / 8;

    if (cachesim::USE_GHOST_CACHE) {
        // A ghost cache entry is one address tag at the LLC's CURRENT block
        // size. At 8B blocks, the same cacheline needs 8 tag slots instead
        // of 1 to cover the same look-back window in terms of actual
        // cachelines - scale capacity by CACHELINE_SIZE/BLOCK_SIZE so
        // --ghost-cache-size keeps meaning "cachelines tracked" regardless
        // of block size.
        uint64_t scale_factor = CACHELINE_SIZE / cachesim::BLOCK_SIZE;
        cachesim::ghostCache.resize(cachesim::GHOST_CACHE_SIZE * scale_factor);
        cachesim::ghostCache.debug = cachesim::GHOST_CACHE_DEBUG;
    }

    // Smaller-block LLCs are sized iso-area with the 64B LLC unless
    // --no-iso-area; HRUpp and PHRUpp are the non-iso-area bounds and turn it
    // off below.
    cachesim::isoArea = !cachesim::NO_ISO_AREA;
    switch(o.replacement_policy) {
        case ReplacementPolicy::LRU:
            cachesim::SET_DUELING = false;
            break;
        case ReplacementPolicy::HRU:
            cachesim::dropBlocks = true;
            break;
        case ReplacementPolicy::HRUpp:
            cachesim::dropBlocks = true;
            cachesim::isoArea = false;
            break;
        case ReplacementPolicy::PHRUpp:
            cachesim::dropBlocks = false;
            cachesim::isoArea = false;
            break;
        case ReplacementPolicy::PHRU:
        case ReplacementPolicy::HubOracle:
            cachesim::dropBlocks = true;
            break;
        case ReplacementPolicy::Belady:
            cachesim::SET_DUELING = false;
            break;
        case ReplacementPolicy::Hawkeye:
        case ReplacementPolicy::HubHawkeye:
        case ReplacementPolicy::GRASP:
        case ReplacementPolicy::POPT:
            cachesim::SET_DUELING = false;
            break;
        case ReplacementPolicy::Amoeba:
            // Amoeba sets keep their own tag words, so Base+Delta tags are off;
            // sets are sized from the 64B budget unless --no-iso-area.
            if (cachesim::BLOCK_SIZE != 8) {
                fmt::print(stderr, "amoeba models a word-granularity LLC; use --cache-block-size 8\n");
                return false;
            }
            cachesim::AMOEBA = true;
            cachesim::TAG_BDI_BASES = 0;
            cachesim::SET_DUELING = false;
            break;
        default:
            cachesim::dropBlocks = false;
            break;
    }

    if (cachesim::BLOCK_SIZE == 64) {
        cachesim::SET_DUELING = false;
    }

    if (cachesim::TAG_BDI_BASES > 0 && cachesim::isoArea && cachesim::BLOCK_SIZE < CACHELINE_SIZE) {
        fmt::print("Tag BDI ({}): bases {} delta {} bits -> {}B LLC sets get {} ways (uncompressed iso-area would give {})\n",
            cachesim::TAG_BDI_UNCONSTRAINED ? "unconstrained" : "base replacement", cachesim::TAG_BDI_BASES, cachesim::TAG_BDI_DELTA, cachesim::BLOCK_SIZE,
            get_iso_area_cache(o.llc_num_sets, o.llc_num_ways, cachesim::BLOCK_SIZE),
            [&]{ auto b = cachesim::TAG_BDI_BASES; cachesim::TAG_BDI_BASES = 0; auto w = get_iso_area_cache(o.llc_num_sets, o.llc_num_ways, cachesim::BLOCK_SIZE); cachesim::TAG_BDI_BASES = b; return w; }());
    }

    try {
        const auto& timing = yaml_config::timing_params();
        PerformanceModel::populateModel(std::unordered_map<std::string, ParamType>(timing.begin(), timing.end()), "--config");
        PerformanceModel::initDram(o.num_cores);
    } catch (const std::exception& e) {
        std::cerr << e.what() << std::endl;
        return false;
    }
    return true;
}

bool build_hierarchy(Options& o, Hierarchy& h) {
    cachesim::PROTOCOL = coh::make(cachesim::COHERENCE);   // null for --coherence none
    // h.per_core[c] = core c's view of the hierarchy: its private levels, then the shared LLC.
    h.per_core.assign(o.num_cores, {});
    // The sparsity predictor is off unless --enable-predictor (its tables are printed by --gen-stats): without
    // either, no instance - access_multi_level then uses the values a disabled predictor returns.
    if (cachesim::ENABLE_PREDICTOR || cachesim::GEN_STATS)
        h.predictor = new SparsityPredictor(0.4, 1024, cachesim::WARMUP_INSTRUCTIONS);
    // h.predictor = new SparsityPredictor(0.4, 1024, cachesim::WARMUP_INSTRUCTIONS);   // (was: always)
#ifdef MULTI_LEVEL
    //cache[0] = new Cache<Set>("L1D", 128, 16, cachesim::BLOCK_SIZE, 0, false, ReplacementPolicy::LRU, o.insertion_policy);
    if (cachesim::L1_AMOEBA && (cachesim::L2_ENABLED || cachesim::SET_DUELING || cachesim::AMOEBA)) {
        fmt::print(stderr, "--l1-amoeba supports two levels only, without set dueling or an amoeba LLC\n");
        return false;
    }
    for (uint32_t c = 0; c < o.num_cores; ++c) {   // private levels of each core: L1D, L2 (core 0), L1D.1, L2.1, ...
        auto& view = h.per_core[c];
        const std::string sfx = c == 0 ? "" : fmt::format(".{}", c);
        if (cachesim::L1_AMOEBA)
            view.push_back(new Cache<Set>("L1D" + sfx, cachesim::L1_NUM_SETS, cachesim::L1_NUM_WAYS, 8, CacheLevel::L1D, false, ReplacementPolicy::Amoeba, o.insertion_policy));
        else
            view.push_back(new Cache<SectoredSet>("L1D" + sfx, cachesim::L1_NUM_SETS, cachesim::L1_NUM_WAYS, 8, CacheLevel::L1D, true, ReplacementPolicy::LRU, o.insertion_policy));
        if (cachesim::L2_ENABLED)
            view.push_back(new Cache<SectoredSet>("L2" + sfx, cachesim::L2_NUM_SETS, cachesim::L2_NUM_WAYS, 8, CacheLevel::L2, true, ReplacementPolicy::LRU, o.insertion_policy));
    }
    if (cachesim::L1_AMOEBA) {
        if (cachesim::L1_AMOEBA_FETCH == L1AmoebaFetch::ORACLE && !Set::load_l1_oracle(o.l1_amoeba_oracle)) {
            fmt::print(stderr, "--l1-amoeba-fetch oracle: cannot read --l1-amoeba-oracle '{}'\n", o.l1_amoeba_oracle);
            return false;
        }
        Set::am_l1_recording = !o.l1_amoeba_record.empty();
        fmt::print("Amoeba L1D: {} sets x {} words (iso-area with {} x 64B ways)\n", cachesim::L1_NUM_SETS,
            get_amoeba_words(cachesim::L1_NUM_SETS, cachesim::L1_NUM_WAYS), cachesim::L1_NUM_WAYS);
    }
    GRASP::trace_path = o.tracename;
    GRASP::llc_bytes = o.llc_num_sets * o.llc_num_ways * CACHELINE_SIZE;
    if (o.replacement_policy == ReplacementPolicy::POPT) {
        // P-OPT gives up LLC ways for two epochs of its rereference matrix, taken from the 64B-equivalent ways
        // before iso-area sizing. Sub-64B blocks use the same 64B-granularity matrix (coarse next references).
        if (!(POPT::hooks ? POPT::setup_hooks() : POPT::setup(o.tracename)))
            return false;
        uint64_t reserved = POPT::active ? POPT::reserved_ways(o.llc_num_sets, CACHELINE_SIZE) : 0;
        if (reserved >= o.llc_num_ways) {
            fmt::print(stderr, "popt: rereference matrix needs {} of {} LLC ways\n", reserved, o.llc_num_ways);
            return false;
        }
        if (POPT::active)
            fmt::print("POPT: reserving {} of {} LLC ways for the rereference matrix\n", reserved, o.llc_num_ways);
        o.llc_num_ways -= reserved;
    }
    h.llc = new Cache<Set>("LLC", o.llc_num_sets, o.llc_num_ways, cachesim::BLOCK_SIZE, CacheLevel::LLC, false, o.replacement_policy, o.insertion_policy);
    for (auto& view : h.per_core)
        view.push_back(h.llc);
    if (h.predictor) {
        if (cachesim::ENABLE_PREDICTOR) h.predictor->enable();
        else h.predictor->disable();
        if (cachesim::useMemSignature)
            h.predictor->set_mem_signature();
        else
            h.predictor->set_pc_signature();
    }
#else
    // Single-level build: one cache, shared by every core.
    h.llc = new Cache<Set>("L1D", o.llc_num_sets, o.llc_num_ways, cachesim::BLOCK_SIZE, CacheLevel::L1D, false, o.replacement_policy, o.insertion_policy);
    for (auto& view : h.per_core)
        view.push_back(h.llc);
#endif
    for (const auto& view : h.per_core)        // each core's private levels, for the snoop filter
        cachesim::core_private.emplace_back(view.begin(), view.end() - (view.size() > 1 ? 1 : 0));
    for (const auto& view : h.per_core)        // every cache once (private levels, then the shared last level)
        for (size_t i = 0; i + 1 < view.size(); ++i)
            cachesim::all_caches.push_back(view[i]);
    if (!h.per_core.empty() && !h.per_core[0].empty())
        cachesim::all_caches.push_back(h.per_core[0].back());
    return true;
}

void print_policy_stats(const Options& o, const Hierarchy& h) {
    if (cachesim::GEN_STATS && h.predictor)
        h.predictor->print_stats();
    if (o.replacement_policy == ReplacementPolicy::HRU)
        Set::print_reuse_by_degree("HRU");
    if (o.replacement_policy == ReplacementPolicy::PHRU)
        PHRU::print_heuristic_stats();
    if (o.replacement_policy == ReplacementPolicy::PHRUpp)
        PHRUpp::print_heuristic_stats();
    if (o.replacement_policy == ReplacementPolicy::HubHawkeye)
        HubHawkeye::print_stats();
    if (o.replacement_policy == ReplacementPolicy::GRASP)
        GRASP::print_stats();
    if (o.replacement_policy == ReplacementPolicy::POPT)
        POPT::print_stats();
    if (o.replacement_policy == ReplacementPolicy::Belady)
        Belady::print_stats();
    if (o.replacement_policy == ReplacementPolicy::LRU && cachesim::BLOCK_SIZE < CACHELINE_SIZE)
        LRU::print_stats();
    if (o.replacement_policy == ReplacementPolicy::Amoeba)
        Set::print_amoeba_stats();
    if (cachesim::L1_AMOEBA)
        Set::print_l1_amoeba_stats();
}

void free_hierarchy(Hierarchy& h) {
    for (auto& view : h.per_core)
        for (size_t i = 0; i + 1 < view.size(); ++i)
            delete view[i];
    delete h.llc;
    h.llc = nullptr;
    h.per_core.clear();
#ifdef MULTI_LEVEL
    delete h.predictor;
#endif
    h.predictor = nullptr;
}

}  // namespace cachesim_system
