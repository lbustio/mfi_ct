# Experimental campaigns

## Unified indexed/linear campaign

Compile `src/mfict_hybrid.c`, place the executable and six datasets in one
directory, copy `scripts/run_main_campaign.ps1` there, and run:

```powershell
.\run_main_campaign.ps1 `
  -Executable .\MFI-CTHybrid.exe `
  -DatasetDirectory . `
  -OutputDirectory .\main_campaign
```

The script executes one excluded warm-up followed by ten paired repetitions of
`indexed` and `linear`, alternates their order, and verifies identical SHA-256
output within every pair.

## Word-width sensitivity

```powershell
.\run_word_width_campaign.ps1 `
  -Executable32 .\MFI-CTHybrid-w32.exe `
  -Executable64 .\MFI-CTHybrid-w64.exe `
  -DatasetDirectory . `
  -OutputDirectory .\word_width_campaign `
  -Runs 10 -Reduced
```

The reduced grid uses Chess 0.69, TDT 0.04, and Webdocs 0.15.

## Zero-block ablation

The first command covers Chess and Kosarak; the second covers Connect, El Pais,
TDT, and Webdocs. Their CSV files together form the 24-configuration ablation.

```powershell
.\run_zero_block_chess_kosarak.ps1 `
  -ExecutableDiscard .\MFI-CTHybrid-discard-zero.exe `
  -ExecutableKeep .\MFI-CTHybrid-store-zero.exe `
  -DatasetDirectory . `
  -OutputDirectory .\zero_block_chess_kosarak `
  -Runs 10

.\run_zero_block_campaign.ps1 `
  -ExecutableDiscard .\MFI-CTHybrid-discard-zero.exe `
  -ExecutableKeep .\MFI-CTHybrid-store-zero.exe `
  -DatasetDirectory . `
  -OutputDirectory .\zero_block_remaining `
  -Runs 10
```

## Webdocs binary cache

```powershell
.\MFI-CTHybrid-cache.exe .\webdocs.dat 0.20 indexed `
  --cache .\webdocs.mfictbin

.\run_binary_cache_campaign.ps1 `
  -Executable .\MFI-CTHybrid-cache.exe `
  -Dataset .\webdocs.dat `
  -Cache .\webdocs.mfictbin `
  -OutputDirectory .\binary_cache_campaign `
  -Repetitions 10
```

The article reports supports 0.20, 0.17, 0.15, and 0.13. The supplied per-run
CSV also retains ten auxiliary executions at 0.18; these are excluded from the
reported four-row summary.

## Hash bucket-count sensitivity

The main source permits a compile-time bucket-count override. For example:

```powershell
gcc -O3 -march=native -flto -DNDEBUG -std=gnu11 `
  -DDEFAULT_HASH_TABLE_SIZE=500000 `
  ..\src\mfict_hybrid.c -lm -o .\MFI-CTHybrid-m500k.exe
```

The reported experiment holds `HASH_MULTIPLIER=19` fixed and evaluates
`DEFAULT_HASH_TABLE_SIZE` at 100000, 250000, 500000, 1000000, and 2000000.
The resulting query, construction, exact-test, and allocated-index values are
provided in `results/hash_sensitivity/bucket_count_results.csv`.

## Statistical protocol

The paired ablations use ten run-aligned differences per configuration. Exact
two-sided Wilcoxon signed-rank tests are applied separately to mining and total
time. Holm correction is applied within each ablation family. The CSV summaries
report means, sample standard deviations, raw and corrected p-values, and the
direction of significant effects.

To regenerate the zero-block summaries after the two campaign scripts finish:

```powershell
python .\analyze_zero_blocks.py `
  .\zero_block_chess_kosarak `
  .\zero_block_remaining `
  .\zero_block_analysis
```

This analysis script requires SciPy.
