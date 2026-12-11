# CacheSim

A trace-driven cache simulator for studying LLC block size (64B vs 8B) and replacement policies on graph workloads
(GAP benchmarks traced with Pin). It models an exclusive hierarchy with a small timing model, and reports miss counts,
MPKI and cycles per level.

## Build

```
make            # release, debug and asan builds of both binaries (six binaries in bin/)
make release    # bin/cachesim and bin/cachesim_multi only
make popt_matrix   # bin/popt_matrix, the P-OPT matrix builder (tools/README.md)
make clean
```

The build expects ChampSim's trace reader at `../ChampSim` (`CHAMPSIM_DIR` in the Makefile). Override it with
`make CHAMPSIM_DIR=/path/to/ChampSim` when building from another directory.

| binary | hierarchy |
|---|---|
| `bin/cachesim` | the LLC alone; every trace access goes to it |
| `bin/cachesim_multi` | L1D (sectored, 128 sets x 16 ways of 64B lines with 8B sectors = 128 KB) + LLC, exclusive; `--l2` adds a sectored 1 MB L2 in between |

`_debug` (-O0) and `_asan` (AddressSanitizer) variants of both binaries are also built.

## Quick start

```
bin/cachesim_multi --config configs/default.yaml --trace <trace.xz> --cache-block-size 8 --replacement-policy srrip
```

All settings live in the YAML config; the flags above override it (see Configuration).

`llc.sets` and `llc.ways` (`--num-cache-sets`, `--num-cache-ways`) describe the 64B-equivalent LLC: 1024 x 32 is 2 MB, and 4096 x 32 is
8 MB. Smaller blocks are sized from that (see iso-area below).

## Traces

`--trace-format instructions` is the format the GAP traces under `pin/pin/traces_roi/hubs/<app>/<G>.<order>.xz` use.
There is one access per line:

```
instCount:2,PC:0x5575223c649c,Read:0x7fff52514278,NextReuse:4,NodeDegree:0,PCAvgDegree:0.00
```

- `NextReuse`: the line index of the next access to the same 64B block (-1 = never).
- `NodeDegree`, `PCAvgDegree`: the degree of the vertex touched, and the PC's average degree. These drive the hub
  labels.

The annotations come from `pin/pin/scripts/hubs.cpp`. `addresses` and `champsim` formats are also accepted. Traces
may be `.xz`-compressed.

## Configuration

`--config <file>.yaml` (required) holds every simulator setting: trace, cache geometry and policy, set dueling,
Base+Delta tags, P-OPT paths, debug switches, and the timing model (core, cache latencies, DRAM). Start from
`configs/default.yaml`, which lists every key with its default.

- **Flags override the file.** Every key maps to one command-line option (`llc.replacement_policy` =
  `--replacement-policy`; table `kKeys` in `src/yaml_config.cc`), so sweeps keep one YAML and vary flags.
- **Timing parameters** sit under `cpu`, `l1i`, `l1d`, `l2`, `llc` and `memory`: `llc.latency` is the timing
  parameter `llc_latency`, also settable as `--llc_latency 24`.
- **`--dump-config`** prints the effective configuration (file + flags) as YAML and exits. Save it next to results to
  record exactly what a run used; it can be passed back as `--config`.
- **Unknown keys are errors**, with the line number, as are tabs, duplicate keys and keys without a value.
- Supported YAML: nested mappings, plain or quoted scalars, `[a, b]` and `- a` lists, `#` comments. No anchors,
  flow mappings or multi-line strings.
- The old flat timing file `configs/default.cfg` (`cpu_frequency: 4000`, ...) is still accepted by `--config`, with the
  cache options given as flags. `configs/intel.cfg` uses parameter names the timing model does not have and is
  rejected (it was before this change too).

### DRAM timing

`memory.model` (`--dram-model`) selects the DRAM timing model:

- **`sniper`**: a port of Sniper's `DramPerfModelConstant` and its queue models (`inc/sniper_dram.h`).
  A read costs a fixed latency (`memory.latency_ns`) plus a 64B transfer at `memory.per_controller_bandwidth` plus
  the queue delay of its controller. Controllers and interleaving follow Sniper: `num_controllers: -1` places one
  every `controllers_interleaving` cores (0 = one per core); lines interleave by `home_lookup_param` (64B).
  Queue models (`memory.queue_model`): `history_list` (default, Sniper's base.cfg), `windowed_mg1`, `basic`,
  `contention`, with Sniper's `queue_model.*` parameters. Times are femtoseconds; each core carries the part of
  a cycle not yet charged into its next DRAM latency, so its total time equals Sniper's. With `detailed_dram`, our
  bank/row latency replaces the fixed latency (queue and transfer time are still Sniper's).
- **`simple`** (default, until the Sniper model is adopted): the original formula (tCAS + tRCD + bus, refresh;
  `detailed_dram`: bank/row model), no queue and no writebacks. Reproduces every result from before the Sniper
  model, and the regression goldens.

Writebacks: dirty data is tracked per 8B word through the hierarchy (`Packet::dirty_addrs`, per-way word masks in
the LLC, per-sector bits in L1D/L2). With `model: sniper`, when dirty data leaves the hierarchy (LLC eviction, a block the LLC declines,
set-dueling breakdown/merge, Amoeba words dropped) its 64B line is written back: it occupies the DRAM queue at
the access's completion time and never delays the core. One core never queues (it issues one access at a time).

`tests/sniper_queue/run.sh` compiles Sniper's own queue-model sources (from `../snipersim`, unchanged) next to the
port and requires identical delays on 84 request-stream/setting combinations (1.68M checks), and identical
bandwidth rounding and latency conversion.

### Cores

`num_cores` (`--num-cores`) builds that many cores with ids 0..N-1. Each core has a private L1D (and L2 with
`l2.enabled`); all cores share the LLC. A core reads its trace and issues each access to its own levels, then the LLC
(`inc/core.h`). `trace` (`--trace`) runs on core 0; `traces` (`--traces t0 t1 ...`, `none` = idle) assigns one trace
per core id.

- **Scheduling** (`scheduler`, `--scheduler`): after each memory access, `min_clock` (default) steps the core with the
  smallest clock (lowest id on ties), so demand accesses reach the LLC in time order. `round_robin_skip` moves to
  the next core in id order whose clock is not ahead of the current one (the current core keeps running if every
  other core is ahead); with 8 cores about 5% of LLC accesses then arrive out of time order (by ~39 cycles), which
  changed LLC misses by under 0.05% and per-core cycles by under 0.15% on the pr web-BerkStan mix. The last `System:` line reports
  the run time (latest core clock) and the largest and mean clock skew: the gap between the running cores' clocks,
  measured after every step (cores waiting at a barrier or finished are excluded).
- **Address spaces:** `core_apps` (`--core-apps`) gives each core an application id. The physical address the caches
  use is the id in bits 48-63 plus the low 48 bits of the virtual address (as Sniper's `va2pa`); PCs are tagged the
  same way. Same id = threads of one program sharing memory; the default numbers the active cores 0, 1, 2, ...
  (separate programs). Application 0 is the identity, so a single active core gives exactly the 1-core results.
  No TLB or page table is modeled: this matches Sniper with `general/translation_enabled = false`. Sniper 9.0's
  default also translates through an MMU (TLBs, walkers) with MimicOS page allocation, which would change LLC set
  mapping (index bits 12-15 come from the page number) and every existing result; a page allocator may be added
  later as an option.
- **Barriers:** a text-trace line `BARRIER:<n>` (instructions or addresses format) marks a thread entering barrier
  n. The core stops being scheduled until every core still running has reached barrier n; then all continue with
  their clocks set to the latest arrival, and each core reports `barriers` and `barrier_wait_cycles`. A core that has
  finished its trace counts as arrived; cores waiting at different ids stop the run with an error.
  `--debug-schedule` logs every step, arrival, finish and release.
- **Invariant checks:** `--check-invariants N` (YAML `debug.check_invariants`) looks at the 8B words every cache
  holds, every N schedule steps and at the end, and reports the largest count of: words held twice in one cache;
  words in a private level and the LLC; words in two levels of one core; words in several cores' private levels.
  The first violation of each kind is printed with its address and holders. One core and separate programs give
  0 everywhere; cores of one application give nonzero private+LLC and cross-core counts, expected until coherence
  is modeled. Skipped for Amoeba sets.
- **Tests:** `python3 tests/multicore/run_tests.py` (hand-written traces, seconds; every multi-core run is replayed
  from its schedule log against the scheduling rule and barrier semantics) and `--real` (2 and 8 cores on real
  traces with set dueling and invariant checks, minutes).
- `--debug-start` / `--debug-end` compare against the instruction count summed over all cores.
- **Event times:** every demand access carries `event_time` (`Packet`): the issuing core's clock at its L1D
  access, advanced by each level's lookup cycles as it misses, and the time its data is back when it completes
  (always equal to the core's clock; a mismatch is reported). `--debug-timing` prints the times. The DRAM model
  takes its notion of "now" (refresh, bank-group stalls) from the request's time; it used the cycle counter, which
  with several cores is the sum of their clocks (refresh fired too often). The `System: LLC arrival order` line
  counts demand accesses that reach the LLC earlier in time than one it already saw (0 with `min_clock`; 8 cores
  with `round_robin_skip` on the pr web-BerkStan mix: 4.9%, late by 39 cycles on average, at most 249).
- **Not yet:** coherence (cores sharing a line keep duplicate copies). `popt`, `belady`, `grasp` and
  `--l1-amoeba` need a single active core.

### Iso-area 8B LLC

A sub-64B LLC holds more, smaller blocks in the same area. Each block needs its own tag, so extra tag storage eats
into the capacity. With 8B blocks and a 1024 x 32 LLC, the default and the related options give:

| mode | 8B ways per set |
|---|---|
| default: iso-area with Base+Delta tag compression (`--tag-bdi-bases 8 --tag-bdi-delta 10`) | 216 |
| `--tag-bdi-bases 0`: iso-area, uncompressed tags | 160 |
| `--no-iso-area`: no tag cost, 64/block-size x the ways | 256 |

`hrupp` and `phrupp` are never iso-area. They are non-iso-area upper bounds of `hru` and `phru`, not separate
algorithms.

## Replacement policies (`--replacement-policy`)

| name | policy |
|---|---|
| `lru`, `srrip`, `drrip`, `prrip` | baselines (SRRIP: accessed blocks inserted at 0, untouched sectors at maxRRPV-1) |
| `ship_pc`, `ship_mem` | SHiP with a PC or memory-region signature |
| `hawkeye` | Hawkeye (OPTgen on num_sets/64 sampled sets + per-PC predictor) |
| `hub_hawkeye` | Hawkeye + a per-block-address predictor, capped at Hawkeye's predictor budget (2x total) |
| `grasp` | GRASP (software-marked hub range gets priority) |
| `hru`, `phru`, `hub_oracle` | hub-aware policies from this project (`hub_oracle` uses the trace's degree labels) |
| `hsrrip` | hub-aware SRRIP: 2-bit RRPV + a hub bit per block (block serviced from the LLC before); reused lines insert touched blocks at 0, untouched at maxRRPV-2, new lines at maxRRPV-1; victims come from the non-hub blocks first (only they age), hubs only when the set has none |
| `hrupp`, `phrupp` | non-iso-area upper bounds of `hru` / `phru` |
| `belady` | Belady's MIN (see below) |
| `popt` | P-OPT (HPCA'21) from a Rereference Matrix (see below) |
| `amoeba` | Amoeba-Cache (variable-size blocks; `--amoeba-*`, `--l1-amoeba*`) |

### Belady

- **64B:** the next use comes from the trace's `NextReuse`.
- **Sub-64B blocks (instruction traces):** the next use comes from an exact 8B next-use oracle. A prescan reads
  the trace once before simulating. No flag is needed.
- **No bypass (MIN):** every block is inserted; the victim is the resident with the farthest next use.
- **Cost:** the oracle needs about 4 B per trace line plus 4 B per touched word.

| trace (8B) | peak memory | run time |
|---|---|---|
| pr sx-stackoverflow | 0.65 GB | about 2.5x a 64B Belady run |
| pr kron21 | 0.88 GB | |
| sssp com-Orkut | 8.2 GB | prescan alone about 18 min; ask for more than 8 GB on the cluster |

### P-OPT

P-OPT (HPCA'21) following the HPCA'21 code (`POPT-CacheSim-HPCA21`): same matrix (128 sub-epochs, 127 throughout
the last epoch), Algorithm 2, tie-break and one matrix line per block. `currDstID` (the vertex being processed) is
inferred from the trace, which has no `PIN_UpdateRegIndex`. Two modes, chosen per trace:

| mode | kernels | matrices | clock |
|---|---|---|---|
| pull (the paper's case) | pr, pr_spmv, cc_sv | files from `make popt_matrix` (`tools/README.md`), looked up in `--popt-matrix-dir`, then `data/popt`, then `<bin>/../data/popt` | per-destination stream, vertices in id order |
| transpose | sssp, bc, bfs (top-down and bottom-up steps), Afforest cc | built in memory from the graph (`<G>.<order>.sg`, `--popt-graph-dir`, default `../gapbs_traces/inputs/<G>/`), one per irregular array the trace reads as `x[neighbour]` | each neighbour-array read; the clock jumps, and a jump re-streams the pinned columns (charged) |

The transpose mode applies the paper's methodology (matrix = compressed transpose, clock = vertex being processed)
to kernels the paper did not evaluate: label its results that way. A trace neither mode recognises falls back to
SRRIP (`POPT inactive`).

- **Alignment:** matrix lines follow the block grid of the traced array. In pull mode an array that starts B bytes
  into a block needs `<G>.<order>[.variant].a<B>.popt` (`popt_matrix --align-offset B`); the run stops and prints the
  builder command if it is missing. The transpose mode handles offsets itself.
- **Block size:** the matrix line is the LLC block. A sub-64B LLC needs `--line-size <block>` matrices
  (`.l8.popt`) in pull mode; without them P-OPT is inactive. An 8B matrix is 8x larger (2 bytes pinned per 8B of the
  array), so it does not fit a 2 MB LLC for sx-stackoverflow or kron21 (`popt: rereference matrix needs N of M LLC ways`).
- `--popt-elem-size` must match the pull-mode matrix.

## Common options

| option | meaning |
|---|---|
| `--set-dueling`, `--dueling-mode psel\|ztest\|ztest-ratio`, `--dueling-period`, `--psel-*`, `--conf-*`, `--z-threshold`, `--window-*` | adaptive 64B/8B set dueling (off by default) |
| `--l1-sets`, `--l1-ways` | L1D geometry (default 128 x 16) |
| `--l2`, `--l2-sets`, `--l2-ways` | add the sectored L2 (default 1024 x 16 = 1 MB) |
| `--tag-bdi-bases`, `--tag-bdi-delta`, `--tag-bdi-unconstrained` | Base+Delta tag compression for 8B sets |
| `--no-iso-area` | size small-block LLCs without tag cost |
| `--use-ghost-cache`, `--ghost-cache-size`, `--ghost-cache-min-serviced` | ghost cache of LLC victims (PHRU/PHRUpp) |
| `--warmup-instructions`, `--iters` | warmup and iteration count |
| `--detailed-dram` | detailed DRAM timing model |
| `--debug`, `--debug-llc`, `--debug-l1`, `--debug-replacement-policy`, `--debug-start`, `--debug-end` | debug prints |

Each has a YAML key (table `kKeys` in `src/yaml_config.cc`; `--dump-config` shows them all). Run
`bin/cachesim_multi --help` for the full list.

## Output

Each level prints a `Cache L1D` / `Cache LLC` block (plus `Cache L2` with `--l2`) with hits, misses, `MPKI` and
`Num Cycles`. Parse by the level header, not by position. A per-PC table of hub, non-hub and regular accesses and
misses per level is always printed. Policy-specific statistics follow, for example
`Belady (MIN, ...)`, `HubHawkeye ...` or P-OPT's epoch and engine counters.

## Regression tests

```
python3 tests/regression/run_regression.py baseline      # HRU/PHRU/hub_oracle at 8B, exact match vs golden values
python3 tests/regression/run_regression.py dueling       # same policies under the psel and ztest presets
python3 tests/regression/run_regression.py performance   # MPKI / speedup report, not pass/fail
```

Each mode rebuilds first and compares exact MPKI and cycles against `tests/regression/golden_values.json`. See
`tests/regression/README.md`. Use `--update` only for a deliberate, understood change.

## Layout

| path | contents |
|---|---|
| `inc/`, `src/` | simulator: `cachesim.cc` (hierarchy, fills, evictions, dueling), `set.cc` / `sectored_set.cc`, `*_replacement_policy.*` |
| `configs/` | YAML system configs (`default.yaml`); legacy timing-only `.cfg` files |
| `tools/` | offline helpers (`popt_matrix`); see `tools/README.md` |
| `tests/regression/` | regression harness and golden values |
| `tests/tag_compression/` | Base+Delta tag tests |
| `tests/multicore/` | scheduler and barrier tests on hand-written traces (`run_tests.py`) |
| `scripts/` | analysis and plotting scripts |
| `data/popt/` | Rereference Matrices (gitignored) |
