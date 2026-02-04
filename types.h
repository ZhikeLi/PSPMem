#ifndef TYPES_H
#define TYPES_H

#include <cstdint>
#include <vector>
#include <map>
#include <bitset>
#include <unordered_set>
#include <sstream>
#include <iomanip>

// =================================================================
// 核心常量定义 (Core Constants)
// =================================================================

// 内存层级参数 (Memory Tier Parameters)
constexpr double HOST_DDR_READ_LATENCY = 100.0;
constexpr double HOST_DDR_WRITE_LATENCY = 110.0;
constexpr double CXL_DRAM_READ_LATENCY = 300.0;
constexpr double CXL_DRAM_WRITE_LATENCY = 330.0;
constexpr double CXL_NAND_READ_LATENCY = 75000.0;
constexpr double CXL_NAND_WRITE_LATENCY = 900000.0;

// 内存容量定义 (Memory Capacity Definitions)
// 已更新为用户指定的 24MB 和 40MB
constexpr uint64_t HOST_DDR_SIZE_BYTES = 1ULL * 32 * 1024 * 1024; // 主机DDR容量: 24 MB
constexpr uint64_t CXL_DRAM_CACHE_SIZE_BYTES = 1ULL * 32 * 1024 * 1024; // CXL-SSD内DRAM缓存容量: 40 MB

// 页面与切片参数
constexpr uint64_t PAGE_SIZE_BYTES = 4096;      // 页面大小: 4KB
constexpr uint64_t CACHE_LINE_SIZE = 64;        // 缓存行大小: 64B
constexpr int CACHE_LINES_PER_PAGE = PAGE_SIZE_BYTES / CACHE_LINE_SIZE; // 每页包含的缓存行数量 (64)

// 缓存行集参数 (Cache Line Set Parameters)
constexpr int CACHE_LINE_SET_SIZE_EXPONENT = 6; // 可调整参数n
constexpr int CACHE_LINES_PER_SET = CACHE_LINES_PER_PAGE >> CACHE_LINE_SET_SIZE_EXPONENT;
constexpr int CACHE_LINE_SETS_PER_PAGE = 1 << CACHE_LINE_SET_SIZE_EXPONENT;

// MAP 参数
constexpr int CMS_D = 40960; // Count-Min Sketch 深度
constexpr int CMS_W = 2;     // Count-Min Sketch 宽度

// SAM 参数
constexpr uint64_t mul = 10;
constexpr double NEOMEM_P_MIN = 0.0001;     // p的下界
constexpr double NEOMEM_P_MAX = 0.0156 * 5; // p的上界
constexpr double P_INIT = 0.001;     // p的初始值
constexpr double k0 = 2.0;         // 访问量统计置信度调整超参数
constexpr double k1 = 1.0;        // 带宽密度比调整超参数
constexpr double k2 = 1.0;         // 乒乓效应调整超参数
constexpr double ACTIVITY_THRESHOLD_LINES = 5000.0; // 阈值
constexpr uint64_t MIGRATION_QUOTA_BYTES_PER_SEC = 256 * 1024 * 1024; // 迁移配额
constexpr uint64_t MIGRATION_INTERVAL_NS = 1ULL * 10 * 1000 * 1000; // 迁移执行周期: 10ms
constexpr uint64_t THR_UPDATE_INTERVAL_NS = 1ULL * 10 * mul * 1000 * 1000; // 阈值更新周期
constexpr uint64_t PROFILER_EPOCH_INTERVAL_NS = 1ULL * 1000 * 1000 * 1000;    // 剖析周期

// 迁移预算与候选池大小
constexpr int PROMOTION_BUDGET_PAGES = 8192 * 3;     
constexpr int TOP_K_CANDIDATE_POOL_SIZE = PROMOTION_BUDGET_PAGES; 
constexpr int PROMOTION_BUDGET_CACHE_LINES = 41943 * mul; 

// CFLRU 算法参数
constexpr int CFLRU_ASSOCIATIVITY = 16;
constexpr int CFLRU_CLEAN_EVICTION_RANGE = 1000;

// =================================================================
// 核心数据结构 (Core Data Structures)
// =================================================================

enum class MemoryTier { HOST_DDR, CXL_DRAM_CACHE, CXL_NAND };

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
                if (placement_map[i] == MemoryTier::HOST_DDR) {
                    has_ddr_dirty_slice = true;
                } else if (placement_map[i] == MemoryTier::CXL_DRAM_CACHE) {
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
            if (dirty_slice_map[i] && placement_map[i] == MemoryTier::HOST_DDR) return true;
        }
        return false;
    }

    bool has_cxl_cache_dirty_slices() const {
        for (int i = 0; i < CACHE_LINES_PER_PAGE; ++i) {
            if (dirty_slice_map[i] && placement_map[i] == MemoryTier::CXL_DRAM_CACHE) return true;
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
    uint64_t demotion_pages = 0;            // 从DDR降级的脏页写回次数
    uint64_t ddr_bytes_accessed = 0;        
    uint64_t cxl_cache_bytes_accessed = 0;        

    uint64_t unique_pages_accessed = 0;     
    uint64_t cache_lines_promoted = 0;      
    uint64_t unique_cache_lines_accessed = 0; 
    
    // 脏页面追踪参数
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