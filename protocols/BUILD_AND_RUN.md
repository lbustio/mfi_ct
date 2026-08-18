# Build and run

## Requirements

- GCC with C11 support
- G++ with C++17 support for the external reimplementations
- PowerShell 7 or Windows PowerShell 5.1 for the campaign scripts
- Python 3 for the zero-block summary script

The reported experiments used 64-bit Windows 11, GCC, one CPU thread, and:

```text
-O3 -march=native -flto -DNDEBUG -std=gnu11
```

## Main hybrid miner

From a directory containing the datasets:

```powershell
gcc -O3 -march=native -flto -DNDEBUG -std=gnu11 `
  ..\src\mfi_ct.c -lm -o .\MFI-CT.exe

.\MFI-CT.exe .\chess.dat 0.75 indexed
```

The output itemsets are written to `MFI_CTOut.txt`. Use `linear` as the final
argument to execute the exhaustive backward-check baseline.

## Word-width builds

```powershell
gcc -O3 -march=native -flto -DNDEBUG -std=gnu11 `
  -DBITMAP_WORD_BITS=32 ..\evidence\variants\mfict_wordwidth_v8.c -lm `
  -o .\MFI-CTHybrid-w32.exe

gcc -O3 -march=native -flto -DNDEBUG -std=gnu11 `
  -DBITMAP_WORD_BITS=64 ..\evidence\variants\mfict_wordwidth_v8.c -lm `
  -o .\MFI-CTHybrid-w64.exe
```

## Zero-block builds

```powershell
gcc -O3 -march=native -flto -DNDEBUG -std=gnu11 `
  -DSTORE_ZERO_BLOCKS=0 ..\evidence\variants\mfict_zero_blocks_v9.c -lm `
  -o .\MFI-CTHybrid-discard-zero.exe

gcc -O3 -march=native -flto -DNDEBUG -std=gnu11 `
  -DSTORE_ZERO_BLOCKS=1 ..\evidence\variants\mfict_zero_blocks_v9.c -lm `
  -o .\MFI-CTHybrid-store-zero.exe
```

## Binary-cache build

```powershell
gcc -O3 -march=native -flto -DNDEBUG -std=gnu11 `
  ..\src\mfi_ct.c -lm -o .\MFI-CT.exe

.\MFI-CT.exe .\webdocs.dat 0.20 indexed `
  --cache .\webdocs.mfictbin
```

The first cache request constructs the file; subsequent requests report
`INPUT_CACHE enabled=1 hit=1`.

## External reimplementations

The independently developed INLA-MFP and FP-MFIA comparison sources are under
`external_reimplementations/`. Build and usage details, including the required
provenance qualification, are given in that directory's `README.md`.
