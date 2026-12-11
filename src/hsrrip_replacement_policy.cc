#include "hsrrip_replacement_policy.h"
#include <fmt/core.h>

void HSRRIP::init_counter(PacketPtr /*packet*/) {
    // Each group ages by its own pending amount; invalid ways (RRPV above the maximum) stay invalid
    for (uint64_t idx = 0; idx < counter.size(); idx++) {
        if (counter[idx] > maxRRPV) continue;
        const uint64_t d = hub[idx] ? diff_hub : diff_nonhub;
        if (d < maxRRPV) counter[idx] = std::min(counter[idx] + d, maxRRPV);
    }
    diff_nonhub = diff_hub = UINT64_MAX;
    global_clock++;
}

void HSRRIP::hit_update(PacketPtr /*packet*/, uint64_t way_idx) {
    counter[way_idx] = 0;
    hub[way_idx] = true;
}

void HSRRIP::fill_update(uint64_t way_idx, uint64_t block_idx, PacketPtr packet, bool was_accessed) {
    const bool block_serviced = block_idx < packet->block_serviced_from_llc.size()
        ? packet->block_serviced_from_llc[block_idx] >= 1
        : packet->serviced_from_llc >= 1;
    hub[way_idx] = block_serviced || packet->from_ghost_cache;

    if (packet->from_ghost_cache)
        counter[way_idx] = 0;
    else if (packet->serviced_from_llc > 0)          // a line serviced from the LLC before
        counter[way_idx] = was_accessed ? 0 : maxRRPV - 2;
    else                                            // never serviced: SRRIP's insertion
        counter[way_idx] = maxRRPV - 1;

    if (cachesim::REPLACEMENT_POLICY_DEBUG)
        fmt::print("HSRRIP fill. address {:#x} way {} block {} accessed {} hub {} rrpv {}\n",
                   packet->address, way_idx, block_idx, was_accessed, (bool)hub[way_idx], counter[way_idx]);
}

uint64_t HSRRIP::get_eviction_candidate(bool /*is_low_priority*/) {
    // The non-hub block with the highest RRPV (the first one, as SRRIP), or, with no non-hub block in the set, the
    // hub block with the highest RRPV
    bool any_nonhub = false;
    for (uint64_t idx = 0; idx < num_ways; idx++)
        if (counter[idx] <= maxRRPV && !hub[idx]) { any_nonhub = true; break; }

    uint64_t candidate_idx = num_ways;
    for (uint64_t idx = 0; idx < num_ways; idx++) {
        if (counter[idx] > maxRRPV || hub[idx] == any_nonhub) continue;   // invalid, or not in the chosen group
        if (candidate_idx == num_ways || counter[idx] > counter[candidate_idx]) candidate_idx = idx;
    }
    if (candidate_idx == num_ways)      // no valid way at all (the set fills free ways before asking)
        return 0;

    uint64_t& diff_group = any_nonhub ? diff_nonhub : diff_hub;
    diff_group = std::min(diff_group, maxRRPV - counter[candidate_idx]);
    return candidate_idx;
}

void HSRRIP::evict(uint64_t way_idx) {
    SRRIP::evict(way_idx);
    hub[way_idx] = false;
}

void HSRRIP::set_breakdown(uint64_t old_block_size, uint64_t new_block_size) {
    const uint64_t scale_factor = old_block_size / new_block_size;
    const uint64_t old_num_ways = num_ways;
    SRRIP::set_breakdown(old_block_size, new_block_size);
    std::vector<bool> h(old_num_ways * scale_factor, false);
    for (uint64_t i = 0; i < old_num_ways; i++)
        for (uint64_t j = 0; j < scale_factor; j++)
            h[i * scale_factor + j] = hub[i];
    hub.swap(h);
}

void HSRRIP::set_contract(uint64_t way_idx, uint64_t size) {
    SRRIP::set_contract(way_idx, size);
    hub.erase(hub.begin() + way_idx, hub.begin() + way_idx + size);
}

void HSRRIP::set_merge(uint64_t old_block_size, uint64_t new_block_size, uint64_t new_num_ways) {
    SRRIP::set_merge(old_block_size, new_block_size, new_num_ways);
    hub.assign(new_num_ways, false);
}
