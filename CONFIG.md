# PSPMem Runtime Configuration

The simulator keeps four required positional arguments and accepts optional runtime settings after them:

```bash
./main <trace_file> <host_ddr_mb> <cxl_cache_mb> <cflru_associativity> \
  [key=value ...] [--config <file>]
```

Both `key=value` and `--key=value` forms are accepted. A configuration file contains one `key=value` entry per line; blank lines and text after `#` are ignored. Arguments are applied from left to right, including `--config`, so later values take precedence.

## Required inputs

| Parameter | Default | Unit | Meaning | CLI/config location |
| --- | --- | --- | --- | --- |
| `trace_file` | required | path | Input memory-access trace. | Positional argument 1 only |
| `host_size_mb` | required | MiB | Host DDR capacity. | Positional argument 2; optional override key `host_size_mb` |
| `cxl_size_mb` | required | MiB | CXL DRAM-cache capacity. | Positional argument 3; optional override key `cxl_size_mb` |
| `cflru_associativity` | required | entries/set | CFLRU set associativity; must be greater than zero. | Positional argument 4; optional override key `cflru_associativity` |

## Core runtime settings

| Parameter | Default | Unit | Meaning | CLI/config location |
| --- | ---: | --- | --- | --- |
| `cache_line_set_size_exponent` | `6` | exponent | Slice granularity `n`: `2^n` sets per 4 KiB page; valid range `0..6`. | Optional key; aliases `slice_exponent`, `n` |
| `migration_quota_bytes_per_sec` | `268435456` | bytes/s | Promotion bandwidth quota. | Optional key |
| `migration_interval_ns` | `10000000` | ns | Migration execution interval; must be nonzero. | Optional key |
| `thr_update_interval_ns` | `100000000` | ns | Adaptive-threshold update interval; must be nonzero. | Optional key |
| `profiler_epoch_interval_ns` | `1000000000` | ns | Profiler epoch interval; must be nonzero. | Optional key |
| `cms_w` | `320` | counters/row | Count-Min Sketch width; must be positive. | Optional key; alias `cms_width` |
| `cms_d` | `2` | rows | Count-Min Sketch depth; must be positive. | Optional key; alias `cms_depth` |
| `cms_counter_bits` | `32` | bits | CMS counter mode; valid values are `16` and `32`, and 16-bit mode saturates at `65535`. | Optional key |
| `slice_activation_touches` | `1` | touches | Touches required to activate a slice; valid values are `1` and `2`. | Optional key |
| `promotion_confirm_epochs` | `1` | epochs | Consecutive profiler epochs required before promotion; valid values are `1` and `2`. | Optional key |
| `cflru_clean_eviction_range` | `1000` | LRU entries | Clean-first search window; the effective value is limited by associativity and becomes zero when WDE is disabled. | Optional key; alias `cpsw` |
| `wde_enabled` | `true` | boolean | Enables the simulator's write-sensitive demotion behavior. | Optional key |

## Latency, remapping, WAF, and output settings

| Parameter | Default | Unit | Meaning | CLI/config location |
| --- | ---: | --- | --- | --- |
| `host_ddr_read_latency_ns` | `100` | ns | Host DDR read latency. | Optional key |
| `host_ddr_write_latency_ns` | `110` | ns | Host DDR write latency. | Optional key |
| `cxl_dram_read_latency_ns` | `300` | ns | CXL DRAM-cache read latency. | Optional key |
| `cxl_dram_write_latency_ns` | `330` | ns | CXL DRAM-cache write latency. | Optional key |
| `cxl_nand_read_latency_ns` | `75000` | ns | CXL NAND read latency. | Optional key |
| `cxl_nand_write_latency_ns` | `900000` | ns | CXL NAND write latency. | Optional key |
| `srt_lookup_latency_ns` | `0` | ns | Additional modeled lookup cost for sparse remapping-table accesses. The revised remapping path is part of the core simulator and has no separate enable switch. | Optional key |
| `flash_internal_page_bytes` | `4096` | bytes | Internal flash program granularity used by WAF accounting; valid values are `4096`, `16384`, and `65536`. | Optional key |
| `nand_capacity_bytes` | `1099511627776` | bytes | NAND capacity used by reported utilization/accounting fields. | Optional key |
| `unique_stats_enabled` | `true` | boolean | Enables unique-page and unique-cache-line accounting. | Optional key; alias `unique_stats` |
| `stats_json_path` | `stats.json` | path | Machine-readable statistics output file. | Optional key; alias `stats_json` |

There is no separate RMW toggle. `wde_enabled` controls write-sensitive demotion, while `flash_internal_page_bytes` selects the device-program granularity used for WAF reporting.

Boolean values accept `true`/`false`, `yes`/`no`, `on`/`off`, or `1`/`0` (case-insensitive).

Example:

```bash
./main ../traces/bert_p.trace 32 32 16 \
  cms_counter_bits=16 \
  srt_lookup_latency_ns=5 \
  wde_enabled=true \
  stats_json_path=stats.json
```
