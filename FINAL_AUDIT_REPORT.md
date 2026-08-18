# Final audit of the MFI-CT revision

## Overall finding

The numerical timing contradiction identified by Bustio is closed in the visible manuscript. All MFI-CT points in the six comparative figures reproduce the indexed mining-time means of the same 480-row v7 campaign (10 runs for each of 24 configurations and two backward-checking policies). The separate timing-decomposition table was independently recomputed from that campaign and matches its preprocessing, mining, output, and measured-total ranges.

The v10 binary-cache experiment is not substituted into the v7 figures. It is reported as a separate prepared-input scenario with its one-time construction cost, 1.143 GiB footprint, ten cache-hit runs per Webdocs threshold, and exact SHA-256 agreement with v7. The older auxiliary bucket-count campaign no longer exposes a whole-mining-time column; only within-build collision, query, construction, and allocated-index micro-metrics remain. Consequently, the manuscript no longer presents a mining phase that exceeds its containing total or two nominally interchangeable MFI-CT mining values for the same principal comparison.

## Point-by-point status

| Bustio point | Status | Evidence or disposition |
|---|---|---|
| 1. Scalability / short-MFI regime | Closed algorithmically | Dynamic DFS and itemsets; hybrid exact index; full indexing only through configurable `L_idx`; exact overflow scan for longer MFIs; synthetic lengths 16, 20, and 30 plus mixed case match exhaustive output. Lower-support dense benchmarking remains a stated limitation rather than a correctness boundary. |
| 2. Contradictory timing tables | Closed | Unified v7 campaign supplies all principal MFI-CT mining values; explicit phase decomposition; old auxiliary whole-mining values removed; v10 cache reported separately. |
| 3. WAH/EWAH/Roaring omission | Closed for scholarship and scope; requested substitution declined | Direct literature discussion and functional taxonomy added. The paper explains why a Roaring replacement changes the complete representation system and would not isolate positional contraction. No superiority over Roaring is claimed. |
| 4. Linear maximality baseline | Narrowed, not literally adopted | Linear checking is explicitly a correctness/policy ablation, not state of the art. Public GenMax and FPmax* are included as full-miner comparisons. An internal MFI-tree/progressive-focusing transplant was not performed because it would change the complete miner. |
| 5. Formal correctness | Closed | Backward-only emission proposition now uses DFS order, antimonotonicity, and support-equality pruning; a separate proposition proves completeness of bucket plus overflow checking. |
| 6. Zero-block ablation | Closed | Six datasets, 24 configurations, ten paired runs, 480 executions, 240 matching hash pairs. The visible 24-row table reports both means and sample SDs, deterministic word reduction, speedup, Holm-adjusted exact Wilcoxon p-values, and direction. |
| 7. Statistical testing | Closed | Exact paired two-sided Wilcoxon tests and Holm correction are reported separately for each ablation family and timing endpoint. Nonsignificant speedups are treated descriptively. |
| 8. Figure ticks, log scale, error bars | Partially closed with explicit limitation | Webdocs has correct ticks and logarithmic time. Ablation and focused-comparison tables report SD. Error bars were not fabricated for historical external baselines because their run-level observations are unavailable; no inferential claim is made from those aggregate curves. |
| 9. Peak RSS | Closed within single-program scope | A 480-run paired Windows peak-working-set campaign measures complete-process resident memory for indexed and linear checking. The paper distinguishes it from allocated index payload and makes no cross-algorithm memory-efficiency claim. |
| 10. 32 versus 64 bits | Closed | Three configurations, ten paired runs each, identical output in all 30 pairs, exact Wilcoxon plus Holm, no corrected significant difference. |
| 11. Contribution list | Closed | Reduced to positional DFS-local contraction and hybrid exact backward checking. Established ordering, vertical bitmap, and PEP components are not claimed as new. |
| 12. Support type error | Closed | Relative `min_sup` is converted once to absolute `theta`; DFS compares integer support with `theta`. |
| 13. Webdocs threshold discrepancy | Closed | Ticks are 0.20, 0.17, 0.15, and 0.13. |
| 14. Research gap and synthesis | Closed | Practical gap stated in the Introduction; functional table compares MAFIA, GenMax, FPmax*, WAH/EWAH, Roaring, and MFI-CT by representation, search, and maximality mechanism. |
| 15. Final overstatement | Closed | Conclusions are phase-specific and regime-specific; no universal superiority claim remains. |
| 16. Acronym, opening, bibliography | Closed | MFI-CT is expanded as “Maximal Frequent Itemset Mining with Compressed Transactions”; visible notation is consistent; filler opening removed; `[J]`, incomplete pagination, Agrawal/Srikant authorship, and FIMI repository entry corrected. |

## Automated and visual checks

- The 480 v7 campaign rows were loaded and every plotted MFI-CT value was matched to its corresponding ten-run indexed mining mean.
- The timing-decomposition ranges were recomputed from the same rows.
- Superseded contradictory values do not occur in the compiled PDF.
- The four v10 Webdocs cache-hit hashes match the corresponding v7 hashes.
- The peak-working-set campaign contains 480 measured paired executions and its output hashes match the unified indexed--linear outputs at all 24 configurations.
- The manuscript compiles without undefined references or overfull boxes.
- The abstract, related-work taxonomy, Webdocs cache table, full zero-block table, bucket-sensitivity table, and conclusions were rendered and inspected visually.

## Submission judgment

The two blocking defects in Bustio's 5/10 assessment--the long-MFI index boundary and irreconcilable principal timing tables--are resolved. Three demands were not followed literally: a Roaring substitution, internal transplantation of MFI-tree/progressive focusing, and external-baseline error bars without raw repetitions. In each case the manuscript now states the boundary and avoids the unsupported claim. The peak-working-set campaign addresses memory only within the paired MFI-CT policy comparison; it is not a cross-algorithm memory benchmark.
