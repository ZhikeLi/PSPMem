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
#include <fstream>
#include <cstdlib>

constexpr bool DEBUG_LOG_ENABLED = false;

namespace {
std::string json_escape(const std::string& value) {
    std::ostringstream escaped;
    for (char c : value) {
        switch (c) {
            case '"': escaped << "\\\""; break;
            case '\\': escaped << "\\\\"; break;
            case '\n': escaped << "\\n"; break;
            case '\r': escaped << "\\r"; break;
            case '\t': escaped << "\\t"; break;
            default: escaped << c; break;
        }
    }
    return escaped.str();
}

void write_u64_map_json(std::ostream& out, const std::map<uint64_t, uint64_t>& values) {
    out << "{";
    bool first = true;
    for (const auto& entry : values) {
        if (!first) out << ",";
        out << "\"" << entry.first << "\":" << entry.second;
        first = false;
    }
    out << "}";
}
}

MemoryManager::MemoryManager(HardwareProfiler& profiler)
    : hw_profiler(profiler), host_ddr_used_bytes(0), cxl_dram_cache_used_bytes(0),
      ddr_victim_used_bytes(0),
      cxl_victim_used_bytes(0),
      stats_header_printed(false),
      total_unique_cache_lines_count(0),
      current_p(P_INIT),
      current_hotness_threshold(0),
      promoted_cache_lines_in_epoch(0),
      ping_pong_cache_lines_in_epoch(0),
      threshold_update_counter(0),
      srt_peak_entries(0),
      srt_sample_entries_sum(0),
      promotion_events(0),
      ping_pong_repromotion_bytes(0),
      demotion_full_page_writebacks(0),
      waf_host_logical_dirty_bytes(0)
{
    task3_profile_stats.enabled = CONFIG.task3_profile_enabled;

    // 初始化组关联结构 - DDR
    uint64_t ddr_pages = CONFIG.host_ddr_size_bytes / PAGE_SIZE_BYTES;
    num_ddr_sets = ddr_pages / CONFIG.cflru_associativity;
    if (num_ddr_sets == 0) num_ddr_sets = 1; 
    ddr_lru_sets.resize(num_ddr_sets);
    ddr_set_used_bytes.resize(num_ddr_sets, 0);
    // 计算每组的字节容量限制
    ddr_bytes_per_set = CONFIG.host_ddr_size_bytes / num_ddr_sets;

    // 初始化组关联结构 - CXL Cache
    uint64_t cxl_cache_pages = CONFIG.cxl_dram_cache_size_bytes / PAGE_SIZE_BYTES;
    num_cxl_cache_sets = cxl_cache_pages / CONFIG.cflru_associativity;
    if (num_cxl_cache_sets == 0) num_cxl_cache_sets = 1; 
    cxl_dram_cache_lru_sets.resize(num_cxl_cache_sets);
    cxl_set_used_bytes.resize(num_cxl_cache_sets, 0);
    cxl_bytes_per_set = CONFIG.cxl_dram_cache_size_bytes / num_cxl_cache_sets;
}

// 优化的哈希函数：解决连续页面导致的组冲突问题
size_t MemoryManager::calculate_set_index(uint64_t page_id, size_t num_sets) const {
    // 简单的 XOR 哈希：将高位折叠到低位，打散连续的 page_id
    uint64_t hash = page_id;
    hash ^= (page_id >> 11); // 混合高位
    hash ^= (page_id >> 22); // 再次混合
    return hash % num_sets;
}

uint64_t MemoryManager::current_srt_entries() const {
    return (host_ddr_used_bytes + ddr_victim_used_bytes) / CACHE_LINE_SIZE;
}

uint64_t MemoryManager::total_unique_pages_accessed() const {
    return CONFIG.unique_stats_enabled ? page_table.size() : 0;
}

uint64_t MemoryManager::total_unique_cache_lines_accessed() const {
    return CONFIG.unique_stats_enabled ? total_unique_cache_lines_count : 0;
}

void MemoryManager::update_total_unique_stats() {
    total_stats.unique_pages_accessed = total_unique_pages_accessed();
    total_stats.unique_cache_lines_accessed = total_unique_cache_lines_accessed();
}

void MemoryManager::update_srt_peak() {
    srt_peak_entries = std::max(srt_peak_entries, current_srt_entries());
}

void MemoryManager::record_srt_sample(uint64_t current_timestamp) {
    uint64_t entries = current_srt_entries();
    update_srt_peak();
    srt_sample_entries_sum += entries;
    srt_series.push_back({current_timestamp, entries, entries * 8});
}

void MemoryManager::record_access_latency(double latency) {
    uint64_t bucket = static_cast<uint64_t>(std::llround(latency));
    latency_histogram_ns[bucket]++;
}

uint64_t MemoryManager::latency_percentile(double percentile) const {
    if (latency_histogram_ns.empty() || total_stats.lines_processed == 0) return 0;
    uint64_t target_rank = static_cast<uint64_t>(std::ceil(percentile * total_stats.lines_processed));
    if (target_rank == 0) target_rank = 1;

    uint64_t cumulative = 0;
    for (const auto& entry : latency_histogram_ns) {
        cumulative += entry.second;
        if (cumulative >= target_rank) return entry.first;
    }
    return latency_histogram_ns.rbegin()->first;
}

void MemoryManager::record_threshold_sample(uint64_t timestamp, double bdr_cxl, double pps_percent, double p_percent,
                                            uint32_t theta, uint64_t promotion_bytes,
                                            double migration_rate_bytes_per_sec, bool migration_rate_over_quota) {
    threshold_series.push_back({
        timestamp,
        bdr_cxl,
        pps_percent,
        p_percent,
        theta,
        periodic_stats.lines_processed,
        promotion_bytes,
        migration_rate_bytes_per_sec,
        migration_rate_over_quota
    });
}

void MemoryManager::record_promotion_event(uint64_t page_id, uint64_t promoted_slices) {
    if (promoted_slices == 0) return;
    promotion_events++;
    promotion_slice_histogram[promoted_slices]++;
    promotion_events_by_page[page_id]++;
}

uint64_t MemoryManager::dirty_bytes_in_slices(const PageMetadata& page_meta, const std::vector<int>& slices) const {
    uint64_t dirty_bytes = 0;
    for (int slice_index : slices) {
        if (page_meta.dirty_slice_map[slice_index]) {
            dirty_bytes += CACHE_LINE_SIZE;
        }
    }
    return dirty_bytes;
}

uint64_t MemoryManager::device_program_bytes(uint64_t page_id, uint64_t logical_dirty_bytes, uint64_t internal_page_bytes) const {
    if (logical_dirty_bytes == 0) return 0;
    uint64_t page_base = page_id * PAGE_SIZE_BYTES;
    bool aligned_full_internal_page = (logical_dirty_bytes == internal_page_bytes) && (page_base % internal_page_bytes == 0);
    if (aligned_full_internal_page) return logical_dirty_bytes;
    if (logical_dirty_bytes == PAGE_SIZE_BYTES && internal_page_bytes == PAGE_SIZE_BYTES) return PAGE_SIZE_BYTES;
    return internal_page_bytes;
}

void MemoryManager::record_nand_writeback(uint64_t page_id, uint64_t logical_dirty_bytes) {
    if (logical_dirty_bytes == 0) return;
    waf_host_logical_dirty_bytes += logical_dirty_bytes;
    for (uint64_t internal_page_bytes : {4096ULL, 16384ULL, 65536ULL}) {
        waf_device_program_bytes_by_internal_page[internal_page_bytes] +=
            device_program_bytes(page_id, logical_dirty_bytes, internal_page_bytes);
    }
    if (logical_dirty_bytes >= PAGE_SIZE_BYTES) {
        demotion_full_page_writebacks++;
    }
}

bool MemoryManager::task3_is_scan_address(uint64_t address) const {
    if (!CONFIG.task3_profile_enabled) return false;
    return CONFIG.task3_scan_end_address > CONFIG.task3_scan_start_address &&
           address >= CONFIG.task3_scan_start_address &&
           address < CONFIG.task3_scan_end_address;
}

bool MemoryManager::task3_is_zipf_address(uint64_t address) const {
    if (!CONFIG.task3_profile_enabled) return false;
    return CONFIG.task3_zipf_end_address > CONFIG.task3_zipf_start_address &&
           address >= CONFIG.task3_zipf_start_address &&
           address < CONFIG.task3_zipf_end_address;
}

bool MemoryManager::task3_is_scan_page(uint64_t page_id) const {
    if (!CONFIG.task3_profile_enabled) return false;
    uint64_t page_start = page_id * PAGE_SIZE_BYTES;
    uint64_t page_end = page_start + PAGE_SIZE_BYTES;
    return CONFIG.task3_scan_end_address > CONFIG.task3_scan_start_address &&
           page_end > CONFIG.task3_scan_start_address &&
           page_start < CONFIG.task3_scan_end_address;
}

void MemoryManager::record_task3_access(const MemoryAccess& access, double latency, bool ddr_hit, bool cxl_hit, bool nand_miss) {
    if (!CONFIG.task3_profile_enabled) return;

    Task3ClassStats* stats = nullptr;
    if (access.source_id == CONFIG.task3_scan_source_id || task3_is_scan_address(access.address)) {
        stats = &task3_profile_stats.scan;
    } else if (access.source_id == CONFIG.task3_zipf_source_id || task3_is_zipf_address(access.address)) {
        stats = &task3_profile_stats.zipf;
    }
    if (stats == nullptr) return;

    stats->accesses++;
    stats->total_latency_ns += latency;
    if (ddr_hit) stats->ddr_hits++;
    if (cxl_hit) stats->cxl_hits++;
    if (nand_miss) stats->nand_misses++;
}

void MemoryManager::record_task3_scan_promotion(uint64_t page_id, const std::vector<int>& slice_indices) {
    if (!task3_is_scan_page(page_id)) return;
    auto& live_slices = task3_live_scan_promoted_slices[page_id];
    for (int slice_index : slice_indices) {
        if (!live_slices[slice_index]) {
            live_slices[slice_index] = 1;
        }
        task3_profile_stats.scan_promotion_bytes += CACHE_LINE_SIZE;
    }
}

void MemoryManager::record_task3_scan_clean_discard(uint64_t page_id, const std::vector<int>& slice_indices) {
    if (!CONFIG.task3_profile_enabled) return;
    auto it = task3_live_scan_promoted_slices.find(page_id);
    if (it == task3_live_scan_promoted_slices.end()) return;

    for (int slice_index : slice_indices) {
        if (it->second[slice_index]) {
            task3_profile_stats.scan_promoted_clean_discard_bytes += CACHE_LINE_SIZE;
            it->second[slice_index] = 0;
        }
    }
    if (it->second.none()) {
        task3_live_scan_promoted_slices.erase(it);
    }
}

void MemoryManager::record_task3_scan_nand_writeback(uint64_t page_id, const std::vector<int>& slice_indices) {
    if (!CONFIG.task3_profile_enabled) return;
    auto it = task3_live_scan_promoted_slices.find(page_id);
    if (it == task3_live_scan_promoted_slices.end()) return;

    uint64_t bytes = 0;
    for (int slice_index : slice_indices) {
        if (it->second[slice_index]) {
            bytes += CACHE_LINE_SIZE;
            it->second[slice_index] = 0;
        }
    }
    if (bytes > 0) {
        task3_profile_stats.scan_promoted_nand_writebacks++;
        task3_profile_stats.scan_promoted_nand_writeback_bytes += bytes;
    }
    if (it->second.none()) {
        task3_live_scan_promoted_slices.erase(it);
    }
}

void MemoryManager::handle_access(const MemoryAccess& access) {
    periodic_stats.lines_processed++;
    access.is_write ? periodic_stats.write_reqs++ : periodic_stats.read_reqs++;

    uint64_t cache_line_addr = access.address / CACHE_LINE_SIZE;
    if (CONFIG.unique_stats_enabled) {
        periodic_unique_pages.insert(access.page_id);
        periodic_unique_cache_lines.insert(cache_line_addr);
    }

    if (page_table.find(access.page_id) == page_table.end()) {
        page_table.emplace(access.page_id, PageMetadata(access.page_id, access.timestamp));
    }
    auto& page_meta = page_table.at(access.page_id);
    page_meta.last_access_timestamp = access.timestamp;
    if (CONFIG.unique_stats_enabled) {
        uint64_t accessed_line_bit = 1ULL << access.cache_line_offset;
        if ((page_meta.accessed_lines_bitmap & accessed_line_bit) == 0) {
            page_meta.accessed_lines_bitmap |= accessed_line_bit;
            total_unique_cache_lines_count++;
        }
    }

    double latency = 0.0;
    MemoryTier tier = page_meta.placement_map[access.cache_line_offset];
    bool ddr_hit = false;
    bool cxl_hit = false;
    bool nand_miss = false;

    switch (tier) {
        case MemoryTier::HOST_DDR: {
            latency = access.is_write ? CONFIG.host_ddr_write_latency_ns : CONFIG.host_ddr_read_latency_ns;
            latency += CONFIG.srt_lookup_latency_ns;
            periodic_stats.ddr_hit_count++;
            ddr_hit = true;
            periodic_stats.ddr_bytes_accessed += CACHE_LINE_SIZE;
            // size_t set_index = access.page_id % num_ddr_sets;
            size_t set_index = calculate_set_index(access.page_id, num_ddr_sets);
            update_lru_on_access(access.page_id, set_index, true);
            break;
        }
        case MemoryTier::HOST_DDR_VICTIM: {
            // Resurrect to Set
            resurrect_from_victim(access.page_id, access.cache_line_offset, true);
            // Treat as DDR hit after resurrection (or maybe slightly higher latency? User didn't specify, assume DDR latency)
            latency = access.is_write ? CONFIG.host_ddr_write_latency_ns : CONFIG.host_ddr_read_latency_ns;
            latency += CONFIG.srt_lookup_latency_ns;
            periodic_stats.ddr_hit_count++;
            ddr_hit = true;
            periodic_stats.ddr_bytes_accessed += CACHE_LINE_SIZE;
            break;
        }
        case MemoryTier::CXL_DRAM_CACHE: {
            latency = access.is_write ? CONFIG.cxl_dram_write_latency_ns : CONFIG.cxl_dram_read_latency_ns;
            periodic_stats.cxl_dram_cache_hit_count++;
            cxl_hit = true;
            periodic_stats.cxl_cache_bytes_accessed += CACHE_LINE_SIZE; 
            hw_profiler.process_cxl_access(access); 
            // size_t set_index = access.page_id % num_cxl_cache_sets;
            size_t set_index = calculate_set_index(access.page_id, num_cxl_cache_sets);
            update_lru_on_access(access.page_id, set_index, false);
            break;
        }
        case MemoryTier::CXL_CACHE_VICTIM: {
            resurrect_from_victim(access.page_id, access.cache_line_offset, false);
            latency = access.is_write ? CONFIG.cxl_dram_write_latency_ns : CONFIG.cxl_dram_read_latency_ns;
            periodic_stats.cxl_dram_cache_hit_count++;
            cxl_hit = true;
            periodic_stats.cxl_cache_bytes_accessed += CACHE_LINE_SIZE;
            hw_profiler.process_cxl_access(access);
            break;
        }
        case MemoryTier::CXL_NAND: {
            latency = CONFIG.cxl_nand_read_latency_ns;
            nand_miss = true;
            load_page_from_nand(page_meta, access);
            hw_profiler.process_cxl_access(access);
            break;
        }
    }

    // 更新缓存行访问统计
    if (access.timestamp - hw_profiler.last_stats_timestamp >= CACHE_LINE_STATS_INTERVAL_NS) {
        hw_profiler.update_cache_line_statistics(access.timestamp);
        record_srt_sample(access.timestamp);
    }

    if (access.is_write) {
        MemoryTier current_tier = page_meta.placement_map[access.cache_line_offset];
        if (current_tier != MemoryTier::CXL_NAND) {
            page_meta.dirty_slice_map[access.cache_line_offset] = 1;
        }
    }

    record_access_latency(latency);
    record_task3_access(access, latency, ddr_hit, cxl_hit, nand_miss);
    update_srt_peak();
    periodic_stats.total_latency += latency;
}

void MemoryManager::load_page_from_nand(PageMetadata& page_meta, const MemoryAccess& access) {
    periodic_stats.nand_reads++; 

    uint64_t bytes_to_load = 0;
    std::vector<int> slices_to_load;
    for (int i = 0; i < CACHE_LINES_PER_PAGE; ++i) {
        if (page_meta.placement_map[i] == MemoryTier::CXL_NAND) {
            bytes_to_load += CACHE_LINE_SIZE;
            slices_to_load.push_back(i);
        }
    }
    if (bytes_to_load == 0) return; 

    // size_t set_index = page_meta.page_id % num_cxl_cache_sets;
    size_t set_index = calculate_set_index(access.page_id, num_cxl_cache_sets);

    make_space_for_cxl_insertion(set_index, bytes_to_load, -1);

    for (int i : slices_to_load) {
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

    double pre_p = current_p; // debug

    // double p_adjustment_factor = (1.0 / (1 + std::exp(1.0 / 2.0 - k1 * bw_den_ratio)) + 1.0 / 2.0) / (1.0 / (1 + std::exp(-k2 * ping_pong_severity_P)) + 1.0 / 2.0); 
    double p_adjustment_factor = (1.0 / (1 + std::exp(1.0 / 2.0 - k1 * bw_den_ratio)) + 1.0 / 2.0) / (1.0 / (1 + std::exp(2.0 / 5.0 - k2 * ping_pong_severity_P)) + 1.0 / 2.0); 
    double activity_weight = 1.0 / (1 + std::exp(k0 * (1.0 - periodic_stats.lines_processed / ACTIVITY_THRESHOLD_LINES)));
    p_adjustment_factor = 1.0 + activity_weight * (p_adjustment_factor - 1.0); 
    current_p *= p_adjustment_factor;
    current_p = std::max(NEOMEM_P_MIN, std::min(NEOMEM_P_MAX, current_p));

    // 启用MIGRATION_QUOTA_BYTES_PER_SEC
    double epoch_duration_s = static_cast<double>(CONFIG.thr_update_interval_ns) / 1e9;
    uint64_t migrated_bytes_in_epoch = periodic_stats.promotion_bytes;
    double migration_rate_bytes_per_sec = (epoch_duration_s > 0) ? migrated_bytes_in_epoch / epoch_duration_s : 0;
    bool migration_rate_over_quota = migration_rate_bytes_per_sec > CONFIG.migration_quota_bytes_per_sec;
    if (migration_rate_over_quota) {
        double new_p = current_p;
        double adj_p = CONFIG.migration_quota_bytes_per_sec / migration_rate_bytes_per_sec;
        current_p = std::max(adj_p * current_p, current_p / 2.0);
        current_p = std::max(NEOMEM_P_MIN, current_p);
        std::cerr << "Debug: The migration rate: " << migration_rate_bytes_per_sec << ", the pre_p: " << pre_p << ", reduce to the new_p: " <<  new_p << " to the cur_p: " << current_p << std::endl;
    }

    // 方法（1）：热页中热缓存行百分比
    uint64_t total_hot_cache_lines = 0;
    auto hot_pages_with_counts = hw_profiler.get_top_k_hot_pages();
    if (CONFIG.promotion_confirm_epochs == 2) {
        hot_pages_with_counts.erase(
            std::remove_if(hot_pages_with_counts.begin(), hot_pages_with_counts.end(),
                           [this](const auto& page_info) {
                               return !hw_profiler.is_promotion_confirmed(page_info.first);
                           }),
            hot_pages_with_counts.end());
    }
    // 统计top_k热页中有多少热缓存行被访问
    for(auto page_info : hot_pages_with_counts) {
        size_t lines_count = hw_profiler.get_sparsity_map(page_info.first).count();
        total_hot_cache_lines += lines_count;
    }
    
    // 递增诊断计数器
    // threshold_update_counter++;
    
    // // 每10个周期输出一次详细的CMS诊断信息
    // if (threshold_update_counter % 10 == 0) {
    //     std::cout << "\n[DEBUG CMS Analysis #" << threshold_update_counter 
    //               << " at " << current_timestamp << " ns]\n";
    //     std::cout << "  Hot pages count: " << hot_pages_with_counts.size() << "\n";
    //     std::cout << "  Total hot cache lines: " << total_hot_cache_lines << "\n";
        
    //     if (!hot_pages_with_counts.empty()) {
    //         std::cout << "  Max hotness: " << hot_pages_with_counts.front().second << "\n";
    //         std::cout << "  Min hotness: " << hot_pages_with_counts.back().second << "\n";
    //         std::cout << "  Median hotness: " << hot_pages_with_counts[hot_pages_with_counts.size()/2].second << "\n";
    //         std::cout << "  90th percentile: " << hot_pages_with_counts[hot_pages_with_counts.size()/10].second << "\n";
            
    //         // 统计热度分布（分桶统计）
    //         std::map<uint32_t, int> hotness_distribution;
    //         // 使用对数桶: [1-10), [10-100), [100-1000), [1000-10000), [10000+)
    //         for (const auto& p : hot_pages_with_counts) {
    //             uint32_t hotness = p.second;
    //             uint32_t bucket = 0;
    //             if (hotness >= 10000) bucket = 10000;
    //             else if (hotness >= 1000) bucket = 1000;
    //             else if (hotness >= 100) bucket = 100;
    //             else if (hotness >= 10) bucket = 10;
    //             else bucket = 1;
    //             hotness_distribution[bucket]++;
    //         }
            
    //         std::cout << "  Hotness distribution:\n";
    //         for (const auto& kv : hotness_distribution) {
    //             std::cout << "    [" << kv.first << "+): " << kv.second << " pages\n";
    //         }
            
    //         // 统计相对于threshold的分布
    //         std::cout << "  Threshold: " << current_hotness_threshold << "\n";
    //         int count_very_hot = 0, count_hot = 0, count_warm = 0;
    //         for (const auto& p : hot_pages_with_counts) {
    //             if (p.second > current_hotness_threshold * 2) count_very_hot++;
    //             else if (p.second > current_hotness_threshold) count_hot++;
    //             else count_warm++;
    //         }
    //         std::cout << "  Very hot (>2x threshold): " << count_very_hot << " pages\n";
    //         std::cout << "  Hot (>threshold): " << count_hot << " pages\n";
    //         std::cout << "  Warm (<=threshold): " << count_warm << " pages\n";
    //         std::cout << "  Current p: " << current_p * 100 << "%\n";
    //     }
    // }
    if (total_hot_cache_lines > 0) {
        uint64_t target_hot_lines = static_cast<uint64_t>(total_hot_cache_lines * current_p);
        uint64_t accumulated_hot_lines = 0;
        current_hotness_threshold = hot_pages_with_counts.back().second;

        for (const auto& page_info : hot_pages_with_counts) {
            accumulated_hot_lines += hw_profiler.get_sparsity_map(page_info.first).count();
            if (accumulated_hot_lines >= target_hot_lines) {
                current_hotness_threshold = page_info.second;
                break;
            }
        }
        // current_hotness_threshold = std::clamp(current_hotness_threshold, static_cast<uint32_t>(0), static_cast<uint32_t>(9));
    } else {
        current_hotness_threshold = 0; 
    }

    // 方法（2）：热页百分比
    // auto hot_pages_with_counts = hw_profiler.get_top_k_hot_pages();
    // if (!hot_pages_with_counts.empty()) {
    //     size_t threshold_index = static_cast<size_t>(hot_pages_with_counts.size() * current_p);
    //     threshold_index = std::min(threshold_index, hot_pages_with_counts.size() - 1);
    //     current_hotness_threshold = hot_pages_with_counts[threshold_index].second;
    // } else {
    //     current_hotness_threshold = -1; 
    // }

    // 方法（3）：固定阈值
    // current_hotness_threshold = 800;

    // --- 严格恢复原始打印格式 ---
    uint64_t processed_lines = periodic_stats.lines_processed;
    double read_rate = (processed_lines > 0) ? static_cast<double>(periodic_stats.read_reqs) / processed_lines * 100.0 : 0.0;
    double total_hit_rate = (processed_lines > 0) ? static_cast<double>(periodic_stats.ddr_hit_count + periodic_stats.cxl_dram_cache_hit_count) / processed_lines * 100.0 : 0.0;
    double ddr_hit_rate = (processed_lines > 0) ? static_cast<double>(periodic_stats.ddr_hit_count) / processed_lines * 100.0 : 0.0;
    double avg_latency = (processed_lines > 0) ? periodic_stats.total_latency / processed_lines : 0.0;
    double host_ddr_usage = ((host_ddr_used_bytes + ddr_victim_used_bytes) / (1024.0 * 1024.0)); 
    double cxl_dram_cache_usage = ((cxl_dram_cache_used_bytes + cxl_victim_used_bytes) / (1024.0 * 1024.0)); 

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
                  << std::setw(10) << "p%"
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
                  << std::setw(10) << std::setprecision(4) << current_p * 100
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

    record_threshold_sample(current_timestamp, bw_den_ratio, ping_pong_severity_P * 100.0,
                            current_p * 100.0, current_hotness_threshold,
                            migrated_bytes_in_epoch, migration_rate_bytes_per_sec,
                            migration_rate_over_quota);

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
    update_total_unique_stats();
    total_stats.cache_lines_promoted += periodic_stats.cache_lines_promoted;
    
    promoted_cache_lines_in_epoch = 0;
    ping_pong_cache_lines_in_epoch = 0;
    recently_demoted_cache_lines.clear();
    periodic_stats.reset_periodic();
    periodic_unique_pages.clear();
    periodic_unique_cache_lines.clear();
    hw_profiler.advance_promotion_confirm_epoch();
}

void MemoryManager::execute_migration(uint64_t current_timestamp) {
    if (current_hotness_threshold > 0) {
        auto hot_pages = hw_profiler.get_top_k_hot_pages();
        for (const auto& page_info : hot_pages) {
            if (page_info.second >= current_hotness_threshold) {
                if (!hw_profiler.is_promotion_confirmed(page_info.first)) continue;
                // if (periodic_stats.cache_lines_promoted >= PROMOTION_BUDGET_CACHE_LINES) break;
                promote_slice(page_info.first, hw_profiler.get_sparsity_map(page_info.first));
            } else {
                break; 
            }
        }
    }
}

int MemoryManager::get_cache_line_set_index(int cache_line_offset) const {
    return cache_line_offset / CONFIG.cache_lines_per_set();
}

std::pair<int, int> MemoryManager::get_cache_line_set_range(int set_index) const {
    int start = set_index * CONFIG.cache_lines_per_set();
    int end = start + CONFIG.cache_lines_per_set();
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

void MemoryManager::promote_slice(uint64_t page_id, const std::bitset<CACHE_LINES_PER_PAGE>& slice_to_promote) {
    if (page_table.find(page_id) == page_table.end()) return;
    auto& page_meta = page_table.at(page_id);

    std::vector<bool> sets_to_promote(CONFIG.cache_line_sets_per_page(), false);
    for (int set_idx = 0; set_idx < CONFIG.cache_line_sets_per_page(); ++set_idx) {
        if (is_cache_line_set_accessed(page_id, set_idx, slice_to_promote)) {
            sets_to_promote[set_idx] = true;
        }
    }

    uint64_t bytes_to_promote = 0;
    std::vector<int> ddr_slice_indices;
    for (int set_idx = 0; set_idx < CONFIG.cache_line_sets_per_page(); ++set_idx) {
        if (sets_to_promote[set_idx]) {
            auto range = get_cache_line_set_range(set_idx);
            for (int i = range.first; i < range.second; ++i) {
                if (page_meta.placement_map[i] == MemoryTier::CXL_DRAM_CACHE || page_meta.placement_map[i] == MemoryTier::CXL_CACHE_VICTIM) {
                    bytes_to_promote += CACHE_LINE_SIZE;
                    ddr_slice_indices.push_back(i);
                }
            }
        }
    }
    if (bytes_to_promote == 0) return;

    // size_t ddr_set_index = page_id % num_ddr_sets;
    size_t ddr_set_index = calculate_set_index(page_id, num_ddr_sets);
    
    // REQUIREMENT (3): Promote Logic Refinement
    make_space_for_ddr_insertion(ddr_set_index, bytes_to_promote, page_id);

    // Re-calculate bytes to remove from CXL cache because the page might have been evicted page 
    // from CXL during the demote_page_from_ddr calls above.
    uint64_t bytes_promoted_from_cxl_cache = 0, bytes_promoted_from_cxl_dram_cache = 0, bytes_promoted_from_cxl_victim_cache = 0, bytes_promoted_from_nand = 0;
    for (int i : ddr_slice_indices) {
        // Only count bytes if they are currently in CXL_DRAM_CACHE
        // If they were evicted to NAND, they are no longer in CXL cache.
        if (page_meta.placement_map[i] == MemoryTier::CXL_DRAM_CACHE) {
             bytes_promoted_from_cxl_dram_cache += CACHE_LINE_SIZE;
        } else if (page_meta.placement_map[i] == MemoryTier::CXL_CACHE_VICTIM) {
             // Handle removal from VICTIM CACHE
             remove_from_victim(page_id, i, false); // 已在此更新 cxl_victim_cache 空间使用
             bytes_promoted_from_cxl_victim_cache += CACHE_LINE_SIZE;
        } else if (page_meta.placement_map[i] == MemoryTier::CXL_NAND) {
             // Handle removal from NAND
             periodic_stats.nand_reads++; 
             periodic_stats.total_latency += CONFIG.cxl_nand_read_latency_ns;
             bytes_promoted_from_nand += CACHE_LINE_SIZE;
             std::cerr << "Debug: Page " << page_id << " is promoted from NAND. Bytes Promoted: " << bytes_promoted_from_nand << std::endl;
        }
        
        page_meta.placement_map[i] = MemoryTier::HOST_DDR;
        
        hw_profiler.sparsity_maps[page_id][i] = 0; // 标记提升过的缓存行的稀疏位为0
        if (CONFIG.slice_activation_touches > 1 && hw_profiler.pending_sparsity_maps.count(page_id)) {
            hw_profiler.pending_sparsity_maps[page_id][i] = 0;
        }

        uint64_t cache_line_id = page_id * CACHE_LINES_PER_PAGE + i; // 追踪乒乓效应
        if (recently_demoted_cache_lines.count(cache_line_id)) {
            ping_pong_cache_lines_in_epoch++;
            ping_pong_repromotion_bytes += CACHE_LINE_SIZE;
            recently_demoted_cache_lines.erase(cache_line_id);
        }
        promoted_cache_lines_in_epoch++;
    }
    bytes_promoted_from_cxl_cache = bytes_promoted_from_cxl_dram_cache + bytes_promoted_from_cxl_victim_cache;

    if (bytes_promoted_from_cxl_dram_cache > 0) {
        cxl_dram_cache_used_bytes -= bytes_promoted_from_cxl_dram_cache;
        size_t cxl_set_index = calculate_set_index(page_id, num_cxl_cache_sets);
        if (cxl_set_used_bytes[cxl_set_index] >= bytes_promoted_from_cxl_dram_cache) {
            cxl_set_used_bytes[cxl_set_index] -= bytes_promoted_from_cxl_dram_cache;
        } else {
            cxl_set_used_bytes[cxl_set_index] = 0;
        }
    }
    host_ddr_used_bytes += bytes_to_promote;
    ddr_set_used_bytes[ddr_set_index] += bytes_to_promote;
    
    // The historical default charges only CXL-cache-origin promotions.
    periodic_stats.total_latency += (double)bytes_promoted_from_cxl_cache / CACHE_LINE_SIZE * (CONFIG.cxl_dram_read_latency_ns + CONFIG.host_ddr_write_latency_ns);
    periodic_stats.promotion_bytes += bytes_to_promote;
    periodic_stats.cache_lines_promoted += bytes_to_promote / CACHE_LINE_SIZE;
    record_task3_scan_promotion(page_id, ddr_slice_indices);
    record_promotion_event(page_id, bytes_to_promote / CACHE_LINE_SIZE);
    update_srt_peak();
    
    update_lru_on_access(page_id, ddr_set_index, true);

    bool has_slice_in_cxl = false;
    for(int i = 0; i < CACHE_LINES_PER_PAGE; ++i) {
        if (page_meta.placement_map[i] == MemoryTier::CXL_DRAM_CACHE) {
            has_slice_in_cxl = true;
            break;
        }
    }
    if (!has_slice_in_cxl && cxl_dram_cache_map.count(page_id)) {
        // size_t cxl_set_index = page_id % num_cxl_cache_sets;
        size_t cxl_set_index = calculate_set_index(page_id, num_cxl_cache_sets);
        update_lru_on_eviction(page_id, cxl_set_index, false);
    }
    
    // 将已提升的热页从 top_k_heap 中移除
    hw_profiler.pop_page_from_heap(page_id);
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

bool MemoryManager::make_space_for_cxl_insertion(uint64_t set_index, uint64_t bytes_needed, uint64_t protected_page_id) {
    // Global Check (Evict Victim First)
    while (cxl_dram_cache_used_bytes + cxl_victim_used_bytes + bytes_needed > CONFIG.cxl_dram_cache_size_bytes) {
         if (!cxl_victim_lru.empty()) {
            evict_from_cxl_victim(protected_page_id);
         } else {
            break;
         }
    }

    while (cxl_set_used_bytes[set_index] + bytes_needed > cxl_bytes_per_set) {
        uint64_t vic = find_victim_in_set_cflru(set_index, cxl_dram_cache_lru_sets, protected_page_id);
        if (vic == -1) { std::cerr << "FATAL ERROR: CXL Set " << set_index << " full but no victim found." << std::endl; exit(1); }
        
        // Check Global Space for the VIC
        bool global_ok = (cxl_dram_cache_used_bytes + cxl_victim_used_bytes + bytes_needed <= CONFIG.cxl_dram_cache_size_bytes);
        
        if (global_ok && CONFIG.wde_enabled) {
            // Determine if we can move 'vic' to Victim Cache
            move_existing_slices_to_victim(vic, false);
        } else {
             // Global Full, VC Empty. Must Evict 'vic' to NAND.
             evict_page_from_cxl_cache(vic);
        }
    }
    return true; // Space made
}

void MemoryManager::invalidate_cxl_resident_slices(uint64_t page_id, PageMetadata& page_meta) {
    uint64_t bytes_removed_from_cxl_set = 0;
    std::vector<int> cxl_victim_slices;
    size_t cxl_set_index = calculate_set_index(page_id, num_cxl_cache_sets);

    for (int i = 0; i < CACHE_LINES_PER_PAGE; ++i) {
        if (page_meta.placement_map[i] == MemoryTier::CXL_DRAM_CACHE) {
            page_meta.placement_map[i] = MemoryTier::CXL_NAND;
            bytes_removed_from_cxl_set += CACHE_LINE_SIZE;
        } else if (page_meta.placement_map[i] == MemoryTier::CXL_CACHE_VICTIM) {
            cxl_victim_slices.push_back(i);
        }
    }

    for (int i : cxl_victim_slices) {
        remove_from_victim(page_id, i, false);
        page_meta.placement_map[i] = MemoryTier::CXL_NAND;
    }

    if (bytes_removed_from_cxl_set > 0) {
        if (cxl_dram_cache_used_bytes >= bytes_removed_from_cxl_set) {
            cxl_dram_cache_used_bytes -= bytes_removed_from_cxl_set;
        } else {
            cxl_dram_cache_used_bytes = 0;
        }
        if (cxl_set_used_bytes[cxl_set_index] >= bytes_removed_from_cxl_set) {
            cxl_set_used_bytes[cxl_set_index] -= bytes_removed_from_cxl_set;
        } else {
            cxl_set_used_bytes[cxl_set_index] = 0;
        }
    }

    bool has_cxl_slice = false;
    for (int i = 0; i < CACHE_LINES_PER_PAGE; ++i) {
        if (page_meta.placement_map[i] == MemoryTier::CXL_DRAM_CACHE) {
            has_cxl_slice = true;
            break;
        }
    }
    if (!has_cxl_slice && cxl_dram_cache_map.count(page_id)) {
        update_lru_on_eviction(page_id, cxl_set_index, false);
    }
}

void MemoryManager::demote_page_from_ddr(uint64_t page_id, uint64_t protected_page_id) {
    size_t set_index = calculate_set_index(page_id, num_ddr_sets);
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

    if (!CONFIG.wde_enabled) {
        bool has_dirty_slices = false;
        for (int i : ddr_slice_indices) {
            if (page_meta.dirty_slice_map[i]) {
                has_dirty_slices = true;
                break;
            }
        }

        if (has_dirty_slices) {
            periodic_stats.nand_writes++;
            periodic_stats.demotion_pages++;
            periodic_stats.total_latency += CONFIG.cxl_nand_write_latency_ns;
            record_nand_writeback(page_id, PAGE_SIZE_BYTES);
            record_task3_scan_nand_writeback(page_id, ddr_slice_indices);
            page_meta.dirty_slice_map.reset();
            invalidate_cxl_resident_slices(page_id, page_meta);
        } else {
            record_task3_scan_clean_discard(page_id, ddr_slice_indices);
        }

        for (int i : ddr_slice_indices) {
            page_meta.placement_map[i] = MemoryTier::CXL_NAND;
        }

        host_ddr_used_bytes -= bytes_to_demote;
        ddr_set_used_bytes[set_index] -= bytes_to_demote;
        periodic_stats.demotion_bytes += bytes_to_demote;
        update_lru_on_eviction(page_id, set_index, true);
        update_srt_peak();
        return;
    }

    // Consolidated WDE Strategy
    bool should_demote_to_cxl = false;
    
    // Condition 1: Partner already in CXL and we have dirty data (Merge)
    if (partner_in_cxl_cache && is_dirty_in_ddr) should_demote_to_cxl = true;
    
    // Condition 2: Full Page Dirty Demotion (Optimization)
    if (!partner_in_cxl_cache && bytes_to_demote == PAGE_SIZE_BYTES && is_dirty_in_ddr) should_demote_to_cxl = true;

    // Condition 3: Partial Page Dirty Demotion (Optimization)
    if (!partner_in_cxl_cache && bytes_to_demote < PAGE_SIZE_BYTES && is_dirty_in_ddr) should_demote_to_cxl = true;

    if (should_demote_to_cxl) {
         // Try to make space in CXL Set
         make_space_for_cxl_insertion(calculate_set_index(page_id, num_cxl_cache_sets), bytes_to_demote, protected_page_id);
         
         // Insert to CXL Set
         for (int i : ddr_slice_indices) {
             page_meta.placement_map[i] = MemoryTier::CXL_DRAM_CACHE;
         }
         cxl_dram_cache_used_bytes += bytes_to_demote;
         size_t cxl_idx = calculate_set_index(page_id, num_cxl_cache_sets);
         cxl_set_used_bytes[cxl_idx] += bytes_to_demote;
         
         if (cxl_dram_cache_map.find(page_id) == cxl_dram_cache_map.end()) { 
             add_to_lru_back(page_id, cxl_idx, false);
         }
         periodic_stats.total_latency += (double)bytes_to_demote / CACHE_LINE_SIZE * (CONFIG.host_ddr_read_latency_ns + CONFIG.cxl_dram_write_latency_ns);

    } else {
        // Evict to NAND
        // Condition4: Partner already in CXL and we have clean data (Merge)
        // Condition5: Full Page Clean demotion;
        // Condition6: Partial Page Clean demotion;
        std::vector<int> clean_scan_discard_slices;
        std::vector<int> dirty_scan_writeback_slices;
        for (int i : ddr_slice_indices) {
            page_meta.placement_map[i] = MemoryTier::CXL_NAND;
             if (page_meta.dirty_slice_map[i]) {
                std::cerr << "Debug: Dirty slice demoted to NAND" << std::endl;
                dirty_scan_writeback_slices.push_back(i);
                //  if (is_dirty_in_ddr) { 
                //      periodic_stats.nand_writes++;
                //      periodic_stats.total_latency += CXL_NAND_WRITE_LATENCY;
                //  }
                //  page_meta.dirty_slice_map.reset(); 
             } else {
                clean_scan_discard_slices.push_back(i);
             }
        }
        record_task3_scan_clean_discard(page_id, clean_scan_discard_slices);
        record_task3_scan_nand_writeback(page_id, dirty_scan_writeback_slices);
    }
    
    host_ddr_used_bytes -= bytes_to_demote;
    ddr_set_used_bytes[set_index] -= bytes_to_demote;

    periodic_stats.demotion_bytes += bytes_to_demote;
    update_lru_on_eviction(page_id, set_index, true);
    update_srt_peak();
}


// Helper to make space in DDR Set, used by promote_slice
bool MemoryManager::make_space_for_ddr_insertion(uint64_t set_index, uint64_t bytes_needed, uint64_t protected_page_id) {
    // 1. Evict from DDR Victim First (Global Check)
    while (host_ddr_used_bytes + ddr_victim_used_bytes + bytes_needed > CONFIG.host_ddr_size_bytes) {
        if (!ddr_victim_lru.empty()) {
            evict_from_ddr_victim(protected_page_id); 
        } else {
            break;
        }
    }

    // 2. Demote from DDR Set
    while (ddr_set_used_bytes[set_index] + bytes_needed > ddr_bytes_per_set) {
        uint64_t victim_page_id = find_victim_in_set_cflru(set_index, ddr_lru_sets);
        
        if (victim_page_id == -1) {
            std::cerr << "FATAL ERROR: DDR Set " << set_index << " full but no victim found." << std::endl;
            exit(1);
        }

        // Logic similar to promote_slice: Try Move to Victim, Else Demote.
        bool global_ok = (host_ddr_used_bytes + ddr_victim_used_bytes + bytes_needed <= CONFIG.host_ddr_size_bytes);
        
        if (global_ok && CONFIG.wde_enabled) {
             move_existing_slices_to_victim(victim_page_id, true);
            //  if (victim_page_id == protected_page_id) {
            //      // Don't need Conflict check
            //  }
        } else {
             // Global Full. Demote victim (DDR -> CXL/NAND).
             demote_page_from_ddr(victim_page_id, protected_page_id);
        }
    }
    return true;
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

// Caller (make_space_for_cxl_insertion) is responsible for trying to move to Victim Cache first.
void MemoryManager::evict_page_from_cxl_cache(uint64_t page_id) {
    auto& page_meta = page_table.at(page_id);
    size_t set_index = calculate_set_index(page_id, num_cxl_cache_sets);
    
    // Remove from Set LRU
    std::list<uint64_t>& lru_list = cxl_dram_cache_lru_sets[set_index];
    if (cxl_dram_cache_map.find(page_id) != cxl_dram_cache_map.end()) {
        lru_list.erase(cxl_dram_cache_map[page_id]);
        cxl_dram_cache_map.erase(page_id);
    }

    uint64_t bytes_removed = 0;
    std::vector<int> dirty_slices_to_write;
    std::vector<int> clean_slices_to_discard;
    
    for (int i = 0; i < CACHE_LINES_PER_PAGE; ++i) {
        if (page_meta.placement_map[i] == MemoryTier::CXL_DRAM_CACHE) {
            page_meta.placement_map[i] = MemoryTier::CXL_NAND;
            bytes_removed += CACHE_LINE_SIZE;
            
            if (page_meta.dirty_slice_map[i]) {
                dirty_slices_to_write.push_back(i);
            } else {
                clean_slices_to_discard.push_back(i);
            }
        }
    }

    if (!dirty_slices_to_write.empty()) {
        periodic_stats.nand_writes++;
        periodic_stats.total_latency += CONFIG.cxl_nand_write_latency_ns;
        record_nand_writeback(page_id, dirty_bytes_in_slices(page_meta, dirty_slices_to_write));
        record_task3_scan_nand_writeback(page_id, dirty_slices_to_write);
        page_meta.dirty_slice_map.reset();
    }
    record_task3_scan_clean_discard(page_id, clean_slices_to_discard);

    if (bytes_removed > 0) {
        cxl_dram_cache_used_bytes -= bytes_removed;
        if (cxl_set_used_bytes[set_index] >= bytes_removed) {
            cxl_set_used_bytes[set_index] -= bytes_removed;
        } else {
            cxl_set_used_bytes[set_index] = 0;
        }
        update_lru_on_eviction(page_id, set_index, false); 
    }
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

uint64_t MemoryManager::find_victim_in_set_cflru(size_t set_index, const std::vector<std::list<uint64_t>>& lru_sets, uint64_t protected_page_id /*= -1*/) {
    const auto& target_lru = lru_sets[set_index];
    if(target_lru.empty()) return -1;

    bool is_ddr = (&lru_sets == &ddr_lru_sets);
    if (!CONFIG.wde_enabled || CONFIG.cflru_clean_eviction_range == 0) {
        return target_lru.back();
    }
    
    auto it = target_lru.rbegin();
    int scan_limit = std::min(static_cast<int>(target_lru.size()), CONFIG.cflru_clean_eviction_range);
    
    for (int i = 0; i < scan_limit; ++i, ++it) {
        uint64_t pid = *it;
        if (page_table.find(pid) != page_table.end()) {
             const auto& pm = page_table.at(pid);
             bool dirty_in_tier = is_ddr ? pm.has_ddr_dirty_slices() : pm.has_cxl_cache_dirty_slices();
             if (!dirty_in_tier && pid != protected_page_id) return pid;
        }
    }
    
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

    update_total_unique_stats();
    uint64_t total_lines_in_accessed_pages = total_stats.unique_pages_accessed * CACHE_LINES_PER_PAGE;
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
    std::cout << "  - Host DRAM Usage: " << (host_ddr_used_bytes + ddr_victim_used_bytes) / (1024.0*1024.0) << " MB ("
              << (CONFIG.host_ddr_size_bytes > 0 ? (host_ddr_used_bytes + ddr_victim_used_bytes) * 100.0 / CONFIG.host_ddr_size_bytes : 0.0) << "%)\n";
    std::cout << "  - CXL DRAM Cache Usage: " << (cxl_dram_cache_used_bytes + cxl_victim_used_bytes) / (1024.0*1024.0) << " MB ("
              << (CONFIG.cxl_dram_cache_size_bytes > 0 ? (cxl_dram_cache_used_bytes + cxl_victim_used_bytes) * 100.0 / CONFIG.cxl_dram_cache_size_bytes : 0.0) << "%)\n";
    std::cout << "  - Slice Promotion Volume: " << total_stats.promotion_bytes / 1024.0 << " KB\n";
    std::cout << "  - Slice Demotion Volume: " << total_stats.demotion_bytes / 1024.0 << " KB\n";
    std::cout << "[Sparsity & Migration Analysis]\n";
    std::cout << "  - Unique Pages Accessed: " << total_stats.unique_pages_accessed << "\n";
    std::cout << "  - Unique Cache Lines Accessed: " << total_stats.unique_cache_lines_accessed << " (" << accessed_lines_ratio << "% of accessed pages' total lines)\n";
    std::cout << "  - Missed Cache Lines (NAND Reads): " << total_stats.nand_reads << " (" << missed_lines_ratio << "% of accessed pages' total lines)\n";
    std::cout << "  - Promoted Cache Lines: " << total_stats.cache_lines_promoted << " (" << promoted_lines_ratio << "% of accessed pages' total lines)\n";
    std::cout << "------------------------------------------\n" << std::endl;

    // 输出所有周期的缓存行访问统计
    hw_profiler.print_all_cache_line_statistics();

    // std::cout << "\n[Threshold Update Cycle Statistics (Aggregated every 10 cycles)]\n";
    // for (size_t i = 0; i < threshold_update_history.size(); i += 10) {
    //     size_t end_idx = std::min(i + 10, threshold_update_history.size());
        
    //     uint64_t start_time = threshold_update_history[i].timestamp;
    //     uint64_t end_time = threshold_update_history[end_idx - 1].timestamp;

    //     // Aggregate raw counts first
    //     std::map<uint32_t, uint64_t> raw_agg_freq_page_counts;
    //     std::map<size_t, uint64_t> agg_lines_page_counts;

    //     for (size_t j = i; j < end_idx; ++j) {
    //         const auto& stats = threshold_update_history[j];
    //         for (const auto& kv : stats.freq_page_counts) {
    //             raw_agg_freq_page_counts[kv.first] += kv.second;
    //         }
    //         for (const auto& kv : stats.lines_page_counts) {
    //             agg_lines_page_counts[kv.first] += kv.second;
    //         }
    //     }

    //     // Processing Frequency Bins [0, 200], (200, 400], ...
    //     // Using string keys for Python dict output
    //     std::map<int, uint64_t> binned_freq_counts; 
    //     // We want to ensure all bins up to the max frequency are present or just sparsely?
    //     // User asked for "按照freq分别在[0, 200], (200, 400]...区间进行累计" and "python字典输出格式"
    //     // Let's determine the max frequency to know how many bins we might need, or just adding to map.
        
    //     for (const auto& kv : raw_agg_freq_page_counts) {
    //         uint32_t freq = kv.first;
    //         uint64_t count = kv.second;
            
    //         int bin_index = (freq > 0) ? ((freq - 1) / 200) : 0;
    //         if (freq == 0) bin_index = 0; // 0 belongs to 0-200. Actually (freq - 1) / 200 for 200 is 0. 
    //         // wait, [0, 200] -> bin 0. (200, 400] -> bin 1.
    //         // if freq=0, bin=0. freq=200, (199)/200 = 0. Correct.
    //         // freq=201, (200)/200 = 1. Correct.
    //         // freq=400, (399)/200 = 1. Correct.
            
    //         binned_freq_counts[bin_index] += count;
    //     }

    //     std::cout << "Cycle Timestamp Range: " << start_time << " - " << end_time << "\n";
        
    //     std::cout << "  Frequency -> Page Count (Python Dict):\n";
    //     std::cout << "{";
    //     bool first = true;
    //     // Iterate through bins in order
    //     if (!binned_freq_counts.empty()) {
    //         int max_bin = binned_freq_counts.rbegin()->first;
    //         for (int k = 0; k <= max_bin; ++k) {
    //             if (binned_freq_counts.find(k) != binned_freq_counts.end()) {
    //                 if (!first) std::cout << ", ";
    //                 int range_start = k * 200;
    //                 int range_end = (k + 1) * 200;
    //                 // Format key as string range "start-end" or tuple? String is safer for keys.
    //                 // User example: "[0, 200], (200, 400]"
    //                 if (k == 0) std::cout << "'[0, 200]': " << binned_freq_counts[k];
    //                 else std::cout << "'(" << range_start << ", " << range_end << "]': " << binned_freq_counts[k];
    //                 first = false;
    //             }
    //         }
    //     }
    //     std::cout << "}\n";

    //     std::cout << "  Hot Cache Lines (out of " << CACHE_LINES_PER_PAGE << ") -> Page Count (Python Dict):\n";
    //     std::cout << "{";
    //     first = true;
    //     for (const auto& kv : agg_lines_page_counts) {
    //          if (!first) std::cout << ", ";
    //          std::cout << kv.first << ": " << kv.second;
    //          first = false;
    //     }
    //     std::cout << "}\n";
    //     std::cout << "------------------------------------------\n";
    // }
}

void MemoryManager::write_stats_json(const std::string& path) const {
    std::ofstream out(path);
    if (!out) {
        std::cerr << "Warning: cannot write stats JSON to " << path << std::endl;
        return;
    }

    uint64_t processed_lines = total_stats.lines_processed;
    double total_hit_rate = processed_lines > 0
        ? static_cast<double>(total_stats.ddr_hit_count + total_stats.cxl_dram_cache_hit_count) / processed_lines * 100.0
        : 0.0;
    double ddr_hit_rate = processed_lines > 0
        ? static_cast<double>(total_stats.ddr_hit_count) / processed_lines * 100.0
        : 0.0;
    double cxl_hit_rate = processed_lines > 0
        ? static_cast<double>(total_stats.cxl_dram_cache_hit_count) / processed_lines * 100.0
        : 0.0;
    double avg_latency = processed_lines > 0 ? total_stats.total_latency / processed_lines : 0.0;
    uint64_t total_lines_in_accessed_pages = total_stats.unique_pages_accessed * CACHE_LINES_PER_PAGE;
    double accessed_lines_ratio = total_lines_in_accessed_pages > 0
        ? static_cast<double>(total_stats.unique_cache_lines_accessed) / total_lines_in_accessed_pages * 100.0
        : 0.0;

    uint64_t srt_final_entries = current_srt_entries();
    uint64_t srt_peak = std::max(srt_peak_entries, srt_final_entries);
    double srt_mean = srt_series.empty()
        ? static_cast<double>(srt_final_entries)
        : static_cast<double>(srt_sample_entries_sum) / srt_series.size();

    uint64_t cms_total_updates = 0;
    uint64_t cms_saturated_updates = 0;
    for (const auto& epoch : hw_profiler.get_cms_saturation_history()) {
        cms_total_updates += epoch.total_counter_updates;
        cms_saturated_updates += epoch.saturated_counter_updates;
    }
    double cms_saturation_rate = cms_total_updates > 0
        ? static_cast<double>(cms_saturated_updates) / cms_total_updates
        : 0.0;

    std::map<uint64_t, uint64_t> promotion_rounds_per_page_histogram;
    uint64_t repeat_promotion_pages = 0;
    uint64_t repeat_promotion_events = 0;
    uint64_t max_promotions_per_page = 0;
    for (const auto& entry : promotion_events_by_page) {
        uint64_t rounds = entry.second;
        promotion_rounds_per_page_histogram[rounds]++;
        max_promotions_per_page = std::max(max_promotions_per_page, rounds);
        if (rounds > 1) {
            repeat_promotion_pages++;
            repeat_promotion_events += rounds - 1;
        }
    }
    uint64_t promoted_pages = promotion_events_by_page.size();
    double mean_slices_per_promotion = promotion_events > 0
        ? static_cast<double>(total_stats.cache_lines_promoted) / promotion_events
        : 0.0;
    double mean_promotion_events_per_promoted_page = promoted_pages > 0
        ? static_cast<double>(promotion_events) / promoted_pages
        : 0.0;

    out << std::fixed << std::setprecision(6);
    out << "{\n";
    out << "  \"schema_version\": 1,\n";
    out << "  \"config\": {\n";
    out << "    \"host_ddr_size_bytes\": " << CONFIG.host_ddr_size_bytes << ",\n";
    out << "    \"cxl_dram_cache_size_bytes\": " << CONFIG.cxl_dram_cache_size_bytes << ",\n";
    out << "    \"cflru_associativity\": " << CONFIG.cflru_associativity << ",\n";
    out << "    \"cache_line_set_size_exponent\": " << CONFIG.cache_line_set_size_exponent << ",\n";
    out << "    \"cache_lines_per_set\": " << CONFIG.cache_lines_per_set() << ",\n";
    out << "    \"cache_line_sets_per_page\": " << CONFIG.cache_line_sets_per_page() << ",\n";
    out << "    \"migration_quota_bytes_per_sec\": " << CONFIG.migration_quota_bytes_per_sec << ",\n";
    out << "    \"migration_interval_ns\": " << CONFIG.migration_interval_ns << ",\n";
    out << "    \"thr_update_interval_ns\": " << CONFIG.thr_update_interval_ns << ",\n";
    out << "    \"profiler_epoch_interval_ns\": " << CONFIG.profiler_epoch_interval_ns << ",\n";
    out << "    \"cms_w\": " << CONFIG.cms_w << ",\n";
    out << "    \"cms_d\": " << CONFIG.cms_d << ",\n";
    out << "    \"cms_counter_bits\": " << CONFIG.cms_counter_bits << ",\n";
    out << "    \"slice_activation_touches\": " << CONFIG.slice_activation_touches << ",\n";
    out << "    \"promotion_confirm_epochs\": " << CONFIG.promotion_confirm_epochs << ",\n";
    out << "    \"promotion_budget_pages\": " << CONFIG.promotion_budget_pages << ",\n";
    out << "    \"top_k_candidate_pool_size\": " << CONFIG.top_k_candidate_pool_size << ",\n";
    out << "    \"promotion_budget_cache_lines\": " << CONFIG.promotion_budget_cache_lines << ",\n";
    out << "    \"promotion_budget_cache_lines_enforced\": false,\n";
    out << "    \"cflru_clean_eviction_range\": " << CONFIG.cflru_clean_eviction_range << ",\n";
    out << "    \"effective_cflru_clean_eviction_range\": " << CONFIG.effective_cflru_clean_eviction_range() << ",\n";
    out << "    \"host_ddr_read_latency_ns\": " << CONFIG.host_ddr_read_latency_ns << ",\n";
    out << "    \"host_ddr_write_latency_ns\": " << CONFIG.host_ddr_write_latency_ns << ",\n";
    out << "    \"cxl_dram_read_latency_ns\": " << CONFIG.cxl_dram_read_latency_ns << ",\n";
    out << "    \"cxl_dram_write_latency_ns\": " << CONFIG.cxl_dram_write_latency_ns << ",\n";
    out << "    \"cxl_nand_read_latency_ns\": " << CONFIG.cxl_nand_read_latency_ns << ",\n";
    out << "    \"cxl_nand_write_latency_ns\": " << CONFIG.cxl_nand_write_latency_ns << ",\n";
    out << "    \"nand_capacity_bytes\": " << CONFIG.nand_capacity_bytes << ",\n";
    out << "    \"srt_lookup_latency_ns\": " << CONFIG.srt_lookup_latency_ns << ",\n";
    out << "    \"flash_internal_page_bytes\": " << CONFIG.flash_internal_page_bytes << ",\n";
    out << "    \"wde_enabled\": " << (CONFIG.wde_enabled ? "true" : "false") << ",\n";
    out << "    \"unique_stats_enabled\": " << (CONFIG.unique_stats_enabled ? "true" : "false") << ",\n";
    out << "    \"task3_profile_enabled\": " << (CONFIG.task3_profile_enabled ? "true" : "false") << ",\n";
    out << "    \"task3_scan_source_id\": " << CONFIG.task3_scan_source_id << ",\n";
    out << "    \"task3_zipf_source_id\": " << CONFIG.task3_zipf_source_id << ",\n";
    out << "    \"task3_scan_start_address\": " << CONFIG.task3_scan_start_address << ",\n";
    out << "    \"task3_scan_end_address\": " << CONFIG.task3_scan_end_address << ",\n";
    out << "    \"task3_zipf_start_address\": " << CONFIG.task3_zipf_start_address << ",\n";
    out << "    \"task3_zipf_end_address\": " << CONFIG.task3_zipf_end_address << "\n";
    out << "  },\n";

    out << "  \"summary\": {\n";
    out << "    \"processed_accesses\": " << processed_lines << ",\n";
    out << "    \"reads\": " << total_stats.read_reqs << ",\n";
    out << "    \"writes\": " << total_stats.write_reqs << ",\n";
    out << "    \"total_latency_ns\": " << total_stats.total_latency << ",\n";
    out << "    \"average_latency_ns\": " << avg_latency << ",\n";
    out << "    \"total_hit_rate_pct\": " << total_hit_rate << ",\n";
    out << "    \"ddr_hit_count\": " << total_stats.ddr_hit_count << ",\n";
    out << "    \"ddr_hit_rate_pct\": " << ddr_hit_rate << ",\n";
    out << "    \"cxl_dram_cache_hit_count\": " << total_stats.cxl_dram_cache_hit_count << ",\n";
    out << "    \"cxl_dram_cache_hit_rate_pct\": " << cxl_hit_rate << ",\n";
    out << "    \"nand_reads\": " << total_stats.nand_reads << ",\n";
    out << "    \"nand_writes\": " << total_stats.nand_writes << ",\n";
    out << "    \"ddr_demotion_writes\": " << total_stats.demotion_pages << ",\n";
    out << "    \"host_usage_bytes\": " << (host_ddr_used_bytes + ddr_victim_used_bytes) << ",\n";
    out << "    \"cxl_usage_bytes\": " << (cxl_dram_cache_used_bytes + cxl_victim_used_bytes) << ",\n";
    out << "    \"unique_pages_accessed\": " << total_stats.unique_pages_accessed << ",\n";
    out << "    \"unique_cache_lines_accessed\": " << total_stats.unique_cache_lines_accessed << ",\n";
    out << "    \"unique_cache_lines_pct_of_accessed_pages\": " << accessed_lines_ratio << "\n";
    out << "  },\n";

    out << "  \"srt\": {\n";
    out << "    \"entry_bytes\": 8,\n";
    out << "    \"peak_entries\": " << srt_peak << ",\n";
    out << "    \"mean_entries\": " << srt_mean << ",\n";
    out << "    \"final_entries\": " << srt_final_entries << ",\n";
    out << "    \"peak_sram_bytes\": " << (srt_peak * 8) << ",\n";
    out << "    \"mean_sram_bytes\": " << (srt_mean * 8.0) << ",\n";
    out << "    \"final_sram_bytes\": " << (srt_final_entries * 8) << ",\n";
    out << "    \"series\": [";
    for (size_t i = 0; i < srt_series.size(); ++i) {
        if (i > 0) out << ",";
        out << "{\"timestamp_ns\":" << srt_series[i].timestamp_ns
            << ",\"entries\":" << srt_series[i].entries
            << ",\"sram_bytes\":" << srt_series[i].sram_bytes << "}";
    }
    out << "]\n";
    out << "  },\n";

    out << "  \"migration\": {\n";
    out << "    \"promotion_events\": " << promotion_events << ",\n";
    out << "    \"mean_slices_per_promotion\": " << mean_slices_per_promotion << ",\n";
    out << "    \"promotion_slice_histogram\": ";
    write_u64_map_json(out, promotion_slice_histogram);
    out << ",\n";
    out << "    \"promoted_pages\": " << promoted_pages << ",\n";
    out << "    \"repeat_promotion_pages\": " << repeat_promotion_pages << ",\n";
    out << "    \"repeat_promotion_events\": " << repeat_promotion_events << ",\n";
    out << "    \"max_promotions_per_page\": " << max_promotions_per_page << ",\n";
    out << "    \"mean_promotion_events_per_promoted_page\": " << mean_promotion_events_per_promoted_page << ",\n";
    out << "    \"promotion_rounds_per_page_histogram\": ";
    write_u64_map_json(out, promotion_rounds_per_page_histogram);
    out << ",\n";
    out << "    \"total_promotion_bytes\": " << total_stats.promotion_bytes << ",\n";
    out << "    \"total_demotion_bytes\": " << total_stats.demotion_bytes << ",\n";
    out << "    \"demotion_full_page_writebacks\": " << demotion_full_page_writebacks << ",\n";
    out << "    \"ping_pong_repromotion_bytes\": " << ping_pong_repromotion_bytes << "\n";
    out << "  },\n";

    out << "  \"waf\": {\n";
    out << "    \"host_logical_dirty_bytes\": " << waf_host_logical_dirty_bytes << ",\n";
    out << "    \"configured_flash_internal_page_bytes\": " << CONFIG.flash_internal_page_bytes << ",\n";
    out << "    \"models\": {";
    bool first_model = true;
    for (uint64_t internal_page_bytes : {4096ULL, 16384ULL, 65536ULL}) {
        if (!first_model) out << ",";
        uint64_t dev_bytes = 0;
        auto it = waf_device_program_bytes_by_internal_page.find(internal_page_bytes);
        if (it != waf_device_program_bytes_by_internal_page.end()) dev_bytes = it->second;
        double waf = waf_host_logical_dirty_bytes > 0
            ? static_cast<double>(dev_bytes) / waf_host_logical_dirty_bytes
            : 0.0;
        out << "\"" << internal_page_bytes << "\":{\"device_program_bytes\":" << dev_bytes
            << ",\"waf\":" << waf << "}";
        first_model = false;
    }
    out << "}\n";
    out << "  },\n";

    out << "  \"latency_histogram\": {\n";
    out << "    \"percentiles_ns\": {\"p50\":" << latency_percentile(0.50)
        << ",\"p90\":" << latency_percentile(0.90)
        << ",\"p99\":" << latency_percentile(0.99)
        << ",\"p999\":" << latency_percentile(0.999) << "},\n";
    out << "    \"buckets_ns\": ";
    write_u64_map_json(out, latency_histogram_ns);
    out << "\n";
    out << "  },\n";

    out << "  \"threshold_series\": [";
    for (size_t i = 0; i < threshold_series.size(); ++i) {
        if (i > 0) out << ",";
        const auto& sample = threshold_series[i];
        out << "{\"timestamp_ns\":" << sample.timestamp_ns
            << ",\"bdr_cxl\":" << sample.bdr_cxl
            << ",\"pps_percent\":" << sample.pps_percent
            << ",\"p_percent\":" << sample.p_percent
            << ",\"theta\":" << sample.theta
            << ",\"accesses\":" << sample.accesses
            << ",\"promotion_bytes\":" << sample.promotion_bytes
            << ",\"migration_rate_bytes_per_sec\":" << sample.migration_rate_bytes_per_sec
            << ",\"migration_rate_over_quota\":" << (sample.migration_rate_over_quota ? "true" : "false")
            << "}";
    }
    out << "],\n";

    out << "  \"cache_line_count_distribution_series\": [";
    for (size_t i = 0; i < hw_profiler.cache_line_stats_history.size(); ++i) {
        if (i > 0) out << ",";
        write_u64_map_json(out, hw_profiler.cache_line_stats_history[i]);
    }
    out << "],\n";

    out << "  \"cms_saturation\": {\n";
    out << "    \"saturated_counter_updates\": " << cms_saturated_updates << ",\n";
    out << "    \"total_counter_updates\": " << cms_total_updates << ",\n";
    out << "    \"saturation_rate\": " << cms_saturation_rate << ",\n";
    out << "    \"warning_gt_0_1pct\": " << (cms_saturation_rate > 0.001 ? "true" : "false") << ",\n";
    out << "    \"epochs\": [";
    const auto& cms_epochs = hw_profiler.get_cms_saturation_history();
    for (size_t i = 0; i < cms_epochs.size(); ++i) {
        if (i > 0) out << ",";
        out << "{\"timestamp_ns\":" << cms_epochs[i].timestamp_ns
            << ",\"saturated_counter_updates\":" << cms_epochs[i].saturated_counter_updates
            << ",\"total_counter_updates\":" << cms_epochs[i].total_counter_updates
            << ",\"saturation_rate\":" << cms_epochs[i].saturation_rate() << "}";
    }
    out << "]\n";
    out << "  },\n";

    auto write_task3_class_stats = [&out](const Task3ClassStats& stats) {
        uint64_t hits = stats.ddr_hits + stats.cxl_hits;
        double avg_latency = stats.accesses > 0 ? stats.total_latency_ns / stats.accesses : 0.0;
        double hit_rate = stats.accesses > 0 ? static_cast<double>(hits) / stats.accesses * 100.0 : 0.0;
        double ddr_hit_rate = stats.accesses > 0 ? static_cast<double>(stats.ddr_hits) / stats.accesses * 100.0 : 0.0;
        double cxl_hit_rate = stats.accesses > 0 ? static_cast<double>(stats.cxl_hits) / stats.accesses * 100.0 : 0.0;
        out << "{\"accesses\":" << stats.accesses
            << ",\"total_latency_ns\":" << stats.total_latency_ns
            << ",\"average_latency_ns\":" << avg_latency
            << ",\"hit_count\":" << hits
            << ",\"hit_rate_pct\":" << hit_rate
            << ",\"ddr_hit_count\":" << stats.ddr_hits
            << ",\"ddr_hit_rate_pct\":" << ddr_hit_rate
            << ",\"cxl_hit_count\":" << stats.cxl_hits
            << ",\"cxl_hit_rate_pct\":" << cxl_hit_rate
            << ",\"nand_misses\":" << stats.nand_misses
            << "}";
    };

    double scan_promoted_clean_discard_ratio = task3_profile_stats.scan_promotion_bytes > 0
        ? static_cast<double>(task3_profile_stats.scan_promoted_clean_discard_bytes) / task3_profile_stats.scan_promotion_bytes * 100.0
        : 0.0;
    double scan_promotion_share = total_stats.promotion_bytes > 0
        ? static_cast<double>(task3_profile_stats.scan_promotion_bytes) / total_stats.promotion_bytes * 100.0
        : 0.0;

    out << "  \"task3_profile\": {\n";
    out << "    \"enabled\": " << (task3_profile_stats.enabled ? "true" : "false") << ",\n";
    out << "    \"scan\": ";
    write_task3_class_stats(task3_profile_stats.scan);
    out << ",\n";
    out << "    \"zipf\": ";
    write_task3_class_stats(task3_profile_stats.zipf);
    out << ",\n";
    out << "    \"scan_promotion_bytes\": " << task3_profile_stats.scan_promotion_bytes << ",\n";
    out << "    \"scan_promotion_share_pct\": " << scan_promotion_share << ",\n";
    out << "    \"scan_promoted_clean_discard_bytes\": " << task3_profile_stats.scan_promoted_clean_discard_bytes << ",\n";
    out << "    \"scan_promoted_clean_discard_ratio_pct\": " << scan_promoted_clean_discard_ratio << ",\n";
    out << "    \"scan_promoted_nand_writebacks\": " << task3_profile_stats.scan_promoted_nand_writebacks << ",\n";
    out << "    \"scan_promoted_nand_writeback_bytes\": " << task3_profile_stats.scan_promoted_nand_writeback_bytes << ",\n";
    out << "    \"scan_promoted_live_bytes_at_end\": "
        << (task3_profile_stats.scan_promotion_bytes -
            task3_profile_stats.scan_promoted_clean_discard_bytes -
            task3_profile_stats.scan_promoted_nand_writeback_bytes) << "\n";
    out << "  },\n";

    out << "  \"nand_capacity\": {\n";
    out << "    \"capacity_bytes\": " << CONFIG.nand_capacity_bytes << ",\n";
    out << "    \"host_logical_dirty_bytes_written\": " << waf_host_logical_dirty_bytes << ",\n";
    out << "    \"logical_write_utilization_pct\": "
        << (CONFIG.nand_capacity_bytes > 0 ? static_cast<double>(waf_host_logical_dirty_bytes) / CONFIG.nand_capacity_bytes * 100.0 : 0.0)
        << "\n";
    out << "  }\n";
    out << "}\n";
}

// --- Victim Cache Helpers ---

void MemoryManager::insert_into_ddr_victim(uint64_t page_id, int slice_index) {
    if (!CONFIG.wde_enabled) return;
    if (ddr_victim_cache[page_id].count(slice_index)) return;

    ddr_victim_cache[page_id].insert(slice_index);
    if (ddr_victim_lru_map.find(page_id) == ddr_victim_lru_map.end()) {
        ddr_victim_lru.push_front(page_id);
        ddr_victim_lru_map[page_id] = ddr_victim_lru.begin();
    }
    ddr_victim_used_bytes += CACHE_LINE_SIZE;
    
    if (page_table.count(page_id)) {
        page_table.at(page_id).placement_map[slice_index] = MemoryTier::HOST_DDR_VICTIM;
    }
}

void MemoryManager::insert_into_cxl_victim(uint64_t page_id, int slice_index) {
    if (!CONFIG.wde_enabled) return;
    if (cxl_victim_cache[page_id].count(slice_index)) return;

    cxl_victim_cache[page_id].insert(slice_index);
    if (cxl_victim_lru_map.find(page_id) == cxl_victim_lru_map.end()) {
        cxl_victim_lru.push_front(page_id);
        cxl_victim_lru_map[page_id] = cxl_victim_lru.begin();
    }
    cxl_victim_used_bytes += CACHE_LINE_SIZE;

    if (page_table.count(page_id)) {
        page_table.at(page_id).placement_map[slice_index] = MemoryTier::CXL_CACHE_VICTIM;
    }
}

void MemoryManager::evict_from_ddr_victim(uint64_t protected_page_id) {
    if (!CONFIG.wde_enabled) return;
    if (ddr_victim_lru.empty()) return;

    uint64_t page_id = ddr_victim_lru.back();
    auto& slices = ddr_victim_cache[page_id];

    // Create a copy of slices
    std::vector<int> slices_to_evict(slices.begin(), slices.end());
    
    // Check for dirty slices
    bool has_dirty_slices = false;
    if (page_table.count(page_id)) {
        auto& page_meta = page_table.at(page_id);
        for (int slice_index : slices_to_evict) {
            if (page_meta.dirty_slice_map[slice_index]) {
                has_dirty_slices = true;
                break;
            }
        }
    }

    if (has_dirty_slices) {
        // Optimization: If we have dirty slices, move to CXL to avoid NAND write latency
        uint64_t total_cxl_bytes_needed = slices_to_evict.size() * CACHE_LINE_SIZE;
        size_t cxl_set_index = calculate_set_index(page_id, num_cxl_cache_sets);
        
        // REQUIREMENT (3): Use evict_from_ddr_victim ... degrade to CXL cache corresponding set or NAND
        // Strategy: Try to Insert to CXL Set, making space if needed using smart eviction.
        bool success = make_space_for_cxl_insertion(cxl_set_index, total_cxl_bytes_needed, protected_page_id);
    
        if (success && page_table.count(page_id)) {
             auto& page_meta = page_table.at(page_id);
             
             // Insert to CXL Set
             for (int slice_index : slices_to_evict) {
                 page_meta.placement_map[slice_index] = MemoryTier::CXL_DRAM_CACHE;
                 // Note: Dirty bits remain set (we are moving dirty data to another volatile cache)

                 // 修复Bug：从ddr_victim降级的缓存行，需要加入到recently_demoted_cache_lines中
                 uint64_t cache_line_id = page_id * CACHE_LINES_PER_PAGE + slice_index;
                 recently_demoted_cache_lines.insert(cache_line_id);
             }
             cxl_set_used_bytes[cxl_set_index] += total_cxl_bytes_needed;
             cxl_dram_cache_used_bytes += total_cxl_bytes_needed;
             update_lru_on_access(page_id, cxl_set_index, false);
        } else {
             // Fallback to NAND (Dirty Write Cost) because CXL was full/failed
             std::cerr << "Fatal Error: Failed to make space for CXL insertion. Evicting to NAND." << std::endl;
             exit(1);
            //  if (page_table.count(page_id)) {
            //      auto& page_meta = page_table.at(page_id);
            //      for (int slice_index : slices_to_evict) {
            //          page_meta.placement_map[slice_index] = MemoryTier::CXL_NAND;
            //          if (page_meta.dirty_slice_map[slice_index]) {
            //              periodic_stats.nand_writes++;
            //              periodic_stats.total_latency += CXL_NAND_WRITE_LATENCY;
            //              page_meta.dirty_slice_map.reset(); 
            //          }
            //      }
            //  }
        }
    } else {
        // Optimization: Accesses are Clean. Evict to NAND with NO latency overhead (Logic Write Back).
         if (page_table.count(page_id)) {
             auto& page_meta = page_table.at(page_id);
             for (int slice_index : slices_to_evict) {
                 page_meta.placement_map[slice_index] = MemoryTier::CXL_NAND;
                 // No stats update for clean eviction
             }
             record_task3_scan_clean_discard(page_id, slices_to_evict);
         }
    }
    
    // Clear page from Victim Cache structures
    periodic_stats.demotion_bytes += slices.size() * CACHE_LINE_SIZE;
    ddr_victim_used_bytes -= slices.size() * CACHE_LINE_SIZE;
    ddr_victim_cache.erase(page_id);
    ddr_victim_lru.pop_back();
    ddr_victim_lru_map.erase(page_id);
}

void MemoryManager::evict_from_cxl_victim(uint64_t protected_page_id) {
    if (!CONFIG.wde_enabled) return;
    if (cxl_victim_lru.empty()) return;

    // Find a victim that is NOT the protected_page_id
    uint64_t page_id = -1;
    auto it = cxl_victim_lru.rbegin();
    while (it != cxl_victim_lru.rend()) {
        if (*it != protected_page_id) {
            page_id = *it;
            break;
        }
        ++it;
    }

    if (page_id == -1) {
        std::cerr << "Debug: No victim found for protected page " << protected_page_id << std::endl;
        // 只能驱逐protected_page_id
        page_id = cxl_victim_lru.back();
        it = cxl_victim_lru.rbegin();
    }

    auto& slices = cxl_victim_cache[page_id];
    std::vector<int> slices_to_evict(slices.begin(), slices.end());
    std::vector<int> dirty_slices_to_write;
    std::vector<int> clean_slices_to_discard;

    for (int slice_index : slices_to_evict) {
        if (page_table.count(page_id)) {
            auto& page_meta = page_table.at(page_id);
            page_meta.placement_map[slice_index] = MemoryTier::CXL_NAND;
            if (page_meta.dirty_slice_map[slice_index]) {
                dirty_slices_to_write.push_back(slice_index);
            } else {
                clean_slices_to_discard.push_back(slice_index);
            }
        }
    }

    if (!dirty_slices_to_write.empty() && page_table.count(page_id)) {
        auto& page_meta = page_table.at(page_id);
        periodic_stats.nand_writes++;
        periodic_stats.total_latency += CONFIG.cxl_nand_write_latency_ns;
        record_nand_writeback(page_id, dirty_bytes_in_slices(page_meta, dirty_slices_to_write));
        record_task3_scan_nand_writeback(page_id, dirty_slices_to_write);
        page_meta.dirty_slice_map.reset();
    }
    record_task3_scan_clean_discard(page_id, clean_slices_to_discard);
    
    cxl_victim_used_bytes -= slices.size() * CACHE_LINE_SIZE;
    cxl_victim_cache.erase(page_id);
    // Remove specific page from LRU (it might not be the back one if we skipped)
    // Convert reverse_iterator to iterator for erase: (it.base() - 1)
    cxl_victim_lru.erase(std::next(it).base()); 
    cxl_victim_lru_map.erase(page_id);
}

void MemoryManager::remove_from_victim(uint64_t page_id, int slice_index, bool is_ddr) {
    auto& victim_cache = is_ddr ? ddr_victim_cache : cxl_victim_cache;
    auto& victim_lru = is_ddr ? ddr_victim_lru : cxl_victim_lru;
    auto& victim_lru_map = is_ddr ? ddr_victim_lru_map : cxl_victim_lru_map;
    auto& used_bytes = is_ddr ? ddr_victim_used_bytes : cxl_victim_used_bytes;

    if (victim_cache.count(page_id) && victim_cache[page_id].count(slice_index)) {
        victim_cache[page_id].erase(slice_index);
        used_bytes -= CACHE_LINE_SIZE;
        
        if (victim_cache[page_id].empty()) {
            victim_cache.erase(page_id);
            if (victim_lru_map.count(page_id)) {
                victim_lru.erase(victim_lru_map[page_id]);
                victim_lru_map.erase(page_id);
            }
        }
    }
}

void MemoryManager::resurrect_from_victim(uint64_t page_id, int slice_index, bool is_ddr) {
    if (!CONFIG.wde_enabled) return;
    // REQUIREMENT (1): Resurrect ALL slices of the page from the victim cache.
    auto& victim_cache = is_ddr ? ddr_victim_cache : cxl_victim_cache;
    if (victim_cache.find(page_id) == victim_cache.end()) return;

    // Get all slices currently in the victim cache
    auto& slices = victim_cache[page_id];
    std::vector<int> slices_to_resurrect(slices.begin(), slices.end());

    size_t set_index = calculate_set_index(page_id, is_ddr ? num_ddr_sets : num_cxl_cache_sets);
    auto& set_used_bytes = is_ddr ? ddr_set_used_bytes : cxl_set_used_bytes;
    auto& bytes_per_set = is_ddr ? ddr_bytes_per_set : cxl_bytes_per_set;
    auto& lru_sets = is_ddr ? ddr_lru_sets : cxl_dram_cache_lru_sets;

    uint64_t bytes_needed = slices_to_resurrect.size() * CACHE_LINE_SIZE;
    
    // Ensure space for ALL slices
    // Note: We might be moving multiple slices. 
    // If the set is nearly full, we might need to evict multiple victims.
    
    // Safety check loop
    while (set_used_bytes[set_index] + bytes_needed > bytes_per_set) {
         uint64_t victim_page_id = find_victim_in_set_cflru(set_index, lru_sets);
         if (victim_page_id == -1) {
             // Should not happen unless set is locked? Forced exit.
             std::cerr << "FATAL ERROR: Set full during resurrection, no victim." << std::endl;
             exit(1);
         }
         
         // Move victim to Victim Cache (Swap logic) or Evict
         // Ideally use move_existing_slices_to_victim which handles the "Swap" to victim cache
         move_existing_slices_to_victim(victim_page_id, is_ddr);
         
         // If we moved the victim to victim cache, space is freed in Set.
         // Loop continues to check if we have enough space for ALL slices.
    }

    // Now we have space. Move slices from Victim to Set.
    for (int idx : slices_to_resurrect) {
        remove_from_victim(page_id, idx, is_ddr);
        
        if (page_table.count(page_id)) {
            page_table.at(page_id).placement_map[idx] = is_ddr ? MemoryTier::HOST_DDR : MemoryTier::CXL_DRAM_CACHE;
        }
        
        if (is_ddr) {
            host_ddr_used_bytes += CACHE_LINE_SIZE;
            ddr_set_used_bytes[set_index] += CACHE_LINE_SIZE;
        } else {
            cxl_dram_cache_used_bytes += CACHE_LINE_SIZE;
            cxl_set_used_bytes[set_index] += CACHE_LINE_SIZE;
        }
    }
    
    update_lru_on_access(page_id, set_index, is_ddr);
}
void MemoryManager::move_existing_slices_to_victim(uint64_t pid, bool is_ddr) {
    if (page_table.find(pid) == page_table.end()) return;
    if (!CONFIG.wde_enabled) {
        if (is_ddr) {
            demote_page_from_ddr(pid);
        } else {
            evict_page_from_cxl_cache(pid);
        }
        return;
    }
    auto& pm = page_table.at(pid);
    size_t set_idx = calculate_set_index(pid, is_ddr ? num_ddr_sets : num_cxl_cache_sets);
    
    // Add to Victim LRU (Page Level) if not present
    auto& victim_lru = is_ddr ? ddr_victim_lru : cxl_victim_lru;
    auto& victim_lru_map = is_ddr ? ddr_victim_lru_map : cxl_victim_lru_map;
    
    if (victim_lru_map.find(pid) == victim_lru_map.end()) {
        victim_lru.push_front(pid);
        victim_lru_map[pid] = victim_lru.begin();
    }

    auto& victim_cache = is_ddr ? ddr_victim_cache : cxl_victim_cache;
    auto& victim_used = is_ddr ? ddr_victim_used_bytes : cxl_victim_used_bytes;
    auto& set_used = is_ddr ? ddr_set_used_bytes : cxl_set_used_bytes;
    uint64_t& host_used = is_ddr ? host_ddr_used_bytes : cxl_dram_cache_used_bytes;

    // Merged Loop: Identify and Move Slices
    for (int i = 0; i < CACHE_LINES_PER_PAGE; ++i) {
        bool move = false;
        if (is_ddr) {
            if (pm.placement_map[i] == MemoryTier::HOST_DDR) move = true;
        } else {
            if (pm.placement_map[i] == MemoryTier::CXL_DRAM_CACHE) move = true;
        }

        if (move) {
            if (victim_cache[pid].insert(i).second) { // set的insert操作返回值std::pair<iterator, bool>
                 victim_used += CACHE_LINE_SIZE;
            }
            if (is_ddr) pm.placement_map[i] = MemoryTier::HOST_DDR_VICTIM;
            else pm.placement_map[i] = MemoryTier::CXL_CACHE_VICTIM;

            host_used -= CACHE_LINE_SIZE;
            if (set_used[set_idx] >= CACHE_LINE_SIZE) set_used[set_idx] -= CACHE_LINE_SIZE;
            else set_used[set_idx] = 0;
        }
    }

    // CRITICAL FIX: Remove from Set LRU to prevent infinite loops (Ghost Victims)
    if (is_ddr) {
        if (ddr_map.find(pid) != ddr_map.end()) {
            auto it = ddr_map[pid];
            ddr_lru_sets[set_idx].erase(it);
            ddr_map.erase(pid);
        }
    } else {
        if (cxl_dram_cache_map.find(pid) != cxl_dram_cache_map.end()) {
            auto it = cxl_dram_cache_map[pid];
            cxl_dram_cache_lru_sets[set_idx].erase(it);
            cxl_dram_cache_map.erase(pid);
        }
    }
}
