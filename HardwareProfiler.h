#ifndef HARDWARE_PROFILER_H
#define HARDWARE_PROFILER_H

#include "types.h"
#include "UpdatableMinHeap.h"
#include <vector>
#include <unordered_map>
#include <bitset>
#include <functional>

class CountMinSketch {
public:
    CountMinSketch(int width, int depth);
    void increment(uint64_t item);
    void increment(uint64_t item, bool is_write);
    uint32_t estimate(uint64_t item) const;
    void reset();
private:
    int width, depth; 
    std::vector<std::vector<uint32_t>> sketch; 
    std::vector<std::function<uint64_t(uint64_t)>> hash_functions; 
};

class HardwareProfiler {
public:
    HardwareProfiler();
    void process_cxl_access(const MemoryAccess& access);
    void end_epoch();
    std::vector<std::pair<uint64_t, uint32_t>> get_top_k_hot_pages();
    std::bitset<CACHE_LINES_PER_PAGE> get_sparsity_map(uint64_t page_id);
    
    std::unordered_map<uint64_t, std::bitset<CACHE_LINES_PER_PAGE>> sparsity_maps;
    std::unordered_map<uint64_t, std::bitset<CACHE_LINES_PER_PAGE>> period_sparsity_maps;

    // Cache line access statistics
    void update_cache_line_statistics(uint64_t current_timestamp);
    void print_cache_line_statistics(uint64_t current_timestamp);
    void print_all_cache_line_statistics();  // Output statistics for all periods
    
    // Remove specified page from the heap
    void pop_page_from_heap(uint64_t page_id);

    // Cache line statistics data
    std::map<size_t, uint64_t> cache_line_count_distribution;  // Number of accessed cache lines -> Number of pages
    uint64_t last_stats_timestamp;
    std::vector<std::map<size_t, uint64_t>> cache_line_stats_history;  // Stores statistics from all periods

private:
    CountMinSketch page_hotness_tracker;
    using HotPageEntry = UpdatableMinHeap<uint32_t, uint64_t>::Node;
    std::unordered_map<uint64_t, size_t> page_pos_map;
    UpdatableMinHeap<uint32_t, uint64_t> top_k_heap;

    void update_top_k_heap(uint64_t page_id);
};

#endif // HARDWARE_PROFILER_H