#include <iostream>
#include <iomanip>
#include <string>

// ==========================================
// Configuration Parameters (Based on USENIX ATC '23)
// ==========================================
// Endurance for TLC NAND Flash (P/E Cycles)
const double ENDURANCE_TLC = 3000.0; 

// Endurance for SLC/ULL NAND Flash (P/E Cycles)
const double ENDURANCE_SLC = 100000.0;

// Device Capacity: 1 TB (1024^4 bytes)
const double CAPACITY_BYTES = 1024.0 * 1024.0 * 1024.0 * 1024.0;

// Page Size: 4 KB
const double PAGE_SIZE_BYTES = 4096.0;

// Time Conversion Constants
const double NS_PER_SEC = 1e9;
const double SEC_PER_YEAR = 365.0 * 24.0 * 3600.0;

/*
Workload parameters:
bp: 0 12090096006 
gprp: 0 22319399094
srp: 0 113124529160
xp: 0 16760289557
yfp: 0 124938473660
*/

int main(int argc, char* argv[]) {
    if (argc != 4) {
        std::cerr << "Usage: " << argv[0] << " <start_time_ns> <end_time_ns> <total_nand_writes>" << std::endl;
        return 1;
    }

    // Input variables
    unsigned long long start_time_ns = 0;
    unsigned long long end_time_ns = 0;
    unsigned long long total_nand_writes = 0;

    try {
        start_time_ns = std::stoull(argv[1]);
        end_time_ns = std::stoull(argv[2]);
        total_nand_writes = std::stoull(argv[3]);
    } catch (const std::exception& e) {
        std::cerr << "Error parsing arguments: " << e.what() << std::endl;
        return 1;
    }

    std::cout << "=== CXL-SSD Lifetime Calculator (Based on ATC '23) ===" << std::endl;

    if (end_time_ns <= start_time_ns) {
        std::cerr << "Error: End time must be greater than start time." << std::endl;
        return 1;
    }

    // 1. Calculate simulation duration (Years)
    double simulation_duration_ns = (double)(end_time_ns - start_time_ns);
    double simulation_duration_years = simulation_duration_ns / NS_PER_SEC / SEC_PER_YEAR;

    // 2. Calculate total written data (Bytes)
    double total_written_bytes = (double)total_nand_writes * PAGE_SIZE_BYTES;

    // 3. Calculate theoretical Total Bytes Written (TBW)
    double tbw_tlc = CAPACITY_BYTES * ENDURANCE_TLC;
    double tbw_slc = CAPACITY_BYTES * ENDURANCE_SLC;

    // 4. Calculate maximum repetitions for this workload
    // Repetitions = TBW / Total Written per Workload
    double repetitions_tlc = tbw_tlc / total_written_bytes;
    double repetitions_slc = tbw_slc / total_written_bytes;

    // 输出结果
    std::cout << "\n------------------------------------------------" << std::endl;
    std::cout << "Simulation Duration: " << std::fixed << std::setprecision(6) << simulation_duration_ns / NS_PER_SEC << " seconds (" 
              << simulation_duration_years << " years)" << std::endl;
    std::cout << "Total Data Written : " << std::setprecision(2) << total_written_bytes / (1024.0 * 1024.0) << " MB" << std::endl;
    std::cout << "------------------------------------------------" << std::endl;
    std::cout << "Max Workload Repetitions (How many times this workload can be run):" << std::endl;
    std::cout << "  [TLC Flash (3K P/E)]: " << "\033[1;32m" << std::scientific << std::setprecision(2) << repetitions_tlc << " Times\033[0m" << std::endl;
    std::cout << "  [SLC/ULL   (100K P/E)]: " << std::scientific << std::setprecision(2) << repetitions_slc << " Times" << std::endl;
    std::cout << "------------------------------------------------" << std::endl;

    return 0;
}