#ifndef __HSRRIP_REPLACEMENT_POLICY_H__
#define __HSRRIP_REPLACEMENT_POLICY_H__

#include "srrip_replacement_policy.h"

// Hub-aware SRRIP: SRRIP's RRPV per block (2 bits, --rrpv-bits) plus one hub bit, as a bounded-state counterpart of PHRU.
//
// Hub bit: set on fill when the block itself was serviced from the LLC before (block_serviced_from_llc >= 1, PHRU's
// hub signal, carried with the data), or it comes back through the ghost cache; set on an LLC hit.
//
// Insertion: a fill of a line that was serviced from the LLC before (serviced_from_llc >= 1) puts its touched blocks
// at RRPV 0 and the untouched ones at maxRRPV-2; a fill of a never-serviced line goes in at maxRRPV-1 (SRRIP's
// insertion). With 2-bit RRPVs that is 0 / 1 / 2.
//
// Victim selection: strict priority, as PHRU's two segments. RRIP (highest RRPV, aging to the maximum) runs over the
// non-hub blocks only, and ages only them; the hub blocks are candidates, and age, only when the set holds no
// non-hub block.
class HSRRIP : public SRRIP {
    std::vector<bool> hub;
    // Pending aging per group (lazy, as SRRIP: applied at the next access): the non-hub and the hub blocks age
    // separately, each by how far its own victim was from the maximum RRPV
    uint64_t diff_nonhub = UINT64_MAX, diff_hub = UINT64_MAX;

    public:
    HSRRIP(uint64_t _set_idx, uint64_t _num_ways, CacheLevel _level)
        : SRRIP(_set_idx, _num_ways, _level) {
        hub.assign(num_ways, false);
    }

    void init_counter(PacketPtr packet) override;
    void hit_update(PacketPtr packet, uint64_t way_idx) override;
    void fill_update(uint64_t way_idx, uint64_t block_idx, PacketPtr packet, bool was_accessed) override;
    uint64_t get_eviction_candidate(bool is_low_priority) override;
    void evict(uint64_t way_idx) override;
    void set_breakdown(uint64_t old_block_size, uint64_t new_block_size) override;
    void set_contract(uint64_t way_idx, uint64_t size) override;
    void set_merge(uint64_t old_block_size, uint64_t new_block_size, uint64_t new_num_ways) override;
};

#endif
