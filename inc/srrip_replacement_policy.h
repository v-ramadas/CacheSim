#ifndef __SRRIP_REPLACEMENT_POLICY_H__
#define __SRRIP_REPLACEMENT_POLICY_H__

#include "replacement_policy.h"
#include <climits>

class SRRIP : public BasePolicy {
    protected:
    const uint64_t maxRRPV;;
    uint64_t denseRRPV;
    uint64_t sparseRRPV;

    uint64_t diff = UINT64_MAX;

    // Split insertion at 8B: the accessed blocks of a fill get RRPV 0, the
    // line's other blocks maxRRPV-1. Multi-level: LLC fills with
    // serviced_from_llc > 0 only. Single-level (no LLC hand-off, so
    // serviced_from_llc is always 0): every fill, the demanded block being
    // the accessed one. DRRIP and SHiP, which reuse fill_update, turn it off.
    bool split_reused_8b = true;

    public:
    SRRIP(): maxRRPV((1ULL << cachesim::RRPV_BITS) - 1) {}

    SRRIP(uint64_t _set_idx, uint64_t _num_ways, CacheLevel _level):
        maxRRPV((1ULL << cachesim::RRPV_BITS) - 1) {
        set_idx = _set_idx;
        num_ways = _num_ways;
        counter.resize(num_ways, maxRRPV);
        denseRRPV = maxRRPV;
        sparseRRPV = maxRRPV;
        level = _level;
        global_clock = 0;
        reserved_ways = 0;
    }
    
    void init_counter(PacketPtr packet);

    void hit_update(PacketPtr packet, uint64_t way_idx);

    void fill_update(uint64_t way_idx, uint64_t block_idx, PacketPtr packet, bool was_accessed);

    uint64_t get_eviction_candidate(bool is_low_priority);

    uint64_t get_reserved_eviction_candidate(bool is_low_priority);

    void evict(uint64_t way_idx);

    uint64_t get_counter_value(uint64_t way_idx);

    uint64_t count_distance(uint64_t threshold);

    void repartition_ways(uint64_t num_ways_to_reserve);

    uint64_t get_reserved_ways() {return reserved_ways;}

    bool can_insert(PacketPtr /*packet*/, uint64_t /*idx*/) { return true;}

    void set_breakdown(uint64_t old_block_size, uint64_t new_block_size);

    template<typename VecType>
    void breakdown(std::vector<VecType>& vec, uint64_t prev_num_ways, uint64_t scale_factor, bool incr);

    void set_contract(uint64_t way_idx, uint64_t size);

    void set_merge(uint64_t old_block_size, uint64_t new_block_size, uint64_t new_num_ways);

    template<typename VecType>
    void contract(std::vector<VecType>& vec, uint64_t way_idx, uint64_t num_blocks);
};

#endif
