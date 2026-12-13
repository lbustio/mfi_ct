> **Branch `v2`.** This branch accompanies the article *Adaptive Maximality
> Checking for Maximal Frequent Itemset Mining*. Everything that article uses
> is in the folder [`v2/`](v2/README.md): the source of the miner, the
> benchmark scripts, and the per-run measurements. The rest of this
> repository belongs to an earlier version of the work, described below, and
> is kept unchanged for reference.

# MFI-CT reproducibility package

This repository accompanies the article **“MFI-CT: Positional Bitmap Contraction and Subset-Indexed Backward 
Checking for Maximal Frequent Itemset Mining.”** It contains the implementation, campaign scripts,
per-run measurements, statistical summaries, and correctness evidence used in
the experimental study. The manuscript source is intentionally maintained
separately.

## Repository structure

- `src/mfi_ct.c`: the sole canonical v10 MFI-CT implementation.
- `evidence/variants/`: frozen v7, v8, and v9 sources retained only to
  reproduce named controlled ablations; they are not alternative releases.
- `scripts/`: PowerShell campaign runners and the zero-block analysis script.
- `results/main_campaign/`: 480 measured indexed/linear executions and the
  paired 24-configuration summary.
- `results/zero_block_ablation/`: 480 measured executions and the paired
  24-configuration summary.
- `results/word_width/`: 60 measured 32/64-bit executions.
- `results/binary_cache/`: the four reported Webdocs cache-hit configurations,
  plus an auxiliary 0.18 configuration retained in the per-run CSV.
- `results/hash_sensitivity/`: bucket-count micro-metrics reported in the paper.
- `results/external_baselines/`: values used in the multi-algorithm figures.
- `validation/`: exact-output validation records for long and mixed MFIs.
- `data/`: the exact TDT and El Pais inputs and a mixed short/long smoke test.
- `external_reimplementations/`: the independently developed INLA-MFP and
  FP-MFIA implementations used for the reported external comparisons.
- `evidence/raw_campaigns/`: complete raw archives for the main, zero-block,
  word-width, and cutoff campaigns.
- `evidence/external_focused/`: complete GenMax and FPmax* focused campaigns.
- `evidence/external_reimplementations/`: source and output-validation archives
  for INLA-MFP and FP-MFIA.
- `protocols/`: build, dataset, campaign, and validation instructions.

## Main implementation

`src/mfi_ct.c` implements positional nonzero-word contraction, hybrid exact
backward maximality checking, and the optional support-independent binary input
cache. MFIs of length at most `INDEX_SUBSET_LIMIT`
are fully subset-indexed. Longer MFIs are stored in an overflow collection and
examined by exact containment tests after the hash-bucket candidates.

The program accepts:

```text
MFI-CT.exe DATASET RELATIVE_MIN_SUPPORT [indexed|linear] [hash_bucket_count] [--cache CACHE_FILE]
```

The `indexed` mode is MFI-CT. The `linear` mode is the exhaustive backward-check
baseline used in the paired ablation.

## Quick start

See `protocols/BUILD_AND_RUN.md`. Dataset acquisition and expected filenames are
documented in `protocols/DATASETS.md`. The campaign grid and statistical design
are documented in `protocols/EXPERIMENTS.md`.

## Reproducibility boundaries

The repository provides every MFI-CT per-run value used in paired inference and
the complete focused GenMax/FPmax* campaign. `EVIDENCE_MANIFEST.md` is the
authoritative mapping from every article table to its source material and
timer boundary.
The exact discretized TDT and El Pais files are included under `data/full/`.
Chess, Connect, Kosarak, and Webdocs remain obtainable from the public sources
cited in the paper; see `protocols/DATASETS.md`.

The INLA-MFP and FP-MFIA sources are independent reimplementations of the
published methods, not official code released by their authors. Their status,
build commands, command-line interfaces, and source hashes are recorded in
`external_reimplementations/README.md`.

The binary Webdocs cache is generated locally and is intentionally excluded
because it occupies 1.143 GiB and is a deterministic derivative of the ASCII
dataset. Historical external-figure curves for MAFIA, PADS, AFOPT, INLA-MFP,
and FP-MFIA are distributed as aggregate values only and are descriptive, not
inputs to cross-program hypothesis tests.
