#!/usr/bin/env python3
"""
生成CDF数据用于Excel/Origin绘图
从analysis_*.txt文件中读取缓存行访问统计，计算CDF
"""

import sys
import re
from collections import defaultdict

def parse_analysis_file(filename):
    """
    解析analysis文件，返回所有周期的统计数据
    返回：字典 {周期: {缓存行数: 页面数}}
    """
    period_data = {}
    
    with open(filename, 'r', encoding='utf-8') as f:
        lines = f.readlines()
    
    # 找到Excel格式统计表的开始
    start_idx = -1
    for i, line in enumerate(lines):
        if '========== 所有周期的缓存行访问统计 (Excel格式) ==========' in line:
            start_idx = i + 2  # 跳过标题和表头
            break
    
    if start_idx == -1:
        print(f"错误: 未找到统计数据 in {filename}")
        return {}
    
    # 解析数据行
    for line in lines[start_idx:]:
        if '=======' in line:
            break
        
        parts = line.strip().split('\t')
        if len(parts) < 65:  # Period + 64个缓存行列
            continue
        
        try:
            period = int(parts[0])
            cache_line_dist = {}
            for cl in range(1, 65):  # 缓存行数量从1到64
                cache_line_dist[cl] = int(parts[cl])
            period_data[period] = cache_line_dist
        except (ValueError, IndexError):
            continue
    
    return period_data


def calculate_cdf(period_data):
    """
    从周期数据计算CDF
    返回：(x_values, y_values) - x是缓存行数量，y是CDF值(0-1)
    """
    # 收集所有页面的缓存行访问数量
    all_pages_cache_lines = []
    
    for period, dist in period_data.items():
        for cache_line_count, num_pages in dist.items():
            # 添加num_pages个该缓存行数量的数据点
            all_pages_cache_lines.extend([cache_line_count] * num_pages)
    
    if not all_pages_cache_lines:
        return [], []
    
    # 排序
    all_pages_cache_lines.sort()
    total_pages = len(all_pages_cache_lines)
    
    # 计算CDF - 去重并统计
    cdf_data = {}
    for i, cl_count in enumerate(all_pages_cache_lines):
        cdf_data[cl_count] = (i + 1) / total_pages
    
    # 转换为列表
    x_values = sorted(cdf_data.keys())
    y_values = [cdf_data[x] for x in x_values]
    
    return x_values, y_values


def calculate_average_distribution(period_data):
    """
    计算所有周期的平均分布
    返回：{缓存行数: 平均页面数}
    """
    avg_dist = defaultdict(float)
    num_periods = len(period_data)
    
    if num_periods == 0:
        return {}
    
    for period, dist in period_data.items():
        for cache_line_count, num_pages in dist.items():
            avg_dist[cache_line_count] += num_pages
    
    # 计算平均值
    for cache_line_count in avg_dist:
        avg_dist[cache_line_count] /= num_periods
    
    return dict(avg_dist)


def save_cdf_for_excel(output_file, workload_cdfs):
    """
    保存CDF数据为Excel/Origin友好的格式
    输出格式：制表符分隔，每列为一个workload的(x, y)对
    """
    with open(output_file, 'w', encoding='utf-8') as f:
        # 写入表头
        header = []
        for workload in workload_cdfs:
            header.extend([f"{workload}_CacheLines", f"{workload}_CDF"])
        f.write('\t'.join(header) + '\n')
        
        # 找出最长的CDF数据
        max_len = max(len(cdfs[0]) for cdfs in workload_cdfs.values())
        
        # 逐行写入数据
        for i in range(max_len):
            row = []
            for workload in workload_cdfs:
                x_vals, y_vals = workload_cdfs[workload]
                if i < len(x_vals):
                    row.append(str(x_vals[i]))
                    row.append(f"{y_vals[i]:.6f}")
                else:
                    row.append('')
                    row.append('')
            f.write('\t'.join(row) + '\n')
    
    print(f"✓ CDF数据已保存到: {output_file}")


def save_binned_distribution(output_file, workload_dists):
    """
    保存分区间的分布数据
    区间：Sparse(1-16), Medium(17-32), Dense(33-48), Full(49-64)
    """
    bins = {
        'Sparse_1-4': range(1, 5),
        'Sparse_5-8': range(5, 9),
        'Sparse_9-16': range(9, 17),
        'Medium_17-32': range(17, 33),
        'Dense_33-48': range(33, 49),
        'Full_49-64': range(49, 65)
    }
    
    with open(output_file, 'w', encoding='utf-8') as f:
        # 写入表头
        header = ['Workload'] + list(bins.keys()) + ['Total']
        f.write('\t'.join(header) + '\n')
        
        # 为每个workload写入数据
        for workload, avg_dist in workload_dists.items():
            row = [workload]
            total = 0
            
            for bin_name, bin_range in bins.items():
                count = sum(avg_dist.get(cl, 0) for cl in bin_range)
                row.append(f"{count:.2f}")
                total += count
            
            row.append(f"{total:.2f}")
            f.write('\t'.join(row) + '\n')
        
        # 写入百分比版本
        f.write('\n')
        f.write('# Percentage Distribution\n')
        header = ['Workload'] + list(bins.keys())
        f.write('\t'.join(header) + '\n')
        
        for workload, avg_dist in workload_dists.items():
            row = [workload]
            total = sum(avg_dist.values())
            
            if total > 0:
                for bin_name, bin_range in bins.items():
                    count = sum(avg_dist.get(cl, 0) for cl in bin_range)
                    percentage = count / total * 100
                    row.append(f"{percentage:.2f}")
            else:
                row.extend(['0.00'] * len(bins))
            
            f.write('\t'.join(row) + '\n')
    
    print(f"✓ 分区间分布数据已保存到: {output_file}")


def main():
    # 定义要处理的文件
    workloads = {
        'BERT': 'analysis_bp.txt',
        'Page_Rank': 'analysis_gprp.txt',
        'Radiosity': 'analysis_srp.txt',
        'XZ': 'analysis_xp.txt',
        'YCSB': 'analysis_yfp.txt'
    }
    
    workload_cdfs = {}
    workload_dists = {}
    
    print("正在处理分析文件...")
    for workload, filename in workloads.items():
        try:
            print(f"  读取 {filename}...", end=' ')
            period_data = parse_analysis_file(filename)
            
            if not period_data:
                print(f"跳过 (无数据)")
                continue
            
            # 计算CDF
            x_vals, y_vals = calculate_cdf(period_data)
            workload_cdfs[workload] = (x_vals, y_vals)
            
            # 计算平均分布
            avg_dist = calculate_average_distribution(period_data)
            workload_dists[workload] = avg_dist
            
            print(f"✓ ({len(period_data)} periods, {sum(sum(d.values()) for d in period_data.values())} total pages)")
            
        except FileNotFoundError:
            print(f"文件不存在，跳过")
        except Exception as e:
            print(f"错误: {e}")
    
    if not workload_cdfs:
        print("\n错误: 没有找到有效的分析文件")
        return
    
    print(f"\n成功处理 {len(workload_cdfs)} 个workload\n")
    
    # 保存CDF数据
    save_cdf_for_excel('cdf_data.tsv', workload_cdfs)
    
    # 保存分区间数据
    save_binned_distribution('binned_distribution.tsv', workload_dists)
    
    # 打印统计信息
    print("\n统计摘要:")
    print("=" * 80)
    for workload in workload_cdfs:
        x_vals, y_vals = workload_cdfs[workload]
        # 找P50, P90, P99
        n = len(x_vals)
        p50_idx = int(n * 0.50)
        p90_idx = int(n * 0.90)
        p99_idx = int(n * 0.99)
        
        p50 = x_vals[min(p50_idx, n-1)]
        p90 = x_vals[min(p90_idx, n-1)]
        p99 = x_vals[min(p99_idx, n-1)]
        
        print(f"{workload:15s} | P50: {p50:2d} | P90: {p90:2d} | P99: {p99:2d} | Max: {x_vals[-1]:2d}")
    
    print("=" * 80)
    print("\n使用说明:")
    print("1. Excel: 打开 cdf_data.tsv，选择'数据'->'从文本/CSV'导入")
    print("2. Origin: File -> Import -> Single ASCII，选择 cdf_data.tsv")
    print("3. 绘图: 使用 X-Y 散点图，X轴为 *_CacheLines，Y轴为 *_CDF")
    print("4. 分区间数据: 可使用 binned_distribution.tsv 绘制堆叠柱状图或饼图")


if __name__ == '__main__':
    main()
