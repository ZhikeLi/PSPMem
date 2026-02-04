# 缓存行访问统计分析工具

## 功能说明

该工具 (`analysis_traces.cpp`) 用于分析内存访问trace文件，按照 `CACHE_LINE_STATS_INTERVAL_NS` (默认1秒) 的时间间隔统计：

- 在每个周期内，被访问的页面中，它们被访问的缓存行数量分别为 1, 2, 3, ..., 64 的页面各有多少个
- 输出Excel兼容的格式，方便后续绘图分析

## 编译方法

### 方法1：使用脚本编译和运行
```bash
chmod +x compile_and_run_analysis.sh
./compile_and_run_analysis.sh <trace_file_path> [output_file]
```

### 方法2：手动编译
```bash
g++ -std=c++17 -O2 -o analysis_traces analysis_traces.cpp
```

## 使用方法

### 基本用法
```bash
./analysis_traces <trace_file_path>
```

示例：
```bash
./analysis_traces traces/bert_p.trace
```

### 输出到文件
```bash
./analysis_traces traces/bert_p.trace > output.txt
```

或者使用脚本：
```bash
./compile_and_run_analysis.sh traces/bert_p.trace output.txt
```

## Trace文件格式

工具支持以下格式的trace文件：
```
<timestamp> <address> <R|W>
```

示例：
```
1000000 0x1a2b3c R
1000100 0x1a2b40 W
1000200 0x2c4d5e R
```

- `timestamp`: 时间戳 (纳秒)
- `address`: 内存地址 (十六进制)
- `R|W`: 读(R)或写(W)操作

## 输出格式

### 1. 进度信息
```
开始分析 trace 文件: traces/bert_p.trace
统计周期: 1000000000 ns
=======================================================

周期 1 完成 | 时间范围: 0 - 1000000000 | 访问的唯一页面数: 1234
周期 2 完成 | 时间范围: 1000000000 - 2000000000 | 访问的唯一页面数: 2345
...
```

### 2. Excel格式统计表
```
========== 所有周期的缓存行访问统计 (Excel格式) ==========
Period	1	2	3	4	...	64
1	100	50	30	20	...	5
2	120	55	35	25	...	8
...
```

- 行: 每个统计周期 (Period 1, 2, 3, ...)
- 列: 被访问的缓存行数量 (1, 2, 3, ..., 64)
- 值: 该周期内，被访问了对应数量缓存行的页面数

例如：`Period 1` 行 `Column 5` 的值为 `30`，表示在第1个周期内，有30个页面恰好被访问了5个缓存行。

### 3. 汇总统计
```
========== 汇总统计 (所有周期平均) ==========
缓存行数量	平均页面数
1		25.50
2		15.30
...
64		2.10
```

## 数据导入Excel

1. 复制"Excel格式统计表"部分的内容
2. 在Excel中，选择"数据" -> "从文本/CSV"
3. 选择分隔符为"制表符(Tab)"
4. 导入后即可进行绘图分析

或者直接将输出重定向到`.tsv`文件：
```bash
./analysis_traces traces/bert_p.trace > results.tsv
```

然后在Excel中打开`.tsv`文件。

## 配置参数

如需修改统计周期，可编辑 `analysis_traces.cpp` 中的常量：

```cpp
constexpr uint64_t CACHE_LINE_STATS_INTERVAL_NS = 1ULL * 1000 * 1000 * 1000;  // 1秒
```

修改后重新编译即可。

## 代码逻辑

1. **读取trace文件**: 逐行解析时间戳、地址和操作类型
2. **计算页面ID和缓存行偏移**: 
   - `page_id = address / 4096`
   - `cache_line_offset = (address % 4096) / 64`
3. **周期性统计**: 每隔 `CACHE_LINE_STATS_INTERVAL_NS` 时间
   - 统计每个页面被访问的缓存行数量
   - 生成分布统计 (被访问1个缓存行的页面数、2个、3个...64个)
   - 清空当前周期数据，开始下一周期
4. **输出结果**: 以Excel兼容格式输出所有周期的统计结果

## 注意事项

- 确保trace文件格式正确
- 内存地址建议使用十六进制格式，工具会自动解析
- 对于大型trace文件，分析可能需要较长时间
- 输出的表格可直接复制到Excel进行数据可视化
