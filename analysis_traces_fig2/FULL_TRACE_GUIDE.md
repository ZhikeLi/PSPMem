# Full Trace Analysis Guide

## 📊 Overview

The comparison tool now supports **full trace analysis** without sampling. Simply omit the `--samples` parameter to analyze the entire trace file.

---

## 🚀 Usage

### Full Trace Analysis (NEW) ⭐
```bash
# Analyze entire trace files (no sampling)
python compare_workloads.py --workloads bert_p ycsb_f_p --export-data
```

### Sampling Mode (Original)
```bash
# Analyze with sampling (faster)
python compare_workloads.py --workloads bert_p ycsb_f_p --samples 500000 --export-data
```

---

## 📋 Comparison

| Mode | Command | Speed | Accuracy | Use Case |
|------|---------|-------|----------|----------|
| **Full** | No `--samples` | Slower | 100% | Final paper figures |
| **Sampling** | `--samples 500000` | Faster | ~95% | Quick preview |

---

## ⚡ Performance Guide

### Small Files (< 2 GB)
```bash
# Use full trace analysis
python compare_workloads.py --workloads bert_p ycsb_f_p --export-data
```
**Time:** 2-5 minutes

### Medium Files (2-5 GB)
```bash
# Option 1: Full analysis (recommended for final figures)
python compare_workloads.py --workloads ycsb_f_p xz_p --export-data

# Option 2: Sampling (for quick preview)
python compare_workloads.py --workloads ycsb_f_p xz_p --samples 1000000 --export-data
```
**Full:** 5-10 minutes  
**Sampling:** 2-3 minutes

### Large Files (> 5 GB)
```bash
# Option 1: Full analysis (for publication)
python compare_workloads.py --workloads gapbs_page_rank_p --export-data

# Option 2: Sampling (for testing)
python compare_workloads.py --workloads gapbs_page_rank_p --samples 2000000 --export-data
```
**Full:** 10-20 minutes  
**Sampling:** 3-5 minutes

---

## 💡 Recommended Workflow

### Step 1: Quick Preview (Sampling)
```bash
# Fast preview with sampling
python compare_workloads.py --workloads bert_p ycsb_f_p --samples 500000
```
**Purpose:** Check if the workloads show interesting characteristics

### Step 2: Final Analysis (Full Trace)
```bash
# Full analysis for paper
python compare_workloads.py --workloads bert_p ycsb_f_p --export-data
```
**Purpose:** Generate publication-quality figures with complete data

---

## 📊 Example Commands

### Two Workloads (Full Trace)
```bash
python compare_workloads.py --workloads bert_p ycsb_f_p --export-data
```

### Three Workloads (Full Trace)
```bash
python compare_workloads.py --workloads bert_p ycsb_f_p xz_p --export-data
```

### All Five Workloads (Full Trace)
```bash
python compare_workloads.py --workloads bert_p ycsb_f_p xz_p splash_radiosity_p gapbs_page_rank_p --export-data
```

### Mixed: Some Full, Some Sampled
```bash
# Not directly supported, run separately:

# Full analysis for small files
python compare_workloads.py --workloads bert_p ycsb_f_p --export-data

# Sampled analysis for large file
python compare_workloads.py --workloads gapbs_page_rank_p --samples 2000000 --export-data
```

---

## 🎯 File Size Reference

| Workload | File Size | Full Analysis Time | Recommended |
|----------|-----------|-------------------|-------------|
| `bert_p` | 1.2 GB | ~3 min | ✅ Full |
| `bert_hint` | 1.2 GB | ~3 min | ✅ Full |
| `ycsb_f_p` | 3.4 GB | ~8 min | ✅ Full |
| `xz_p` | 2.2 GB | ~5 min | ✅ Full |
| `splash_radiosity_p` | 1.8 GB | ~4 min | ✅ Full |
| `gapbs_page_rank_p` | 13.5 GB | ~20 min | ⚠️ Consider sampling |

---

## 📝 Output Differences

### Sampling vs Full Trace

**Sampling (500K lines):**
```
Mode: Sampling (500,000 lines per workload)

Loading bert_p...
  ✓ 500,000 accesses, 8,771 unique pages
```

**Full Trace:**
```
Mode: Full trace analysis (reading all data)

Loading bert_p...
  ✓ 45,234,567 accesses, 123,456 unique pages
```

---

## ⚙️ Technical Details

### Default Behavior
- **Without `--samples`**: Reads entire file (`max_lines=None`)
- **With `--samples N`**: Reads first N lines

### Memory Usage
- **Sampling (500K)**: ~100 MB per workload
- **Full trace**: Depends on file size
  - 1 GB file ≈ 200 MB memory
  - 3 GB file ≈ 600 MB memory
  - 13 GB file ≈ 2.5 GB memory

### Accuracy
- **Sampling**: Representative if sample size > 100K
- **Full trace**: 100% accurate

---

## 🎓 Best Practices

### For Paper Submission
```bash
# Use full trace analysis
python compare_workloads.py --workloads bert_p ycsb_f_p --export-data
```
**Why:** Reviewers may ask about sampling bias

### For Exploration
```bash
# Use sampling for speed
python compare_workloads.py --workloads bert_p ycsb_f_p --samples 500000
```
**Why:** Faster iteration during analysis

### For Large Files
```bash
# Start with sampling
python compare_workloads.py --workloads gapbs_page_rank_p --samples 2000000

# If needed, run full analysis overnight
nohup python compare_workloads.py --workloads gapbs_page_rank_p --export-data > full_analysis.log 2>&1 &
```

---

## 🔍 Verification

### Check if using full trace
```bash
# Look for this line in output:
Mode: Full trace analysis (reading all data)
```

### Check if using sampling
```bash
# Look for this line in output:
Mode: Sampling (500,000 lines per workload)
```

---

## ✅ Summary

| Feature | Command |
|---------|---------|
| **Full trace** | `python compare_workloads.py --workloads bert_p ycsb_f_p --export-data` |
| **Sampling** | `python compare_workloads.py --workloads bert_p ycsb_f_p --samples 500000 --export-data` |
| **Default** | Full trace (no sampling) |

---

**Last Updated:** 2026-01-25  
**Version:** 2.1 (with full trace support)
