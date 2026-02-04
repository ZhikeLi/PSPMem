import matplotlib.pyplot as plt
import numpy as np
import seaborn as sns
import os

# Set academic plotting style
try:
    plt.style.use('seaborn-v0_8-paper')
except:
    try:
        plt.style.use('seaborn-paper')
    except:
        plt.style.use('default')
        
sns.set_context("paper", font_scale=1.5)
plt.rcParams['font.family'] = 'serif'
plt.rcParams['axes.linewidth'] = 1.5

# Configuration parameters
PAGE_SIZE = 4096  # 4KB page size
CACHE_LINE_SIZE = 64  # 64B cache line size

def read_trace_file(trace_file, max_lines=None):
    """
    Read and parse trace file
    
    Args:
        trace_file: Path to trace file
        max_lines: Maximum number of lines to read (for sampling), None means read all
    
    Returns:
        timestamps: Timestamp array
        addresses: Address array
        operations: Operation type array (1=read, 0=write)
    """
    print(f"Reading trace file: {trace_file}")
    
    timestamps = []
    addresses = []
    operations = []
    
    with open(trace_file, 'r') as f:
        for i, line in enumerate(f):
            if max_lines and i >= max_lines:
                break
                
            # Skip empty lines and comments
            line = line.strip()
            if not line or line.startswith('#'):
                continue
            
            try:
                parts = line.split()
                if len(parts) >= 5:
                    timestamp = int(parts[0])
                    address = int(parts[2])
                    operation = int(parts[4])
                    
                    timestamps.append(timestamp)
                    addresses.append(address)
                    operations.append(operation)
            except (ValueError, IndexError) as e:
                print(f"Warning: Failed to parse line {i+1}: {line}")
                continue
    
    print(f"Successfully read {len(timestamps):,} access records")
    
    return np.array(timestamps), np.array(addresses), np.array(operations)

def get_page_trace(addresses, page_size=PAGE_SIZE):
    """
    Convert address sequence to page access sequence
    
    Args:
        addresses: Address array
        page_size: Page size (bytes)
    
    Returns:
        page_trace: Page ID sequence
    """
    return addresses // page_size

def analyze_read_write_ratio(operations):
    """
    Analyze read/write ratio
    
    Args:
        operations: Operation type array (1=read, 0=write)
    
    Returns:
        read_ratio: Read operation percentage
        write_ratio: Write operation percentage
    """
    reads = np.sum(operations == 1)
    writes = np.sum(operations == 0)
    total = len(operations)
    
    read_ratio = reads / total * 100
    write_ratio = writes / total * 100
    
    print(f"\n=== Read/Write Ratio Analysis ===")
    print(f"Read operations: {reads:,} ({read_ratio:.2f}%)")
    print(f"Write operations: {writes:,} ({write_ratio:.2f}%)")
    
    return read_ratio, write_ratio

def analyze_address_space(addresses):
    """
    Analyze address space distribution
    
    Args:
        addresses: Address array
    
    Returns:
        Statistics dictionary
    """
    min_addr = np.min(addresses)
    max_addr = np.max(addresses)
    addr_range = max_addr - min_addr
    unique_addrs = len(np.unique(addresses))
    
    print(f"\n=== Address Space Analysis ===")
    print(f"Min address: {min_addr:,} ({min_addr / (1024**3):.2f} GB)")
    print(f"Max address: {max_addr:,} ({max_addr / (1024**3):.2f} GB)")
    print(f"Address range: {addr_range:,} ({addr_range / (1024**3):.2f} GB)")
    print(f"Unique addresses: {unique_addrs:,}")
    
    return {
        'min_addr': min_addr,
        'max_addr': max_addr,
        'addr_range': addr_range,
        'unique_addrs': unique_addrs
    }

def plot_motivation_figure(trace, window_size=5000, top_k_ratio=0.1):
    """
    Plot Motivation Figure: Skewness (Left) & Dynamism (Right)
    """
    n_unique_pages = len(np.unique(trace))
    top_k = int(n_unique_pages * top_k_ratio)
    
    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(12, 4.5))
    
    # --- 1. 偏斜性分析 (Skewness / CDF) ---
    # 统计全局访问频率
    unique, counts = np.unique(trace, return_counts=True)
    sorted_counts = np.sort(counts)[::-1] # 降序排列
    
    # 计算累积分布
    cumulative_access = np.cumsum(sorted_counts)
    cumulative_access_ratio = cumulative_access / cumulative_access.max() * 100
    
    # 内存占用比例 (X轴)
    memory_footprint_ratio = np.arange(1, len(sorted_counts) + 1) / len(sorted_counts) * 100
    
    ax1.plot(memory_footprint_ratio, cumulative_access_ratio, 
             color='#C0392B', linewidth=2.5, label='YCSB-Like Workload')
    
    # 标注关键点 (例如 Top 10% 承载了多少流量)
    hot_cutoff_x = 10
    hot_cutoff_y = cumulative_access_ratio[int(len(sorted_counts)*0.1)]
    ax1.scatter([hot_cutoff_x], [hot_cutoff_y], color='black', zorder=5)
    ax1.annotate(f'Top 10% Pages\nServe {hot_cutoff_y:.1f}% Accesses', 
                 xy=(hot_cutoff_x, hot_cutoff_y), xytext=(25, 60),
                 arrowprops=dict(arrowstyle="->", connectionstyle="arc3,rad=.2"))

    ax1.set_xlabel('Memory Footprint (%)')
    ax1.set_ylabel('Cumulative Accesses (%)')
    ax1.set_title('(a) Access Skewness (Zipfian)')
    ax1.grid(True, linestyle='--', alpha=0.6)
    ax1.set_xlim(0, 100)
    ax1.set_ylim(0, 105)

    # --- 2. 动态性分析 (Jaccard Similarity over Time) ---
    jaccard_indices = []
    timestamps = []
    
    # 滑动窗口计算
    num_windows = len(trace) // window_size
    prev_hot_set = set()
    
    for i in range(num_windows):
        window_start = i * window_size
        window_end = (i + 1) * window_size
        chunk = trace[window_start:window_end]
        
        # 提取当前窗口的 Top-K 热页
        u, c = np.unique(chunk, return_counts=True)
        # 获取 Top-K 的索引
        top_indices = np.argsort(c)[::-1][:top_k]
        curr_hot_set = set(u[top_indices])
        
        if i > 0:
            # 计算 Jaccard Index
            intersection = len(prev_hot_set.intersection(curr_hot_set))
            union = len(prev_hot_set.union(curr_hot_set))
            similarity = intersection / union if union > 0 else 0
            jaccard_indices.append(similarity)
            timestamps.append(i)
            
        prev_hot_set = curr_hot_set

    ax2.plot(timestamps, jaccard_indices, marker='o', markersize=6,
             color='#2980B9', linewidth=2, linestyle='-')
    
    # 添加"Phase Change"的标注
    ax2.axvspan(3, 5, color='gray', alpha=0.1, label='Phase Change')
    ax2.annotate('Hotspot Drift', xy=(4, 0.3), xytext=(6, 0.6),
                 arrowprops=dict(arrowstyle="->", color='black'))

    ax2.set_xlabel('Time Window (Epoch)')
    ax2.set_ylabel('Hot Set Similarity (Jaccard Index)')
    ax2.set_title('(b) Temporal Dynamism (Hotspot Drift)')
    ax2.set_ylim(0, 1.0)
    ax2.grid(True, linestyle='--', alpha=0.6)

    plt.tight_layout()
    plt.savefig('motivation_analysis.pdf', bbox_inches='tight')
    print("Figure generated: motivation_analysis.pdf")

def main(trace_file, max_lines=None, window_size=50000, top_k_ratio=0.1):
    """
    Main function: Analyze trace file and generate visualizations
    
    Args:
        trace_file: Path to trace file
        max_lines: Maximum lines to read (None means read all)
        window_size: Time window size (for dynamism analysis)
        top_k_ratio: Top-K hot page ratio
    """
    # 1. Read trace file
    timestamps, addresses, operations = read_trace_file(trace_file, max_lines)
    
    if len(addresses) == 0:
        print("Error: No valid data read")
        return
    
    # 2. Analyze read/write ratio
    read_ratio, write_ratio = analyze_read_write_ratio(operations)
    
    # 3. Analyze address space
    addr_stats = analyze_address_space(addresses)
    
    # 4. Convert to page access sequence
    page_trace = get_page_trace(addresses, PAGE_SIZE)
    unique_pages = len(np.unique(page_trace))
    print(f"\n=== Page Access Analysis ===")
    print(f"Unique pages: {unique_pages:,}")
    print(f"Total accesses: {len(page_trace):,}")
    print(f"Average accesses per page: {len(page_trace) / unique_pages:.2f}")
    
    # 5. Generate Motivation Figure
    print(f"\nGenerating visualization figures...")
    plot_motivation_figure(page_trace, window_size=window_size, top_k_ratio=top_k_ratio)
    
    # 6. Generate additional statistics charts
    plot_additional_stats(page_trace, read_ratio, write_ratio, addr_stats)

def plot_additional_stats(page_trace, read_ratio, write_ratio, addr_stats):
    """
    Generate additional statistics charts
    """
    fig, ((ax1, ax2), (ax3, ax4)) = plt.subplots(2, 2, figsize=(14, 10))
    
    # 1. Read/Write ratio pie chart
    ax1.pie([read_ratio, write_ratio], 
            labels=['Read', 'Write'],
            autopct='%1.1f%%',
            colors=['#3498DB', '#E74C3C'],
            startangle=90)
    ax1.set_title('(a) Read/Write Operation Ratio')
    
    # 2. Page access frequency distribution (log scale)
    unique, counts = np.unique(page_trace, return_counts=True)
    sorted_counts = np.sort(counts)[::-1]
    
    ax2.plot(range(1, len(sorted_counts) + 1), sorted_counts, 
             color='#9B59B6', linewidth=2)
    ax2.set_xlabel('Page Rank (by Access Frequency)')
    ax2.set_ylabel('Access Count')
    ax2.set_title('(b) Page Access Frequency Distribution')
    ax2.set_yscale('log')
    ax2.set_xscale('log')
    ax2.grid(True, linestyle='--', alpha=0.6)
    
    # 3. Access frequency histogram
    ax3.hist(counts, bins=50, color='#1ABC9C', edgecolor='black', alpha=0.7)
    ax3.set_xlabel('Access Count')
    ax3.set_ylabel('Number of Pages')
    ax3.set_title('(c) Access Frequency Histogram')
    ax3.set_yscale('log')
    ax3.grid(True, linestyle='--', alpha=0.6)
    
    # 4. Statistics summary text
    ax4.axis('off')
    summary_text = f"""
    === Trace Statistics Summary ===
    
    Total accesses: {len(page_trace):,}
    Unique pages: {len(unique):,}
    
    Read ops: {read_ratio:.2f}%
    Write ops: {write_ratio:.2f}%
    
    Address range: {addr_stats['addr_range'] / (1024**3):.2f} GB
    Unique addresses: {addr_stats['unique_addrs']:,}
    
    Hottest page accesses: {sorted_counts[0]:,}
    Median access count: {int(np.median(counts)):,}
    Average access count: {int(np.mean(counts)):,}
    """
    ax4.text(0.1, 0.5, summary_text, fontsize=12, family='monospace',
             verticalalignment='center')
    
    plt.tight_layout()
    plt.savefig('trace_statistics.pdf', bbox_inches='tight')
    print("Statistics figure generated: trace_statistics.pdf")

# Execute analysis
if __name__ == "__main__":
    import sys
    
    # Default parameters
    trace_file = "bert_p.trace"
    max_lines = None  # Set to None to read all, or set to a number (e.g., 1000000) for sampling
    
    # Support command line arguments
    if len(sys.argv) > 1:
        trace_file = sys.argv[1]
    if len(sys.argv) > 2:
        max_lines = int(sys.argv[2])
    
    # Check if file exists
    if not os.path.exists(trace_file):
        print(f"Error: File '{trace_file}' does not exist")
        print(f"Usage: python trace_analysis.py <trace_file> [max_lines]")
        print(f"Example: python trace_analysis.py bert_p.trace 1000000")
        sys.exit(1)
    
    main(trace_file, max_lines=max_lines)