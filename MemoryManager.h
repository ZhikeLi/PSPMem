#ifndef MEMORY_MANAGER_H
#define MEMORY_MANAGER_H

#include "types.h"
#include "HardwareProfiler.h"
#include <unordered_map>
#include <list>
#include <unordered_set>
#include <bitset>
#include <vector>
#include <map>


class MemoryManager {
public:
    MemoryManager(HardwareProfiler& profiler);

    void handle_access(const MemoryAccess& access);
    void update_hotness_threshold_and_policy(uint64_t current_timestamp);
    void execute_migration(uint64_t current_timestamp);
    void print_final_stats();
    void write_stats_json(const std::string& path) const;

private:
    struct ThresholdSeriesSample {
        uint64_t timestamp_ns;
        double bdr_cxl;
        double pps_percent;
        double p_percent;
        uint32_t theta;
        uint64_t accesses;
        uint64_t promotion_bytes;
        double migration_rate_bytes_per_sec;
        bool migration_rate_over_quota;
    };

    struct SrtSeriesSample {
        uint64_t timestamp_ns;
        uint64_t entries;
        uint64_t sram_bytes;
    };

    struct Task3ClassStats {
        uint64_t accesses = 0;
        uint64_t ddr_hits = 0;
        uint64_t cxl_hits = 0;
        uint64_t nand_misses = 0;
        double total_latency_ns = 0.0;
    };

    struct Task3ProfileStats {
        bool enabled = false;
        Task3ClassStats scan;
        Task3ClassStats zipf;
        uint64_t scan_promotion_bytes = 0;
        uint64_t scan_promoted_clean_discard_bytes = 0;
        uint64_t scan_promoted_nand_writebacks = 0;
        uint64_t scan_promoted_nand_writeback_bytes = 0;
    };

    HardwareProfiler& hw_profiler; 

    // 全局页表
    std::unordered_map<uint64_t, PageMetadata> page_table;

    // 统计用的内存使用量 (仅用于报告)
    uint64_t host_ddr_used_bytes;
    uint64_t cxl_dram_cache_used_bytes;

    // --- 组关联CFLRU替换策略所需的数据结构 ---
    size_t num_ddr_sets; 
    size_t num_cxl_cache_sets; 

    // 组容量限制 (Bytes)
    uint64_t ddr_bytes_per_set;
    uint64_t cxl_bytes_per_set;

    // 每个Set的LRU列表
    std::vector<std::list<uint64_t>> ddr_lru_sets;
    std::vector<std::list<uint64_t>> cxl_dram_cache_lru_sets;

    // 每个Set的已用字节数 - 新增
    std::vector<uint64_t> ddr_set_used_bytes;
    std::vector<uint64_t> cxl_set_used_bytes;

    // --- Victim Cache Data Structures ---
    // PageID -> Set of CacheLineOffsets in Victim Cache
    std::unordered_map<uint64_t, std::unordered_set<int>> ddr_victim_cache;
    std::unordered_map<uint64_t, std::unordered_set<int>> cxl_victim_cache;

    // LRU Lists for Victim Cache: stores PageID
    std::list<uint64_t> ddr_victim_lru;
    std::list<uint64_t> cxl_victim_lru;

    // Map to quickly find iterator in LRU list: PageID -> Iterator
    std::unordered_map<uint64_t, std::list<uint64_t>::iterator> ddr_victim_lru_map;
    std::unordered_map<uint64_t, std::list<uint64_t>::iterator> cxl_victim_lru_map;

    // Victim Cache Usage
    uint64_t ddr_victim_used_bytes;
    uint64_t cxl_victim_used_bytes;

    // 快速定位页面在LRU列表中的位置
    std::unordered_map<uint64_t, std::list<uint64_t>::iterator> ddr_map;
    std::unordered_map<uint64_t, std::list<uint64_t>::iterator> cxl_dram_cache_map;

    Statistics periodic_stats; 
    Statistics total_stats;    
    bool stats_header_printed; 

    std::unordered_set<uint64_t> periodic_unique_pages;
    std::unordered_set<uint64_t> periodic_unique_cache_lines;
    uint64_t total_unique_cache_lines_count;

    // NeoMem策略状态
    double current_p;
    uint32_t current_hotness_threshold;
    uint64_t promoted_cache_lines_in_epoch;
    uint64_t ping_pong_cache_lines_in_epoch;
    std::unordered_set<uint64_t> recently_demoted_cache_lines;
    
    // 诊断计数器：用于定期输出调试信息
    uint64_t threshold_update_counter;
    std::map<uint64_t, uint64_t> latency_histogram_ns;
    std::vector<ThresholdSeriesSample> threshold_series;
    std::vector<SrtSeriesSample> srt_series;
    uint64_t srt_peak_entries;
    uint64_t srt_sample_entries_sum;
    uint64_t promotion_events;
    std::map<uint64_t, uint64_t> promotion_slice_histogram;
    std::unordered_map<uint64_t, uint64_t> promotion_events_by_page;
    uint64_t ping_pong_repromotion_bytes;
    uint64_t demotion_full_page_writebacks;
    uint64_t waf_host_logical_dirty_bytes;
    std::map<uint64_t, uint64_t> waf_device_program_bytes_by_internal_page;
    Task3ProfileStats task3_profile_stats;
    std::unordered_map<uint64_t, std::bitset<CACHE_LINES_PER_PAGE>> task3_live_scan_promoted_slices;

    // Statistics for each threshold update cycle
    struct ThresholdUpdateStats {
        uint64_t timestamp;
        std::unordered_map<uint32_t, uint64_t> freq_page_counts; // <Frequency, PageCount>
        std::unordered_map<size_t, uint64_t> lines_page_counts;   // <CacheLineCount, PageCount>
    };
    std::vector<ThresholdUpdateStats> threshold_update_history;

    // --- 内部辅助函数 ---
    size_t calculate_set_index(uint64_t page_id, size_t num_sets) const; // 新增：优化的哈希计算函数
    void update_lru_on_access(uint64_t page_id, size_t set_index, bool is_ddr);
    void update_lru_on_eviction(uint64_t page_id, size_t set_index, bool is_ddr);
    
    // 在特定Set中寻找牺牲者 (Local CFLRU)
    uint64_t find_victim_in_set_cflru(size_t set_index, const std::vector<std::list<uint64_t>>& lru_sets, uint64_t protected_page_id = -1);
    
    int get_cache_line_set_index(int cache_line_offset) const;
    std::pair<int, int> get_cache_line_set_range(int set_index) const;
    bool is_cache_line_set_accessed(uint64_t page_id, int set_index, 
                                   const std::bitset<CACHE_LINES_PER_PAGE>& slice_to_promote) const;
    
    void promote_slice(uint64_t page_id, const std::bitset<CACHE_LINES_PER_PAGE>& slice_to_promote);
    void add_to_lru_back(uint64_t page_id, size_t set_index, bool is_ddr);
    bool make_space_for_cxl_insertion(uint64_t set_index, uint64_t bytes_needed, uint64_t protected_page_id);
    bool make_space_for_ddr_insertion(uint64_t set_index, uint64_t bytes_needed, uint64_t protected_page_id);
    void demote_page_from_ddr(uint64_t page_id, uint64_t protected_page_id = -1);
    void evict_page_from_cxl_cache(uint64_t page_id);
    void load_page_from_nand(PageMetadata& page_meta, const MemoryAccess& access);
    void invalidate_cxl_resident_slices(uint64_t page_id, PageMetadata& page_meta);
    
    void update_dirty_page_stats();
    uint64_t current_srt_entries() const;
    uint64_t total_unique_pages_accessed() const;
    uint64_t total_unique_cache_lines_accessed() const;
    void update_total_unique_stats();
    void update_srt_peak();
    void record_srt_sample(uint64_t current_timestamp);
    void record_access_latency(double latency);
    uint64_t latency_percentile(double percentile) const;
    void record_threshold_sample(uint64_t timestamp, double bdr_cxl, double pps_percent, double p_percent,
                                 uint32_t theta, uint64_t promotion_bytes, double migration_rate_bytes_per_sec,
                                 bool migration_rate_over_quota);
    void record_promotion_event(uint64_t page_id, uint64_t promoted_slices);
    void record_nand_writeback(uint64_t page_id, uint64_t logical_dirty_bytes);
    uint64_t dirty_bytes_in_slices(const PageMetadata& page_meta, const std::vector<int>& slices) const;
    uint64_t device_program_bytes(uint64_t page_id, uint64_t logical_dirty_bytes, uint64_t internal_page_bytes) const;
    bool task3_is_scan_address(uint64_t address) const;
    bool task3_is_zipf_address(uint64_t address) const;
    bool task3_is_scan_page(uint64_t page_id) const;
    void record_task3_access(const MemoryAccess& access, double latency, bool ddr_hit, bool cxl_hit, bool nand_miss);
    void record_task3_scan_promotion(uint64_t page_id, const std::vector<int>& slice_indices);
    void record_task3_scan_clean_discard(uint64_t page_id, const std::vector<int>& slice_indices);
    void record_task3_scan_nand_writeback(uint64_t page_id, const std::vector<int>& slice_indices);

    // --- Victim Cache Helpers ---
    void insert_into_ddr_victim(uint64_t page_id, int slice_index);
    void insert_into_cxl_victim(uint64_t page_id, int slice_index);
    void evict_from_ddr_victim(uint64_t protected_page_id = -1);
    void evict_from_cxl_victim(uint64_t protected_page_id = -1);
    void remove_from_victim(uint64_t page_id, int slice_index, bool is_ddr);
    void resurrect_from_victim(uint64_t page_id, int slice_index, bool is_ddr);
    void move_existing_slices_to_victim(uint64_t page_id, bool is_ddr);
};

#endif // MEMORY_MANAGER_H
