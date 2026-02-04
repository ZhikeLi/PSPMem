# Trace 分析工具使用说明

## 功能概述

这个工具用于分析 `*.trace` 格式的内存访问数据集，支持以下分析：

1. **读写比例分析**：统计读操作和写操作的比例
2. **地址空间分析**：分析访问的地址范围和分布
3. **页面访问特征**：
   - 访问偏斜性（Skewness）：展示热页面的访问集中度
   - 时间动态性（Dynamism）：展示热点页面随时间的变化
4. **访问频率分布**：页面访问频率的统计分布

## Trace 文件格式

每行包含 5 列，空格分隔：

```
时间戳(ns)  预留字段  地址(十进制)  数据长度  操作类型
9350        0         45245111936   8         1
12019       0         26178679424   8         1
```

- **第1列**：缩放后的时间戳（纳秒）
- **第2列**：固定值 0（预留字段）
- **第3列**：访问的内存地址（十进制）
- **第4列**：数据长度（固定为 8，表示 8×8=64B）
- **第5列**：操作类型（1=读，0=写）

## 使用方法

### 基本用法

```bash
# 分析完整的 trace 文件
python trace_analysis.py bert_p.trace

# 分析指定的 trace 文件
python trace_analysis.py <trace_file_path>
```

### 采样分析（推荐用于大文件）

由于 trace 文件可能很大（如 bert_p.trace 约 1.2GB），建议先用采样方式快速分析：

```bash
# 只读取前 100 万行进行分析
python trace_analysis.py bert_p.trace 1000000

# 只读取前 500 万行
python trace_analysis.py bert_p.trace 5000000
```

### 分析其他 trace 文件

```bash
# 分析 YCSB workload
python trace_analysis.py ycsb_f_p.trace 1000000

# 分析 XZ 压缩 workload
python trace_analysis.py xz_p.trace 1000000

# 分析 GAPBS PageRank（文件较大，建议采样）
python trace_analysis.py gapbs_page_rank_p.trace 2000000
```

## 输出结果

### 1. 终端输出

程序会在终端打印以下统计信息：

```
=== 读写比例分析 ===
读操作: 850,234 (85.02%)
写操作: 149,766 (14.98%)

=== 地址空间分析 ===
最小地址: 26,178,679,424 (24.38 GB)
最大地址: 45,245,112,064 (42.14 GB)
地址范围: 19,066,432,640 (17.76 GB)
唯一地址数: 125,432

=== 页面访问分析 ===
唯一页面数: 31,358
总访问次数: 1,000,000
平均每页访问次数: 31.89
```

### 2. 生成的图表文件

#### `motivation_analysis.pdf`
包含两个子图：
- **(a) Access Skewness**：访问偏斜性 CDF 曲线，展示 Top-K% 页面承载的访问比例
- **(b) Temporal Dynamism**：热点集合的 Jaccard 相似度随时间变化

#### `trace_statistics.pdf`
包含四个子图：
- **(a) 读写操作比例**：饼图
- **(b) 页面访问频率分布**：双对数坐标下的 Zipfian 分布
- **(c) 访问频率直方图**：页面数量 vs 访问次数
- **(d) 统计摘要**：关键指标汇总

## 配置参数

可以在代码中修改以下参数：

```python
# 在 trace_analysis.py 中
PAGE_SIZE = 4096          # 页面大小（字节）
CACHE_LINE_SIZE = 64      # 缓存行大小（字节）

# 在 main() 函数调用中
window_size = 50000       # 动态性分析的时间窗口大小
top_k_ratio = 0.1         # Top-K 热页比例（10%）
```

## 性能建议

| Trace 文件大小 | 建议采样行数 | 预计分析时间 |
|---------------|-------------|-------------|
| < 500 MB      | 全部读取     | < 1 分钟    |
| 500 MB - 2 GB | 1,000,000   | 1-2 分钟    |
| 2 GB - 5 GB   | 2,000,000   | 2-3 分钟    |
| > 5 GB        | 5,000,000   | 3-5 分钟    |

## 示例分析流程

```bash
# 1. 快速采样分析（推荐首次使用）
python trace_analysis.py bert_p.trace 1000000

# 2. 查看生成的图表
# - motivation_analysis.pdf
# - trace_statistics.pdf

# 3. 如果需要更精确的结果，增加采样数或读取全部
python trace_analysis.py bert_p.trace 5000000

# 4. 批量分析多个 trace 文件
for trace in *.trace; do
    echo "分析 $trace ..."
    python trace_analysis.py "$trace" 1000000
    mv motivation_analysis.pdf "${trace%.trace}_motivation.pdf"
    mv trace_statistics.pdf "${trace%.trace}_statistics.pdf"
done
```

## 常见问题

### Q1: 内存不足怎么办？
**A**: 减少 `max_lines` 参数，使用更小的采样量。

### Q2: 如何调整时间窗口大小？
**A**: 修改 `main()` 函数中的 `window_size` 参数。较小的窗口可以捕捉更细粒度的动态性变化。

### Q3: 如何导出数据用于其他工具？
**A**: 可以修改代码，在分析函数中添加数据导出功能（如导出为 CSV）。

## 技术细节

- **页面划分**：地址除以 `PAGE_SIZE` (4096) 得到页面 ID
- **偏斜性计算**：基于页面访问频率的累积分布函数（CDF）
- **动态性计算**：使用 Jaccard Index 衡量相邻时间窗口的热页集合相似度
- **可视化**：使用 matplotlib 和 seaborn，符合学术论文标准

## 依赖库

```bash
pip install matplotlib numpy seaborn
```
