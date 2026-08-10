#include "HardwareProfiler.h"
#include "types.h"
#include <algorithm>
#include <iostream>

CountMinSketch::CountMinSketch(int w, int d, int bits)
    : width(w), depth(d), counter_bits(bits),
      saturated_updates(0),
      total_updates(0) {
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
        add_to_counter(sketch[i][hash_functions[i](item)], 1);
    }
}
void CountMinSketch::increment(uint64_t item, bool is_write) {
    for (int i = 0; i < depth; ++i) {
        if (is_write){
            add_to_counter(sketch[i][hash_functions[i](item)], 11);
        }
        else {
            add_to_counter(sketch[i][hash_functions[i](item)], 10);
        }
    }
}

void CountMinSketch::add_to_counter(uint32_t& counter, uint32_t delta) {
    if (static_cast<uint64_t>(counter) + delta > 65535ULL) {
        saturated_updates++;
        if (counter_bits == 16) {
            counter = 65535U;
            total_updates++;
            return;
        }
    }
    total_updates++;
    counter += delta;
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

uint64_t CountMinSketch::saturated_counter_updates() const {
    return saturated_updates;
}

uint64_t CountMinSketch::total_counter_updates() const {
    return total_updates;
}

bool CountMinSketch::has_pending_counter_updates() const {
    return total_updates > 0;
}

void CountMinSketch::reset_counter_update_stats() {
    saturated_updates = 0;
    total_updates = 0;
}

HardwareProfiler::HardwareProfiler(const RuntimeConfig& cfg)
    : config(cfg),
      page_hotness_tracker(config.cms_w, config.cms_d, config.cms_counter_bits),
      top_k_heap(page_pos_map),
      last_stats_timestamp(0) {}     

void HardwareProfiler::process_cxl_access(const MemoryAccess& access) {
    page_hotness_tracker.increment(access.page_id, access.is_write);
    update_top_k_heap(access.page_id);

    if (page_pos_map.count(access.page_id)) {
        mark_promotion_epoch_touch(access.page_id);
        mark_slice_access(access.page_id, access.cache_line_offset);
        period_sparsity_maps[access.page_id][access.cache_line_offset] = 1;
    }
}

bool HardwareProfiler::has_bit_in_set(const std::bitset<CACHE_LINES_PER_PAGE>& bits, int set_index) const {
    int start = set_index * config.cache_lines_per_set();
    int end = start + config.cache_lines_per_set();
    for (int i = start; i < end; ++i) {
        if (bits[i]) return true;
    }
    return false;
}

void HardwareProfiler::clear_set_bits(std::bitset<CACHE_LINES_PER_PAGE>& bits, int set_index) const {
    int start = set_index * config.cache_lines_per_set();
    int end = start + config.cache_lines_per_set();
    for (int i = start; i < end; ++i) {
        bits[i] = 0;
    }
}

void HardwareProfiler::mark_slice_access(uint64_t page_id, int cache_line_offset) {
    if (config.slice_activation_touches == 1) {
        sparsity_maps[page_id][cache_line_offset] = 1;
        return;
    }

    int set_index = cache_line_offset / config.cache_lines_per_set();
    auto& active = sparsity_maps[page_id];
    if (has_bit_in_set(active, set_index)) return;

    auto& pending = pending_sparsity_maps[page_id];
    if (has_bit_in_set(pending, set_index)) {
        clear_set_bits(pending, set_index);
        active[cache_line_offset] = 1;
    } else {
        pending[cache_line_offset] = 1;
    }
}

void HardwareProfiler::mark_promotion_epoch_touch(uint64_t page_id) {
    if (config.promotion_confirm_epochs == 1) return;
    cur_epoch_touched_pages.insert(page_id);
}

void HardwareProfiler::clear_promotion_confirm_state(uint64_t page_id) {
    if (config.promotion_confirm_epochs == 1) return;
    cur_epoch_touched_pages.erase(page_id);
    prev_epoch_touched_pages.erase(page_id);
}

void HardwareProfiler::advance_promotion_confirm_epoch() {
    if (config.promotion_confirm_epochs == 1) return;
    prev_epoch_touched_pages.swap(cur_epoch_touched_pages);
    cur_epoch_touched_pages.clear();
}

bool HardwareProfiler::is_promotion_confirmed(uint64_t page_id) const {
    if (config.promotion_confirm_epochs == 1) return true;
    return prev_epoch_touched_pages.count(page_id) > 0 &&
           cur_epoch_touched_pages.count(page_id) > 0;
}

void HardwareProfiler::update_top_k_heap(uint64_t page_id) {
    uint32_t current_hotness = page_hotness_tracker.estimate(page_id);
    auto it = page_pos_map.find(page_id);

    if (it != page_pos_map.end()) {
        size_t index_in_heap = it->second;
        top_k_heap.update(index_in_heap, current_hotness);
        return;
    }

    if (top_k_heap.size() < static_cast<size_t>(config.top_k_candidate_pool_size)) {
        top_k_heap.push({current_hotness, page_id});
        sparsity_maps[page_id];
        period_sparsity_maps[page_id];
        return;
    }

    if (current_hotness > top_k_heap.top().key) {
        uint64_t page_to_evict = top_k_heap.top().value;
        top_k_heap.pop();
        sparsity_maps.erase(page_to_evict); 
        pending_sparsity_maps.erase(page_to_evict);
        clear_promotion_confirm_state(page_to_evict);
        // period_sparsity_maps.erase(page_to_evict); 

        top_k_heap.push({current_hotness, page_id});
        sparsity_maps[page_id]; 
        if (config.slice_activation_touches > 1) {
            pending_sparsity_maps[page_id];
        }
        period_sparsity_maps[page_id]; 
    }
}

void HardwareProfiler::end_epoch(uint64_t current_timestamp) {
    if (page_hotness_tracker.has_pending_counter_updates()) {
        cms_saturation_history.push_back({
            current_timestamp,
            page_hotness_tracker.saturated_counter_updates(),
            page_hotness_tracker.total_counter_updates()
        });
    }
    page_hotness_tracker.reset(); 
    page_hotness_tracker.reset_counter_update_stats();
    top_k_heap.clear();           
    sparsity_maps.clear();        
    pending_sparsity_maps.clear();
    cur_epoch_touched_pages.clear();
    prev_epoch_touched_pages.clear();
}

std::vector<std::pair<uint64_t, uint32_t>> HardwareProfiler::get_top_k_hot_pages() {
    // 堆的底层 `vector` 数据并不是完全有序的，只满足堆性质。
    // 如果需要严格按频率从大到小返回，必须显式排序。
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
    // 检查是否达到统计周期 (1秒)
    // if (last_stats_timestamp == 0) {
    //     last_stats_timestamp = current_timestamp;
    //     return;
    // }
    
    // if (current_timestamp - last_stats_timestamp >= CACHE_LINE_STATS_INTERVAL_NS) {
    // 清空之前的统计数据
    cache_line_count_distribution.clear();
    
    // 遍历所有在 period_sparsity_maps 中的页面
    for (const auto& entry : period_sparsity_maps) {
        // 统计该页面被访问的缓存行数量
        size_t accessed_cache_lines = entry.second.count();
        
        // 更新分布统计
        cache_line_count_distribution[accessed_cache_lines]++;
    }
    
    // 保存到历史记录
    cache_line_stats_history.push_back(cache_line_count_distribution);
    // 清空当前周期的 sparsity_maps
    period_sparsity_maps.clear();
    
    // 更新时间戳
    last_stats_timestamp = current_timestamp;
    // }
}


void HardwareProfiler::print_cache_line_statistics(uint64_t current_timestamp) {
    // 这个函数现在不再使用,保留以兼容
}

void HardwareProfiler::print_all_cache_line_statistics() {
    if (cache_line_stats_history.empty()) {
        return;
    }
    
    std::cout << "\n========== 所有周期的缓存行访问统计 (Excel格式) ==========\n";
    
    // 输出表头: Period\t0\t1\t2\t...\t64
    std::cout << "Period";
    for (size_t i = 0; i <= CACHE_LINES_PER_PAGE; ++i) {
        std::cout << "\t" << i;
    }
    std::cout << "\n";
    
    // 输出每个周期的数据
    for (size_t period = 0; period < cache_line_stats_history.size(); ++period) {
        const auto& stats = cache_line_stats_history[period];
        std::cout << (period + 1);  // Period 从 1 开始
        
        // 输出 0-64 每个缓存行数量对应的页面数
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
    // 从 top_k_heap 中移除指定页面
    if (top_k_heap.pop(page_id)) {
        // 同时清理 sparsity_maps 中的对应条目
        sparsity_maps.erase(page_id);
        pending_sparsity_maps.erase(page_id);
        clear_promotion_confirm_state(page_id);
        // period_sparsity_maps.erase(page_id);
    }
}

const std::vector<CmsSaturationEpoch>& HardwareProfiler::get_cms_saturation_history() const {
    return cms_saturation_history;
}
