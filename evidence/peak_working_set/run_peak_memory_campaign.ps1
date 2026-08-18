param(
    [Parameter(Mandatory = $true)]
    [string]$Executable,

    [Parameter(Mandatory = $true)]
    [string]$DatasetRoot,

    [string]$OutputRoot = ".\peak_memory_campaign",

    [int]$MeasuredRepetitions = 10
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

if ($MeasuredRepetitions -lt 1) {
    throw "MeasuredRepetitions must be at least 1."
}

$executablePath = (Resolve-Path $Executable).Path
$datasetRootPath = (Resolve-Path $DatasetRoot).Path
$outputRootPath = [System.IO.Path]::GetFullPath($OutputRoot)

$configurations = @(
    [pscustomobject]@{ Dataset = "chess";   File = "chess.dat";   Support = "0.75" },
    [pscustomobject]@{ Dataset = "chess";   File = "chess.dat";   Support = "0.72" },
    [pscustomobject]@{ Dataset = "chess";   File = "chess.dat";   Support = "0.69" },
    [pscustomobject]@{ Dataset = "chess";   File = "chess.dat";   Support = "0.66" },
    [pscustomobject]@{ Dataset = "connect"; File = "connect.dat"; Support = "0.95" },
    [pscustomobject]@{ Dataset = "connect"; File = "connect.dat"; Support = "0.94" },
    [pscustomobject]@{ Dataset = "connect"; File = "connect.dat"; Support = "0.93" },
    [pscustomobject]@{ Dataset = "connect"; File = "connect.dat"; Support = "0.92" },
    [pscustomobject]@{ Dataset = "elpais";  File = "elpais.dat";  Support = "0.09" },
    [pscustomobject]@{ Dataset = "elpais";  File = "elpais.dat";  Support = "0.08" },
    [pscustomobject]@{ Dataset = "elpais";  File = "elpais.dat";  Support = "0.07" },
    [pscustomobject]@{ Dataset = "elpais";  File = "elpais.dat";  Support = "0.06" },
    [pscustomobject]@{ Dataset = "tdt";     File = "tdt.dat";     Support = "0.06" },
    [pscustomobject]@{ Dataset = "tdt";     File = "tdt.dat";     Support = "0.05" },
    [pscustomobject]@{ Dataset = "tdt";     File = "tdt.dat";     Support = "0.04" },
    [pscustomobject]@{ Dataset = "tdt";     File = "tdt.dat";     Support = "0.03" },
    [pscustomobject]@{ Dataset = "kosarak"; File = "kosarak.dat"; Support = "0.011" },
    [pscustomobject]@{ Dataset = "kosarak"; File = "kosarak.dat"; Support = "0.010" },
    [pscustomobject]@{ Dataset = "kosarak"; File = "kosarak.dat"; Support = "0.009" },
    [pscustomobject]@{ Dataset = "kosarak"; File = "kosarak.dat"; Support = "0.008" },
    [pscustomobject]@{ Dataset = "webdocs"; File = "webdocs.dat"; Support = "0.20" },
    [pscustomobject]@{ Dataset = "webdocs"; File = "webdocs.dat"; Support = "0.17" },
    [pscustomobject]@{ Dataset = "webdocs"; File = "webdocs.dat"; Support = "0.15" },
    [pscustomobject]@{ Dataset = "webdocs"; File = "webdocs.dat"; Support = "0.13" }
)

function Get-SupportTag {
    param([string]$Support)
    return $Support.Replace(".", "")
}

function Get-Mean {
    param([double[]]$Values)
    if ($Values.Count -eq 0) { return [double]::NaN }
    return ($Values | Measure-Object -Average).Average
}

function Get-SampleSd {
    param([double[]]$Values)
    if ($Values.Count -lt 2) { return 0.0 }
    $mean = Get-Mean $Values
    $sumSquares = 0.0
    foreach ($value in $Values) {
        $difference = $value - $mean
        $sumSquares += $difference * $difference
    }
    return [Math]::Sqrt($sumSquares / ($Values.Count - 1))
}

function Invoke-MemoryRun {
    param(
        [string]$Dataset,
        [string]$DatasetPath,
        [string]$Support,
        [string]$Mode,
        [int]$Run,
        [bool]$Warmup
    )

    $supportTag = Get-SupportTag $Support
    $phase = if ($Warmup) { "warmup" } else { "run{0:D2}" -f $Run }
    $runName = "{0}_{1}_{2}_{3}" -f $Dataset, $supportTag, $Mode, $phase
    $runDirectory = Join-Path $runsDirectory $runName
    New-Item -ItemType Directory -Path $runDirectory -Force | Out-Null

    $stdoutPath = Join-Path $runDirectory "stdout.log"
    $stderrPath = Join-Path $runDirectory "stderr.log"

    $stopwatch = [System.Diagnostics.Stopwatch]::StartNew()
    $startInfo = New-Object System.Diagnostics.ProcessStartInfo
    $startInfo.FileName = $executablePath
    $startInfo.WorkingDirectory = $runDirectory
    $startInfo.Arguments = ('"{0}" {1} {2}' -f $DatasetPath, $Support, $Mode)
    $startInfo.UseShellExecute = $false
    $startInfo.CreateNoWindow = $true
    $startInfo.RedirectStandardOutput = $true
    $startInfo.RedirectStandardError = $true

    $process = New-Object System.Diagnostics.Process
    $process.StartInfo = $startInfo
    if (-not $process.Start()) {
        throw "Could not start $runName."
    }

    $stdoutTask = $process.StandardOutput.ReadToEndAsync()
    $stderrTask = $process.StandardError.ReadToEndAsync()

    # Windows PowerShell may clear Process peak counters after termination.
    # Sample them while the process is alive and retain the largest value.
    $peakWorkingSetBytes = [int64]0
    $peakPagedMemoryBytes = [int64]0
    $peakVirtualMemoryBytes = [int64]0
    $peakPrivateMemoryBytes = [int64]0
    do {
        try {
            $process.Refresh()
            $peakWorkingSetBytes = [Math]::Max(
                $peakWorkingSetBytes,
                [Math]::Max([int64]$process.WorkingSet64,
                            [int64]$process.PeakWorkingSet64))
            $peakPagedMemoryBytes = [Math]::Max(
                $peakPagedMemoryBytes,
                [Math]::Max([int64]$process.PagedMemorySize64,
                            [int64]$process.PeakPagedMemorySize64))
            $peakVirtualMemoryBytes = [Math]::Max(
                $peakVirtualMemoryBytes,
                [Math]::Max([int64]$process.VirtualMemorySize64,
                            [int64]$process.PeakVirtualMemorySize64))
            $peakPrivateMemoryBytes = [Math]::Max(
                $peakPrivateMemoryBytes,
                [int64]$process.PrivateMemorySize64)
        } catch {
            # The process may terminate between HasExited and Refresh.
        }
        if (-not $process.HasExited) {
            Start-Sleep -Milliseconds 5
        }
    } while (-not $process.HasExited)

    $process.WaitForExit()
    $stdoutTask.Wait()
    $stderrTask.Wait()
    $stopwatch.Stop()

    $exitCode = [int]$process.ExitCode
    [System.IO.File]::WriteAllText($stdoutPath, $stdoutTask.Result)
    [System.IO.File]::WriteAllText($stderrPath, $stderrTask.Result)
    $process.Dispose()

    if ($exitCode -ne 0) {
        throw "Execution failed ($runName), exit code $exitCode. See $stderrPath."
    }
    if ($peakWorkingSetBytes -le 0) {
        throw "Peak working set was not captured for $runName; campaign stopped before further runs."
    }

    $generatedOutput = Join-Path $runDirectory "MFI_CTOut.txt"
    if (-not (Test-Path $generatedOutput)) {
        throw "MFI_CTOut.txt was not generated for $runName."
    }

    $hash = (Get-FileHash $generatedOutput -Algorithm SHA256).Hash
    if (-not $Warmup) {
        $canonicalName = "MFI_CTOut_{0}_{1}_{2}.txt" -f $Dataset, $supportTag, $Mode
        $canonicalPath = Join-Path $canonicalDirectory $canonicalName
        if (-not (Test-Path $canonicalPath)) {
            Copy-Item $generatedOutput $canonicalPath
        }
        Remove-Item $generatedOutput -Force
    }

    return [pscustomobject]@{
        Dataset = $Dataset
        Support = $Support
        Mode = $Mode
        Run = $Run
        Warmup = $Warmup
        Order = ""
        ExitCode = $exitCode
        WallTimeSeconds = $stopwatch.Elapsed.TotalSeconds
        PeakWorkingSetBytes = $peakWorkingSetBytes
        PeakWorkingSetMiB = $peakWorkingSetBytes / 1MB
        PeakPagedMemoryBytes = $peakPagedMemoryBytes
        PeakPagedMemoryMiB = $peakPagedMemoryBytes / 1MB
        PeakVirtualMemoryBytes = $peakVirtualMemoryBytes
        PeakVirtualMemoryMiB = $peakVirtualMemoryBytes / 1MB
        PeakPrivateMemoryBytes = $peakPrivateMemoryBytes
        PeakPrivateMemoryMiB = $peakPrivateMemoryBytes / 1MB
        OutputSHA256 = $hash
        StdoutPath = $stdoutPath
        StderrPath = $stderrPath
    }
}

New-Item -ItemType Directory -Path $outputRootPath -Force | Out-Null
$runsDirectory = Join-Path $outputRootPath "runs"
$canonicalDirectory = Join-Path $outputRootPath "canonical_outputs"
New-Item -ItemType Directory -Path $runsDirectory -Force | Out-Null
New-Item -ItemType Directory -Path $canonicalDirectory -Force | Out-Null

foreach ($configuration in $configurations) {
    $datasetPath = Join-Path $datasetRootPath $configuration.File
    if (-not (Test-Path $datasetPath)) {
        throw "Dataset not found: $datasetPath"
    }
}

$allRows = [System.Collections.Generic.List[object]]::new()

foreach ($configuration in $configurations) {
    $datasetPath = (Resolve-Path (Join-Path $datasetRootPath $configuration.File)).Path
    Write-Host ("Starting {0} support {1}" -f $configuration.Dataset, $configuration.Support)

    foreach ($mode in @("indexed", "linear")) {
        $warmupRow = Invoke-MemoryRun `
            -Dataset $configuration.Dataset `
            -DatasetPath $datasetPath `
            -Support $configuration.Support `
            -Mode $mode `
            -Run 0 `
            -Warmup $true
        $warmupRow.Order = "warmup"
        $allRows.Add($warmupRow)
    }

    for ($run = 1; $run -le $MeasuredRepetitions; $run++) {
        $modeOrder = if (($run % 2) -eq 1) {
            @("indexed", "linear")
        } else {
            @("linear", "indexed")
        }

        for ($position = 0; $position -lt $modeOrder.Count; $position++) {
            $mode = $modeOrder[$position]
            $row = Invoke-MemoryRun `
                -Dataset $configuration.Dataset `
                -DatasetPath $datasetPath `
                -Support $configuration.Support `
                -Mode $mode `
                -Run $run `
                -Warmup $false
            $row.Order = "{0}/{1}" -f ($position + 1), $modeOrder.Count
            $allRows.Add($row)
        }
    }
}

$rawPath = Join-Path $outputRootPath "peak_memory_raw.csv"
$allRows | Export-Csv -Path $rawPath -NoTypeInformation -Encoding UTF8

$measuredRows = @($allRows | Where-Object { -not $_.Warmup })
$summaryRows = [System.Collections.Generic.List[object]]::new()

foreach ($configuration in $configurations) {
    foreach ($mode in @("indexed", "linear")) {
        $rows = @($measuredRows | Where-Object {
            $_.Dataset -eq $configuration.Dataset -and
            $_.Support -eq $configuration.Support -and
            $_.Mode -eq $mode
        })

        $workingSetValues = [double[]]@($rows | ForEach-Object { $_.PeakWorkingSetMiB })
        $pagedValues = [double[]]@($rows | ForEach-Object { $_.PeakPagedMemoryMiB })
        $virtualValues = [double[]]@($rows | ForEach-Object { $_.PeakVirtualMemoryMiB })
        $privateValues = [double[]]@($rows | ForEach-Object { $_.PeakPrivateMemoryMiB })
        $wallValues = [double[]]@($rows | ForEach-Object { $_.WallTimeSeconds })
        $hashCount = @($rows.OutputSHA256 | Sort-Object -Unique).Count

        $summaryRows.Add([pscustomobject]@{
            Dataset = $configuration.Dataset
            Support = $configuration.Support
            Mode = $mode
            Repetitions = $rows.Count
            PeakWorkingSetMeanMiB = Get-Mean $workingSetValues
            PeakWorkingSetSdMiB = Get-SampleSd $workingSetValues
            PeakWorkingSetMinMiB = ($workingSetValues | Measure-Object -Minimum).Minimum
            PeakWorkingSetMaxMiB = ($workingSetValues | Measure-Object -Maximum).Maximum
            PeakPagedMemoryMeanMiB = Get-Mean $pagedValues
            PeakPagedMemorySdMiB = Get-SampleSd $pagedValues
            PeakVirtualMemoryMeanMiB = Get-Mean $virtualValues
            PeakVirtualMemorySdMiB = Get-SampleSd $virtualValues
            PeakPrivateMemoryMeanMiB = Get-Mean $privateValues
            PeakPrivateMemorySdMiB = Get-SampleSd $privateValues
            WallTimeMeanSeconds = Get-Mean $wallValues
            WallTimeSdSeconds = Get-SampleSd $wallValues
            UniqueOutputHashes = $hashCount
        })
    }
}

$summaryPath = Join-Path $outputRootPath "peak_memory_summary.csv"
$summaryRows | Export-Csv -Path $summaryPath -NoTypeInformation -Encoding UTF8

$pairRows = [System.Collections.Generic.List[object]]::new()
foreach ($configuration in $configurations) {
    for ($run = 1; $run -le $MeasuredRepetitions; $run++) {
        $indexed = $measuredRows | Where-Object {
            $_.Dataset -eq $configuration.Dataset -and
            $_.Support -eq $configuration.Support -and
            $_.Mode -eq "indexed" -and
            $_.Run -eq $run
        } | Select-Object -First 1
        $linear = $measuredRows | Where-Object {
            $_.Dataset -eq $configuration.Dataset -and
            $_.Support -eq $configuration.Support -and
            $_.Mode -eq "linear" -and
            $_.Run -eq $run
        } | Select-Object -First 1

        if ($indexed.OutputSHA256 -ne $linear.OutputSHA256) {
            throw "Output hash mismatch for $($configuration.Dataset) $($configuration.Support), pair $run."
        }

        $pairRows.Add([pscustomobject]@{
            Dataset = $configuration.Dataset
            Support = $configuration.Support
            Pair = $run
            IndexedPeakWorkingSetMiB = $indexed.PeakWorkingSetMiB
            LinearPeakWorkingSetMiB = $linear.PeakWorkingSetMiB
            DifferenceMiB = $indexed.PeakWorkingSetMiB - $linear.PeakWorkingSetMiB
            RatioIndexedToLinear = $indexed.PeakWorkingSetMiB / $linear.PeakWorkingSetMiB
            OutputSHA256 = $indexed.OutputSHA256
        })
    }
}

$pairsPath = Join-Path $outputRootPath "peak_memory_pairs.csv"
$pairRows | Export-Csv -Path $pairsPath -NoTypeInformation -Encoding UTF8

Write-Host "Campaign completed."
Write-Host "Raw results: $rawPath"
Write-Host "Summary: $summaryPath"
Write-Host "Paired indexed-linear results: $pairsPath"
