# CDF数据生成指南

## 📁 生成的文件

已成功生成以下数据文件用于Excel/Origin绘图：

### 1. `cdf_data.tsv` - CDF曲线数据
- **格式**: 制表符分隔 (TSV)
- **内容**: 每个workload的缓存行访问数量及其累积分布函数值
- **列结构**: 
  - `bert_p_CacheLines`, `bert_p_CDF`
  - `gapbs_pr_CacheLines`, `gapbs_pr_CDF`
  - `speccpu_xz_CacheLines`, `speccpu_xz_CDF`
  - `yolov5_p_CacheLines`, `yolov5_p_CDF`

### 2. `binned_distribution.tsv` - 分区间分布数据
- **格式**: 制表符分隔 (TSV)
- **内容**: 按区间聚合的页面分布统计
- **区间定义**:
  - **Sparse (1-16)**: 访问 ≤25% 缓存行
  - **Medium (17-32)**: 访问 25%-50% 缓存行
  - **Dense (33-48)**: 访问 50%-75% 缓存行
  - **Full (49-64)**: 访问 >75% 缓存行

---

## 📊 在Excel中绘制CDF图

### 步骤1: 导入数据
1. 打开Excel
2. 选择 **数据** → **从文本/CSV**
3. 选择 `cdf_data.tsv`
4. 确认分隔符为 **制表符 (Tab)**
5. 点击 **导入**

### 步骤2: 创建散点图
1. 选择两列数据，例如 `bert_p_CacheLines` (列A) 和 `bert_p_CDF` (列B)
2. 点击 **插入** → **散点图** → **带平滑线的散点图**
3. 重复此步骤为其他workload添加数据系列

### 步骤3: 格式化图表
- **X轴标题**: "Number of Cache Lines Accessed per Page"
- **Y轴标题**: "CDF"
- **Y轴范围**: 0 到 1
- **X轴范围**: 0 到 64
- 添加图例，标注每个workload

### Excel公式提示
如果需要计算百分位数：
```
P50 (中位数): =PERCENTILE(A:A, 0.5)
P90: =PERCENTILE(A:A, 0.9)
P99: =PERCENTILE(A:A, 0.99)
```

---

## 📈 在Origin中绘制CDF图

### 步骤1: 导入数据
1. 在Origin中，选择 **File** → **Import** → **Single ASCII**
2. 选择 `cdf_data.tsv`
3. 在导入向导中：
   - **Delimiter**: Tab
   - **Header Lines**: 1
   - 点击 **OK**

### 步骤2: 创建图表
1. 选择 `bert_p_CacheLines` (X) 和 `bert_p_CDF` (Y)
2. 点击 **Plot** → **Line** → **Line**
3. 右键图表 → **Add Plot to Layer**，添加其他workload

### 步骤3: 格式化
- 双击坐标轴设置范围和标签
- 设置线条样式和颜色
- 添加图例

---

## 📉 绘制分区间堆叠图

使用 `binned_distribution.tsv` 的百分比数据（第7-12行）：

### Excel:
1. 选择百分比数据区域
2. **插入** → **柱形图** → **堆积柱形图**
3. 美化配色和标签

### Origin:
1. 导入百分比数据
2. **Plot** → **Column/Bar** → **Stacked Column**

---

## 📊 统计摘要

| Workload   | P50 | P90 | P99 | % Sparse | % Full |
|------------|-----|-----|-----|----------|--------|
| bert_p     | 33  | 58  | 64  | 33.05%   | 34.39% |
| gapbs_pr   | 33  | 58  | 64  | 36.92%   | 41.21% |
| speccpu_xz | 33  | 58  | 64  | 32.77%   | 25.42% |
| yolov5_p   | 33  | 58  | 64  | 85.66%   | 5.23%  |

**关键洞察**:
- **yolov5_p** 显示出强烈的稀疏访问模式（85.66%的页面只访问≤16个缓存行）
- **gapbs_pr** 有最高比例的Full访问（41.21%的页面访问≥49个缓存行）
- 所有workload的中位数都在33个缓存行，说明普遍存在中等密度访问

---

## 🎨 论文级配色建议

### CDF曲线推荐配色 (ColorBrewer Qualitative Set2):
- **bert_p**: RGB(102, 194, 165) - 青绿色
- **gapbs_pr**: RGB(252, 141, 98) - 橙色
- **speccpu_xz**: RGB(141, 160, 203) - 蓝紫色
- **yolov5_p**: RGB(231, 138, 195) - 粉色

### 分区间堆叠图推荐配色:
- **Sparse**: #2ecc71 (绿色) - 低密度
- **Medium**: #f39c12 (橙色) - 中密度
- **Dense**: #e74c3c (红色) - 高密度
- **Full**: #9b59b6 (紫色) - 完全访问

---

## 🔄 重新生成数据

如果需要修改或重新生成数据：

```bash
# 运行生成脚本
python3 generate_cdf_data.py

# 输出文件
# - cdf_data.tsv
# - binned_distribution.tsv
```

脚本会自动查找以下文件：
- `analysis_bp.txt` (bert_p)
- `analysis_gprp.txt` (gapbs_pr)
- `analysis_srp.txt` (speccpu_xz)
- `analysis_yfp.txt` (yolov5_p)

---

## 💡 论文撰写建议

### 图表标题示例:
```
Figure X: CDF of cache line access density across different workloads.
The x-axis shows the number of cache lines accessed per page (out of 64 total),
and the y-axis shows the cumulative distribution function.
```

### 关键观察描述示例:
```
As shown in Figure X, workload access patterns exhibit significant heterogeneity.
YOLOv5 demonstrates highly sparse access (85.7% of pages access ≤16 cache lines),
while GAPBS PageRank shows denser patterns (41.2% of pages access ≥49 cache lines).
This diversity motivates fine-grained cache line management strategies.
```

---

## 📧 问题排查

如果遇到导入问题：
1. **编码问题**: 确保使用UTF-8编码
2. **分隔符错误**: 检查是否为制表符(Tab)而非空格
3. **数据格式**: 确认Y轴值在0-1范围内
4. **缺失数据**: 检查 `.txt` 分析文件是否完整

需要帮助可以查看 `generate_cdf_data.py` 中的数据处理逻辑。
