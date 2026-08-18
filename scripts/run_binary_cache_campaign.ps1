param(
    [string]$Executable = ".\MFI-CTHybrid-cache.exe",
    [string]$Dataset = ".\webdocs.dat",
    [string]$Cache = ".\webdocs.mfictbin",
    [string]$OutputDirectory = ".\webdocs_cache_campaign",
    [int]$Repetitions = 10
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"
$culture = [System.Globalization.CultureInfo]::InvariantCulture

function Resolve-ExistingPath([string]$Path, [string]$Label) {
    if (-not (Test-Path -LiteralPath $Path)) {
        throw "$Label not found: $Path"
    }
    return (Resolve-Path -LiteralPath $Path).Path
}

function Match-Value([string]$Text, [string]$Pattern, [string]$Label) {
    $match = [regex]::Match($Text, $Pattern, [System.Text.RegularExpressions.RegexOptions]::Multiline)
    if (-not $match.Success) {
        throw "Cannot parse $Label from executable output."
    }
    return $match.Groups[1].Value
}

function Mean([double[]]$Values) {
    if ($Values.Count -eq 0) { return [double]::NaN }
    return (($Values | Measure-Object -Average).Average)
}

function Sample-Sd([double[]]$Values) {
    if ($Values.Count -lt 2) { return 0.0 }
    $average = Mean $Values
    $sum = 0.0
    foreach ($value in $Values) { $sum += ($value - $average) * ($value - $average) }
    return [math]::Sqrt($sum / ($Values.Count - 1))
}

$executablePath = Resolve-ExistingPath $Executable "Executable"
$datasetPath = Resolve-ExistingPath $Dataset "Dataset"
$cachePath = Resolve-ExistingPath $Cache "Cache"
$workingDirectory = Split-Path -Parent $executablePath
$outputRoot = [System.IO.Path]::GetFullPath((Join-Path (Get-Location) $OutputDirectory))
$logsDirectory = Join-Path $outputRoot "logs"
$mfiDirectory = Join-Path $outputRoot "mfi_outputs"
$resultsPath = Join-Path $outputRoot "results.csv"
$summaryPath = Join-Path $outputRoot "summary.csv"

[System.IO.Directory]::CreateDirectory($logsDirectory) | Out-Null
[System.IO.Directory]::CreateDirectory($mfiDirectory) | Out-Null

$completed = @{}
if (Test-Path -LiteralPath $resultsPath) {
    foreach ($row in @(Import-Csv -LiteralPath $resultsPath)) {
        $completed["$($row.support)|$($row.run)"] = $true
    }
}

$supports = @("0.20", "0.17", "0.15", "0.13")
$originalDirectory = (Get-Location).Path

try {
    Set-Location -LiteralPath $workingDirectory
    foreach ($support in $supports) {
        $supportTag = $support.Replace(".", "")
        for ($run = 1; $run -le $Repetitions; $run++) {
            $key = "$support|$run"
            if ($completed.ContainsKey($key)) {
                Write-Host "Skipping webdocs_$supportTag run $run (already recorded)"
                continue
            }

            Write-Host "Running webdocs_$supportTag cache-hit $run/$Repetitions"
            $lines = @(& $executablePath $datasetPath $support indexed --cache $cachePath 2>&1 |
                ForEach-Object { $_.ToString() })
            $exitCode = $LASTEXITCODE
            $text = $lines -join [Environment]::NewLine
            $logPath = Join-Path $logsDirectory ("webdocs_{0}_run{1:D2}.log" -f $supportTag, $run)
            [System.IO.File]::WriteAllText($logPath, $text + [Environment]::NewLine)

            if ($exitCode -ne 0) {
                throw "Executable failed for webdocs_$supportTag run $run (exit code $exitCode). See $logPath"
            }

            $cacheHit = Match-Value $text '^INPUT_CACHE enabled=1 hit=([01])' "cache hit"
            if ($cacheHit -ne "1") {
                throw "Expected cache hit for webdocs_$supportTag run $run. See $logPath"
            }

            $generatedOutput = Join-Path $workingDirectory "MFI_CTOut.txt"
            if (-not (Test-Path -LiteralPath $generatedOutput)) {
                throw "MFI_CTOut.txt was not generated for webdocs_$supportTag run $run."
            }
            $mfiPath = Join-Path $mfiDirectory ("MFI_CTOut_webdocs_{0}_run{1:D2}.txt" -f $supportTag, $run)
            Move-Item -LiteralPath $generatedOutput -Destination $mfiPath -Force
            $hash = (Get-FileHash -LiteralPath $mfiPath -Algorithm SHA256).Hash

            $row = [pscustomobject][ordered]@{
                dataset = "webdocs"
                support = $support
                run = $run
                cache_hit = 1
                total_maximals = [uint32](Match-Value $text '^Total of Maximals\s+(\d+)' "total maximals")
                preprocessing_time = [double]::Parse((Match-Value $text '^Preprocessing time:\s+([0-9.]+)' "preprocessing time"), $culture)
                input_parsing_time = [double]::Parse((Match-Value $text '^\s*Input parsing:\s+([0-9.]+)' "input parsing time"), $culture)
                frequent_item_setup_time = [double]::Parse((Match-Value $text '^\s*Frequent-item setup:\s+([0-9.]+)' "frequent-item setup time"), $culture)
                vertical_matrix_time = [double]::Parse((Match-Value $text '^\s*Vertical-matrix construction:\s+([0-9.]+)' "vertical matrix time"), $culture)
                other_setup_time = [double]::Parse((Match-Value $text '^\s*Other setup:\s+([0-9.]+)' "other setup time"), $culture)
                mining_time = [double]::Parse((Match-Value $text '^Mining time:\s+([0-9.]+)' "mining time"), $culture)
                output_time = [double]::Parse((Match-Value $text '^Output time:\s+([0-9.]+)' "output time"), $culture)
                measured_total_time = [double]::Parse((Match-Value $text '^Measured total time:\s+([0-9.]+)' "measured total time"), $culture)
                sha256 = $hash
                log_file = [System.IO.Path]::GetFileName($logPath)
                output_file = [System.IO.Path]::GetFileName($mfiPath)
            }

            if (Test-Path -LiteralPath $resultsPath) {
                $row | Export-Csv -LiteralPath $resultsPath -NoTypeInformation -Append
            } else {
                $row | Export-Csv -LiteralPath $resultsPath -NoTypeInformation
            }
            $completed[$key] = $true
        }
    }
}
finally {
    Set-Location -LiteralPath $originalDirectory
}

$allResults = @(Import-Csv -LiteralPath $resultsPath)
$summary = foreach ($support in $supports) {
    $rows = @($allResults | Where-Object { $_.support -eq $support })
    if ($rows.Count -ne $Repetitions) {
        throw "Support $support has $($rows.Count) recorded runs; expected $Repetitions."
    }
    $hashes = @($rows.sha256 | Sort-Object -Unique)
    if ($hashes.Count -ne 1) {
        throw "Output hash mismatch among repetitions for support $support."
    }
    $preprocessing = [double[]]@($rows | ForEach-Object { [double]::Parse($_.preprocessing_time, $culture) })
    $parsing = [double[]]@($rows | ForEach-Object { [double]::Parse($_.input_parsing_time, $culture) })
    $vertical = [double[]]@($rows | ForEach-Object { [double]::Parse($_.vertical_matrix_time, $culture) })
    $mining = [double[]]@($rows | ForEach-Object { [double]::Parse($_.mining_time, $culture) })
    $total = [double[]]@($rows | ForEach-Object { [double]::Parse($_.measured_total_time, $culture) })
    [pscustomobject][ordered]@{
        dataset = "webdocs"
        support = $support
        repetitions = $rows.Count
        total_maximals = $rows[0].total_maximals
        preprocessing_mean = Mean $preprocessing
        preprocessing_sd = Sample-Sd $preprocessing
        input_parsing_mean = Mean $parsing
        input_parsing_sd = Sample-Sd $parsing
        vertical_matrix_mean = Mean $vertical
        vertical_matrix_sd = Sample-Sd $vertical
        mining_mean = Mean $mining
        mining_sd = Sample-Sd $mining
        measured_total_mean = Mean $total
        measured_total_sd = Sample-Sd $total
        sha256 = $hashes[0]
    }
}

$summary | Export-Csv -LiteralPath $summaryPath -NoTypeInformation
Write-Host "Campaign completed."
Write-Host "Results: $resultsPath"
Write-Host "Summary: $summaryPath"
