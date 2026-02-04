
import sys
import os

# Add current directory to path so we can import plot_heatmap
sys.path.append(os.getcwd())

import plot_heatmap

def main():
    # Collect all dictionaries
    dicts = []
    for i in range(1, 24):
        name = f'hotcacheline_list{i}'
        if hasattr(plot_heatmap, name):
            dicts.append(getattr(plot_heatmap, name))
        else:
            print(f"Warning: {name} not found", file=sys.stderr)
            dicts.append({})

    # Determine all unique keys across all dictionaries to ensure alignment
    all_keys = set()
    for d in dicts:
        all_keys.update(d.keys())
    
    sorted_keys = sorted(list(all_keys))

    # Print header (optional, but good for checking)
    # print("\t".join([f"List{i+1}" for i in range(len(dicts))]))

    # Print data rows
    # Each row corresponds to one of the 23 lists (hotcacheline_list1...23)
    # Each column corresponds to a key (cacheline index)
    for d in dicts:
        row_values = []
        for key in sorted_keys:
            # Use get(key, 0) to handle missing keys (sparse dictionaries)
            # Assuming missing value means 0 count
            val = d.get(key, 0)
            row_values.append(str(val))
        
        # Output as tab-separated values for easy pasting into Excel
        print("\t".join(row_values))

if __name__ == "__main__":
    main()
