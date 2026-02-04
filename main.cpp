#include <iostream>
#include <fstream>
#include <string>
#include <sstream>
#include <vector>
#include "types.h"
#include "HardwareProfiler.h"
#include "MemoryManager.h"

bool parse_line(const std::string& line, MemoryAccess& access) {
    std::stringstream ss(line);
    uint64_t ignored, length;
    int type;
    ss >> access.timestamp >> ignored >> access.address >> length >> type;
    if (ss.fail()) return false; 

    access.is_write = (type == 0); 
    access.page_id = access.address / PAGE_SIZE_BYTES; 
    access.cache_line_offset = (access.address % PAGE_SIZE_BYTES) / CACHE_LINE_SIZE; 
    return true;
}

// Global variables
uint64_t HOST_DDR_SIZE_BYTES;
uint64_t CXL_DRAM_CACHE_SIZE_BYTES;
int CFLRU_ASSOCIATIVITY;

int main(int argc, char* argv[]) {
    if (argc != 5) {
        std::cerr << "Usage: " << argv[0] << " <trace_file_path> <host_size_mb> <cxl_size_mb> <cflru_assoc>" << std::endl;
        return 1;
    }

    std::string trace_file = argv[1];
    uint64_t host_size_mb = std::stoull(argv[2]);
    uint64_t cxl_size_mb = std::stoull(argv[3]);
    CFLRU_ASSOCIATIVITY = std::stoi(argv[4]);

    HOST_DDR_SIZE_BYTES = host_size_mb * 1024 * 1024;
    CXL_DRAM_CACHE_SIZE_BYTES = cxl_size_mb * 1024 * 1024;

    std::cout << "Configuration:" << std::endl;
    std::cout << "  Trace File: " << trace_file << std::endl;
    std::cout << "  Host DDR Size: " << host_size_mb << " MB (" << HOST_DDR_SIZE_BYTES << " bytes)" << std::endl;
    std::cout << "  CXL Cache Size: " << cxl_size_mb << " MB (" << CXL_DRAM_CACHE_SIZE_BYTES << " bytes)" << std::endl;
    std::cout << "  CFLRU Associativity: " << CFLRU_ASSOCIATIVITY << std::endl;

    std::ifstream infile(trace_file);
    if (!infile) {
        std::cerr << "Error: Cannot open trace file " << trace_file << std::endl;
        return 1;
    }

    HardwareProfiler profiler;
    MemoryManager memory_manager(profiler);

    std::string line;
    MemoryAccess access;
    uint64_t line_count = 0;

    uint64_t next_migration_execution_time = 0; 
    uint64_t next_thr_update_time = 0;          
    uint64_t next_profiler_epoch_time = 0;      

    std::cout << "Starting PSPMem simulation with trace file: " << trace_file << std::endl;

    while (std::getline(infile, line)) {
        line_count++;
        if (!parse_line(line, access)) {
            continue;
        }

        if (line_count == 1) {
            next_migration_execution_time = access.timestamp + MIGRATION_INTERVAL_NS;
            next_thr_update_time = access.timestamp + THR_UPDATE_INTERVAL_NS;
            next_profiler_epoch_time = access.timestamp + PROFILER_EPOCH_INTERVAL_NS;
        }

        memory_manager.handle_access(access);

        if (access.timestamp >= next_migration_execution_time) {
            memory_manager.execute_migration(access.timestamp);
            next_migration_execution_time += MIGRATION_INTERVAL_NS;
        }

        if (access.timestamp >= next_thr_update_time) {
            memory_manager.update_hotness_threshold_and_policy(access.timestamp);
            next_thr_update_time += THR_UPDATE_INTERVAL_NS;
        }
        
        if (access.timestamp >= next_profiler_epoch_time) {
            profiler.end_epoch();
            next_profiler_epoch_time += PROFILER_EPOCH_INTERVAL_NS;
        }

        // if (line_count % 20000000 == 0) memory_manager.print_final_stats();
    }
    // Final update for cache line statistics to catch remaining records
    profiler.update_cache_line_statistics(access.timestamp);
    // Final update for hotness threshold and statistics to catch remaining records
    memory_manager.update_hotness_threshold_and_policy(access.timestamp);
    memory_manager.print_final_stats(); 
    return 0;
}