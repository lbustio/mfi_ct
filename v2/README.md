# MFI-CT version 2

This folder holds the second version of MFI-CT, an exact depth-first miner of
maximal frequent itemsets over a vertical bitmap layout. Version 1 remains in
`src/mfi_ct.c` at the root of the repository and is not modified.

## What changed with respect to version 1

- The search keeps a combine set at each node, reorders its candidates by
  increasing support, and prunes with PEP and FHUT.
- The support state of a node is either positional (coordinate and nonzero word
  pairs) or a plain word array when more than half of the words are nonzero.
- Every known MFI is kept in exactly one of two structures: the subset index of
  version 1, or the local lists of progressive focusing. The structure is chosen
  for each MFI by comparing the cost of its index references with the cost of
  carrying it in the lists. Both costs are measured during the run.
- The index table is created on demand with 16,384 buckets and grows by a factor
  of four up to 1,000,000 buckets.

## Build

    gcc -O3 -march=native -flto v2/src/mfi_ct_v2.c -lm -o mfict_v2

## Run

The version 2 behaviour is selected with environment variables. Without them the
program runs the version 1 search.

    V3=1 V3_LOOKAHEAD=2 V3_CHECK=8 ./mfict_v2 <transactions file> <relative minimum support>

Variants used in the ablation:

| Variant | Setting |
|---|---|
| Without FHUT | `V3_LOOKAHEAD=0` |
| Positional state only | `V3_DENSE=2` |
| Local lists only | `V3_CHECK=4` |
| Count rule for the index decision | `V3_CHECK=6` |

## Results in this folder

- `results/head_to_head/`: version 2 and the two fastest competitors of each
  configuration, run consecutively on the same machine (1,838 runs).
  `config_h2h.json` lists the programs run at each threshold.
- `results/ablation/`: version 2 and its four variants (1,412 runs), with the
  configuration and the SHA-256 manifest of binaries and sources.
- `results/screening/`: the first stage, run on a different machine, in which
  the six competitors were run on the whole grid (3,391 runs, skipped
  configurations excluded) to select the two fastest of each configuration.
  The file also holds the runs of the earlier MFI-CT variant used at that stage
  (`mfict3`, source in `src/mfi_ct_screening.c`) and of its ablation. Times of
  this stage are not comparable with those of the other two folders because
  the machine differs.
- `scripts/`: the runners (`bench3.py` for the screening stage, `bench4.py`, `bench5.py`), the aggregation script and
  the scripts that produce the tables.

Each configuration has one warm-up run followed by 10 repetitions when the
warm-up takes less than 60 s and 3 otherwise, on a single thread with a 300 s
limit. The output of every run is sorted and hashed with SHA-256. All completed
runs of a configuration produced the same hash.

Measured by process wall time with 95% bootstrap intervals of the median,
version 2 was faster than the fastest competitor at 37 of 56 configurations,
slower at 11, and not distinguishable at 8. The slower configurations are
Connect at thresholds 0.95 to 0.92 and 0.35 to 0.10, and Kosarak at 0.001.

The competitor programs (FPmax*, LCM 5.3, GenMax, MAFIA 1.4) are not
redistributed here. INLA-MFP and FP-MFIA are the reimplementations in
`external_reimplementations/`.
