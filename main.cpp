#include <iostream>
#include <fstream>
#include <string>
#include <sstream>
#include <vector>
#include <algorithm>
#include <cctype>
#include <stdexcept>
#include "types.h"
#include "HardwareProfiler.h"
#include "MemoryManager.h"

bool parse_line(const std::string& line, MemoryAccess& access) {
    std::stringstream ss(line);
    uint64_t source_id, length;
    int type;
    ss >> access.timestamp >> source_id >> access.address >> length >> type;
    if (ss.fail()) return false; 

    access.source_id = source_id;
    access.is_write = (type == 0); 
    access.page_id = access.address / PAGE_SIZE_BYTES; 
    access.cache_line_offset = (access.address % PAGE_SIZE_BYTES) / CACHE_LINE_SIZE; 
    return true;
}

RuntimeConfig CONFIG;

std::string trim(const std::string& input) {
    size_t begin = 0;
    while (begin < input.size() && std::isspace(static_cast<unsigned char>(input[begin]))) ++begin;
    size_t end = input.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(input[end - 1]))) --end;
    return input.substr(begin, end - begin);
}

std::string normalize_key(std::string key) {
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) {
        if (c == '-') return static_cast<char>('_');
        return static_cast<char>(std::tolower(c));
    });
    return key;
}

bool parse_bool_value(const std::string& value) {
    std::string v = normalize_key(value);
    if (v == "1" || v == "true" || v == "yes" || v == "on") return true;
    if (v == "0" || v == "false" || v == "no" || v == "off") return false;
    throw std::invalid_argument("invalid boolean value: " + value);
}

void apply_config_override(const std::string& raw_key, const std::string& raw_value) {
    const std::string key = normalize_key(trim(raw_key));
    const std::string value = trim(raw_value);

    if (key == "host_ddr_size_bytes") CONFIG.host_ddr_size_bytes = std::stoull(value);
    else if (key == "host_size_mb" || key == "host_ddr_size_mb") CONFIG.host_ddr_size_bytes = std::stoull(value) * 1024ULL * 1024ULL;
    else if (key == "cxl_dram_cache_size_bytes") CONFIG.cxl_dram_cache_size_bytes = std::stoull(value);
    else if (key == "cxl_size_mb" || key == "cxl_dram_cache_size_mb") CONFIG.cxl_dram_cache_size_bytes = std::stoull(value) * 1024ULL * 1024ULL;
    else if (key == "cflru_associativity" || key == "assoc") CONFIG.cflru_associativity = std::stoi(value);
    else if (key == "cache_line_set_size_exponent" || key == "slice_exponent" || key == "n") CONFIG.cache_line_set_size_exponent = std::stoi(value);
    else if (key == "migration_quota_bytes_per_sec") CONFIG.migration_quota_bytes_per_sec = std::stoull(value);
    else if (key == "migration_interval_ns") CONFIG.migration_interval_ns = std::stoull(value);
    else if (key == "thr_update_interval_ns") CONFIG.thr_update_interval_ns = std::stoull(value);
    else if (key == "profiler_epoch_interval_ns") CONFIG.profiler_epoch_interval_ns = std::stoull(value);
    else if (key == "cms_w" || key == "cms_width") CONFIG.cms_w = std::stoi(value);
    else if (key == "cms_d" || key == "cms_depth") CONFIG.cms_d = std::stoi(value);
    else if (key == "cms_counter_bits") CONFIG.cms_counter_bits = std::stoi(value);
    else if (key == "slice_activation_touches") CONFIG.slice_activation_touches = std::stoi(value);
    else if (key == "promotion_confirm_epochs") CONFIG.promotion_confirm_epochs = std::stoi(value);
    else if (key == "promotion_budget_pages") CONFIG.promotion_budget_pages = std::stoi(value);
    else if (key == "top_k_candidate_pool_size" || key == "top_k") CONFIG.top_k_candidate_pool_size = std::stoi(value);
    else if (key == "promotion_budget_cache_lines") CONFIG.promotion_budget_cache_lines = std::stoi(value);
    else if (key == "cflru_clean_eviction_range" || key == "cpsw") CONFIG.cflru_clean_eviction_range = std::stoi(value);
    else if (key == "host_ddr_read_latency_ns") CONFIG.host_ddr_read_latency_ns = std::stod(value);
    else if (key == "host_ddr_write_latency_ns") CONFIG.host_ddr_write_latency_ns = std::stod(value);
    else if (key == "cxl_dram_read_latency_ns") CONFIG.cxl_dram_read_latency_ns = std::stod(value);
    else if (key == "cxl_dram_write_latency_ns") CONFIG.cxl_dram_write_latency_ns = std::stod(value);
    else if (key == "cxl_nand_read_latency_ns") CONFIG.cxl_nand_read_latency_ns = std::stod(value);
    else if (key == "cxl_nand_write_latency_ns") CONFIG.cxl_nand_write_latency_ns = std::stod(value);
    else if (key == "nand_capacity_bytes") CONFIG.nand_capacity_bytes = std::stoull(value);
    else if (key == "srt_lookup_latency_ns") CONFIG.srt_lookup_latency_ns = std::stod(value);
    else if (key == "flash_internal_page_bytes") CONFIG.flash_internal_page_bytes = std::stoull(value);
    else if (key == "wde_enabled") CONFIG.wde_enabled = parse_bool_value(value);
    else if (key == "unique_stats" || key == "unique_stats_enabled") CONFIG.unique_stats_enabled = parse_bool_value(value);
    else if (key == "stats_json" || key == "stats_json_path") CONFIG.stats_json_path = value;
    else if (key == "task3_profile_enabled") CONFIG.task3_profile_enabled = parse_bool_value(value);
    else if (key == "task3_scan_source_id") CONFIG.task3_scan_source_id = std::stoull(value);
    else if (key == "task3_zipf_source_id") CONFIG.task3_zipf_source_id = std::stoull(value);
    else if (key == "task3_scan_start_address") CONFIG.task3_scan_start_address = std::stoull(value);
    else if (key == "task3_scan_end_address") CONFIG.task3_scan_end_address = std::stoull(value);
    else if (key == "task3_zipf_start_address") CONFIG.task3_zipf_start_address = std::stoull(value);
    else if (key == "task3_zipf_end_address") CONFIG.task3_zipf_end_address = std::stoull(value);
    else throw std::invalid_argument("unknown config key: " + raw_key);
}

void apply_config_file(const std::string& path) {
    std::ifstream config_file(path);
    if (!config_file) throw std::runtime_error("cannot open config file: " + path);

    std::string line;
    uint64_t line_no = 0;
    while (std::getline(config_file, line)) {
        ++line_no;
        size_t comment_pos = line.find('#');
        if (comment_pos != std::string::npos) line = line.substr(0, comment_pos);
        line = trim(line);
        if (line.empty()) continue;

        size_t eq_pos = line.find('=');
        if (eq_pos == std::string::npos) {
            throw std::invalid_argument("invalid config line " + std::to_string(line_no) + ": " + line);
        }
        apply_config_override(line.substr(0, eq_pos), line.substr(eq_pos + 1));
    }
}

void validate_config() {
    if (CONFIG.host_ddr_size_bytes == 0) throw std::invalid_argument("host DDR size must be > 0");
    if (CONFIG.cxl_dram_cache_size_bytes == 0) throw std::invalid_argument("CXL DRAM cache size must be > 0");
    if (CONFIG.cflru_associativity <= 0) throw std::invalid_argument("cflru_associativity must be > 0");
    if (CONFIG.cache_line_set_size_exponent < MIN_CACHE_LINE_SET_SIZE_EXPONENT ||
        CONFIG.cache_line_set_size_exponent > MAX_CACHE_LINE_SET_SIZE_EXPONENT) {
        throw std::invalid_argument("cache_line_set_size_exponent must be in [0, 6]");
    }
    if (CONFIG.migration_interval_ns == 0) throw std::invalid_argument("migration_interval_ns must be > 0");
    if (CONFIG.thr_update_interval_ns == 0) throw std::invalid_argument("thr_update_interval_ns must be > 0");
    if (CONFIG.profiler_epoch_interval_ns == 0) throw std::invalid_argument("profiler_epoch_interval_ns must be > 0");
    if (CONFIG.cms_w <= 0 || CONFIG.cms_d <= 0) throw std::invalid_argument("cms_w and cms_d must be > 0");
    if (CONFIG.cms_counter_bits != 16 && CONFIG.cms_counter_bits != 32) {
        throw std::invalid_argument("cms_counter_bits must be 16 or 32");
    }
    if (CONFIG.slice_activation_touches != 1 && CONFIG.slice_activation_touches != 2) {
        throw std::invalid_argument("slice_activation_touches must be 1 or 2");
    }
    if (CONFIG.promotion_confirm_epochs != 1 && CONFIG.promotion_confirm_epochs != 2) {
        throw std::invalid_argument("promotion_confirm_epochs must be 1 or 2");
    }
    if (CONFIG.top_k_candidate_pool_size <= 0) throw std::invalid_argument("top_k_candidate_pool_size must be > 0");
    if (CONFIG.promotion_budget_pages <= 0) throw std::invalid_argument("promotion_budget_pages must be > 0");
    if (CONFIG.promotion_budget_cache_lines <= 0) throw std::invalid_argument("promotion_budget_cache_lines must be > 0");
    if (CONFIG.cflru_clean_eviction_range < 0) throw std::invalid_argument("cflru_clean_eviction_range must be >= 0");
    if (CONFIG.flash_internal_page_bytes != 4096 &&
        CONFIG.flash_internal_page_bytes != 16384 &&
        CONFIG.flash_internal_page_bytes != 65536) {
        throw std::invalid_argument("flash_internal_page_bytes must be 4096, 16384, or 65536");
    }
    if (CONFIG.task3_profile_enabled) {
        if (CONFIG.task3_scan_end_address < CONFIG.task3_scan_start_address) {
            throw std::invalid_argument("task3_scan_end_address must be >= task3_scan_start_address");
        }
        if (CONFIG.task3_zipf_end_address < CONFIG.task3_zipf_start_address) {
            throw std::invalid_argument("task3_zipf_end_address must be >= task3_zipf_start_address");
        }
    }
}

void print_usage(const char* program) {
    std::cerr << "Usage: " << program << " <trace_file_path> <host_size_mb> <cxl_size_mb> <cflru_assoc> [key=value ...] [--config <file>]" << std::endl;
}

int main(int argc, char* argv[]) {
    if (argc < 5) {
        print_usage(argv[0]);
        return 1;
    }

    std::string trace_file = argv[1];
    uint64_t host_size_mb = std::stoull(argv[2]);
    uint64_t cxl_size_mb = std::stoull(argv[3]);
    CONFIG.cflru_associativity = std::stoi(argv[4]);

    CONFIG.host_ddr_size_bytes = host_size_mb * 1024 * 1024;
    CONFIG.cxl_dram_cache_size_bytes = cxl_size_mb * 1024 * 1024;

    try {
        for (int i = 5; i < argc; ++i) {
            std::string arg = argv[i];
            if (arg == "--config") {
                if (i + 1 >= argc) {
                    throw std::invalid_argument("--config requires a file path");
                }
                apply_config_file(argv[++i]);
                continue;
            }
            if (arg.rfind("--", 0) == 0) arg = arg.substr(2);
            size_t eq_pos = arg.find('=');
            if (eq_pos == std::string::npos) {
                throw std::invalid_argument("expected key=value override, got: " + arg);
            }
            apply_config_override(arg.substr(0, eq_pos), arg.substr(eq_pos + 1));
        }
        validate_config();
    } catch (const std::exception& ex) {
        std::cerr << "Configuration error: " << ex.what() << std::endl;
        print_usage(argv[0]);
        return 1;
    }

    std::cout << "Configuration:" << std::endl;
    std::cout << "  Trace File: " << trace_file << std::endl;
    std::cout << "  Host DDR Size: " << CONFIG.host_ddr_size_bytes / (1024 * 1024) << " MB (" << CONFIG.host_ddr_size_bytes << " bytes)" << std::endl;
    std::cout << "  CXL Cache Size: " << CONFIG.cxl_dram_cache_size_bytes / (1024 * 1024) << " MB (" << CONFIG.cxl_dram_cache_size_bytes << " bytes)" << std::endl;
    std::cout << "  CFLRU Associativity: " << CONFIG.cflru_associativity << std::endl;
    std::cout << "  CPSW Clean Eviction Range: " << CONFIG.cflru_clean_eviction_range
              << " (effective: " << CONFIG.effective_cflru_clean_eviction_range() << ")" << std::endl;
    std::cout << "  Slice Exponent n: " << CONFIG.cache_line_set_size_exponent
              << " (" << CONFIG.cache_line_sets_per_page() << " sets/page, "
              << CONFIG.cache_lines_per_set() << " cache lines/set)" << std::endl;
    std::cout << "  WDE Enabled: " << (CONFIG.wde_enabled ? "true" : "false") << std::endl;
    std::cout << "  CMS Counter Bits: " << CONFIG.cms_counter_bits << std::endl;
    std::cout << "  Slice Activation Touches: " << CONFIG.slice_activation_touches << std::endl;
    std::cout << "  Promotion Confirm Epochs: " << CONFIG.promotion_confirm_epochs << std::endl;
    std::cout << "  TASK-3 Profile: " << (CONFIG.task3_profile_enabled ? "true" : "false") << std::endl;
    std::cout << "  Stats JSON: " << CONFIG.stats_json_path << std::endl;

    std::ifstream infile(trace_file);
    if (!infile) {
        std::cerr << "Error: Cannot open trace file " << trace_file << std::endl;
        return 1;
    }

    HardwareProfiler profiler(CONFIG);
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
            next_migration_execution_time = access.timestamp + CONFIG.migration_interval_ns;
            next_thr_update_time = access.timestamp + CONFIG.thr_update_interval_ns;
            next_profiler_epoch_time = access.timestamp + CONFIG.profiler_epoch_interval_ns;
        }

        memory_manager.handle_access(access);

        if (access.timestamp >= next_migration_execution_time) {
            memory_manager.execute_migration(access.timestamp);
            next_migration_execution_time += CONFIG.migration_interval_ns;
        }

        if (access.timestamp >= next_thr_update_time) {
            memory_manager.update_hotness_threshold_and_policy(access.timestamp);
            next_thr_update_time += CONFIG.thr_update_interval_ns;
        }
        
        if (access.timestamp >= next_profiler_epoch_time) {
            profiler.end_epoch(access.timestamp);
            next_profiler_epoch_time += CONFIG.profiler_epoch_interval_ns;
        }

        // if (line_count % 20000000 == 0) memory_manager.print_final_stats();
    }
    // 未到下一个缓存行统计周期，仅为了更新period_sparsity_maps中未统计的缓存行访问情况
    profiler.update_cache_line_statistics(access.timestamp);
    // 未到下一个阈值更新周期，仅为了更新total_stats中未统计的内存访问情况
    memory_manager.update_hotness_threshold_and_policy(access.timestamp);
    memory_manager.print_final_stats(); 
    profiler.end_epoch(access.timestamp);
    memory_manager.write_stats_json(CONFIG.stats_json_path);
    return 0;
}
