#include "MemoryManager.h"
#include "types.h"
#include <cstdint>
#include <iostream>
#include <algorithm>
#include <vector>
#include <tuple>
#include <iomanip>
#include <cmath>
#include <numeric>
#include <string>
#include <sstream>

constexpr bool DEBUG_LOG_ENABLED = false;

MemoryManager::MemoryManager(HardwareProfiler& profiler)
    : hw_profiler(profiler), host_ddr_used_bytes(0), cxl_dram_cache_used_bytes(0),
      current_p(P_INIT),
      current_hotness_threshold(0),
      promoted_cache_lines_in_epoch(0),
      ping_pong_cache_lines_in_epoch(0),
      stats_header_printed(false) 
{
    // 初始化组关联结构 - DDR
    uint64_t ddr_pages = HOST_DDR_SIZE_BYTES / PAGE_SIZE_BYTES;
    num_ddr_sets = ddr_pages / CFLRU_ASSOCIATIVITY;
    if (num_ddr_sets == 0) num_ddr_sets = 1; 
    ddr_lru_sets.resize(num_ddr_sets);
    ddr_set_used_bytes.resize(num_ddr_sets, 0);
    // 计算每组的字节容量限制
    ddr_bytes_per_set = HOST_DDR_SIZE_BYTES / num_ddr_sets;

    // 初始化组关联结构 - CXL Cache
    uint64_t cxl_cache_pages = CXL_DRAM_CACHE_SIZE_BYTES / PAGE_SIZE_BYTES;
    num_cxl_cache_sets = cxl_cache_pages / CFLRU_ASSOCIATIVITY;
    if (num_cxl_cache_sets == 0) num_cxl_cache_sets = 1; 
    cxl_dram_cache_lru_sets.resize(num_cxl_cache_sets);
    cxl_set_used_bytes.resize(num_cxl_cache_sets, 0);
    cxl_bytes_per_set = CXL_DRAM_CACHE_SIZE_BYTES / num_cxl_cache_sets;
}

double MemoryManager::handle_access(const MemoryAccess& access) {
    periodic_stats.lines_processed++;
    access.is_write ? periodic_stats.write_reqs++ : periodic_stats.read_reqs++;

    periodic_unique_pages.insert(access.page_id);
    total_unique_pages.insert(access.page_id);
    uint64_t cache_line_addr = access.address / CACHE_LINE_SIZE;
    periodic_unique_cache_lines.insert(cache_line_addr);
    total_unique_cache_lines.insert(cache_line_addr);

    if (page_table.find(access.page_id) == page_table.end()) {
        page_table.emplace(access.page_id, PageMetadata(access.page_id, access.timestamp));
    }
    auto& page_meta = page_table.at(access.page_id);
    page_meta.last_access_timestamp = access.timestamp;

    double latency = 0.0;
    MemoryTier tier = page_meta.placement_map[access.cache_line_offset];

    switch (tier) {
        case MemoryTier::HOST_DDR: {
            latency = access.is_write ? HOST_DDR_WRITE_LATENCY : HOST_DDR_READ_LATENCY;
            periodic_stats.ddr_hit_count++;
            periodic_stats.ddr_bytes_accessed += CACHE_LINE_SIZE;
            size_t set_index = access.page_id % num_ddr_sets;
            update_lru_on_access(access.page_id, set_index, true);
            break;
        }
        case MemoryTier::CXL_DRAM_CACHE: {
            latency = access.is_write ? CXL_DRAM_WRITE_LATENCY : CXL_DRAM_READ_LATENCY;
            periodic_stats.cxl_dram_cache_hit_count++;
            periodic_stats.cxl_cache_bytes_accessed += CACHE_LINE_SIZE; 
            hw_profiler.process_cxl_access(access); 
            size_t set_index = access.page_id % num_cxl_cache_sets;
            update_lru_on_access(access.page_id, set_index, false);
            break;
        }
        case MemoryTier::CXL_NAND: {
            latency = CXL_NAND_READ_LATENCY;
            load_page_from_nand(page_meta, access);
            hw_profiler.process_cxl_access(access);
            break;
        }
    }

    if (access.is_write) {
        MemoryTier current_tier = page_meta.placement_map[access.cache_line_offset];
        if (current_tier != MemoryTier::CXL_NAND) {
            page_meta.dirty_slice_map[access.cache_line_offset] = 1;
        }
    }

    periodic_stats.total_latency += latency;
    return latency;
}

void MemoryManager::load_page_from_nand(PageMetadata& page_meta, const MemoryAccess& access) {
    periodic_stats.nand_reads++; 

    uint64_t bytes_to_load = 0;
    std::vector<int> ddr_slice_indices;
    for (int i = 0; i < CACHE_LINES_PER_PAGE; ++i) {
        if (page_meta.placement_map[i] == MemoryTier::CXL_NAND) {
            bytes_to_load += CACHE_LINE_SIZE;
            ddr_slice_indices.push_back(i);
        }
    }
    if (bytes_to_load == 0) return; 

    size_t set_index = page_meta.page_id % num_cxl_cache_sets;

    // 使用组内字节容量判断
    while (cxl_set_used_bytes[set_index] + bytes_to_load > cxl_bytes_per_set) {

        uint64_t victim_page_id = find_victim_in_set_cflru(set_index, cxl_dram_cache_lru_sets);

        if (victim_page_id == page_meta.page_id) {
            if (cxl_dram_cache_used_bytes + bytes_to_load <= CXL_DRAM_CACHE_SIZE_BYTES) {
                // 因为简单哈希造成每个set_index的页面数量不一（有多有少），所以组关联策略让页面切片占不满内存，因此减少set_index的虚拟内存占用，cxl_dram_cache_used_bytes物理内存占用不变，负责记录真实总体内存占用
                if (cxl_set_used_bytes[set_index] >= bytes_to_load) { 
                    cxl_set_used_bytes[set_index] -= bytes_to_load;
                } else {
                    cxl_set_used_bytes[set_index] = 0;
                }
            }
            break;
        }
        if (victim_page_id == -1) {
            std::cerr << "FATAL ERROR: CXL Cache Set " << set_index << " full but no victim found." << std::endl;
            exit(1);
        }
        
        evict_page_from_cxl_cache(victim_page_id);
    }

    // bool is_in_cxl_cache = (cxl_dram_cache_map.find(page_meta.page_id) != cxl_dram_cache_map.end());
    // if (!is_in_cxl_cache) {
    //     // 使用组内字节容量判断
    //     while (cxl_set_used_bytes[set_index] + bytes_to_load > cxl_bytes_per_set) {
    //          uint64_t victim_page_id = find_victim_in_set_cflru(set_index, cxl_dram_cache_lru_sets);
    //          if (victim_page_id == -1) {
    //              std::cerr << "FATAL ERROR: CXL Cache Set " << set_index << " full but no victim found." << std::endl;
    //              exit(1);
    //          }
    //          evict_page_from_cxl_cache(victim_page_id);
    //     }
    // } else {
    //     // 页面已在Cache中，但数据量增加，仍需检查空间
    //     while (cxl_set_used_bytes[set_index] + bytes_to_load > cxl_bytes_per_set) {
    //          uint64_t victim_page_id = find_victim_in_set_cflru(set_index, cxl_dram_cache_lru_sets);
    //          if (victim_page_id == page_meta.page_id) break; // 防止驱逐自己
    //          if (victim_page_id == -1) break;
    //          evict_page_from_cxl_cache(victim_page_id);
    //     }
    // }

    // for (int i = 0; i < CACHE_LINES_PER_PAGE; ++i) {
    //     if (page_meta.placement_map[i] == MemoryTier::CXL_NAND) {
    //         page_meta.placement_map[i] = MemoryTier::CXL_DRAM_CACHE;
    //     }
    // }
    for (int i : ddr_slice_indices) {
        page_meta.placement_map[i] = MemoryTier::CXL_DRAM_CACHE;
    }
    cxl_dram_cache_used_bytes += bytes_to_load; 
    cxl_set_used_bytes[set_index] += bytes_to_load;

    update_lru_on_access(page_meta.page_id, set_index, false);
}

void MemoryManager::update_hotness_threshold_and_policy(uint64_t current_timestamp) {
    uint64_t cxl_bytes_accessed = periodic_stats.cxl_cache_bytes_accessed;  
    uint64_t ddr_bytes_accessed = periodic_stats.ddr_bytes_accessed;
    
    double bw_cxl = static_cast<double>(cxl_bytes_accessed);
    double bw_ddr = static_cast<double>(ddr_bytes_accessed);
    double bw_den_cxl = (cxl_dram_cache_used_bytes > 0) ? bw_cxl / cxl_dram_cache_used_bytes : 0.0;
    double bw_den_ddr = (host_ddr_used_bytes > 0) ? bw_ddr / host_ddr_used_bytes : 0.0;
    double bw_den_tot = bw_den_cxl + bw_den_ddr;
    double bw_den_ratio = (bw_den_tot > 0) ? bw_den_cxl / bw_den_tot : 0.0;

    double ping_pong_severity_P = (promoted_cache_lines_in_epoch > 0) ? static_cast<double>(ping_pong_cache_lines_in_epoch) / promoted_cache_lines_in_epoch : 0.0;

    double p_adjustment_factor = (1.0 / (1 + std::exp(1.0 / 2.0 - k1 * bw_den_ratio)) + 1.0 / 2.0) / (1.0 / (1 + std::exp(-k2 * ping_pong_severity_P)) + 1.0 / 2.0); 
    double activity_weight = 1.0 / (1 + std::exp(k0 * (1.0 - periodic_stats.lines_processed / ACTIVITY_THRESHOLD_LINES)));
    p_adjustment_factor = 1.0 + activity_weight * (p_adjustment_factor - 1.0); 
    current_p *= p_adjustment_factor;
    current_p = std::max(NEOMEM_P_MIN, std::min(NEOMEM_P_MAX, current_p));

    auto hot_pages_with_counts = hw_profiler.get_top_k_hot_pages();
    if (!hot_pages_with_counts.empty()) {
        size_t threshold_index = static_cast<size_t>(hot_pages_with_counts.size() * current_p);
        threshold_index = std::min(threshold_index, hot_pages_with_counts.size() - 1);
        current_hotness_threshold = hot_pages_with_counts[threshold_index].second;
    } else {
        current_hotness_threshold = -1; 
    }

    // --- 严格恢复原始打印格式 ---
    uint64_t processed_lines = periodic_stats.lines_processed;
    double read_rate = (processed_lines > 0) ? static_cast<double>(periodic_stats.read_reqs) / processed_lines * 100.0 : 0.0;
    double total_hit_rate = (processed_lines > 0) ? static_cast<double>(periodic_stats.ddr_hit_count + periodic_stats.cxl_dram_cache_hit_count) / processed_lines * 100.0 : 0.0;
    double ddr_hit_rate = (processed_lines > 0) ? static_cast<double>(periodic_stats.ddr_hit_count) / processed_lines * 100.0 : 0.0;
    double avg_latency = (processed_lines > 0) ? periodic_stats.total_latency / processed_lines : 0.0;
    double host_ddr_usage = (host_ddr_used_bytes / (1024.0 * 1024.0)); 
    double cxl_dram_cache_usage = (cxl_dram_cache_used_bytes / (1024.0 * 1024.0)); 

    double ddr_writes_ratio = (periodic_stats.nand_writes > 0)? static_cast<double>(periodic_stats.demotion_pages) / periodic_stats.nand_writes * 100.0: 0.0;
    
    periodic_stats.unique_pages_accessed = periodic_unique_pages.size();
    periodic_stats.unique_cache_lines_accessed = periodic_unique_cache_lines.size();
    uint64_t total_lines_in_accessed_pages = periodic_stats.unique_pages_accessed * CACHE_LINES_PER_PAGE;
    double accessed_lines_ratio = (total_lines_in_accessed_pages > 0) ? static_cast<double>(periodic_stats.unique_cache_lines_accessed) / total_lines_in_accessed_pages * 100.0 : 0.0;
    double missed_lines_ratio = (total_lines_in_accessed_pages > 0) ? static_cast<double>(periodic_stats.nand_reads) / total_lines_in_accessed_pages * 100.0 : 0.0;
    double promoted_lines_ratio = (total_lines_in_accessed_pages > 0) ? static_cast<double>(periodic_stats.cache_lines_promoted) / total_lines_in_accessed_pages * 100.0 : 0.0;

    if (!stats_header_printed) {
        std::cout << std::left
                  << std::setw(18) << "Timestamp(ns)"
                //   << std::setw(13) << "BW_Util(%)"
                  << std::setw(10) << "BDR_CXL"
                  << std::setw(10) << "PPS%"
                  << std::setw(20) << "Accesses(reads%)"
                  << std::setw(8) << "p%"
                  << std::setw(12) << "Threshold"
                //   << std::setw(12) << "DDRHit(%)"
                //   << std::setw(13) << "TotalHit(%)"
                  << std::setw(20) << "TotalHit%(DDRHit%)"
                  << std::setw(12) << "NANDReads"
                  << std::setw(18) << "NANDWrites(ddr%)" 
                  << std::setw(12) << "AvgLat(ns)"
                  << std::setw(10) << "HDU(MB)"
                  << std::setw(10) << "CDU(MB)"
                  << std::setw(14) << "Promote(KB)"
                  << std::setw(13) << "Demote(KB)"
                  << std::setw(10) << "UPA"   
                  << std::setw(20) << "UCLA"
                  << std::setw(16) << "MCL"
                  << std::setw(8) << "PCL" << std::endl;
        stats_header_printed = true;
    }

    std::ostringstream read_rate_ss, ddr_writes_ratio_ss, accessed_lines_ratio_ss, missed_lines_ratio_ss, promoted_lines_ratio_ss, total_hit_rate_ss, ddr_hit_rate_ss;
    
    read_rate_ss << std::fixed << std::setprecision(2) << read_rate;
    ddr_writes_ratio_ss << std::fixed << std::setprecision(2) << ddr_writes_ratio;
    accessed_lines_ratio_ss << std::fixed << std::setprecision(2) << accessed_lines_ratio;
    missed_lines_ratio_ss << std::fixed << std::setprecision(2) << missed_lines_ratio;
    promoted_lines_ratio_ss << std::fixed << std::setprecision(2) << promoted_lines_ratio;
    total_hit_rate_ss << std::fixed << std::setprecision(2) << total_hit_rate;
    ddr_hit_rate_ss << std::fixed << std::setprecision(2) << ddr_hit_rate;
    
    if (processed_lines > 0) {
        std::cout << std::left << std::fixed
                  << std::setw(18) << current_timestamp
                //   << std::setw(13) << std::setprecision(2) << bandwidth_utilization_B * 100
                  << std::setw(10) << std::setprecision(4) << bw_den_ratio
                  << std::setw(10) << ping_pong_severity_P * 100
                  << std::setw(20) << std::to_string(processed_lines) + "(" + read_rate_ss.str() + "%)"
                  << std::setw(8) << std::setprecision(4) << current_p * 100
                  << std::setw(12) << current_hotness_threshold
                //   << std::setw(12) << ddr_hit_rate
                //   << std::setw(13) << total_hit_rate
                //   << std::setw(25) << std::to_string(total_hit_rate) + "(" + std::to_string(ddr_hit_rate) + "%)"
                  << std::setw(20) << total_hit_rate_ss.str() + "%(" + ddr_hit_rate_ss.str() + "%)"
                  << std::setw(12) << periodic_stats.nand_reads
                  << std::setw(18) << std::to_string(periodic_stats.nand_writes) + "(" + ddr_writes_ratio_ss.str() + "%)"
                  << std::setw(12) << avg_latency
                  << std::setw(10) << host_ddr_usage
                  << std::setw(10) << cxl_dram_cache_usage
                  << std::setw(14) << periodic_stats.promotion_bytes / 1024.0
                  << std::setw(13) << periodic_stats.demotion_bytes / 1024.0
                  << std::setw(10) << periodic_stats.unique_pages_accessed   
                  << std::setw(20) << std::to_string(periodic_stats.unique_cache_lines_accessed) + "(" + accessed_lines_ratio_ss.str() + "%)"
                  << std::setw(16) << std::to_string(periodic_stats.nand_reads) + "(" + missed_lines_ratio_ss.str() + "%)"
                  << std::setw(8) << std::to_string(periodic_stats.cache_lines_promoted) + "(" + promoted_lines_ratio_ss.str() + "%)" << std::endl;
    }

    total_stats.lines_processed += periodic_stats.lines_processed;
    total_stats.read_reqs += periodic_stats.read_reqs;
    total_stats.write_reqs += periodic_stats.write_reqs;
    total_stats.ddr_hit_count += periodic_stats.ddr_hit_count;
    total_stats.cxl_dram_cache_hit_count += periodic_stats.cxl_dram_cache_hit_count;
    total_stats.total_latency += periodic_stats.total_latency;
    total_stats.nand_reads += periodic_stats.nand_reads;
    total_stats.nand_writes += periodic_stats.nand_writes;
    total_stats.promotion_bytes += periodic_stats.promotion_bytes;
    total_stats.demotion_bytes += periodic_stats.demotion_bytes;
    total_stats.demotion_pages += periodic_stats.demotion_pages;
    total_stats.unique_pages_accessed = total_unique_pages.size();
    total_stats.unique_cache_lines_accessed = total_unique_cache_lines.size();
    total_stats.cache_lines_promoted += periodic_stats.cache_lines_promoted;
    
    promoted_cache_lines_in_epoch = 0;
    ping_pong_cache_lines_in_epoch = 0;
    recently_demoted_cache_lines.clear();
    periodic_stats.reset_periodic();
    periodic_unique_pages.clear();
    periodic_unique_cache_lines.clear();
}

void MemoryManager::execute_migration(uint64_t current_timestamp) {
    if (current_hotness_threshold > 0) {
        auto hot_pages = hw_profiler.get_top_k_hot_pages();
        for (const auto& page_info : hot_pages) {
            if (page_info.second > current_hotness_threshold) {
                if (periodic_stats.cache_lines_promoted >= PROMOTION_BUDGET_CACHE_LINES) break;
                promote_slice(page_info.first, hw_profiler.get_sparsity_map(page_info.first));
            } else {
                break; 
            }
        }
    }
}

int MemoryManager::get_cache_line_set_index(int cache_line_offset) const {
    return cache_line_offset / CACHE_LINES_PER_SET;
}

std::pair<int, int> MemoryManager::get_cache_line_set_range(int set_index) const {
    int start = set_index * CACHE_LINES_PER_SET;
    int end = start + CACHE_LINES_PER_SET;
    return {start, end};
}

bool MemoryManager::is_cache_line_set_accessed(uint64_t page_id, int set_index, 
                                              const std::bitset<CACHE_LINES_PER_PAGE>& slice_to_promote) const {
    auto range = get_cache_line_set_range(set_index);
    for (int i = range.first; i < range.second; ++i) {
        if (slice_to_promote[i]) return true;
    }
    return false;
}

// void MemoryManager::promote_slice(uint64_t page_id, const std::bitset<CACHE_LINES_PER_PAGE>& slice_to_promote) {
//     if (page_table.find(page_id) == page_table.end()) return;
//     auto& page_meta = page_table.at(page_id);

//     std::bitset<CACHE_LINE_SETS_PER_PAGE> sets_to_promote;
//     for (int set_idx = 0; set_idx < CACHE_LINE_SETS_PER_PAGE; ++set_idx) {
//         if (is_cache_line_set_accessed(page_id, set_idx, slice_to_promote)) {
//             sets_to_promote[set_idx] = 1;
//         }
//     }

//     uint64_t bytes_to_promote = 0;
//     uint64_t bytes_to_promote_cxl_cache = 0;
//     uint64_t bytes_to_promote_nand = 0;
//     std::vector<int> ddr_slice_indices;
//     for (int set_idx = 0; set_idx < CACHE_LINE_SETS_PER_PAGE; ++set_idx) {
//         if (sets_to_promote[set_idx]) {
//             auto range = get_cache_line_set_range(set_idx);
//             for (int i = range.first; i < range.second; ++i) {
//                 if (page_meta.placement_map[i] == MemoryTier::CXL_DRAM_CACHE) {
//                     bytes_to_promote_cxl_cache += CACHE_LINE_SIZE;
//                     ddr_slice_indices.push_back(i);
//                 }
//                 if (page_meta.placement_map[i] == MemoryTier::CXL_NAND) {
//                     bytes_to_promote_nand += CACHE_LINE_SIZE;
//                     ddr_slice_indices.push_back(i);
//                 }
//             }
//         }
//     }
//     bytes_to_promote = bytes_to_promote_cxl_cache + bytes_to_promote_nand;
//     if (bytes_to_promote == 0) return;

//     size_t ddr_set_index = page_id % num_ddr_sets;
//     while (ddr_set_used_bytes[ddr_set_index] + bytes_to_promote > ddr_bytes_per_set) {
//         uint64_t victim_page_id = find_victim_in_set_cflru(ddr_set_index, ddr_lru_sets);
//         if (victim_page_id == -1) {
//             std::cerr << "FATAL ERROR: DDR Set " << ddr_set_index << " full but no victim found." << std::endl;
//             exit(1);
//         }
//         demote_page_from_ddr(victim_page_id);
//     }

//     for (int i : ddr_slice_indices) {
//         page_meta.placement_map[i] = MemoryTier::HOST_DDR;
        
//         hw_profiler.sparsity_maps[page_id][i] = 0; // 标记提升过的缓存行的稀疏位为0

//         uint64_t cache_line_id = page_id * CACHE_LINES_PER_PAGE + i; // 追踪乒乓效应
//         if (recently_demoted_cache_lines.count(cache_line_id)) {
//             ping_pong_cache_lines_in_epoch++;
//             recently_demoted_cache_lines.erase(cache_line_id);
//         }
//         promoted_cache_lines_in_epoch++;
//     }

//     if (bytes_to_promote_cxl_cache > 0) {
//         cxl_dram_cache_used_bytes -= bytes_to_promote_cxl_cache;
//         cxl_set_used_bytes[page_id % num_cxl_cache_sets] -= bytes_to_promote_cxl_cache;
//         periodic_stats.total_latency += (double)bytes_to_promote_cxl_cache / CACHE_LINE_SIZE * (CXL_DRAM_READ_LATENCY + HOST_DDR_WRITE_LATENCY);
        
//         bool has_slice_in_cxl = false;
//         for(int i = 0; i < CACHE_LINES_PER_PAGE; ++i) {
//             if (page_meta.placement_map[i] == MemoryTier::CXL_DRAM_CACHE) {
//                 has_slice_in_cxl = true;
//                 break;
//             }
//         }
//         if (!has_slice_in_cxl && cxl_dram_cache_map.count(page_id)) {
//             size_t cxl_set_index = page_id % num_cxl_cache_sets;
//             update_lru_on_eviction(page_id, cxl_set_index, false);
//         }
//     }
//     if (bytes_to_promote_nand > 0) {
//         periodic_stats.nand_reads++;
//         periodic_stats.total_latency += CXL_NAND_READ_LATENCY;
//     }

//     host_ddr_used_bytes += bytes_to_promote;
//     ddr_set_used_bytes[ddr_set_index] += bytes_to_promote;
    
//     periodic_stats.promotion_bytes += bytes_to_promote;
//     periodic_stats.cache_lines_promoted += bytes_to_promote / CACHE_LINE_SIZE;
    
//     update_lru_on_access(page_id, ddr_set_index, true);
// }
void MemoryManager::promote_slice(uint64_t page_id, const std::bitset<CACHE_LINES_PER_PAGE>& slice_to_promote) {
    if (page_table.find(page_id) == page_table.end()) return;
    auto& page_meta = page_table.at(page_id);

    std::bitset<CACHE_LINE_SETS_PER_PAGE> sets_to_promote;
    for (int set_idx = 0; set_idx < CACHE_LINE_SETS_PER_PAGE; ++set_idx) {
        if (is_cache_line_set_accessed(page_id, set_idx, slice_to_promote)) {
            sets_to_promote[set_idx] = 1;
        }
    }

    uint64_t bytes_to_promote = 0;
    std::vector<int> ddr_slice_indices;
    for (int set_idx = 0; set_idx < CACHE_LINE_SETS_PER_PAGE; ++set_idx) {
        if (sets_to_promote[set_idx]) {
            auto range = get_cache_line_set_range(set_idx);
            for (int i = range.first; i < range.second; ++i) {
                // if (page_meta.placement_map[i] != MemoryTier::HOST_DDR) {
                if (page_meta.placement_map[i] == MemoryTier::CXL_DRAM_CACHE) {
                    bytes_to_promote += CACHE_LINE_SIZE;
                    ddr_slice_indices.push_back(i);
                }
            }
        }
    }
    if (bytes_to_promote == 0) return;

    size_t ddr_set_index = page_id % num_ddr_sets;
    while (ddr_set_used_bytes[ddr_set_index] + bytes_to_promote > ddr_bytes_per_set) {
        uint64_t victim_page_id = find_victim_in_set_cflru(ddr_set_index, ddr_lru_sets);
        
        if (victim_page_id == page_id) {
            if (host_ddr_used_bytes + bytes_to_promote <= HOST_DDR_SIZE_BYTES) {
                if (ddr_set_used_bytes[ddr_set_index] >= bytes_to_promote) {
                    ddr_set_used_bytes[ddr_set_index] -= bytes_to_promote;
                } else {
                    ddr_set_used_bytes[ddr_set_index] = 0;
                }
            }
            break;
        }
        if (victim_page_id == -1) {
            std::cerr << "FATAL ERROR: DDR Set " << ddr_set_index << " full but no victim found." << std::endl;
            exit(1);
        }

        demote_page_from_ddr(victim_page_id, page_id);
    }
    
    // uint64_t bytes_promoted_real = 0;
    // for (int set_idx = 0; set_idx < CACHE_LINE_SETS_PER_PAGE; ++set_idx) {
    //     if (sets_to_promote[set_idx]) {
    //         auto range = get_cache_line_set_range(set_idx);
    //         for (int i = range.first; i < range.second; ++i) {
    //             if (page_meta.placement_map[i] == MemoryTier::CXL_DRAM_CACHE) {
    //                 page_meta.placement_map[i] = MemoryTier::HOST_DDR;
    //                 bytes_promoted_real += CACHE_LINE_SIZE;
    //                 cxl_dram_cache_used_bytes -= CACHE_LINE_SIZE;
    //                 cxl_set_used_bytes[page_id % num_cxl_cache_sets] -= CACHE_LINE_SIZE;

    //                 hw_profiler.sparsity_maps[page_id][i] = 0; 

    //                 uint64_t cache_line_id = page_id * CACHE_LINES_PER_PAGE + i;
    //                 if (recently_demoted_cache_lines.count(cache_line_id)) {
    //                     ping_pong_cache_lines_in_epoch++;
    //                     recently_demoted_cache_lines.erase(cache_line_id);
    //                 }
    //                 promoted_cache_lines_in_epoch++;
    //             }
    //         }
    //     }
    // }
    // if (bytes_to_promote != bytes_promoted_real) {
    //     // std::cerr << "MISMATCH in promote_slice! Page " << page_id << " Calc: " << bytes_to_promote << " Real: " << bytes_promoted_real << std::endl;
    //     // Fix the leak by using real bytes
    //     bytes_to_promote = bytes_promoted_real;
    // }

    // Re-calculate bytes to remove from CXL cache because the page might have been evicted 
    // from CXL during the demote_page_from_ddr calls above.
    uint64_t bytes_removed_from_cxl = 0;
    for (int i : ddr_slice_indices) {
        // Only count bytes if they are currently in CXL_DRAM_CACHE
        // If they were evicted to NAND, they are no longer in CXL cache.
        if (page_meta.placement_map[i] == MemoryTier::CXL_DRAM_CACHE) {
             bytes_removed_from_cxl += CACHE_LINE_SIZE;
        }
        
        page_meta.placement_map[i] = MemoryTier::HOST_DDR;
        
        hw_profiler.sparsity_maps[page_id][i] = 0; // 标记提升过的缓存行的稀疏位为0

        uint64_t cache_line_id = page_id * CACHE_LINES_PER_PAGE + i; // 追踪乒乓效应
        if (recently_demoted_cache_lines.count(cache_line_id)) {
            ping_pong_cache_lines_in_epoch++;
            recently_demoted_cache_lines.erase(cache_line_id);
        }
        promoted_cache_lines_in_epoch++;
    }

    if (bytes_removed_from_cxl > 0) {
        cxl_dram_cache_used_bytes -= bytes_removed_from_cxl;
        if (cxl_set_used_bytes[page_id % num_cxl_cache_sets] >= bytes_removed_from_cxl) {
            cxl_set_used_bytes[page_id % num_cxl_cache_sets] -= bytes_removed_from_cxl;
        } else {
            cxl_set_used_bytes[page_id % num_cxl_cache_sets] = 0;
        }
    }
    host_ddr_used_bytes += bytes_to_promote;
    ddr_set_used_bytes[ddr_set_index] += bytes_to_promote;
    
    periodic_stats.total_latency += (double)bytes_to_promote / CACHE_LINE_SIZE * (CXL_DRAM_READ_LATENCY + HOST_DDR_WRITE_LATENCY);
    periodic_stats.promotion_bytes += bytes_to_promote;
    periodic_stats.cache_lines_promoted += bytes_to_promote / CACHE_LINE_SIZE;
    
    update_lru_on_access(page_id, ddr_set_index, true);

    bool has_slice_in_cxl = false;
    for(int i = 0; i < CACHE_LINES_PER_PAGE; ++i) {
        if (page_meta.placement_map[i] == MemoryTier::CXL_DRAM_CACHE) {
            has_slice_in_cxl = true;
            break;
        }
    }
    if (!has_slice_in_cxl && cxl_dram_cache_map.count(page_id)) {
        size_t cxl_set_index = page_id % num_cxl_cache_sets;
        update_lru_on_eviction(page_id, cxl_set_index, false);
    }
}

void MemoryManager::add_to_lru_back(uint64_t page_id, size_t set_index, bool is_ddr) {
    auto& lru_sets = is_ddr ? ddr_lru_sets : cxl_dram_cache_lru_sets;
    auto& page_map = is_ddr ? ddr_map : cxl_dram_cache_map;
    
    if (page_map.count(page_id)) {
        lru_sets[set_index].erase(page_map[page_id]);
    }
    lru_sets[set_index].push_back(page_id);
    page_map[page_id] = std::prev(lru_sets[set_index].end());
}

void MemoryManager::demote_page_from_ddr(uint64_t page_id, uint64_t protected_page_id) {
    size_t set_index = page_id % num_ddr_sets;
    if (ddr_map.find(page_id) == ddr_map.end()) return;

    auto& page_meta = page_table.at(page_id);
    bool partner_in_cxl_cache = (cxl_dram_cache_map.find(page_id) != cxl_dram_cache_map.end());
    bool is_dirty_in_ddr = page_meta.has_ddr_dirty_slices();

    uint64_t bytes_to_demote = 0;
    std::vector<int> ddr_slice_indices;
    for (int i = 0; i < CACHE_LINES_PER_PAGE; ++i) {
        if (page_meta.placement_map[i] == MemoryTier::HOST_DDR) {
            bytes_to_demote += CACHE_LINE_SIZE;
            ddr_slice_indices.push_back(i);
            uint64_t cache_line_id = page_id * CACHE_LINES_PER_PAGE + i;
            recently_demoted_cache_lines.insert(cache_line_id);
        }
    }

    if (bytes_to_demote == 0) { 
        update_lru_on_eviction(page_id, set_index, true);
        return;
    }

    auto check_and_make_space_in_cxl = [&](uint64_t pid, uint64_t bytes) {
        size_t cxl_idx = pid % num_cxl_cache_sets;
        while (cxl_set_used_bytes[cxl_idx] + bytes > cxl_bytes_per_set) {
            uint64_t vic = find_victim_in_set_cflru(cxl_idx, cxl_dram_cache_lru_sets, protected_page_id);
            // if (vic == pid) break;
            if (vic == page_id) {
                if (cxl_dram_cache_used_bytes + bytes <= CXL_DRAM_CACHE_SIZE_BYTES) {
                    if (cxl_set_used_bytes[cxl_idx] >= bytes) {
                        cxl_set_used_bytes[cxl_idx] -= bytes;
                    } else {
                        cxl_set_used_bytes[cxl_idx] = 0;
                    }
                }
                break;
            }
            if (vic == -1) { std::cerr << "FATAL CXL Full" << std::endl; exit(1); }
            
            evict_page_from_cxl_cache(vic);
        }
    };

    if (partner_in_cxl_cache) {
        if (is_dirty_in_ddr) {
            check_and_make_space_in_cxl(page_id, bytes_to_demote);
            for (int i : ddr_slice_indices) {
                page_meta.placement_map[i] = MemoryTier::CXL_DRAM_CACHE;
            }
            cxl_dram_cache_used_bytes += bytes_to_demote;
            cxl_set_used_bytes[page_id % num_cxl_cache_sets] += bytes_to_demote;
            periodic_stats.total_latency += (double)bytes_to_demote / CACHE_LINE_SIZE * (HOST_DDR_READ_LATENCY + CXL_DRAM_WRITE_LATENCY);
            
            // Fix: If the page was evicted from CXL during check_and_make_space_in_cxl,
            // we must add it back to the LRU.
            if (cxl_dram_cache_map.find(page_id) == cxl_dram_cache_map.end()) { // partner_in_cxl_cache表明page_id部分页面在cxl cache，弹药确保没被驱逐
                add_to_lru_back(page_id, page_id % num_cxl_cache_sets, false);
            }
        } else {
            for (int i : ddr_slice_indices) {
                page_meta.placement_map[i] = MemoryTier::CXL_NAND;
            }
        }    
    } else {
        bool is_full_page_in_ddr = (bytes_to_demote == PAGE_SIZE_BYTES);

        if (is_full_page_in_ddr && is_dirty_in_ddr) {
            check_and_make_space_in_cxl(page_id, bytes_to_demote);
            for (int i : ddr_slice_indices) {
                page_meta.placement_map[i] = MemoryTier::CXL_DRAM_CACHE;
            }
            cxl_dram_cache_used_bytes += bytes_to_demote;
            cxl_set_used_bytes[page_id % num_cxl_cache_sets] += bytes_to_demote;
            periodic_stats.total_latency += (double)bytes_to_demote / CACHE_LINE_SIZE * (HOST_DDR_READ_LATENCY + CXL_DRAM_WRITE_LATENCY);
            add_to_lru_back(page_id, page_id % num_cxl_cache_sets, false);
        } else { 
            if (!is_dirty_in_ddr) {
                for (int i : ddr_slice_indices) {
                    page_meta.placement_map[i] = MemoryTier::CXL_NAND;
                }
            } else {
                check_and_make_space_in_cxl(page_id, bytes_to_demote);
                for (int i : ddr_slice_indices) {
                    page_meta.placement_map[i] = MemoryTier::CXL_DRAM_CACHE;
                }
                cxl_dram_cache_used_bytes += bytes_to_demote;
                cxl_set_used_bytes[page_id % num_cxl_cache_sets] += bytes_to_demote;
                periodic_stats.total_latency += (double)bytes_to_demote / CACHE_LINE_SIZE * (HOST_DDR_READ_LATENCY + CXL_DRAM_WRITE_LATENCY);
                add_to_lru_back(page_id, page_id % num_cxl_cache_sets, false);
            }
        }
    }
    
    host_ddr_used_bytes -= bytes_to_demote;
    ddr_set_used_bytes[set_index] -= bytes_to_demote;

    periodic_stats.demotion_bytes += bytes_to_demote;
    update_lru_on_eviction(page_id, set_index, true);
}

void MemoryManager::update_dirty_page_stats() {
    periodic_stats.ddr_dirty_pages = 0;
    periodic_stats.cxl_dirty_pages = 0;
    periodic_stats.total_dirty_pages = 0;
    
    std::unordered_set<uint64_t> dirty_pages;
    for (const auto& entry : ddr_map) {
        uint64_t page_id = entry.first;
        if (page_table.count(page_id) && page_table.at(page_id).has_ddr_dirty_slices()) {
            periodic_stats.ddr_dirty_pages++;
            dirty_pages.insert(page_id);
        }
    }
    for (const auto& entry : cxl_dram_cache_map) {
        uint64_t page_id = entry.first;
        if (page_table.count(page_id) && page_table.at(page_id).has_cxl_cache_dirty_slices()) {
            periodic_stats.cxl_dirty_pages++;
            dirty_pages.insert(page_id);
        }
    }
    periodic_stats.total_dirty_pages = dirty_pages.size();
}

void MemoryManager::evict_page_from_cxl_cache(uint64_t page_id) {
    size_t set_index = page_id % num_cxl_cache_sets;
    if (cxl_dram_cache_map.find(page_id) == cxl_dram_cache_map.end()) return;

    auto& page_meta = page_table.at(page_id);
    DirtyLocation dirty_loc = page_meta.get_dirty_location();

    uint64_t freed_bytes_from_cxl = 0;
    for (int i = 0; i < CACHE_LINES_PER_PAGE; ++i) {
        if (page_meta.placement_map[i] == MemoryTier::CXL_DRAM_CACHE) {
            page_meta.placement_map[i] = MemoryTier::CXL_NAND;
            freed_bytes_from_cxl += CACHE_LINE_SIZE;
        }
    }

    if (freed_bytes_from_cxl > 0) {
        if (dirty_loc == DirtyLocation::CXL_ONLY || dirty_loc == DirtyLocation::DDR_AND_CXL) {
            periodic_stats.nand_writes++;
            periodic_stats.total_latency += CXL_NAND_WRITE_LATENCY;
            page_meta.dirty_slice_map.reset(); 
        } 
        cxl_dram_cache_used_bytes -= freed_bytes_from_cxl;
        if (cxl_set_used_bytes[set_index] >= freed_bytes_from_cxl) {
            cxl_set_used_bytes[set_index] -= freed_bytes_from_cxl;
        } else {
            cxl_set_used_bytes[set_index] = 0;
        }
    } 
    update_lru_on_eviction(page_id, set_index, false);
}

void MemoryManager::update_lru_on_access(uint64_t page_id, size_t set_index, bool is_ddr) {
    auto& lru_sets = is_ddr ? ddr_lru_sets : cxl_dram_cache_lru_sets;
    auto& page_map = is_ddr ? ddr_map : cxl_dram_cache_map;
    
    if (page_map.count(page_id)) {
        lru_sets[set_index].erase(page_map[page_id]);
    }
    lru_sets[set_index].push_front(page_id);
    page_map[page_id] = lru_sets[set_index].begin();
}

void MemoryManager::update_lru_on_eviction(uint64_t page_id, size_t set_index, bool is_ddr) {
    auto& lru_sets = is_ddr ? ddr_lru_sets : cxl_dram_cache_lru_sets;
    auto& page_map = is_ddr ? ddr_map : cxl_dram_cache_map;

    if (page_map.count(page_id)) {
        lru_sets[set_index].erase(page_map[page_id]);
        page_map.erase(page_id);
    }
}

uint64_t MemoryManager::find_victim_in_set_cflru(size_t set_index, const std::vector<std::list<uint64_t>>& lru_sets, uint64_t protected_page_id) {
    const auto& target_lru = lru_sets[set_index];
    if(target_lru.empty()) return -1;

    bool is_ddr = (&lru_sets == &ddr_lru_sets);
    
    auto it = target_lru.rbegin();
    int scan_limit = std::min((int)target_lru.size(), CFLRU_CLEAN_EVICTION_RANGE);
    
    for (int i = 0; i < scan_limit; ++i, ++it) {
        uint64_t pid = *it;
        if (page_table.find(pid) != page_table.end()) {
             const auto& pm = page_table.at(pid);
             bool dirty_in_tier = is_ddr ? pm.has_ddr_dirty_slices() : pm.has_cxl_cache_dirty_slices();
             if (!dirty_in_tier && pid != protected_page_id) return pid;
        }
    }
    
    // Fallback: if all clean pages are protected (unlikely) or no clean pages found, pick from tail
    // But must ensure we don't pick the protected page
    // if (target_lru.back() == protected_page_id) {
    //     // Try to find a non-protected victim from the back
    //     for (auto it = target_lru.rbegin(); it != target_lru.rend(); ++it) {
    //         if (*it != protected_page_id) return *it;
    //     }
    //     return -1; // Should not happen if set size > 1
    // }
    // if (target_lru.back() == protected_page_id) {
    //     std::cerr << "Debug: Protected page is the last page in the set. This should not happen.\n";
    // }
    
    return target_lru.back();
}

void MemoryManager::print_final_stats() {
    update_dirty_page_stats();
    std::cout << "\n\n>>> Simulation Finished. Final Report <<<";
    
    uint64_t processed_lines = total_stats.lines_processed;
    if (processed_lines == 0) {
        std::cout << "\nNo memory accesses were processed." << std::endl;
        return;
    }

    double total_hit_rate = static_cast<double>(total_stats.ddr_hit_count + total_stats.cxl_dram_cache_hit_count) / processed_lines * 100.0;
    double ddr_hit_rate = static_cast<double>(total_stats.ddr_hit_count) / processed_lines * 100.0;
    double avg_latency = total_stats.total_latency / processed_lines;
    double cxl_cache_hit_rate = static_cast<double>(total_stats.cxl_dram_cache_hit_count) / processed_lines * 100.0;
    double ddr_writes_ratio = (total_stats.nand_writes > 0)? static_cast<double>(total_stats.demotion_pages) / total_stats.nand_writes * 100.0: 0.0;

    uint64_t total_lines_in_accessed_pages = total_stats.unique_pages_accessed * CACHE_LINES_PER_PAGE;
    total_stats.unique_pages_accessed = total_unique_pages.size();
    total_stats.unique_cache_lines_accessed = total_unique_cache_lines.size();
    double accessed_lines_ratio = (total_lines_in_accessed_pages > 0) ? static_cast<double>(total_stats.unique_cache_lines_accessed) / total_lines_in_accessed_pages * 100.0 : 0.0;
    double missed_lines_ratio = (total_lines_in_accessed_pages > 0) ? static_cast<double>(total_stats.nand_reads) / total_lines_in_accessed_pages * 100.0 : 0.0;
    double promoted_lines_ratio = (total_lines_in_accessed_pages > 0) ? static_cast<double>(total_stats.cache_lines_promoted) / total_lines_in_accessed_pages * 100.0 : 0.0;


    std::cout << "\n[Overall Performance]\n";
    std::cout << "  - Processed Accesses: " << processed_lines
              << " (Reads: " << total_stats.read_reqs << ", Writes: " << total_stats.write_reqs << ")\n";
    std::cout << "  - Hit Rate -> Total: " << std::fixed << std::setprecision(2) << total_hit_rate << "% (DDR: " << ddr_hit_rate << "%, CXL Cache: " << cxl_cache_hit_rate << "%)\n";
    std::cout << "  - Average Access Latency: " << avg_latency << " ns\n";
    std::cout << "[CXL-SSD Internals]\n";
    std::cout << "  - NAND Reads (Cache Line Miss): " << total_stats.nand_reads << "\n";
    std::cout << "  - NAND Writes (Page Eviction/Demotion): " << total_stats.nand_writes << " pages" << ", DDR Demotion Writes: " << total_stats.demotion_pages << "(" << ddr_writes_ratio<< "%)\n";
    std::cout << "[Dirty Pages Debug Info]\n";
    std::cout << "  - DDR Dirty Pages: " << periodic_stats.ddr_dirty_pages << "\n";
    std::cout << "  - CXL Cache Dirty Pages: " << periodic_stats.cxl_dirty_pages << "\n";
    std::cout << "  - Total Dirty Pages: " << periodic_stats.total_dirty_pages << "\n";
    std::cout << "[Host <-> CXL-SSD Interaction]\n";
    std::cout << "  - Host DRAM Usage: " << host_ddr_used_bytes / (1024.0*1024.0) << " MB ("
              << (HOST_DDR_SIZE_BYTES > 0 ? host_ddr_used_bytes * 100.0 / HOST_DDR_SIZE_BYTES : 0.0) << "%)\n";
    std::cout << "  - CXL DRAM Cache Usage: " << cxl_dram_cache_used_bytes / (1024.0*1024.0) << " MB ("
              << (CXL_DRAM_CACHE_SIZE_BYTES > 0 ? cxl_dram_cache_used_bytes * 100.0 / CXL_DRAM_CACHE_SIZE_BYTES : 0.0) << "%)\n";
    std::cout << "  - Slice Promotion Volume: " << total_stats.promotion_bytes / 1024.0 << " KB\n";
    std::cout << "  - Slice Demotion Volume: " << total_stats.demotion_bytes / 1024.0 << " KB\n";
    std::cout << "[Sparsity & Migration Analysis]\n";
    std::cout << "  - Unique Pages Accessed: " << total_stats.unique_pages_accessed << "\n";
    std::cout << "  - Unique Cache Lines Accessed: " << total_stats.unique_cache_lines_accessed << " (" << accessed_lines_ratio << "% of accessed pages' total lines)\n";
    std::cout << "  - Missed Cache Lines (NAND Reads): " << total_stats.nand_reads << " (" << missed_lines_ratio << "% of accessed pages' total lines)\n";
    std::cout << "  - Promoted Cache Lines: " << total_stats.cache_lines_promoted << " (" << promoted_lines_ratio << "% of accessed pages' total lines)\n";
    std::cout << "------------------------------------------\n" << std::endl;
}