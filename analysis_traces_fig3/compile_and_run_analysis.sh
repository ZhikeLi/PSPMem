#!/bin/bash

# 编译 analysis_traces.cpp
echo "正在编译 analysis_traces.cpp ..."
g++ -std=c++17 -O2 -o analysis_traces analysis_traces.cpp

if [ $? -ne 0 ]; then
    echo "编译失败！"
    exit 1
fi

echo "编译成功！"
echo ""

# 检查是否提供了trace文件参数
if [ $# -lt 1 ]; then
    echo "用法: $0 <trace_file_path> [output_file]"
    echo "示例: $0 traces/bert_p.trace"
    echo "示例: $0 traces/bert_p.trace output.txt"
    exit 1
fi

TRACE_FILE=$1
OUTPUT_FILE=$2

# 运行分析工具
echo "正在运行分析工具..."
echo ""

if [ -z "$OUTPUT_FILE" ]; then
    # 不指定输出文件，直接输出到终端
    ./analysis_traces "$TRACE_FILE"
else
    # 输出到文件
    ./analysis_traces "$TRACE_FILE" > "$OUTPUT_FILE"
    echo "结果已保存到: $OUTPUT_FILE"
fi
