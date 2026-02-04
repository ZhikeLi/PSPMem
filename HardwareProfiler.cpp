#include "HardwareProfiler.h"
#include "types.h"
#include <algorithm>
#include <iostream>

CountMinSketch::CountMinSketch(int w, int d) : width(w), depth(d) {
    sketch.assign(depth, std::vector<uint32_t>(width, 0));
    for (int i = 0; i < depth; ++i) {
        hash_functions.push_back([i, w](uint64_t item) {
            uint64_t x = item + (0x9e3779b97f4a7c15ULL * i);
            x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
            x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
            x = x ^ (x >> 31);
            return x % w; 
        });
    }
}

void CountMinSketch::increment(uint64_t item) {
    for (int i = 0; i < depth; ++i) {
        sketch[i][hash_functions[i](item)]++;
    }
}
void CountMinSketch::increment(uint64_t item, bool is_write) {
    for (int i = 0; i < depth; ++i) {
        if (is_write){
            sketch[i][hash_functions[i](item)] += 11; 
        }
        else {
            sketch[i][hash_functions[i](item)] += 10; 
        }
    }
}

uint32_t CountMinSketch::estimate(uint64_t item) const {
    uint32_t min_count = -1; 
    for (int i = 0; i < depth; ++i) {
        min_count = std::min(min_count, sketch[i][hash_functions[i](item)]);
    }
    return min_count;
}

void CountMinSketch::reset() {
    for (auto& row : sketch) {
        std::fill(row.begin(), row.end(), 0);
    }
}

HardwareProfiler::HardwareProfiler()
    : page_hotness_tracker(CMS_D, CMS_W), 
      top_k_heap(page_pos_map) {}     

void HardwareProfiler::process_cxl_access(const MemoryAccess& access) {
    page_hotness_tracker.increment(access.page_id, access.is_write);
    update_top_k_heap(access.page_id);

    if (page_pos_map.count(access.page_id)) {
        sparsity_maps[access.page_id][access.cache_line_offset] = 1;
    }
}

void HardwareProfiler::update_top_k_heap(uint64_t page_id) {
    uint32_t current_hotness = page_hotness_tracker.estimate(page_id);
    auto it = page_pos_map.find(page_id);

    if (it != page_pos_map.end()) {
        size_t index_in_heap = it->second;
        top_k_heap.update(index_in_heap, current_hotness);
        return;
    }

    if (top_k_heap.size() < TOP_K_CANDIDATE_POOL_SIZE) {
        top_k_heap.push({current_hotness, page_id});
        sparsity_maps[page_id];
        return;
    }

    if (current_hotness > top_k_heap.top().key) {
        uint64_t page_to_evict = top_k_heap.top().value;
        top_k_heap.pop();
        sparsity_maps.erase(page_to_evict); 

        top_k_heap.push({current_hotness, page_id});
        sparsity_maps[page_id]; 
    }
}

void HardwareProfiler::end_epoch() {
    page_hotness_tracker.reset(); 
    top_k_heap.clear();           
    sparsity_maps.clear();        
}

std::vector<std::pair<uint64_t, uint32_t>> HardwareProfiler::get_top_k_hot_pages() {
    const auto& heap_data = top_k_heap.get_data();
    std::vector<std::pair<uint64_t, uint32_t>> result;
    result.reserve(heap_data.size());
    for(const auto& node : heap_data) {
        result.push_back({node.value, node.key});
    }
    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
        return a.second > b.second;
    });
    return result;
}

std::bitset<CACHE_LINES_PER_PAGE> HardwareProfiler::get_sparsity_map(uint64_t page_id) {
    return sparsity_maps.count(page_id) ? sparsity_maps[page_id] : std::bitset<CACHE_LINES_PER_PAGE>();
}