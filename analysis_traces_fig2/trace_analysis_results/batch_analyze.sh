#!/bin/bash
# Trace 文件批量分析脚本

# 配置参数
SAMPLE_SIZE=1000000  # 每个文件采样的行数

# 颜色输出
GREEN='\033[0;32m'
BLUE='\033[0;34m'
YELLOW='\033[1;33m'
NC='\033[0m' # No Color

echo -e "${BLUE}========================================${NC}"
echo -e "${BLUE}   Trace 文件批量分析工具${NC}"
echo -e "${BLUE}========================================${NC}"
echo ""

# 检查是否有 trace 文件
if ! ls *.trace 1> /dev/null 2>&1; then
    echo -e "${YELLOW}错误: 当前目录没有找到 *.trace 文件${NC}"
    exit 1
fi

# 创建输出目录
OUTPUT_DIR="trace_analysis_results"
mkdir -p "$OUTPUT_DIR"

echo -e "${GREEN}输出目录: $OUTPUT_DIR${NC}"
echo -e "${GREEN}采样大小: $SAMPLE_SIZE 行${NC}"
echo ""

# 分析每个 trace 文件
for trace_file in *.trace; do
    echo -e "${BLUE}正在分析: $trace_file${NC}"
    
    # 获取文件名（不含扩展名）
    basename="${trace_file%.trace}"
    
    # 运行分析
    python trace_analysis.py "$trace_file" $SAMPLE_SIZE 2>&1 | grep -v "UserWarning\|Glyph\|missing from\|plt\."
    
    # 移动生成的 PDF 文件
    if [ -f "motivation_analysis.pdf" ]; then
        mv motivation_analysis.pdf "$OUTPUT_DIR/${basename}_motivation.pdf"
        echo -e "${GREEN}✓ 生成: ${basename}_motivation.pdf${NC}"
    fi
    
    if [ -f "trace_statistics.pdf" ]; then
        mv trace_statistics.pdf "$OUTPUT_DIR/${basename}_statistics.pdf"
        echo -e "${GREEN}✓ 生成: ${basename}_statistics.pdf${NC}"
    fi
    
    echo ""
done

echo -e "${BLUE}========================================${NC}"
echo -e "${GREEN}分析完成！所有结果保存在: $OUTPUT_DIR/${NC}"
echo -e "${BLUE}========================================${NC}"

# 列出生成的文件
echo ""
echo "生成的文件列表:"
ls -lh "$OUTPUT_DIR"/*.pdf 2>/dev/null || echo "未找到生成的 PDF 文件"
