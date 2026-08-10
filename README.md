# PSPMem

**Sparsity-Aware Dynamic Slicing and Write-Sensitive Migration for CXL-SSD Tiered Memory Systems**

## Overview

PSPMem is a memory management simulator for CXL-based tiered memory systems that implements intelligent page migration strategies with sparsity awareness and write-sensitive optimizations. The system manages data placement across three memory tiers: Host DDR, CXL DRAM Cache, and CXL NAND, using adaptive policies to minimize access latency and NAND wear.

The `tcad-revision` branch contains the simulator source corresponding to the revised IEEE TCAD submission. The `main` branch is retained as the artifact associated with the original submission.

## Key Features

- **Sparsity-Aware Migration**: Tracks cache line-level access patterns within pages to migrate only hot data slices
- **Write-Sensitive Demotion**: Optimizes dirty page handling to reduce NAND write operations
- **Victim Cache Architecture**: Implements DDR and CXL victim caches to improve hit rates and reduce eviction overhead
- **Set-Associative CFLRU**: Uses Clean-First LRU replacement with configurable associativity
- **Adaptive Threshold Policy**: Dynamically adjusts hotness thresholds based on bandwidth utilization and ping-pong effects
- **Count-Min Sketch**: Efficient frequency estimation for hot page identification

## Architecture

### Memory Tiers

1. **Host DDR**: Fast local memory with ~100ns latency
2. **CXL DRAM Cache**: Medium-latency cache (~300ns) within CXL-SSD
3. **CXL NAND**: High-capacity, high-latency storage (~75μs read, ~900μs write)

### Core Components

- **HardwareProfiler**: Tracks page hotness using Count-Min Sketch and maintains sparsity maps
- **MemoryManager**: Handles memory access, migration, and replacement policies
- **UpdatableMinHeap**: Efficient data structure for maintaining top-k hot pages
- **Victim Cache**: Temporary storage for evicted pages to improve resurrection performance

## Building

### Prerequisites

**Operating System:**
- Linux environment recommended (tested on Ubuntu 20.04.5 LTS with Linux Kernel 5.17.4)
- The simulator is designed to be platform-independent

**Software Requirements:**
- C++17 compatible compiler (g++ recommended)
- Standard C++ libraries

**Hardware Recommendations:**
- 32GB of DRAM or more for fast and stable simulation
- The simulator can consume significant memory for large trace files

### Compilation

```bash
g++ -std=c++17 -O2 -o main \
  HardwareProfiler.cpp \
  main.cpp \
  MemoryManager.cpp
```

## Usage

### Basic Execution

```bash
./main <trace_file> <host_ddr_mb> <cxl_cache_mb> <cflru_associativity> \
  [key=value ...] [--config <file>]
```

**Parameters:**
- `trace_file`: Path to memory trace file
- `host_ddr_mb`: Host DDR capacity in MB
- `cxl_cache_mb`: CXL DRAM cache capacity in MB
- `cflru_associativity`: Set associativity for CFLRU replacement
- `key=value`: Optional runtime override; a leading `--` is also accepted
- `--config <file>`: Optional file containing one `key=value` setting per line

**Example:**
```bash
./main ../traces/bert_p.trace 32 32 16
```

Optional overrides and configuration-file keys are documented in [CONFIG.md](CONFIG.md). Options are applied from left to right, so a later setting overrides an earlier one.

### Batch Simulations

Use the provided script to run multiple configurations:

```bash
./run_simulations_all.sh <output_directory>
```

This script:
- Compiles the simulator
- Runs simulations across multiple workloads
- Tests different memory configurations (e.g., 32MB/32MB, 16MB/48MB, 8MB/56MB)
- Varies CFLRU associativity settings
- Saves results to organized output files

### Flash Lifetime Calculator

A utility to estimate the operational lifespan of CXL-SSD based on simulation results (NAND write counts and duration), following the methodology in USENIX ATC '23.

**Building:**
```bash
g++ -O2 -o flashLifeCalculator flashLifeCalculator.cpp
```

**Usage:**
```bash
./flashLifeCalculator <start_time_ns> <end_time_ns> <total_nand_writes>
```

**Batch Calculation:**
Use the provided script for preset workloads:
```bash
./run_flashLifeCalc.sh
```

## Workloads and Trace Files

### Supported Workloads

PSPMem has been evaluated with two types of workloads:

#### Real-World Workloads
- **BERT**: Transformer-based language model
- **PageRank (GAPBS)**: Graph analytics benchmark
- **Radiosity (SPLASH-3)**: Parallel rendering application
- **XZ (SPEC CPU)**: Compression benchmark
- **YCSB-F**: Database workload (read-modify-write pattern)

#### Synthetic Workloads
- **Hash map**: Hash table operations
- **Matrix multiply (indirect delta)**: Indirect memory access patterns
- **Min heap**: Priority queue operations
- **Random**: Random memory access
- **Stride**: Strided memory access patterns

### Obtaining Trace Files

**Option 1: Download Pre-generated Traces**

Pre-generated trace files used in research are available on Zenodo:
- [Memory Traces for CXL-flash Simulator](https://doi.org/10.5281/zenodo.7916219)

Trace file naming convention:
- `*_p.trace`: Traces with physical memory addresses
- `*_v.trace`: Traces with virtual memory addresses
- `*_hint.trace`: Traces with hints included
- `trace_synthetic_workloads.zip`: All synthetic workload traces

**Option 2: Generate Your Own Traces**

To generate custom memory traces:

1. **Install Trace Generator**
   ```bash
   git clone https://github.com/dgist-datalab/trace_generator.git
   ```
   Follow the installation instructions in the repository.

2. **Run Your Workload with Tracing**
   The trace generator will produce `*.vout` or `*.pout` files.

3. **Convert to Simulator Format**
   Use the [trace translation tool](https://github.com/spypaul/trace_translation.git):
   ```bash
   git clone https://github.com/spypaul/trace_translation.git
   ```
   Convert `*.vout` or `*.pout` files to `*.trace` format.

4. **Place Traces in Directory**
   ```bash
   mkdir -p ../traces
   cp your_trace.trace ../traces/
   ```

### Trace File Organization

Recommended directory structure:
```
PSPMem/
├── traces/
│   ├── bert_p.trace
│   ├── splash_radiosity_p.trace
│   ├── xz_p.trace
│   ├── ycsb_f_p.trace
│   ├── gapbs_page_rank_p.trace
│   └── trace_synthetic_workloads/
│       └── Physical/
│           ├── synthetic_hash_p.trace
│           ├── synthetic_heap_p.trace
│           ├── synthetic_indirect_delta_p.trace
│           ├── synthetic_stride_p.trace
│           └── synthetic_true_rand_p.trace
└── PSPMem/
    ├── main.cpp
    └── ...
```

## Configuration Parameters

The revised simulator accepts runtime overrides for the Count-Min Sketch dimensions and counter width, slice granularity, migration timing and budgets, tier latencies, sparse-remapping lookup latency, write-sensitive demotion, WAF accounting granularity, and statistics output. Defaults remain defined in `types.h`; normal runs do not require editing source code. See [CONFIG.md](CONFIG.md) for the public runtime interface and validation constraints.

## Output Statistics

The simulator provides detailed periodic and final statistics:

It also writes a machine-readable JSON report to `stats.json` by default. Set `stats_json_path=<path>` to select another output path; `unique_stats_enabled=false` disables unique-page/cache-line tracking when that accounting is not needed.

### Periodic Output (every threshold update interval)
- Timestamp
- Bandwidth density ratio (BDR_CXL)
- Ping-pong severity (PPS%)
- Access counts and read ratio
- Adaptive percentile (p%)
- Hotness threshold
- Hit rates (Total, DDR, CXL)
- NAND operations (reads, writes)
- Average latency
- Memory usage (DDR, CXL)
- Migration volumes (promotion, demotion)
- Unique pages and cache lines accessed

### Final Report
- Overall performance metrics
- Hit rate breakdown
- Average access latency
- NAND read/write statistics
- Memory utilization
- Dirty page tracking
- Sparsity and migration analysis
- Cache line access distribution

## Project Structure

```
PSPMem/
├── HardwareProfiler.h/cpp    # Page hotness tracking and sparsity profiling
├── MemoryManager.h/cpp       # Core memory management and migration logic
├── UpdatableMinHeap.h        # Min-heap for top-k hot page tracking
├── types.h                   # System constants and data structures
├── main.cpp                  # Entry point and trace processing
├── CONFIG.md                 # Runtime configuration reference
├── run_simulations_all.sh    # Batch simulation script
├── flashLifeCalculator.cpp   # CXL-SSD lifetime estimation tool
├── run_flashLifeCalc.sh      # Batch lifetime calculation script
└── README.md                 # This file
```

## Algorithm Details

### Migration Strategy

1. **Promotion (CXL → DDR)**:
   - Identify hot pages using Count-Min Sketch
   - Promote cache line sets (not individual lines) above hotness threshold
   - Make space in DDR using CFLRU victim selection
   - Track ping-pong effects to prevent thrashing

2. **Demotion (DDR → CXL/NAND)**:
   - Evict cold pages from DDR sets when space needed
   - Dirty pages demoted to CXL cache to avoid NAND writes
   - Clean pages can be evicted directly to NAND
   - Victim cache used as intermediate buffer

3. **Victim Cache Management**:
   - Stores recently evicted pages for fast resurrection
   - Separate victim caches for DDR and CXL tiers
   - LRU-based victim eviction when full
   - Dirty victims preferentially moved to CXL cache

### Adaptive Threshold

The hotness threshold adapts based on:
- **Bandwidth density ratio**: Adjusts for CXL vs DDR access patterns
- **Ping-pong severity**: Reduces threshold if excessive migration occurs
- **Activity level**: Confidence weighting based on access volume
- **Migration quota**: Rate-limits promotion to prevent bandwidth saturation

## Performance Considerations

- **Sparsity Tracking**: Reduces migration overhead by identifying truly hot cache lines
- **Write Optimization**: Minimizes NAND writes through intelligent dirty page handling
- **Set-Associative Design**: Reduces conflict misses and improves space utilization
- **Victim Caching**: Improves performance for workloads with temporal locality

## References

### Workload Benchmarks

1. **BERT**: Devlin, J., et al. "BERT: Pre-training of Deep Bidirectional Transformers for Language Understanding." NAACL 2019.
2. **GAPBS**: Beamer, S., et al. "The GAP Benchmark Suite." arXiv:1508.03619, 2015.
3. **SPLASH-3**: Sakalis, C., et al. "Splash-3: A Properly Synchronized Benchmark Suite for Contemporary Research." ISPASS 2016.
4. **SPEC CPU**: Standard Performance Evaluation Corporation. [https://www.spec.org/cpu/](https://www.spec.org/cpu/)
5. **XZ Utils**: Lasse Collin. [https://tukaani.org/xz/](https://tukaani.org/xz/)
6. **YCSB**: Cooper, B., et al. "Benchmarking Cloud Serving Systems with YCSB." SoCC 2010.

### Related Tools

- **Trace Generator**: [https://github.com/dgist-datalab/trace_generator](https://github.com/dgist-datalab/trace_generator)
- **Trace Translation**: [https://github.com/spypaul/trace_translation](https://github.com/spypaul/trace_translation)
- **MQSim CXL**: [https://github.com/spypaul/MQSim_CXL](https://github.com/spypaul/MQSim_CXL)
- **Trace Files Repository**: [https://doi.org/10.5281/zenodo.7916219](https://doi.org/10.5281/zenodo.7916219)

## License

[Add your license information here]

## Citation

[Add citation information if this is research work]

## Contact

[Add contact information]
