# Datasets

All input files use one transaction per line and space-separated integer item
identifiers. Place the following files in the directory from which the campaign
scripts are launched:

| Dataset | Expected filename | Transactions | Source |
|---|---:|---:|---|
| Chess | `chess.dat` | 3,196 | FIMI repository |
| Connect | `connect.dat` | 67,557 | FIMI repository |
| Kosarak | `kosarak.dat` | 990,002 | FIMI repository |
| Webdocs | `webdocs.dat` | 1,692,082 | FIMI/Webdocs distribution cited in the paper |
| TDT | `tdt.dat` | 8,169 | Included under `data/full/` |
| El Pais | `elpais.dat` | 550 | Included under `data/full/` |

Chess, Connect, Kosarak, and Webdocs should be downloaded from the public
repositories cited in the article. The exact discretized TDT and El Pais files
used in the experiments are distributed in this repository:

| File | SHA-256 |
|---|---|
| `data/full/tdt.dat` | `6ee3ad2ae40ea51bb00317bf6b3f9d04ec777f42e3264738447cc6836e91f225` |
| `data/full/elpais.dat` | `97a6fcec49959c826dac74ac3b68d6735eb6381959ff460ca8f022ce56b8e2a7` |

Copy or link the six expected dataset filenames into the campaign working
directory before launching the complete grid.

`data/mixed_short_long_smoke.dat` is a small controlled input that exercises
both full subset indexing and the exact overflow path.
