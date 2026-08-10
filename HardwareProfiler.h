#ifndef HARDWARE_PROFILER_H
#define HARDWARE_PROFILER_H

#include "types.h"
#include "UpdatableMinHeap.h"
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <bitset>
#include <functional>
#include <cstdint>

struct CmsSaturationEpoch {
    uint64_t timestamp_ns = 0;
    uint64_t saturated_counter_updates = 0;
    uint64_t total_counter_updates = 0;

    double saturation_rate() const {
        return total_counter_updates > 0 ? static_cast<double>(saturated_counter_updates) / total_counter_updates : 0.0;
    }
};

class CountMinSketch {
public:
    CountMinSketch(int width, int depth, int counter_bits);
    void increment(uint64_t item);
    void increment(uint64_t item, bool is_write);
    uint32_t estimate(uint64_t item) const;
    void reset();
    uint64_t saturated_counter_updates() const;
    uint64_t total_counter_updates() const;
    bool has_pending_counter_updates() const;
    void reset_counter_update_stats();
private:
    int width, depth; 
    int counter_bits;
    std::vector<std::vector<uint32_t>> sketch; 
    std::vector<std::function<uint64_t(uint64_t)>> hash_functions; 
    uint64_t saturated_updates;
    uint64_t total_updates;
    void add_to_counter(uint32_t& counter, uint32_t delta);
};

class HardwareProfiler {
public:
    explicit HardwareProfiler(const RuntimeConfig& config);
    void process_cxl_access(const MemoryAccess& access);
    void end_epoch(uint64_t current_timestamp = 0);
    void advance_promotion_confirm_epoch();
    std::vector<std::pair<uint64_t, uint32_t>> get_top_k_hot_pages();
    std::bitset<CACHE_LINES_PER_PAGE> get_sparsity_map(uint64_t page_id);
    bool is_promotion_confirmed(uint64_t page_id) const;
    
    std::unordered_map<uint64_t, std::bitset<CACHE_LINES_PER_PAGE>> sparsity_maps;
    std::unordered_map<uint64_t, std::bitset<CACHE_LINES_PER_PAGE>> pending_sparsity_maps;
    std::unordered_map<uint64_t, std::bitset<CACHE_LINES_PER_PAGE>> period_sparsity_maps;

    // 缓存行访问统计
    void update_cache_line_statistics(uint64_t current_timestamp);
    void print_cache_line_statistics(uint64_t current_timestamp);
    void print_all_cache_line_statistics();  // 输出所有周期的统计数据
    
    // 从堆中移除指定页面
    void pop_page_from_heap(uint64_t page_id);
    const std::vector<CmsSaturationEpoch>& get_cms_saturation_history() const;

    // 缓存行统计数据
    std::map<size_t, uint64_t> cache_line_count_distribution;  // 被访问缓存行数量 -> 页面数量
    uint64_t last_stats_timestamp;
    std::vector<std::map<size_t, uint64_t>> cache_line_stats_history;  // 存储所有周期的统计数据

private:
    const RuntimeConfig& config;
    CountMinSketch page_hotness_tracker;
    using HotPageEntry = UpdatableMinHeap<uint32_t, uint64_t>::Node;
    std::unordered_map<uint64_t, size_t> page_pos_map;
    UpdatableMinHeap<uint32_t, uint64_t> top_k_heap;
    std::vector<CmsSaturationEpoch> cms_saturation_history;
    std::unordered_set<uint64_t> cur_epoch_touched_pages;
    std::unordered_set<uint64_t> prev_epoch_touched_pages;

    void update_top_k_heap(uint64_t page_id);
    void mark_slice_access(uint64_t page_id, int cache_line_offset);
    void mark_promotion_epoch_touch(uint64_t page_id);
    void clear_promotion_confirm_state(uint64_t page_id);
    bool has_bit_in_set(const std::bitset<CACHE_LINES_PER_PAGE>& bits, int set_index) const;
    void clear_set_bits(std::bitset<CACHE_LINES_PER_PAGE>& bits, int set_index) const;
};

#endif // HARDWARE_PROFILER_H
