#!/bin/bash
# Quick examples for multi-workload comparison

echo "╔══════════════════════════════════════════════════════════════╗"
echo "║     Multi-Workload Comparison - Quick Examples              ║"
echo "╚══════════════════════════════════════════════════════════════╝"
echo ""

# Example 1: Two workloads (recommended for motivation)
echo "Example 1: Two Workloads (Motivation Section)"
echo "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━"
echo "python compare_workloads.py --workloads bert_p ycsb_f_p --samples 500000"
echo ""

# Example 2: Three workloads
echo "Example 2: Three Workloads (Balanced Coverage)"
echo "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━"
echo "python compare_workloads.py --workloads bert_p ycsb_f_p xz_p --samples 500000"
echo ""

# Example 3: All five workloads
echo "Example 3: All Five Workloads (Evaluation Section)"
echo "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━"
echo "python compare_workloads.py --workloads bert_p ycsb_f_p xz_p splash_radiosity_p gapbs_page_rank_p --samples 1000000"
echo ""

# Example 4: Separate figures
echo "Example 4: Generate Separate Figures"
echo "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━"
echo "python compare_workloads.py --workloads bert_p ycsb_f_p --samples 500000 --mode separate"
echo ""

echo "╔══════════════════════════════════════════════════════════════╗"
echo "║  Run any of the above commands to generate comparison plots ║"
echo "╚══════════════════════════════════════════════════════════════╝"
