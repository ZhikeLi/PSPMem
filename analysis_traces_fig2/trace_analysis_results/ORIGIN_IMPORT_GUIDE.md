# Origin Import Guide - Updated Format

## 🎯 New Format (v2.1)

The data export format has been **updated** to fix the issue where workloads with different data lengths caused display problems in Origin.

---

## 📊 New Format: Independent X-Y Column Pairs

### Old Format (v2.0) - DEPRECATED
```
Memory_Footprint(%)     BERT_Cumulative_Accesses(%)     YCSB-F_Cumulative_Accesses(%)
0.036193        0.296000        4.503000
0.072385        0.362000        4.567000
```
**Problem:** Shared X-axis caused issues when workloads had different data lengths

### New Format (v2.1) - CURRENT ✅
```
BERT_Memory_Footprint(%)    BERT_Cumulative_Accesses(%)    YCSB-F_Memory_Footprint(%)    YCSB-F_Cumulative_Accesses(%)
0.036193        0.296000        0.033738        4.503000
0.072385        0.362000        0.067476        4.567000
```
**Advantage:** Each workload has its own X-Y column pair, handles different data lengths perfectly

---

## 🚀 Importing to Origin

### Method 1: Automatic Import (Recommended)

1. Open Origin
2. File → Import → Single ASCII
3. Select the `*_data.txt` file
4. Origin will detect:
   - Tab-separated format
   - Multiple X-Y column pairs
   - Header row

### Method 2: Drag and Drop

1. Drag `*_data.txt` into Origin workspace
2. Data imports automatically with correct structure

---

## 📈 Plotting in Origin

### For Skewness Data

**Columns:**
- `BERT_Memory_Footprint(%)` (X) → `BERT_Cumulative_Accesses(%)` (Y)
- `YCSB-F_Memory_Footprint(%)` (X) → `YCSB-F_Cumulative_Accesses(%)` (Y)

**Steps:**
1. Select `BERT_Memory_Footprint(%)` column
2. Plot → Line
3. Add `YCSB-F_Memory_Footprint(%)` vs `YCSB-F_Cumulative_Accesses(%)` to same graph

### For Dynamism Data

**Columns:**
- `BERT_Time_Window(Epoch)` (X) → `BERT_Jaccard_Index` (Y)
- `YCSB-F_Time_Window(Epoch)` (X) → `YCSB-F_Jaccard_Index` (Y)

**Steps:**
1. Select `BERT_Time_Window(Epoch)` column
2. Plot → Line + Scatter
3. Add other workloads to same graph

---

## 💡 Advantages of New Format

### ✅ Handles Different Data Lengths
Each workload can have different number of data points without issues

### ✅ Independent X-Axes
Each workload has its own X values (important for dynamism analysis where window counts may differ)

### ✅ No Data Loss
Empty cells for shorter datasets, no truncation

### ✅ Origin-Friendly
Origin automatically recognizes X-Y column pairs

---

## 📋 Example Data Structure

### Skewness Data (2 workloads)
```
# Columns: 4 (2 workloads × 2 columns each)
BERT_X    BERT_Y    YCSB_X    YCSB_Y
0.01      0.5       0.01      2.3
0.02      1.0       0.02      4.5
0.03      1.5       0.03      6.7
...       ...       ...       ...
```

### Skewness Data (5 workloads)
```
# Columns: 10 (5 workloads × 2 columns each)
BERT_X  BERT_Y  YCSB_X  YCSB_Y  XZ_X  XZ_Y  RAD_X  RAD_Y  PR_X  PR_Y
0.01    0.5     0.01    2.3     0.01  1.2   0.01   3.4    0.01  0.8
...
```

---

## 🔧 Handling Different Data Lengths

### Example Scenario
- BERT: 2,763 data points
- YCSB-F: 2,964 data points

**Old format:** Would truncate or cause alignment issues

**New format:**
```
BERT_X    BERT_Y    YCSB_X    YCSB_Y
0.01      0.5       0.01      2.3
0.02      1.0       0.02      4.5
...       ...       ...       ...
(empty)   (empty)   0.99      99.5    ← YCSB continues
(empty)   (empty)   1.00      100.0   ← BERT already ended
```

Origin handles empty cells correctly!

---

## 📊 Quick Reference

| Aspect | Old Format | New Format |
|--------|-----------|------------|
| X-axis | Shared | Independent per workload |
| Columns | 1 + N | 2 × N |
| Different lengths | ❌ Problem | ✅ Handled |
| Origin import | ⚠️ Manual setup | ✅ Automatic |

---

## 🎨 Plotting Tips in Origin

### Tip 1: Use Different Colors
```
BERT: Red (#C0392B)
YCSB-F: Blue (#2980B9)
XZ: Green (#27AE60)
```

### Tip 2: Use Different Line Styles
```
BERT: Solid line
YCSB-F: Dashed line
XZ: Dotted line
```

### Tip 3: Add Markers for Dynamism
```
Plot Type: Line + Symbol
Symbol: Circle, size 4
```

---

## ✅ Verification

### Check Column Count
For N workloads, you should have **2N columns**:
- 2 workloads → 4 columns ✅
- 3 workloads → 6 columns ✅
- 5 workloads → 10 columns ✅

### Check Header Format
```
WorkloadName_XLabel    WorkloadName_YLabel    ...
```

### Check Data Alignment
Each row should have values or empty cells for all workloads

---

## 🔄 Migration from Old Format

If you have old format files, regenerate them:
```bash
python compare_workloads.py --workloads bert_p ycsb_f_p --export-data
```

---

**Last Updated:** 2026-01-25  
**Version:** 2.1 (Independent column pairs)
