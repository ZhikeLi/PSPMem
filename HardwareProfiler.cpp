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
    : page_hotness_tracker(CMS_W, CMS_D), 
      top_k_heap(page_pos_map),
      last_stats_timestamp(0) {}     

void HardwareProfiler::process_cxl_access(const MemoryAccess& access) {
    page_hotness_tracker.increment(access.page_id, access.is_write);
    update_top_k_heap(access.page_id);

    if (page_pos_map.count(access.page_id)) {
        sparsity_maps[access.page_id][access.cache_line_offset] = 1;
        period_sparsity_maps[access.page_id][access.cache_line_offset] = 1;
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
        period_sparsity_maps[page_id];
        return;
    }

    if (current_hotness > top_k_heap.top().key) {
        uint64_t page_to_evict = top_k_heap.top().value;
        top_k_heap.pop();
        sparsity_maps.erase(page_to_evict); 
        // period_sparsity_maps.erase(page_to_evict); 

        top_k_heap.push({current_hotness, page_id});
        sparsity_maps[page_id]; 
        period_sparsity_maps[page_id]; 
    }
}

void HardwareProfiler::end_epoch() {
    page_hotness_tracker.reset(); 
    top_k_heap.clear();           
    sparsity_maps.clear();        
}

std::vector<std::pair<uint64_t, uint32_t>> HardwareProfiler::get_top_k_hot_pages() {
    // The underlying vector of the heap is not fully sorted; it only satisfies the heap property.
    // If strict descending order by frequency is required, it must be explicitly sorted.
    const auto& heap_data = top_k_heap.get_data();
    std::vector<std::pair<uint64_t, uint32_t>> result;
    result.reserve(heap_data.size());
    for(const auto& node : heap_data) {
        result.emplace_back(node.value, node.key);
    }
    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
        return a.second > b.second;
    });
    return result;
}

std::bitset<CACHE_LINES_PER_PAGE> HardwareProfiler::get_sparsity_map(uint64_t page_id) {
    return sparsity_maps.count(page_id) ? sparsity_maps[page_id] : std::bitset<CACHE_LINES_PER_PAGE>();
}

void HardwareProfiler::update_cache_line_statistics(uint64_t current_timestamp) {
    // Check if the statistics period (e.g., 1 second) has been reached
    // if (last_stats_timestamp == 0) {
    //     last_stats_timestamp = current_timestamp;
    //     return;
    // }
    
    // if (current_timestamp - last_stats_timestamp >= CACHE_LINE_STATS_INTERVAL_NS) {
    // Clear previous statistics
    cache_line_count_distribution.clear();
    
    // Iterate through all pages in period_sparsity_maps
    for (const auto& entry : period_sparsity_maps) {
        // Count the number of accessed cache lines for this page
        size_t accessed_cache_lines = entry.second.count();
        
        // Update distribution statistics
        cache_line_count_distribution[accessed_cache_lines]++;
    }
    
    // Save to history
    cache_line_stats_history.push_back(cache_line_count_distribution);
    // Clear period_sparsity_maps for the current period
    period_sparsity_maps.clear();
    
    // Update timestamp
    last_stats_timestamp = current_timestamp;
    // }
}


void HardwareProfiler::print_cache_line_statistics(uint64_t current_timestamp) {
    // This function is no longer used, kept for compatibility
}

void HardwareProfiler::print_all_cache_line_statistics() {
    if (cache_line_stats_history.empty()) {
        return;
    }
    
    std::cout << "\n========== Cache line access statistics for all periods (Excel format) ==========\n";
    
    // Output header: Period\t0\t1\t2\t...\t64
    std::cout << "Period";
    for (size_t i = 0; i <= CACHE_LINES_PER_PAGE; ++i) {
        std::cout << "\t" << i;
    }
    std::cout << "\n";
    
    // Output data for each period
    for (size_t period = 0; period < cache_line_stats_history.size(); ++period) {
        const auto& stats = cache_line_stats_history[period];
        std::cout << (period + 1);  // Period starts from 1
        
        // Output number of pages for each cache line count from 0 to 64
        for (size_t i = 0; i <= CACHE_LINES_PER_PAGE; ++i) {
            std::cout << "\t";
            if (stats.count(i) > 0) {
                std::cout << stats.at(i);
            } else {
                std::cout << "0";
            }
        }
        std::cout << "\n";
    }
    
    std::cout << "=======================================================\n\n";
}

void HardwareProfiler::pop_page_from_heap(uint64_t page_id) {
    // Remove specified page from top_k_heap
    if (top_k_heap.pop(page_id)) {
        // Also clear the corresponding entry in sparsity_maps
        sparsity_maps.erase(page_id);
        // period_sparsity_maps.erase(page_id);
    }
}