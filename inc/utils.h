#ifndef __UTILS_H__
#define __UTILS_H__

#include <stdint.h>
#include <vector>
#include <map>
#include <tuple>
#include <unordered_map>
#include <fmt/chrono.h>
#include <fmt/core.h>
#include "performance_model.h"
#include "ghost_cache.h"

const uint64_t CACHELINE_SIZE = 64;

// PSEL: the original mechanism - a single saturating +-1 counter on Leader64
// vs Leader8 misses, decision re-checked live every access past DUELING_PERIOD.
// ZTEST: cumulative + windowed conditional-binomial z-test on Leader64 vs
// Leader8 miss *counts* (assumes ~equal exposure between the two leader
// groups; doesn't need per-side access counts). ZTEST_RATIO: the same
// cumulative + windowed structure, but a two-proportion z-test on miss
// *rates* (misses/accesses per side) - corrects for any exposure imbalance,
// at the cost of tracking access counts too. Both z-test modes lock in
// permanently once confidently favored.
enum class DuelingMode {
    PSEL,
    ZTEST,
    ZTEST_RATIO,
};

// Which words of an L1D victim an Amoeba-Cache LLC stores, always as one
// block: SPAN = from the first to the last touched word, untouched words in
// between included (the paper's single contiguous range per insertion);
// LINE = the whole 64B line (fixed granularity).
enum class AmoebaInsert {
    SPAN,
    LINE,
};

// What an Amoeba L1D fetches around the demanded word on a miss (always one
// contiguous run, limited to words the source holds and the L1D does not):
// HISTORY = within the span the line used in its previous L1 residency (the
// whole line on its first touch); LINE = the whole line; ORACLE = within the
// span a recorded run says this residency of the line uses.
enum class L1AmoebaFetch {
    HISTORY,
    LINE,
    ORACLE,
};

namespace cachesim {
    extern uint64_t instCount;
    extern uint64_t prevInstCount;
    // Instructions the issuing core retired since its previous memory access, this access's instruction included
    // (0 for a further access of the same instruction); Core::issue sets it, the timing model charges it (IPC 1).
    inline uint64_t ISSUE_INSTRUCTIONS = 1;

    extern uint64_t BLOCK_SIZE;

    extern bool DEBUG;
    extern bool DEBUG_ALL;
    extern bool L1_DEBUG;
    extern bool REPLACEMENT_POLICY_DEBUG;
    extern bool LLC_DEBUG;
    extern bool NO_ISO_AREA;
    extern bool GEN_STATS;
    extern bool dropBlocks;
    extern bool useMemSignature;
    extern bool isoArea;
    extern bool ENABLE_PREDICTOR;
    extern uint64_t START_DEBUG;
    extern uint64_t END_DEBUG;

    extern uint64_t WARMUP_INSTRUCTIONS;

    extern bool SET_DUELING;
    // --rrpv-bits: width of the re-reference counter of SRRIP and the policies built on it (HSRRIP, DRRIP, SHiP,
    // GRASP, P-OPT); maxRRPV = 2^bits - 1
    inline uint64_t RRPV_BITS = 2;
    extern int NUM_DUELS;
    extern uint64_t PSEL_MAX;
    extern uint64_t PSEL_THRESHOLD;
    // PSEL mode: half-width of the band around PSEL_THRESHOLD in which the
    // 64B/8B decision is kept as is (default PSEL_MAX / 8; 0 = plain threshold).
    extern uint64_t PSEL_HYSTERESIS;
    extern uint64_t DUELING_PERIOD;

    extern DuelingMode DUELING_MODE;
    extern bool LOG_DUELING_METRICS;

    extern uint64_t CONF_EPOCH;
    extern uint64_t CONF_MAX;
    extern uint64_t CONF_MARGIN;
    extern double Z_THRESHOLD;

    extern uint64_t Z_WINDOW_SIZE;
    extern double WINDOW_Z_THRESHOLD;

    extern PerformanceModel performanceModel;

    extern bool USE_GHOST_CACHE;
    extern uint64_t GHOST_CACHE_SIZE;
    extern GhostCache ghostCache;
    extern bool GHOST_CACHE_DEBUG;
    extern uint64_t GHOST_CACHE_MIN_SERVICED;

    // L1D geometry (--l1-sets / --l1-ways; each way is a 64B line with 8B sectors).
    extern uint64_t L1_NUM_SETS;
    extern uint64_t L1_NUM_WAYS;

    // Optional sectored L2 between L1D and LLC (--l2).
    extern bool L2_ENABLED;
    extern uint64_t L2_NUM_SETS;
    extern uint64_t L2_NUM_WAYS;

    // Base+Delta LLC tag compression (--tag-bdi-bases B, --tag-bdi-delta d):
    // get_iso_area_cache() sizes 8B sets as if each block stored a (base id,
    // d-bit delta, sector) tag against B per-set base tags, and Set stores and
    // looks up tags in that form. Default B=8, d=10; --tag-bdi-bases 0 turns it
    // off (uncompressed tags).
    extern uint64_t TAG_BDI_BASES;
    extern uint64_t TAG_BDI_DELTA;
    // Step 2 behaviour (no admission constraint: a tag that fits no base is
    // kept in full) instead of step 3's base replacement.
    extern bool TAG_BDI_UNCONSTRAINED;
    // Print every Base+Delta encode / lookup / release / base replacement.
    extern bool DEBUG_TAG_BDI;
    extern bool DEBUG_TIMING;   // --debug-timing: per-access event times at each level
    // Amoeba-Cache LLC (--replacement-policy amoeba, 8B blocks): each set is an
    // array of 64-bit words holding variable-size blocks, each a tag word plus
    // a contiguous run of data words from one 64B line (Kumar et al., MICRO
    // 2012). AMOEBA_INSERT picks which words of an L1D victim are stored.
    extern bool AMOEBA;
    extern AmoebaInsert AMOEBA_INSERT;
    // Debug knobs: words per set (0 = from the iso-area budget), and blocks
    // that take no tag word (tags cost nothing; data words only).
    extern uint64_t AMOEBA_WORDS;
    extern bool AMOEBA_FREE_TAGS;
    // Amoeba-Cache as the L1D (--l1-amoeba, multi-level build): the L1D is an
    // Amoeba word array sized iso-area with the 64B L1D; on a miss it fetches
    // the words the line used in its previous L1 residency (all of it on the
    // first touch); the line's other words are dropped.
    extern bool L1_AMOEBA;
    extern L1AmoebaFetch L1_AMOEBA_FETCH;
    // --l1-amoeba-keep-llc: no word is lost - on an LLC hit the words the L1D
    // does not take stay in the LLC, and on a memory fill they go into it, as
    // a partial line (line-level exclusivity no longer holds; a word is still
    // in one level only).
    extern bool L1_AMOEBA_KEEP_LLC;
    // 0-based index of the trace line being simulated (the units of NextReuse).
    extern uint64_t TRACE_LINE;
};

enum class InsertionPolicy {
    EXCLUSIVE,
    INCLUSIVE,
};

// Position of a cache in the hierarchy. The LLC is always CacheLevel::LLC,
// whether or not the optional L2 is present.
enum class CacheLevel {
    L1D,
    L2,
    LLC,
};

inline const char* to_string(CacheLevel level) {
    switch (level) {
        case CacheLevel::L1D: return "L1D";
        case CacheLevel::L2:  return "L2";
        case CacheLevel::LLC: return "LLC";
    }
    return "?";
}

// Lets fmt print a CacheLevel with "{}".
inline const char* format_as(CacheLevel level) { return to_string(level); }

// Address spaces. Each core runs one application (app id). The physical address
// is the app id in bits 48-63 plus the low 48 bits of the virtual address
// (Sniper's va2pa without page randomization): threads of one application share
// addresses, different applications never do. Application 0 keeps its virtual
// addresses unchanged, so a single-application run is not affected. No page
// table or TLB is modeled.
constexpr unsigned APP_SHIFT = 48;
constexpr uint64_t VA_MASK = (uint64_t(1) << APP_SHIFT) - 1;
inline uint64_t translate(uint64_t vaddr, uint32_t app = 0) {
    return app == 0 ? vaddr : (uint64_t(app) << APP_SHIFT) | (vaddr & VA_MASK);
}
// Virtual address of a physical address made by translate() (user-space virtual addresses fit in 48 bits).
inline uint64_t virtual_of(uint64_t paddr) {
    return paddr == UINT64_MAX || (paddr >> APP_SHIFT) == 0 ? paddr : paddr & VA_MASK;
}

struct Packet {
    uint64_t pc;
    uint64_t address;            // physical address = translate(vaddr, app): caches index and tag with this
    uint64_t vaddr = 0;          // virtual address, as in the trace; kept in step by set_address()
    // Timestamp (core cycles) of this packet's next event. A demand access starts with the issuing core's clock
    // (its L1D access); each level it misses advances it by that level's lookup cycles, so before a lookup it is
    // the time of that lookup; when the access completes it is the time the data returns (= the core's clock).
    // Fill, eviction and invalidation packets copy the access's value but are not timed yet.
    uint64_t event_time = 0;
    // Dirty data carried by this packet: the 8B-aligned addresses of its dirty words (any line). Set by a level
    // a block leaves (eviction, promotion) and applied by the level it is filled into; a dirty word leaving the
    // hierarchy is written back (Cache fills, Set::retire_way).
    std::vector<uint64_t> dirty_addrs;
    uint64_t aligned_address;
    uint64_t size;
    std::vector<uint64_t> blocks;
    bool is_read;
    bool is_high_reuse;
    bool is_hub_node;
    uint64_t footprint;
    uint64_t serviced_from_llc;
    uint64_t l1_hits = 0;
    float reuse_probability = 0.0;
    uint64_t reuse_distance = 0;
    uint64_t next_reuse=0;
    uint64_t shct_value=0;
    uint64_t degree=0;
    std::vector<uint64_t> block_degrees;
    float avg_degree=0.0f;
    std::vector<uint64_t> block_serviced_from_llc;
    // Per block: its LLC replacement counter when it last left the LLC for
    // L1D (UINT64_MAX = none), carried through L1D/L2 back to the LLC fill.
    std::vector<uint64_t> block_prev_counter;
    // Words of the 64B line this packet's data holds (bit = 8B word); below
    // all-ones only with --l1-amoeba, whose L1D keeps and evicts partial lines.
    uint8_t present_mask = 0xff;
    bool from_ghost_cache = false;
    // Coherence state of the line this packet carries (coherence.h; 0 = invalid / not tracked): set by the private
    // level it leaves, applied by the private level it fills.
    uint8_t coh_state = 0;

    Packet() {
        clear_pc();
        clear();
    }
    
    Packet(const Packet &packet) = default;
     ~Packet() = default;

    // Set the (physical) address and its virtual address together.
    void set_address(uint64_t paddr) {
        address = paddr;
        vaddr = virtual_of(paddr);
    }

    void clear() {
        dirty_addrs.clear();
        address = 0;
        vaddr = 0;
        aligned_address = 0;
        size = 0;
        blocks.clear();
        is_read = false;
        is_high_reuse = false;
        is_hub_node = false;
        serviced_from_llc = 0;
        footprint = 0;
        reuse_probability = 0.0;
        reuse_distance = 0;
        next_reuse = 0;
        l1_hits = 0;
        degree = 0;
        block_degrees.clear();
        avg_degree = 0.0f;
        block_serviced_from_llc.clear();
        block_prev_counter.clear();
        present_mask = 0xff;
        from_ghost_cache = false;
        coh_state = 0;
    }

    void clear_pc() {
        pc = 0;
    }

    void clear_address() {
        dirty_addrs.clear();
        address = 0;
        vaddr = 0;
        aligned_address = 0;
        size = 0;
        blocks.clear();
        block_serviced_from_llc.clear();
        block_prev_counter.clear();
    }
    
    void clear_blocks() {
        blocks.clear();
        block_degrees.clear();
        block_serviced_from_llc.clear();
        block_prev_counter.clear();
    }

    void clear_metadata() {
        is_read = false;
        is_high_reuse = false;
        is_hub_node = false;
        footprint = 0;
    }

    void print() {
        fmt::print("Packet pc {:#x} address {:#x} vaddr {:#x} aligned_address {:#x} size {} is_read {} is_high_reuse {} is_hub_node {} footprint {:#x} serviced_from_llc {} reuse_probability {} reuse_distance {} next_reuse {} l1_hits {} degree {} avg_degree {:4f}\n",
            pc, address, vaddr, aligned_address, size, is_read, is_high_reuse, is_hub_node, footprint, serviced_from_llc, reuse_probability, reuse_distance, next_reuse, l1_hits, degree, avg_degree);
    }

    Packet& operator=(const Packet &packet) {
        pc = packet.pc;
        address = packet.address;
        vaddr = packet.vaddr;
        event_time = packet.event_time;
        dirty_addrs = packet.dirty_addrs;
        aligned_address = packet.aligned_address;
        size = packet.size;
        blocks = packet.blocks;
        is_read = packet.is_read;
        is_high_reuse = packet.is_high_reuse;
        is_hub_node = packet.is_hub_node;
        serviced_from_llc = packet.serviced_from_llc;
        footprint = packet.footprint;
        reuse_probability = packet.reuse_probability;
        next_reuse = packet.next_reuse;
        l1_hits = packet.l1_hits;
        shct_value = packet.shct_value;
        degree = packet.degree;
        block_degrees = packet.block_degrees;
        avg_degree = packet.avg_degree;
        block_serviced_from_llc = packet.block_serviced_from_llc;
        block_prev_counter = packet.block_prev_counter;
        present_mask = packet.present_mask;
        from_ghost_cache = packet.from_ghost_cache;
        coh_state = packet.coh_state;

        return *this;
    }
};

typedef Packet *PacketPtr;

// Lines with dirty data that left the hierarchy during the current access (LLC victims, blocks the LLC declined,
// set breakdown/merge, Amoeba words dropped); access_multi_level writes each back (64B) when the access completes.
namespace cachesim { inline std::vector<uint64_t> pending_writebacks; }

// --llc-occupancy-sample N (diagnostic): every N instructions (all cores together), count the LLC's resident 8B words
// by (inserting PC, data class, reused). Data class from the trace's hubs.py labels, as the PC hub stats: 0 regular
// (PCAvgDegree 0), 1 hub (is_hub_node), 2 non-hub; reused = the block has been served by the LLC before
// (serviced_from_llc > 0). Sums over samples; printed at the end as the mean share of LLC capacity.
namespace cachesim {
    inline uint64_t LLC_OCC_PERIOD = 0, llc_occ_next = 0, llc_occ_samples = 0, llc_occ_capacity = 0;
    inline std::map<std::tuple<uint64_t, uint8_t, uint8_t>, uint64_t> llc_occ;
    // Sub-line (8B) LLC only: per sample, every resident 64B line by its blocks' classes (0 regular only, 1 hub only,
    // 2 non-hub only, 3 hub + non-hub) and number of resident 8B pieces (1-8): llc_occ_lines[class][pieces].
    inline uint64_t llc_occ_lines[4][9] = {};
}

// --llc-line-writeback: when a dirty 8B (sub-line) LLC block is evicted, the dirty blocks of the same 64B line in that
// set go out in the same 64B write and are marked clean; they stay cached with their replacement state. Without it,
// each dirty block of a line costs its own 64B write when it leaves. Writebacks are also counted as full-line (all 8
// words dirty: no read-modify-write with ECC) or partial.
namespace cachesim {
    inline bool LLC_LINE_WRITEBACK = false;
    inline uint64_t llc_wb_full = 0, llc_wb_partial = 0, llc_wb_siblings_cleaned = 0;
    // (line, dirty-word mask) of each dirty LLC block retired during the current access; the writebacks are merged
    // per line per access (as pending_writebacks is), so one 64B write is counted per line.
    inline std::vector<std::pair<uint64_t, uint8_t>> pending_llc_wb_masks;
    inline void count_llc_writebacks() {
        auto& m = pending_llc_wb_masks;
        for (size_t k = 0; k < m.size(); k++) {
            bool first = true;
            uint8_t mask = 0;
            for (size_t j = 0; j < m.size() && first; j++)
                if (m[j].first == m[k].first) {
                    if (j < k) first = false;
                    else mask |= m[j].second;
                }
            if (first)
                ++(mask == 0xff ? llc_wb_full : llc_wb_partial);
        }
        m.clear();
    }
}

// --shared-llc-history (diagnostic): copies of one block in different cores' private caches (no coherence) each
// carry their own LLC round-trip count (serviced_from_llc), which PHRU uses to find hubs. With this on, a block
// inserted into the LLC takes the largest count any copy has had (table keyed by block), and the entry is dropped
// once no cache holds the block - so with one core (one copy) nothing changes.
namespace cachesim {
    inline bool SHARED_LLC_HISTORY = false;
    inline std::unordered_map<uint64_t, uint64_t> llc_history;          // key: block address | size class
    inline std::vector<std::pair<uint64_t, uint64_t>> history_leaving;  // (block address, block size) left the LLC
    inline uint64_t history_key(uint64_t block, uint64_t size) {
        return block | (size >= 64 ? 3 : size >= 32 ? 2 : size >= 16 ? 1 : 0);
    }
}

#endif
