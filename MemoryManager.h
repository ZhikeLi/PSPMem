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

private:
    HardwareProfiler& hw_profiler; 

    // Global page table
    std::unordered_map<uint64_t, PageMetadata> page_table;

    // Memory usage for statistics (reporting only)
    uint64_t host_ddr_used_bytes;
    uint64_t cxl_dram_cache_used_bytes;

    // --- Data structures for set-associative CFLRU replacement policy ---
    size_t num_ddr_sets; 
    size_t num_cxl_cache_sets; 

    // Set capacity limit (Bytes)
    uint64_t ddr_bytes_per_set;
    uint64_t cxl_bytes_per_set;

    // LRU list for each set
    std::vector<std::list<uint64_t>> ddr_lru_sets;
    std::vector<std::list<uint64_t>> cxl_dram_cache_lru_sets;

    // Used bytes for each set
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

    // Page position map to quickly find iterator in LRU list
    std::unordered_map<uint64_t, std::list<uint64_t>::iterator> ddr_map;
    std::unordered_map<uint64_t, std::list<uint64_t>::iterator> cxl_dram_cache_map;

    Statistics periodic_stats; 
    Statistics total_stats;    
    bool stats_header_printed; 

    std::unordered_set<uint64_t> periodic_unique_pages;
    std::unordered_set<uint64_t> total_unique_pages;
    std::unordered_set<uint64_t> periodic_unique_cache_lines;
    std::unordered_set<uint64_t> total_unique_cache_lines;

    // NeoMem policy status
    double current_p;
    uint32_t current_hotness_threshold;
    uint64_t promoted_cache_lines_in_epoch;
    uint64_t ping_pong_cache_lines_in_epoch;
    std::unordered_set<uint64_t> recently_demoted_cache_lines;
    
    // Diagnostic counter: used for periodic debug output
    uint64_t threshold_update_counter;

    // Statistics for each threshold update cycle
    struct ThresholdUpdateStats {
        uint64_t timestamp;
        std::unordered_map<uint32_t, uint64_t> freq_page_counts; // <Frequency, PageCount>
        std::unordered_map<size_t, uint64_t> lines_page_counts;   // <CacheLineCount, PageCount>
    };
    std::vector<ThresholdUpdateStats> threshold_update_history;

    // --- Internal helper functions ---
    size_t calculate_set_index(uint64_t page_id, size_t num_sets) const; // Optimized hash calculation function
    void update_lru_on_access(uint64_t page_id, size_t set_index, bool is_ddr);
    void update_lru_on_eviction(uint64_t page_id, size_t set_index, bool is_ddr);
    
    // Find victim in a specific set (Local CFLRU)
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
    
    void update_dirty_page_stats();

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