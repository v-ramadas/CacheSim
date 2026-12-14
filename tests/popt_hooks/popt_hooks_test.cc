// P-OPT hook mode test, without Sniper: one pull-PageRank pass over a graph, as a synthetic access stream.
//
//   popt_hooks_test trace <graph.sg> <out.txt> <align>   the stream as an instructions-format trace, for standalone
//                                                       cachesim_multi (P-OPT infers the array and the clock)
//   popt_hooks_test embed <graph.sg> <stats> <align> <cachesim args...>
//                                                       the same stream through the embedding API, with the kernel's
//                                                       hooks (inc/popt_hooks.h) through cachesim_embed::user
//
// Per destination u (in-neighbour CSR, as the pull loop): read offsets[u], then for each in-neighbour v read
// neighbours[k] and contrib[v] (the irregular array, 4B elements, <align> bytes into a 64B block), then write
// scores[u]. Both modes issue the same accesses in the same order, so the two runs' LLC misses must match.
#include "cachesim_embed.h"
#include "popt_hooks.h"
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

static bool load(const char* path, uint64_t& n, std::vector<int64_t>& off, std::vector<int32_t>& nb) {
    std::ifstream f(path, std::ios::binary);
    bool directed = false;
    int64_t m = 0, nn = 0;
    f.read(reinterpret_cast<char*>(&directed), sizeof(bool));
    f.read(reinterpret_cast<char*>(&m), sizeof(m));
    f.read(reinterpret_cast<char*>(&nn), sizeof(nn));
    if (!f || nn <= 0) return false;
    n = nn;
    // Directed .sg: out CSR, then in CSR; the pull loop reads the in CSR (the last one read).
    for (int d = 0; d < (directed ? 2 : 1); d++) {
        off.resize(n + 1);
        nb.resize(m);
        f.read(reinterpret_cast<char*>(off.data()), (n + 1) * sizeof(int64_t));
        f.read(reinterpret_cast<char*>(nb.data()), m * sizeof(int32_t));
    }
    return (bool)f;
}

// Addresses (application 0) and PCs of the synthetic kernel.
constexpr uint64_t OFF = 0x10000000000ULL, NB = 0x20000000000ULL, CONTRIB = 0x40000000000ULL, SCORES = 0x50000000000ULL;
constexpr uint64_t PC_OFF = 0x401000, PC_NB = 0x401010, PC_GATHER = 0x401020, PC_SCORE = 0x401030;

int main(int argc, char** argv) {
    if (argc < 5) { std::fprintf(stderr, "usage: see the file header\n"); return 2; }
    const std::string mode = argv[1];
    uint64_t n = 0;
    std::vector<int64_t> off;
    std::vector<int32_t> nb;
    if (!load(argv[2], n, off, nb)) { std::fprintf(stderr, "cannot read %s\n", argv[2]); return 1; }
    const uint64_t contrib = CONTRIB + std::strtoull(argv[4], nullptr, 10);

    if (mode == "trace") {
        FILE* t = std::fopen(argv[3], "w");
        if (!t) return 1;
        uint64_t inst = 0;
        auto rec = [&](uint64_t pc, const char* rw, uint64_t a) {
            std::fprintf(t, "instCount:%lu,PC:%#lx,%s:%#lx,NextReuse:-1,NodeDegree:0,PCAvgDegree:0.00\n",
                         (unsigned long)++inst, (unsigned long)pc, rw, (unsigned long)a);
        };
        for (uint64_t u = 0; u < n; u++) {
            rec(PC_OFF, "Read", OFF + 8 * u);
            for (int64_t k = off[u]; k < off[u + 1]; k++) {
                rec(PC_NB, "Read", NB + 4 * k);
                rec(PC_GATHER, "Read", contrib + 4 * (uint64_t)nb[k]);
            }
            rec(PC_SCORE, "Write", SCORES + 4 * u);
        }
        std::fclose(t);
        return 0;
    }
    if (mode != "embed") return 2;
    std::string args;
    for (int i = 5; i < argc; i++) { args += argv[i]; args += ' '; }
    char err[1024] = "";
    if (!cachesim_embed::init(args.c_str(), 1, argv[3], err, sizeof(err))) { std::fprintf(stderr, "%s\n", err); return 1; }
    const uint64_t period = cachesim_embed::period_fs();
    uint64_t inst = 0, now = 0;
    auto acc = [&](uint64_t pc, bool w, uint64_t a) {
        ++inst;
        now += period + cachesim_embed::access(0, a, pc, w, now, inst);
    };
    cachesim_embed::user(0, POPT_HOOK_ARRAY_BASE, contrib);
    cachesim_embed::user(0, POPT_HOOK_ARRAY_BYTES, 4 * n);
    cachesim_embed::user(0, POPT_HOOK_ELEM_SIZE, 4);
    cachesim_embed::user(0, POPT_HOOK_CSR, 1);
    cachesim_embed::user(0, POPT_HOOK_WINDOW, 1);
    for (uint64_t u = 0; u < n; u++) {
        cachesim_embed::user(0, POPT_HOOK_INDEX, u);
        acc(PC_OFF, false, OFF + 8 * u);
        for (int64_t k = off[u]; k < off[u + 1]; k++) {
            acc(PC_NB, false, NB + 4 * k);
            acc(PC_GATHER, false, contrib + 4 * (uint64_t)nb[k]);
        }
        acc(PC_SCORE, true, SCORES + 4 * u);
    }
    cachesim_embed::user(0, POPT_HOOK_WINDOW, 0);
    cachesim_embed::finish();
    return 0;
}
