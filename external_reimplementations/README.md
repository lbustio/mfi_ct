# External comparison implementations

This directory contains the exact independent C++17 reimplementations used in
the reported INLA-MFP and FP-MFIA comparisons. They reproduce the algorithms
from their respective publications; they are **not official implementations
released or endorsed by the original authors**. Results obtained with these
programs must therefore be described as comparisons against independent
reimplementations.

## Build on MSYS2 UCRT64

```powershell
g++ -O3 -march=native -flto -std=c++17 -DNDEBUG -static `
  .\inla_mfp.cpp -o .\INLA-MFP.exe

g++ -O3 -march=native -flto -std=c++17 -DNDEBUG -static `
  .\fp_mfia.cpp -o .\FP-MFIA.exe
```

If static runtime libraries are unavailable, omit `-static`.

## Run

```powershell
.\INLA-MFP.exe DATASET RELATIVE_MIN_SUPPORT OUTPUT
.\FP-MFIA.exe DATASET MIN_SUPPORT OUTPUT
```

INLA-MFP expects relative support. FP-MFIA accepts relative support as a
decimal or absolute support as an integer; use `1.0`, rather than `1`, for
relative support 100%.

For correctness checks, canonicalize and compare complete itemsets rather than
comparing only their counts. The campaign values derived from these programs
are retained under `results/external_baselines/`.

## Source integrity

| File | SHA-256 |
|---|---|
| `inla_mfp.cpp` | `a23da98427603078e993e799ecdf9cb31c44333231e3eb7b7f342926a50b5dda` |
| `fp_mfia.cpp` | `05538629837f72826d6f1e25b077a0fa1b67d8c5047e5cd2ca9c1c5ca7919e2a` |

The INLA-MFP implementation includes PPC-tree construction, pre/post coding,
N-list intersection, depth-first maximal-pattern search, look-ahead pruning,
dense item remapping, and exact maximal-output filtering. The FP-MFIA
implementation follows the published FP-tree architecture with two database
scans, header links, conditional pattern growth, and an exact maximal-itemset
repository.
