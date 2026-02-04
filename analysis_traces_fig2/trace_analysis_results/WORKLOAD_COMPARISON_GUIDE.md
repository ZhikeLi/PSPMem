# Multi-Workload Comparison Guide

## 📊 Recommendation for Academic Papers

### Strategy 1: **Two Representative Workloads** (Recommended) ⭐
**Best for:** Clear, focused motivation

**Approach:**
- Pick 2 workloads with **contrasting characteristics**
- Example: One with high skewness + low dynamism, another with moderate skewness + high dynamism
- Creates clean, easy-to-understand figures

**Example:**
```bash
python compare_workloads.py --workloads bert_p ycsb_f_p --samples 500000
```

### Strategy 2: **All Five Workloads**
**Best for:** Comprehensive evaluation section

**Approach:**
- Show all 5 workloads in one figure
- Use for evaluation/results section, not motivation
- May be cluttered for motivation

**Example:**
```bash
python compare_workloads.py --workloads bert_p ycsb_f_p xz_p splash_radiosity_p gapbs_page_rank_p --samples 500000
```

---

## 🎯 Usage Examples

### Basic Usage (2 workloads, combined figure)
```bash
python compare_workloads.py --workloads bert_p ycsb_f_p --samples 500000
```
**Output:** `motivation_comparison.pdf` (one figure with 2 subplots)

### Separate Figures
```bash
python compare_workloads.py --workloads bert_p ycsb_f_p --samples 500000 --mode separate
```
**Output:** 
- `skewness_comparison.pdf`
- `dynamism_comparison.pdf`

### Both Combined and Separate
```bash
python compare_workloads.py --workloads bert_p ycsb_f_p --samples 500000 --mode both
```
**Output:** All three PDF files

### Custom Parameters
```bash
python compare_workloads.py \
    --workloads bert_p ycsb_f_p xz_p \
    --samples 1000000 \
    --window-size 100000 \
    --top-k-ratio 0.05 \
    --mode combined
```

---

## 📋 Available Workloads

| Workload | Display Name | File | Size | Recommended Samples |
|----------|-------------|------|------|---------------------|
| `bert_p` | BERT | bert_p.trace | 1.2 GB | 500K - 1M |
| `bert_hint` | BERT-Hint | bert_hint.trace | 1.2 GB | 500K - 1M |
| `ycsb_f_p` | YCSB-F | ycsb_f_p.trace | 3.4 GB | 500K - 1M |
| `xz_p` | XZ | xz_p.trace | 2.2 GB | 500K - 1M |
| `splash_radiosity_p` | Radiosity | splash_radiosity_p.trace | 1.8 GB | 500K - 1M |
| `gapbs_page_rank_p` | PageRank | gapbs_page_rank_p.trace | 13.5 GB | 1M - 2M |

---

## 🎨 Output Files

### Combined Mode (Default)
**File:** `motivation_comparison.pdf`

Contains:
- **(a) Access Skewness**: CDF curves for all workloads
- **(b) Temporal Dynamism**: Jaccard similarity over time

### Separate Mode
**Files:** 
- `skewness_comparison.pdf`: Only skewness comparison
- `dynamism_comparison.pdf`: Only dynamism comparison

---

## 💡 Best Practices for Academic Papers

### For Motivation Section
**Option A: Two Contrasting Workloads**
```bash
# Example: BERT (high skew, low dynamism) vs YCSB (moderate skew, high dynamism)
python compare_workloads.py --workloads bert_p ycsb_f_p --samples 500000
```

**Why?**
- ✅ Clean, easy to read
- ✅ Clear contrast highlights the problem
- ✅ Fits well in 2-column format
- ✅ Reviewers can easily understand

**Option B: Three Representative Workloads**
```bash
# Example: BERT, YCSB, XZ
python compare_workloads.py --workloads bert_p ycsb_f_p xz_p --samples 500000
```

**Why?**
- ✅ Shows diversity without clutter
- ✅ Still readable
- ⚠️ Slightly more complex

### For Evaluation Section
**All Five Workloads**
```bash
python compare_workloads.py --workloads bert_p ycsb_f_p xz_p splash_radiosity_p gapbs_page_rank_p --samples 500000
```

**Why?**
- ✅ Comprehensive coverage
- ✅ Shows generality
- ⚠️ May be cluttered (use larger figure size)

---

## 🔍 How to Choose Workloads

### Step 1: Analyze Each Workload Individually
```bash
# Analyze each workload separately first
python trace_analysis.py bert_p.trace 500000
python trace_analysis.py ycsb_f_p.trace 500000
python trace_analysis.py xz_p.trace 500000
# ... etc
```

### Step 2: Identify Characteristics
Look at the individual `motivation_analysis.pdf` files:
- **Skewness**: How steep is the CDF curve?
- **Dynamism**: How much does Jaccard similarity vary?

### Step 3: Select Representative Workloads

**For Motivation (pick 2-3):**
- ✅ One with **high skewness** (e.g., BERT)
- ✅ One with **high dynamism** (e.g., YCSB)
- ✅ Optionally one with **moderate both** (e.g., XZ)

**For Evaluation (use all 5):**
- Show comprehensive results

---

## 📊 Example Workflow

### Scenario: Writing a Paper on Memory Management

**Step 1: Motivation Section**
```bash
# Use 2 contrasting workloads
python compare_workloads.py --workloads bert_p ycsb_f_p --samples 500000

# This generates: motivation_comparison.pdf
# Use this in your motivation section to show:
# - BERT: High skewness (good for caching), Low dynamism (stable hot set)
# - YCSB: Moderate skewness, High dynamism (challenging for static policies)
```

**Step 2: Evaluation Section**
```bash
# Use all 5 workloads
python compare_workloads.py --workloads bert_p ycsb_f_p xz_p splash_radiosity_p gapbs_page_rank_p --samples 1000000

# This generates: motivation_comparison.pdf (with all 5)
# Use this to show your solution works across diverse workloads
```

---

## ⚙️ Advanced Options

### Adjust Window Size (for Dynamism)
```bash
# Smaller window = more fine-grained dynamism detection
python compare_workloads.py --workloads bert_p ycsb_f_p --window-size 25000

# Larger window = smoother curves
python compare_workloads.py --workloads bert_p ycsb_f_p --window-size 100000
```

### Adjust Top-K Ratio
```bash
# Top 5% hot pages (more selective)
python compare_workloads.py --workloads bert_p ycsb_f_p --top-k-ratio 0.05

# Top 20% hot pages (more inclusive)
python compare_workloads.py --workloads bert_p ycsb_f_p --top-k-ratio 0.20
```

---

## 🎯 Quick Reference

| Use Case | Command | Output |
|----------|---------|--------|
| **Motivation (2 workloads)** | `python compare_workloads.py --workloads bert_p ycsb_f_p --samples 500000` | `motivation_comparison.pdf` |
| **Motivation (3 workloads)** | `python compare_workloads.py --workloads bert_p ycsb_f_p xz_p --samples 500000` | `motivation_comparison.pdf` |
| **Evaluation (all 5)** | `python compare_workloads.py --workloads bert_p ycsb_f_p xz_p splash_radiosity_p gapbs_page_rank_p --samples 1000000` | `motivation_comparison.pdf` |
| **Separate figures** | `python compare_workloads.py --workloads bert_p ycsb_f_p --mode separate` | `skewness_comparison.pdf`<br>`dynamism_comparison.pdf` |

---

## 💬 My Recommendation

**For your paper's motivation section:**

1. **First, analyze all 5 individually** to understand their characteristics
2. **Pick 2 workloads** with contrasting behavior:
   - One "easy" workload (high skewness, low dynamism)
   - One "challenging" workload (moderate skewness, high dynamism)
3. **Use the combined figure** (`motivation_comparison.pdf`) in your motivation
4. **Save all 5 workloads comparison** for the evaluation section

**Example:**
```bash
# Motivation section (2 workloads)
python compare_workloads.py --workloads bert_p ycsb_f_p --samples 500000

# Evaluation section (all 5 workloads)
python compare_workloads.py --workloads bert_p ycsb_f_p xz_p splash_radiosity_p gapbs_page_rank_p --samples 1000000
```

This gives you:
- ✅ Clean, focused motivation
- ✅ Comprehensive evaluation
- ✅ Easy for reviewers to understand
- ✅ Professional presentation

---

**Last Updated:** 2026-01-25  
**Version:** 1.0
