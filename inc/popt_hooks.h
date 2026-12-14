// P-OPT application hooks: what an annotated graph kernel tells the cache model, the counterpart of the HPCA'21
// code's PIN_* functions (POPT-CacheSim-HPCA21/applications/popt/pr.cc). Shared by CacheSim (POPT::hook, reached
// through cachesim_embed::user) and the annotated kernels in flex/gapbs, which send each command with Sniper's
// SimUser(cmd, value) magic instruction. Plain C macros, so a C or C++ kernel can include this file.
//
//   HPCA'21 hook                         here
//   PIN_RegisterDataType(addr, IRREG..)  POPT_HOOK_ARRAY_BASE (addr), POPT_HOOK_ARRAY_BYTES, POPT_HOOK_ELEM_SIZE
//   (graph direction: PIN_RegisterGraph) POPT_HOOK_CSR (0: the traversal reads out-neighbours, 1: in-neighbours)
//   PIN_UpdateIrregRanges(0, n) / (-1)   POPT_HOOK_WINDOW (1: P-OPT on, from epoch 0 / 0: off, plain SRRIP)
//   PIN_UpdateRegIndex(u, tid)           POPT_HOOK_INDEX (u, the destination vertex being processed)
//   PIN_RegisterOffsetMatrix(...)        none: CacheSim builds the same matrix from the graph (--popt-graph); the
//                                        simulator cannot read the application's memory under Sniper
//
// Order: the array and CSR commands before the first POPT_HOOK_WINDOW(1); the matrix is built then.
#ifndef POPT_HOOKS_H
#define POPT_HOOKS_H

#define POPT_HOOK_PREFIX      0x504F0000UL   /* "PO" */
#define POPT_HOOK_ARRAY_BASE  (POPT_HOOK_PREFIX + 1)
#define POPT_HOOK_ARRAY_BYTES (POPT_HOOK_PREFIX + 2)
#define POPT_HOOK_ELEM_SIZE   (POPT_HOOK_PREFIX + 3)
#define POPT_HOOK_CSR         (POPT_HOOK_PREFIX + 4)
#define POPT_HOOK_WINDOW      (POPT_HOOK_PREFIX + 5)
#define POPT_HOOK_INDEX       (POPT_HOOK_PREFIX + 6)
#define POPT_HOOK_IS(cmd)     (((unsigned long)(cmd) & 0xFFFF0000UL) == POPT_HOOK_PREFIX)

#endif
