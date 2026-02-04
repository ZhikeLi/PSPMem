#!/bin/bash

g++ -std=c++17 -O2 -o main *.cpp

if [ "$#" -ne 3 ]; then
    echo "Usage: $0 <output_dir> <config_id> <suffix>"
    echo "Example: $0 ./results0 h1y7 ca1_test"
    exit 1
fi

OUTPUT_DIR=$1
ID=$2
SUFFIX=$3

# Create output directory if it doesn't exist
if [ ! -d "$OUTPUT_DIR" ]; then
    echo "Creating output directory: $OUTPUT_DIR"
    mkdir -p "$OUTPUT_DIR"
fi

# Define arrays for trace files and their corresponding output names
TRACES=(
    "bert_p.trace"
    "gapbs_page_rank_p.trace"
    "splash_radiosity_p.trace"
    "xz_p.trace"
    "ycsb_f_p.trace"
)

NAMES=(
    "bp"
    "gprp"
    "srp"
    "xp"
    "yfp"
)

# Check if arrays have the same length
if [ "${#TRACES[@]}" -ne "${#NAMES[@]}" ]; then
    echo "Error: The number of traces and output names must match."
    exit 1
fi

# Loop through the arrays
for i in "${!TRACES[@]}"; do
    TRACE="${TRACES[$i]}"
    NAME="${NAMES[$i]}"
    
    echo "Running simulation for ${TRACE}..."
    ./main ../traces/${TRACE} > ${OUTPUT_DIR}/${NAME}_${ID}_${SUFFIX}.txt
done

echo "All simulations completed."
