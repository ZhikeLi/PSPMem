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

int main(int argc, char* argv[]) {
    if (argc != 2) {
        std::cerr << "Usage: " << argv[0] << " <trace_file_path>" << std::endl;
        return 1;
    }

    std::string trace_file = argv[1];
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

        if (line_count % 20000000 == 0) memory_manager.print_final_stats();
    }
    
    memory_manager.print_final_stats(); 
    return 0;
}