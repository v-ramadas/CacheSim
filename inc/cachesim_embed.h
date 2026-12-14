// Embedding API: CacheSim as another simulator's memory hierarchy (the Sniper `cachesim` memory manager).
// Plain types only - the embedder never includes CacheSim headers (Sniper has its own global Core / Cache
// classes). Built into libcachesim_embed.so (make embed), which exports only these functions.
// Thread-safe: access() may be called concurrently from one host thread per core (own spin locks; see
// src/embed.cc). init() and finish() must not run concurrently with anything.
#pragma once

#include <cstdint>
#include <cstddef>

namespace cachesim_embed {

// Parse CacheSim options from args (whitespace-separated, as on the cachesim_multi command line, e.g.
// "--config configs/two_level.yaml --replacement-policy phru --cache-block-size 8 --set-dueling"), override
// --num-cores with num_cores, and build the hierarchy (threads of one program: every core is app 0). Trace-only
// policies (belady, grasp, popt without --popt-hooks, hub_oracle) and --l1-amoeba are refused. Returns false with a message in err.
// stats_path: file that receives CacheSim's setup and end-of-run output (stdout during init/finish).
// C strings only, so the embedder may use another std::string ABI (Sniper with libtorch: pre-C++11 ABI).
__attribute__((visibility("default")))
bool init(const char* args, uint32_t num_cores, const char* stats_path, char* err, size_t err_size);

// One data access by core `core`: address = byte address (no straddling of a 64B line), pc = instruction address,
// is_write = store (or read-for-ownership), now_fs = the core's time when the access issues, in femtoseconds;
// core_instructions = instructions the core has retired so far (drives instruction-based epochs and MPKI).
// Returns the access latency in femtoseconds beyond the 1-cycle L1D lookup (the embedder's load pipeline, as
// Sniper's fast_nehalem): 0 for an L1D hit, else lower-level lookups + coherence + DRAM.
// served_by (optional): level that served it - 0 = L1D, ..., num_levels() - 1 = LLC, num_levels() = memory.
__attribute__((visibility("default")))
uint64_t access(uint32_t core, uint64_t address, uint64_t pc, bool is_write, uint64_t now_fs, uint64_t core_instructions,
                int* served_by = nullptr);

// Levels in each core's view (private levels + the shared LLC); served_by == num_levels() means memory.
__attribute__((visibility("default")))
int num_levels();

// CacheSim's clock period in femtoseconds (its cpu_frequency), for the embedder's sanity check.
__attribute__((visibility("default")))
uint64_t period_fs();

// A hook from the simulated program, issued by core `core` (Sniper: SimUser(cmd, value) magic). Commands
// CacheSim knows (POPT_HOOK_* in inc/popt_hooks.h: P-OPT's array, window and clock) are applied in program order
// with this core's accesses; any other cmd is ignored. Thread-safe (global lock).
__attribute__((visibility("default")))
void user(uint32_t core, uint64_t cmd, uint64_t value);

// Print CacheSim's statistics into stats_path and free the hierarchy. Safe to call once.
__attribute__((visibility("default")))
void finish();

}  // namespace cachesim_embed
