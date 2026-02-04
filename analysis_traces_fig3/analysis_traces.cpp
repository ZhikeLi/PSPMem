// analysis traces - 缓存行访问统计分析工具
// 功能：按 CACHE_LINE_STATS_INTERVAL_NS 间隔，统计每个周期内:
//      被访问的缓存行数量分别为 1, 2, 3, ..., 64 的页面各有多少个

#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <map>
#include <unordered_map>
#include <bitset>
#include <vector>
#include <iomanip>

// 配置常量
constexpr uint64_t PAGE_SIZE_BYTES = 4096;        // 页面大小: 4KB
constexpr uint64_t CACHE_LINE_SIZE = 64;          // 缓存行大小: 64B
constexpr int CACHE_LINES_PER_PAGE = PAGE_SIZE_BYTES / CACHE_LINE_SIZE; // 每页64个缓存行
constexpr uint64_t CACHE_LINE_STATS_INTERVAL_NS = 1ULL * 1000 * 1000 * 1000;  // 统计周期: 1秒

// 获取页面ID
inline uint64_t get_page_id(uint64_t address) {
    return address / PAGE_SIZE_BYTES;
}

// 获取缓存行偏移
inline int get_cache_line_offset(uint64_t address) {
    return (address % PAGE_SIZE_BYTES) / CACHE_LINE_SIZE;
}

// 主函数
int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "用法: " << argv[0] << " <trace_file_path>" << std::endl;
        std::cerr << "示例: " << argv[0] << " traces/bert_p.trace" << std::endl;
        return 1;
    }

    std::string trace_file = argv[1];
    std::ifstream infile(trace_file);
    
    if (!infile.is_open()) {
        std::cerr << "错误: 无法打开文件 " << trace_file << std::endl;
        return 1;
    }

    std::cout << "开始分析 trace 文件: " << trace_file << std::endl;
    std::cout << "统计周期: " << CACHE_LINE_STATS_INTERVAL_NS << " ns" << std::endl;
    std::cout << "=======================================================\n" << std::endl;

    // 数据结构
    std::unordered_map<uint64_t, std::bitset<CACHE_LINES_PER_PAGE>> period_sparsity_maps;
    std::vector<std::map<size_t, uint64_t>> cache_line_stats_history;
    
    uint64_t first_timestamp = 0;
    uint64_t last_stats_timestamp = 0;
    uint64_t total_accesses = 0;
    uint64_t period_count = 0;
    
    std::string line;
    bool first_line = true;
    
    // 逐行读取trace文件
    while (std::getline(infile, line)) {
        if (line.empty() || line[0] == '#') continue;  // 跳过空行和注释
        
        std::istringstream iss(line);
        uint64_t timestamp, ignored, address, length;
        int type;
        
        // 解析: timestamp ignored_op address length type
        // type=0 表示写, type=1 表示读
        if (!(iss >> timestamp >> ignored >> address >> length >> type)) {
            continue;  // 跳过格式错误的行
        }
        
        // 记录第一个时间戳
        if (first_line) {
            first_timestamp = timestamp;
            last_stats_timestamp = timestamp;
            first_line = false;
        }
        
        // 获取页面ID和缓存行偏移
        uint64_t page_id = get_page_id(address);
        int cache_line_offset = get_cache_line_offset(address);
        
        // 标记该缓存行被访问
        period_sparsity_maps[page_id].set(cache_line_offset);
        total_accesses++;
        
        // 检查是否需要进行周期统计
        if (timestamp - last_stats_timestamp >= CACHE_LINE_STATS_INTERVAL_NS) {
            // 统计当前周期的分布
            std::map<size_t, uint64_t> cache_line_count_distribution;
            
            for (const auto& entry : period_sparsity_maps) {
                // 统计该页面被访问的缓存行数量
                size_t accessed_cache_lines = entry.second.count();
                
                // 更新分布统计
                cache_line_count_distribution[accessed_cache_lines]++;
            }
            
            // 保存到历史记录
            cache_line_stats_history.push_back(cache_line_count_distribution);
            
            period_count++;
            std::cout << "周期 " << period_count << " 完成 | 时间范围: " 
                      << last_stats_timestamp << " - " << timestamp 
                      << " | 访问的唯一页面数: " << period_sparsity_maps.size() << std::endl;
            
            // 清空当前周期的数据
            period_sparsity_maps.clear();
            
            // 更新时间戳
            last_stats_timestamp = timestamp;
        }
    }
    
    // 处理最后一个未完成的周期
    if (!period_sparsity_maps.empty()) {
        std::map<size_t, uint64_t> cache_line_count_distribution;
        
        for (const auto& entry : period_sparsity_maps) {
            size_t accessed_cache_lines = entry.second.count();
            cache_line_count_distribution[accessed_cache_lines]++;
        }
        
        cache_line_stats_history.push_back(cache_line_count_distribution);
        period_count++;
        std::cout << "周期 " << period_count << " (最后一个周期) 完成 | 访问的唯一页面数: " 
                  << period_sparsity_maps.size() << std::endl;
    }
    
    infile.close();
    
    std::cout << "\n分析完成!" << std::endl;
    std::cout << "总访问次数: " << total_accesses << std::endl;
    std::cout << "统计周期数: " << cache_line_stats_history.size() << std::endl;
    std::cout << "=======================================================\n" << std::endl;
    
    // =========================================
    // 输出所有周期的统计结果 (Excel格式)
    // =========================================
    if (!cache_line_stats_history.empty()) {
        std::cout << "\n========== 所有周期的缓存行访问统计 (Excel格式) ==========\n";
        
        // 输出表头: Period\t1\t2\t3\t...\t64
        std::cout << "Period";
        for (size_t i = 1; i <= CACHE_LINES_PER_PAGE; ++i) {
            std::cout << "\t" << i;
        }
        std::cout << "\n";
        
        // 输出每个周期的数据
        for (size_t period = 0; period < cache_line_stats_history.size(); ++period) {
            const auto& stats = cache_line_stats_history[period];
            std::cout << (period + 1);  // Period 从 1 开始
            
            // 输出 1-64 每个缓存行数量对应的页面数
            for (size_t i = 1; i <= CACHE_LINES_PER_PAGE; ++i) {
                std::cout << "\t";
                if (stats.count(i) > 0) {
                    std::cout << stats.at(i);
                } else {
                    std::cout << "0";
                }
            }
            std::cout << "\n";
        }
        
        std::cout << "=======================================================\n\n";
        
        // =========================================
        // 输出汇总统计（所有周期的平均值）
        // =========================================
        std::cout << "\n========== 汇总统计 (所有周期平均) ==========\n";
        std::map<size_t, double> avg_distribution;
        
        // 计算每个缓存行数量的平均页面数
        for (const auto& stats : cache_line_stats_history) {
            for (const auto& entry : stats) {
                avg_distribution[entry.first] += entry.second;
            }
        }
        
        size_t num_periods = cache_line_stats_history.size();
        std::cout << "缓存行数量\t平均页面数\n";
        for (size_t i = 1; i <= CACHE_LINES_PER_PAGE; ++i) {
            double avg = avg_distribution[i] / num_periods;
            std::cout << i << "\t\t" << std::fixed << std::setprecision(2) << avg << "\n";
        }
        std::cout << "===========================================\n";
    }
    
    return 0;
}