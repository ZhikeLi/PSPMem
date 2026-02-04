#!/bin/bash

g++ -std=c++17 -O2 -o main HardwareProfiler.cpp main.cpp MemoryManager.cpp

OUTPUT_DIR=$1

# Create output directory if it doesn't exist
if [ ! -d "$OUTPUT_DIR" ]; then
    echo "Creating output directory: $OUTPUT_DIR"
    mkdir -p "$OUTPUT_DIR"
fi

# Define arrays for trace files and their corresponding output names
TRACES=(
    "../traces/bert_p.trace"
    "../traces/splash_radiosity_p.trace"
    "../traces/xz_p.trace"
    "../traces/ycsb_f_p.trace"
    "../traces/gapbs_page_rank_p.trace"
    # "../traces/trace_synthetic_workloads/Physical/synthetic_hash_p.trace"
    # "../traces/trace_synthetic_workloads/Physical/synthetic_heap_p.trace"
    # "../traces/trace_synthetic_workloads/Physical/synthetic_indirect_delta_p.trace"
    # "../traces/trace_synthetic_workloads/Physical/synthetic_stride_p.trace"
    # "../traces/trace_synthetic_workloads/Physical/synthetic_true_rand_p.trace"
)

NAMES=(
    "bp"
    "srp"
    "xp"
    "yfp"
    "gprp"
    # "shp"
    # "shep"
    # "sidp"
    # "ssp"
    # "strp"
)

# Check if arrays have the same length
if [ "${#TRACES[@]}" -ne "${#NAMES[@]}" ]; then
    echo "Error: The number of traces and output names must match."
    exit 1
fi

# Define configurations
# Memory configs: name host_mb cxl_mb
MEM_CONFIGS=(
    "h1y1 32 32"
    "h1y3 16 48"
    "h1y7 8 56"
)

# Associativity configs: name value
ASSOC_CONFIGS=(
    # "ca1 1"
    # "ca8 8"
    "ca16 16"
    # "ca32 32"
)

# Loop through the arrays
for i in "${!TRACES[@]}"; do
    TRACE="${TRACES[$i]}"
    NAME="${NAMES[$i]}"
    
    echo "Running simulations for ${TRACE}..."

    for mem_conf in "${MEM_CONFIGS[@]}"; do
        read -r mem_name host_mb cxl_mb <<< "$mem_conf"
        
        for assoc_conf in "${ASSOC_CONFIGS[@]}"; do
            read -r assoc_name assoc_val <<< "$assoc_conf"
            
            OUTPUT_FILE="${OUTPUT_DIR}/${NAME}_${mem_name}_${assoc_name}.txt"
            echo "  Config: ${mem_name} (${host_mb}MB/${cxl_mb}MB), ${assoc_name} (Assoc: ${assoc_val})"
            ./main "${TRACE}" "$host_mb" "$cxl_mb" "$assoc_val" > "$OUTPUT_FILE"
        done
    done
done

echo "All simulations completed."
