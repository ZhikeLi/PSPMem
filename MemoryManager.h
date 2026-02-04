#ifndef MEMORY_MANAGER_H
#define MEMORY_MANAGER_H

#include "types.h"
#include "HardwareProfiler.h"
#include <unordered_map>
#include <list>
#include <unordered_set>
#include <bitset>
#include <vector>

class MemoryManager {
public:
    MemoryManager(HardwareProfiler& profiler);

    double handle_access(const MemoryAccess& access);
    void update_hotness_threshold_and_policy(uint64_t current_timestamp);
    void execute_migration(uint64_t current_timestamp);
    void print_final_stats();

private:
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

    // 快速定位页面在LRU列表中的位置
    std::unordered_map<uint64_t, std::list<uint64_t>::iterator> ddr_map;
    std::unordered_map<uint64_t, std::list<uint64_t>::iterator> cxl_dram_cache_map;

    Statistics periodic_stats; 
    Statistics total_stats;    
    bool stats_header_printed; 

    std::unordered_set<uint64_t> periodic_unique_pages;
    std::unordered_set<uint64_t> total_unique_pages;
    std::unordered_set<uint64_t> periodic_unique_cache_lines;
    std::unordered_set<uint64_t> total_unique_cache_lines;

    // NeoMem策略状态
    double current_p;
    uint32_t current_hotness_threshold;
    uint64_t promoted_cache_lines_in_epoch;
    uint64_t ping_pong_cache_lines_in_epoch;
    std::unordered_set<uint64_t> recently_demoted_cache_lines;

    // --- 内部辅助函数 ---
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
    void demote_page_from_ddr(uint64_t page_id, uint64_t protected_page_id = -1);
    void evict_page_from_cxl_cache(uint64_t page_id);
    void load_page_from_nand(PageMetadata& page_meta, const MemoryAccess& access);
    
    void update_dirty_page_stats();
};

#endif // MEMORY_MANAGER_H