# MFI-CT version 2

Code and measurements of the article "Adaptive Maximality Checking for Maximal
Frequent Itemset Mining".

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

    ./mfict_v2 <transactions file> <relative minimum support>

The version 2 behaviour is compiled in as the default. The variants measured in
the ablation are selected with environment variables.

| Variant | Setting |
|---|---|
| Local lists only | `V3_CHECK=4` |
| Count rule for the storage decision | `V3_RULE=1` |
| Every MFI of at most 15 items in the index | `V3_RULE=2` |
| Without FHUT | `V3_LOOKAHEAD=0` |
| Positional state only | `V3_DENSE=2` |

## Results in this folder

- `results/screening/`: the first stage, in which the six competitors were run
  on the whole grid (3,391 runs) to select the two fastest of each
  configuration. The file also holds the runs of the earlier MFI-CT variant
  used at that stage (`mfict3`, source in `src/mfi_ct_screening.c`) and of its
  ablation. This stage ran on a different machine, so its times are not
  comparable with those of the other folders.
- `results/sessionA/` and `results/sessionB/`: version 2 and the two fastest
  competitors of each configuration, run in rounds (1,845 and 1,838 runs). The
  two sessions used the same binaries and the same machine and started five
  hours apart. `results/config_sessions.json` lists the programs run at each
  threshold.
- `results/ablation/`: version 2 and its five variants, run in rounds between
  the two sessions (1,188 runs), with its configuration.
- `results/manifest.json`: SHA-256 of the binaries and sources of the two
  sessions and the ablation. `bench6.py` in this folder differs from the hash
  in the manifest only in how it locates the benchmark folder (see below).

Each `results.csv` has one row per run with the dataset, the threshold, the
program, the repetition, the status, the internal mining and total times when
the program reports them, the process wall time, the peak resident memory, the
SHA-256 of the sorted output, the number of MFIs, the start time and the
position of the run inside its round. The raw logs of the runs are not in the
repository.

## Protocol

Each configuration has one warm-up run of each program. It is followed by 10
rounds when the warm-up takes less than 60 s and by 3 rounds otherwise. Every
round runs each program once, in an order rotated from one round to the next.
Runs use a single thread, with a limit of 300 s and 13 GB. All completed runs of
a configuration produced the same output hash, in both sessions.

The ablation was interrupted once, at Connect with threshold 0.15, because the
storage that received the logs filled up. Rounds 0 to 2 of that configuration
ran before the interruption and the remaining rounds after it.

## Summary of the measurements

The comparison uses process wall time and 95% bootstrap intervals of the median.
A difference counts as resolved only when the intervals are disjoint, in the
same direction, in both sessions. Against the fastest competitor of each of the
56 configurations that have one, version 2 was faster at 41, slower at 7, and
not distinguishable at 8. The slower configurations are Chess at 0.30 and
Connect from 0.35 to 0.10. The unresolved ones are Connect from 0.95 to 0.85
and at 0.40, Chess at 0.35, and Kosarak at 0.001. Between the two sessions the
median time of version 2 changed by 11.5% in the median configuration and by
35% at most.

## Scripts

- `scripts/two_sessions.py`: verdicts over the two sessions, drift between
  them, memory and the split between reading and search. Run it without
  arguments from any folder.
- `scripts/tables.py`: ratios and intervals of one `results.csv` at a time.
  Without arguments it processes every `results.csv` under `results/`.
- `scripts/aggregate_screening.py <folder>`: summary of the screening stage.
- `scripts/bench6.py <config.json> <output folder>`: runner of the two
  sessions and the ablation. `scripts/bench3.py` is the runner of the
  screening stage. Both expect the environment variable `MFICT_BENCH` to point
  to a folder with `bin/` (the programs and `memrun`, built from
  `scripts/memrun.c`), `data/` (the datasets) and `work/`. Without the
  variable they use the current folder.
- `scripts/genmax_run.sh`: wrapper that converts the input for GenMax. It reads
  the paths of the two GenMax programs from `TPOSEDB` and `GENMAX`.

The competitor programs (FPmax*, LCM 5.3, GenMax, MAFIA 1.4) are not
redistributed here. INLA-MFP and FP-MFIA are the reimplementations in
`external_reimplementations/` at the root of the repository.
