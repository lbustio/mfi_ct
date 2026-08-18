# MFI-CT v10 binary transaction cache

## Purpose

The optional cache removes repeated decimal parsing of large ASCII datasets. It does not change the DFS, support threshold, maximality policy, or output format. When a cache is first requested, v10 parses the ASCII file once, writes binary transaction records, and uses those records for vertical-matrix construction. Later executions load the cached singleton supports and binary transaction records directly.

The cache is accepted only when its magic/version, source-file size, and source modification time match the dataset. Otherwise it is rebuilt.

## Compile in Cygwin

```powershell
gcc -O3 -march=native -flto -DNDEBUG -std=gnu11 ..\src\MFI_CT_hybrid_cache_v10.c -lm -o MFI-CTHybrid-v10.exe
```

Adjust the source path if the file is copied directly into `Default`.

## Validate without cache

```powershell
.\MFI-CTHybrid-v10.exe .\webdocs.dat 0.20 indexed
Rename-Item .\MFI_CTOut.txt .\MFI_CTOut_webdocs_020_v10_ascii.txt
```

## Create the cache

```powershell
.\MFI-CTHybrid-v10.exe .\webdocs.dat 0.20 indexed --cache .\webdocs.mfictbin
Rename-Item .\MFI_CTOut.txt .\MFI_CTOut_webdocs_020_v10_cache_build.txt
```

The output line `INPUT_CACHE enabled=1 hit=0` confirms cache creation.

## Reuse the cache

```powershell
.\MFI-CTHybrid-v10.exe .\webdocs.dat 0.20 indexed --cache .\webdocs.mfictbin
Rename-Item .\MFI_CTOut.txt .\MFI_CTOut_webdocs_020_v10_cache_hit.txt
```

The output line `INPUT_CACHE enabled=1 hit=1` confirms reuse.

## Exact validation

```powershell
Get-FileHash .\MFI_CTOut_webdocs_020_v10_ascii.txt, `
             .\MFI_CTOut_webdocs_020_v10_cache_build.txt, `
             .\MFI_CTOut_webdocs_020_v10_cache_hit.txt -Algorithm SHA256
```

All three hashes must match. Also verify identical transaction count, absolute support, frequent 1-item count, MFI count, and maximality metrics.

## Initial reduced test

Before Webdocs, run the same three commands with TDT at `0.06`. If the hashes match, proceed to Webdocs. Cache files may be large because every transaction ID is stored as a 32-bit integer; ensure sufficient free disk space.

## Reporting

Report separately:

- initial ASCII-to-cache construction;
- cache-hit preprocessing;
- vertical-matrix construction;
- mining;
- output;
- measured total.

Do not exclude initial cache construction from an asserted one-off end-to-end time. For repeated support sweeps, report both the one-time construction cost and the amortized cache-hit runs.
