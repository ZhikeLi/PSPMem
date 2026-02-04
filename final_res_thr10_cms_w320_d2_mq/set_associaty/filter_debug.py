#!/usr/bin/env python3
"""
删除文件中的 DEBUG CMS Analysis 调试输出块

用法:
    1. 处理单个文件: python3 filter_debug.py input.txt
    2. 批量处理当前目录所有 .txt 文件: python3 filter_debug.py
"""

import sys
import glob
import os

def filter_debug_output(input_file, output_file):
    """
    读取输入文件，过滤掉 DEBUG CMS Analysis 块，写入输出文件
    
    Args:
        input_file: 输入文件路径
        output_file: 输出文件路径
    """
    with open(input_file, 'r', encoding='utf-8') as f:
        lines = f.readlines()
    
    filtered_lines = []
    i = 0
    
    while i < len(lines):
        line = lines[i]
        
        # 检测是否是 DEBUG 块的开始
        if line.strip().startswith('[DEBUG CMS Analysis #'):
            # 检查前一行是否为空行，如果是则删除它
            if filtered_lines and filtered_lines[-1].strip() == '':
                filtered_lines.pop()
            
            # 跳过 DEBUG 块的第一行
            i += 1
            
            # 继续跳过所有以两个空格开头的统计信息行
            while i < len(lines):
                current_line = lines[i]
                
                # 如果是以两个空格开头的行，继续跳过
                if current_line.startswith('  ') and current_line.strip() != '':
                    i += 1
                    # 检查是否包含 "Current p:"，这是最后一行
                    if 'Current p:' in current_line:
                        # 检查下一行是否为空行，如果是也跳过
                        if i < len(lines) and lines[i].strip() == '':
                            i += 1
                        break
                else:
                    # 如果遇到不是以两个空格开头的行，说明调试块结束
                    break
        else:
            # 不是 DEBUG 块，保留这一行
            filtered_lines.append(line)
            i += 1
    
    # 写入输出文件
    with open(output_file, 'w', encoding='utf-8') as f:
        f.writelines(filtered_lines)
    
    print(f"✓ 过滤完成: {input_file} -> {output_file}")
    print(f"  原始行数: {len(lines)}, 过滤后行数: {len(filtered_lines)}, 删除行数: {len(lines) - len(filtered_lines)}")
    
    return len(lines) - len(filtered_lines)


def process_single_file(input_file):
    """处理单个文件"""
    # 生成输出文件名
    if input_file.endswith('.txt'):
        base_name = input_file[:-4]
        output_file = f"{base_name}_filter.txt"
    else:
        output_file = f"{input_file}_filter"
    
    if not os.path.exists(input_file):
        print(f"❌ 错误: 找不到文件 {input_file}")
        return False
    
    filter_debug_output(input_file, output_file)
    return True


def process_all_files():
    """批量处理当前目录下所有 .txt 文件"""
    # 获取当前目录下所有 .txt 文件
    txt_files = glob.glob("*.txt")
    
    # 过滤掉已经是 _filter.txt 的文件
    txt_files = [f for f in txt_files if not f.endswith('_filter.txt')]
    
    if not txt_files:
        print("❌ 当前目录下没有找到需要处理的 .txt 文件")
        return
    
    print(f"找到 {len(txt_files)} 个文件需要处理:\n")
    
    total_deleted = 0
    success_count = 0
    
    for txt_file in txt_files:
        try:
            base_name = txt_file[:-4]
            output_file = f"{base_name}_filter.txt"
            deleted = filter_debug_output(txt_file, output_file)
            total_deleted += deleted
            success_count += 1
        except Exception as e:
            print(f"❌ 处理文件 {txt_file} 时出错: {e}")
    
    print(f"\n{'='*60}")
    print(f"批量处理完成! 成功处理 {success_count}/{len(txt_files)} 个文件")
    print(f"总共删除 {total_deleted} 行调试信息")
    print(f"{'='*60}")


if __name__ == '__main__':
    if len(sys.argv) > 1:
        # 模式 1: 处理指定的单个文件
        input_file = sys.argv[1]
        print(f"模式: 处理单个文件\n")
        process_single_file(input_file)
    else:
        # 模式 2: 批量处理当前目录下所有 .txt 文件
        print(f"模式: 批量处理当前目录所有 .txt 文件\n")
        process_all_files()















# #!/usr/bin/env python3
# """
# 删除文件中的 DEBUG CMS Analysis 调试输出块
# """

# def filter_debug_output(input_file, output_file):
#     """
#     读取输入文件，过滤掉 DEBUG CMS Analysis 块，写入输出文件
    
#     Args:
#         input_file: 输入文件路径
#         output_file: 输出文件路径
#     """
#     with open(input_file, 'r', encoding='utf-8') as f:
#         lines = f.readlines()
    
#     filtered_lines = []
#     i = 0
    
#     while i < len(lines):
#         line = lines[i]
        
#         # 检测是否是 DEBUG 块的开始
#         if line.strip().startswith('[DEBUG CMS Analysis #'):
#             # 检查前一行是否为空行，如果是则删除它
#             if filtered_lines and filtered_lines[-1].strip() == '':
#                 filtered_lines.pop()
            
#             # 跳过 DEBUG 块的第一行
#             i += 1
            
#             # 继续跳过所有以两个空格开头的统计信息行
#             while i < len(lines):
#                 current_line = lines[i]
                
#                 # 如果是以两个空格开头的行，继续跳过
#                 if current_line.startswith('  ') and current_line.strip() != '':
#                     i += 1
#                     # 检查是否包含 "Current p:"，这是最后一行
#                     if 'Current p:' in current_line:
#                         # 检查下一行是否为空行，如果是也跳过
#                         if i < len(lines) and lines[i].strip() == '':
#                             i += 1
#                         break
#                 else:
#                     # 如果遇到不是以两个空格开头的行，说明调试块结束
#                     break
#         else:
#             # 不是 DEBUG 块，保留这一行
#             filtered_lines.append(line)
#             i += 1
    
#     # 写入输出文件
#     with open(output_file, 'w', encoding='utf-8') as f:
#         f.writelines(filtered_lines)
    
#     print(f"过滤完成！")
#     print(f"输入文件: {input_file}")
#     print(f"输出文件: {output_file}")
#     print(f"原始行数: {len(lines)}")
#     print(f"过滤后行数: {len(filtered_lines)}")
#     print(f"删除行数: {len(lines) - len(filtered_lines)}")


# if __name__ == '__main__':
#     input_file = 'yfp_h1y3_ca16.txt'
#     output_file = 'yfp_h1y3_ca16_filter.txt'
    
#     filter_debug_output(input_file, output_file)
