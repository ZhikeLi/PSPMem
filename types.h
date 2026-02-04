#ifndef TYPES_H
#define TYPES_H

#include <cstdint>
#include <vector>
#include <map>
#include <bitset>
#include <unordered_set>
#include <sstream>
#include <iomanip>

// Core Constants

// Memory Tier Parameters
constexpr double HOST_DDR_READ_LATENCY = 100.0;
constexpr double HOST_DDR_WRITE_LATENCY = 110.0;
constexpr double CXL_DRAM_READ_LATENCY = 300.0;
constexpr double CXL_DRAM_WRITE_LATENCY = 330.0;
constexpr double CXL_NAND_READ_LATENCY = 75000.0;
constexpr double CXL_NAND_WRITE_LATENCY = 900000.0;

// Memory Capacity Definitions
extern uint64_t HOST_DDR_SIZE_BYTES; // Host DDR capacity
extern uint64_t CXL_DRAM_CACHE_SIZE_BYTES; // DRAM cache capacity within CXL-SSD

// Page and slice parameters
constexpr uint64_t PAGE_SIZE_BYTES = 4096;      // Page size: 4KB
constexpr uint64_t CACHE_LINE_SIZE = 64;        // Cache line size: 64B
constexpr int CACHE_LINES_PER_PAGE = PAGE_SIZE_BYTES / CACHE_LINE_SIZE; // Number of cache lines per page (64)

// Cache Line Set Parameters
constexpr int CACHE_LINE_SET_SIZE_EXPONENT = 6; // Adjustable parameter n
constexpr int CACHE_LINES_PER_SET = CACHE_LINES_PER_PAGE >> CACHE_LINE_SET_SIZE_EXPONENT;
constexpr int CACHE_LINE_SETS_PER_PAGE = 1 << CACHE_LINE_SET_SIZE_EXPONENT;

// MAP parameters
constexpr int CMS_W = 320; // Count-Min Sketch depth
constexpr int CMS_D = 2;     // Count-Min Sketch width

// SAM parameters
constexpr uint64_t mul = 10;
constexpr double NEOMEM_P_MIN = 0.0001;     // lower bound of p
constexpr double NEOMEM_P_MAX = 1; // 0.0156 * 10; // upper bound of p
constexpr double P_INIT = 0.005;     // initial value of p
constexpr double k0 = 2.0;         // hyperparameter for access count confidence adjustment
constexpr double k1 = 2.0;        // hyperparameter for bandwidth density ratio adjustment
constexpr double k2 = 2.0;         // hyperparameter for ping-pong effect adjustment
constexpr double ACTIVITY_THRESHOLD_LINES = 5000.0; // threshold
constexpr uint64_t MIGRATION_QUOTA_BYTES_PER_SEC = 256 * 1024 * 1024; // migration quota
constexpr uint64_t MIGRATION_INTERVAL_NS = 1ULL * 10 * 1000 * 1000; // migration execution interval: 10ms
constexpr uint64_t THR_UPDATE_INTERVAL_NS = 1ULL * 10 * mul * 1000 * 1000; // threshold update interval
constexpr uint64_t PROFILER_EPOCH_INTERVAL_NS = 1ULL * 1000 * 1000 * 1000;    // profiling interval
constexpr uint64_t CACHE_LINE_STATS_INTERVAL_NS = 1ULL * 1000 * 1000 * 1000;  // cache line statistics interval: 1s

// Migration budget and candidate pool size
constexpr int PROMOTION_BUDGET_PAGES = 8192 * 5;     
constexpr int TOP_K_CANDIDATE_POOL_SIZE = PROMOTION_BUDGET_PAGES;
constexpr int PROMOTION_BUDGET_CACHE_LINES = 41943 * mul; 

// CFLRU algorithm parameters
extern int CFLRU_ASSOCIATIVITY;
constexpr int CFLRU_CLEAN_EVICTION_RANGE = 1000;

// Core Data Structures

enum class MemoryTier { HOST_DDR, CXL_DRAM_CACHE, CXL_NAND, HOST_DDR_VICTIM, CXL_CACHE_VICTIM };

struct MemoryAccess {
    uint64_t timestamp;         
    uint64_t address;           
    bool is_write;              
    uint64_t page_id;           
    int cache_line_offset;      
};

enum class DirtyLocation {
    NONE,           
    DDR_ONLY,       
    CXL_ONLY,       
    DDR_AND_CXL     
};

struct PageMetadata {
    uint64_t page_id;                                       
    std::vector<MemoryTier> placement_map;                  
    std::bitset<CACHE_LINES_PER_PAGE> dirty_slice_map;      
    uint64_t last_access_timestamp;                         

    PageMetadata(uint64_t id, uint64_t ts)
        : page_id(id),
          placement_map(CACHE_LINES_PER_PAGE, MemoryTier::CXL_NAND), 
          last_access_timestamp(ts) {}
    
    bool is_dirty() const {
        return dirty_slice_map.any();
    }

    DirtyLocation get_dirty_location() const {
        if (!is_dirty()) return DirtyLocation::NONE;

        bool has_ddr_dirty_slice = false;
        bool has_cxl_dirty_slice = false;

        for (int i = 0; i < CACHE_LINES_PER_PAGE; ++i) {
            if (dirty_slice_map[i]) {
                if (placement_map[i] == MemoryTier::HOST_DDR || placement_map[i] == MemoryTier::HOST_DDR_VICTIM) {
                    has_ddr_dirty_slice = true;
                } else if (placement_map[i] == MemoryTier::CXL_DRAM_CACHE || placement_map[i] == MemoryTier::CXL_CACHE_VICTIM) {
                    has_cxl_dirty_slice = true;
                }
            }
            if (has_ddr_dirty_slice && has_cxl_dirty_slice) break;
        }

        if (has_ddr_dirty_slice && has_cxl_dirty_slice) return DirtyLocation::DDR_AND_CXL;
        else if (has_ddr_dirty_slice) return DirtyLocation::DDR_ONLY;
        else if (has_cxl_dirty_slice) return DirtyLocation::CXL_ONLY;
        else return DirtyLocation::NONE;
    }

    bool has_ddr_dirty_slices() const {
        for (int i = 0; i < CACHE_LINES_PER_PAGE; ++i) {
            if (dirty_slice_map[i] && (placement_map[i] == MemoryTier::HOST_DDR || placement_map[i] == MemoryTier::HOST_DDR_VICTIM)) return true;
        }
        return false;
    }

    bool has_cxl_cache_dirty_slices() const {
        for (int i = 0; i < CACHE_LINES_PER_PAGE; ++i) {
            if (dirty_slice_map[i] && (placement_map[i] == MemoryTier::CXL_DRAM_CACHE || placement_map[i] == MemoryTier::CXL_CACHE_VICTIM)) return true;
        }
        return false;
    }
};

struct Statistics {
    uint64_t lines_processed = 0;           
    uint64_t read_reqs = 0;                 
    uint64_t write_reqs = 0;                
    double total_latency = 0.0;             
    uint64_t ddr_hit_count = 0;             
    uint64_t cxl_dram_cache_hit_count = 0;  
    uint64_t nand_reads = 0;                
    uint64_t nand_writes = 0;               
    uint64_t promotion_bytes = 0;           
    uint64_t demotion_bytes = 0;            
    uint64_t demotion_pages = 0;            // Number of dirty page write-backs demoted from DDR
    uint64_t ddr_bytes_accessed = 0;        
    uint64_t cxl_cache_bytes_accessed = 0;        

    uint64_t unique_pages_accessed = 0;     
    uint64_t cache_lines_promoted = 0;      
    uint64_t unique_cache_lines_accessed = 0; 
    
    // Dirty page tracking parameters
    uint64_t ddr_dirty_pages = 0;           
    uint64_t cxl_dirty_pages = 0;           
    uint64_t total_dirty_pages = 0;         

    void reset_periodic() {
        lines_processed = read_reqs = write_reqs = 0;
        ddr_hit_count = cxl_dram_cache_hit_count = 0;
        nand_reads = nand_writes = promotion_bytes = demotion_bytes = demotion_pages = 0;
        ddr_bytes_accessed = cxl_cache_bytes_accessed = 0;
        total_latency = 0.0;
        unique_pages_accessed = 0;
        cache_lines_promoted = 0;
        unique_cache_lines_accessed = 0;
        ddr_dirty_pages = cxl_dirty_pages = total_dirty_pages = 0;
    }
};

#endif // TYPES_H