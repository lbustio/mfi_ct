# Experimental evidence manifest

This manifest maps the experimental results in `main.tex` to the evidence
distributed with the project. Relative support values are proportions, and all
reported standard deviations are sample standard deviations.

## Evidence included

| Manuscript result | Evidence | Coverage |
|---|---|---|
| Unified timing decomposition; indexed versus linear ablation; index construction ranges | `evidence/indexed_linear/MFI_CT_v7_paired_statistical_analysis.xlsx` | 480 measured executions: 24 dataset-support configurations, 10 indexed and 10 linear runs per configuration. Includes per-run timers, maximality metrics, hashes, executable hashes, Wilcoxon results, and Holm adjustment. |
| Raw unified indexed--linear campaign | `evidence/indexed_linear/mfict_v7_campaign_final.zip` | Complete raw campaign: warm-ups, 480 measured runs, outputs, logs, summaries, scripts, and executable manifest. |
| Zero-block ablation | `evidence/zero_block/MFI_CT_zero_block_ablation_full.xlsx` | 480 measured executions: 24 configurations, 10 paired runs. Includes per-run timers, deterministic word counts, hashes, Wilcoxon results, and Holm adjustment. |
| Raw zero-block ablation | `evidence/zero_block/mfict_v9_zero_blocks_campaign.zip` and `evidence/zero_block/mfict_v9_zero_blocks_remaining.zip` | Complete 480-run campaign, split into Chess/Kosarak and the remaining four datasets. |
| Process-level peak working set | `evidence/peak_working_set/` | Complete campaign archive, 48 warm-ups, 480 measured executions, per-run process-memory values, paired values, summaries, stdout/stderr logs, canonical outputs, and campaign script. |
| Webdocs binary cache | `evidence/webdocs_cache/` | Per-run and summary CSV files for 40 cache-hit runs, complete campaign archive, cache protocol, hashes, and implementation source. |
| Word-width sensitivity | `evidence/word_width/mfict_v8_wordwidth_reduced.zip` | 30 paired 32--64-bit measurements over the three reported configurations, with warm-ups, outputs, hashes, scripts, and summaries. |
| Downward cutoff sensitivity: Chess and TDT | `evidence/cutoff_sensitivity/lidx_downward_sensitivity.zip` and `evidence/cutoff_sensitivity/lidx_downward_sensitivity_chess_058_054.zip` | 360 measured executions, completing the Chess 0.58--0.54 and TDT 0.03 portions of the 580-run sensitivity experiment. |
| Downward cutoff sensitivity: Connect 0.87--0.84 | `evidence/cutoff_sensitivity/connect/connect_087_084_L11_L15.zip` | 200 measured executions, logs, outputs, per-run CSV, and summary CSV. |
| Downward cutoff sensitivity: Connect 0.88 | `evidence/cutoff_sensitivity/connect/connect_088_L11_vs_L15.zip` | 20 measured executions, logs, outputs, per-run CSV, and summary CSV. This support is excluded from the table averages because only cutoffs 11 and 15 were evaluated. |
| Cross-program runtime figures | `evidence/external_comparisons/*Experiments.txt` | Aggregate values plotted in the six benchmark panels. |
| Focused public-implementation comparison | `evidence/external_focused/GenMaxExperiment.zip` and `evidence/external_focused/FPmax_fimi06_campaign.zip` | Complete warm-up-plus-ten-run campaigns for GenMax and FPmax* on the four Chess and four TDT configurations in the focused-comparison table. |
| Independent reimplementation validation | `evidence/external_reimplementations/` | Source, compilation/output logs, and canonical-output material for INLA-MFP and FP-MFIA. These archives support source provenance and output validation; they are not a reconstructed per-run timing campaign. |
| Evaluated implementation variants | `evidence/source_variants/` and `evidence/word_width/` | Sources for the hybrid exact path, binary cache, zero-block policy, and 32/64-bit layout. |

The peak-memory output hashes match the corresponding output hashes in the
unified indexed-linear campaign for all 24 dataset-support configurations.
Within each paired campaign, the compared modes also have identical output
hashes in every configuration.

## Scope and release boundary

The repository is fully reconstructable for the MFI-CT paired ablations, peak
working-set campaign, cache experiment, word-width experiment, downward cutoff
sensitivity, controlled long-MFI validation, and the focused GenMax/FPmax*
comparison. The latter two public programs retain their own timer boundaries,
which the manuscript reports explicitly.

The six multi-program figure files contain the available aggregate plotted
values. Raw repeated timing records are not claimed for MAFIA, PADS, AFOPT,
INLA-MFP, or FP-MFIA; the INLA-MFP and FP-MFIA archives provide source and
canonical-output validation rather than a reconstructed timing campaign. The
figures are therefore descriptive implementation-level comparisons and are not
used for cross-program hypothesis tests. The bucket-count table is retained as
an instrumented index micro-metric experiment; its CSV is distributed in the
reproducibility package, with no cross-algorithm claim.

The public code has one canonical implementation: the v10 source with its
optional binary cache. The v7, v8, and v9 sources are archived only as named
historical ablation variants. The main timing campaign used the uncached build
of the same DFS, positional-contraction, and hybrid exact backward-checking
core; cache-specific measurements are reported separately.

## Table 10 correction

The index-construction ranges in Table 10 are calculated from the indexed rows
of the unified campaign workbook. The traceable ranges are:

| Dataset | Construction range (ms) |
|---|---:|
| Connect | 2.09--10.13 |
| TDT | 1.63--45.15 |
| El Pais | 1.25--9.18 |
| Chess | 20.02--105.51 |
| Kosarak | 0.28--0.52 |
| Webdocs | 1.85--27.88 |
