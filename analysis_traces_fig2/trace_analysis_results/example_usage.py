#!/usr/bin/env python3
"""
Trace 分析示例脚本
展示如何使用 trace_analysis.py 进行各种分析
"""

import subprocess
import os

def run_analysis(trace_file, sample_size, description):
    """运行单个分析"""
    print(f"\n{'='*60}")
    print(f"示例: {description}")
    print(f"文件: {trace_file}")
    print(f"采样: {sample_size:,} 行")
    print(f"{'='*60}\n")
    
    cmd = f"python trace_analysis.py {trace_file} {sample_size}"
    subprocess.run(cmd, shell=True)
    
    # 重命名输出文件
    if os.path.exists("motivation_analysis.pdf"):
        new_name = f"example_{description.replace(' ', '_')}_motivation.pdf"
        os.rename("motivation_analysis.pdf", new_name)
        print(f"\n✓ 生成: {new_name}")
    
    if os.path.exists("trace_statistics.pdf"):
        new_name = f"example_{description.replace(' ', '_')}_statistics.pdf"
        os.rename("trace_statistics.pdf", new_name)
        print(f"✓ 生成: {new_name}")

def main():
    print("""
╔══════════════════════════════════════════════════════════╗
║         Trace 分析工具 - 使用示例                        ║
╚══════════════════════════════════════════════════════════╝
    """)
    
    # 示例 1: 快速采样分析
    print("\n【示例 1】快速采样分析 - 适合初步了解数据特征")
    print("说明: 只读取 10 万行，快速获得初步结果")
    run_analysis("bert_p.trace", 100000, "快速采样")
    
    # 示例 2: 中等规模分析
    print("\n【示例 2】中等规模分析 - 平衡速度和准确性")
    print("说明: 读取 100 万行，获得较为准确的统计结果")
    run_analysis("bert_p.trace", 1000000, "中等规模")
    
    # 示例 3: 大规模分析
    print("\n【示例 3】大规模分析 - 最高准确性")
    print("说明: 读取 500 万行，用于论文级别的精确分析")
    run_analysis("bert_p.trace", 5000000, "大规模")
    
    print(f"\n{'='*60}")
    print("所有示例分析完成！")
    print("生成的文件:")
    for f in os.listdir("."):
        if f.startswith("example_") and f.endswith(".pdf"):
            print(f"  - {f}")
    print(f"{'='*60}\n")

if __name__ == "__main__":
    # 检查必要文件
    if not os.path.exists("trace_analysis.py"):
        print("错误: 找不到 trace_analysis.py")
        exit(1)
    
    if not os.path.exists("bert_p.trace"):
        print("错误: 找不到 bert_p.trace")
        print("请将此脚本放在包含 trace 文件的目录中")
        exit(1)
    
    main()
