param(
    [Parameter(Mandatory=$true)][string]$Executable,
    [Parameter(Mandatory=$true)][string]$DatasetDirectory,
    [string]$OutputDirectory = "mfict_main_campaign",
    [int]$Repetitions = 10,
    [switch]$Resume
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

if ($Repetitions -lt 1) { throw "Repetitions must be at least 1." }

$exePath = (Resolve-Path $Executable).Path
$dataRoot = (Resolve-Path $DatasetDirectory).Path
$campaignRoot = [System.IO.Path]::GetFullPath((Join-Path (Get-Location) $OutputDirectory))
New-Item -ItemType Directory -Force -Path $campaignRoot | Out-Null

$grid = @(
    [PSCustomObject]@{ Dataset="webdocs"; File="webdocs.dat"; Supports=@("0.20","0.17","0.15","0.13") },
    [PSCustomObject]@{ Dataset="kosarak"; File="kosarak.dat"; Supports=@("0.011","0.010","0.009","0.008") },
    [PSCustomObject]@{ Dataset="elpais";  File="elpais.dat";  Supports=@("0.09","0.08","0.07","0.06") },
    [PSCustomObject]@{ Dataset="tdt";     File="tdt.dat";     Supports=@("0.06","0.05","0.04","0.03") },
    [PSCustomObject]@{ Dataset="connect"; File="connect.dat"; Supports=@("0.95","0.94","0.93","0.92") },
    [PSCustomObject]@{ Dataset="chess";   File="chess.dat";   Supports=@("0.75","0.72","0.69","0.66") }
)

foreach ($entry in $grid) {
    $candidate = Join-Path $dataRoot $entry.File
    if (-not (Test-Path -LiteralPath $candidate -PathType Leaf)) {
        throw "Dataset not found: $candidate"
    }
}

$exeHash = (Get-FileHash -LiteralPath $exePath -Algorithm SHA256).Hash
$manifest = [PSCustomObject]@{
    campaign_started = (Get-Date).ToString("o")
    executable = $exePath
    executable_sha256 = $exeHash
    dataset_directory = $dataRoot
    repetitions = $Repetitions
    computer = $env:COMPUTERNAME
    operating_system = [System.Environment]::OSVersion.VersionString
    powershell = $PSVersionTable.PSVersion.ToString()
}
$manifest | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $campaignRoot "campaign_manifest.json") -Encoding UTF8

function Get-MetricMap([string[]]$Lines, [string]$Tag) {
    $metricLine = $Lines | Where-Object { $_ -like "MAXIMALITY_METRICS*" } | Select-Object -First 1
    if (-not $metricLine) { throw "MAXIMALITY_METRICS was not found in $Tag" }
    $metrics = @{}
    foreach ($token in ($metricLine -split ' ' | Select-Object -Skip 1)) {
        $parts = @($token -split '=', 2)
        if ($parts.Count -eq 2) { $metrics[$parts[0]] = $parts[1] }
    }
    return $metrics
}

function Read-Seconds([string[]]$Lines, [string]$Prefix, [string]$Tag) {
    $line = $Lines | Where-Object { $_ -like "$Prefix*" } | Select-Object -First 1
    if ($line -match '([0-9]+(?:\.[0-9]+)?)\s+seconds') { return $Matches[1] }
    throw "$Prefix was not found in $Tag"
}

function Read-IndentedSeconds([string[]]$Lines, [string]$Label, [string]$Tag) {
    $line = $Lines | Where-Object { $_.TrimStart() -like "$Label*" } | Select-Object -First 1
    if ($line -match ':\s*([0-9]+(?:\.[0-9]+)?)\s+seconds') { return $Matches[1] }
    throw "$Label was not found in $Tag"
}

function Read-Unsigned([string[]]$Lines, [string]$Prefix, [string]$Tag) {
    $line = $Lines | Where-Object { $_ -like "$Prefix*" } | Select-Object -First 1
    if ($line -match '([0-9]+)\s*$') { return $Matches[1] }
    throw "$Prefix was not found in $Tag"
}

function Invoke-MFIRun(
    [string]$DatasetName,
    [string]$DatasetPath,
    [string]$Support,
    [string]$Mode,
    [int]$Run,
    [bool]$Warmup,
    [string]$ConfigurationRoot
) {
    $tag = if ($Warmup) { "warmup_$Mode" } else { "run_${Run}_$Mode" }
    $runDir = Join-Path $ConfigurationRoot $tag
    New-Item -ItemType Directory -Force -Path $runDir | Out-Null
    $logPath = Join-Path $runDir "stdout.txt"

    Push-Location $runDir
    try {
        $lines = @(& $exePath $DatasetPath $Support $Mode 2>&1 | ForEach-Object { $_.ToString() })
        if ($LASTEXITCODE -ne 0) { throw "MFI-CT failed in $tag (exit code $LASTEXITCODE)." }
        $lines | Set-Content -LiteralPath $logPath -Encoding UTF8
        if (-not (Test-Path -LiteralPath "MFI_CTOut.txt" -PathType Leaf)) {
            throw "MFI_CTOut.txt was not produced in $tag"
        }
        $hash = (Get-FileHash -LiteralPath "MFI_CTOut.txt" -Algorithm SHA256).Hash
    }
    finally {
        Pop-Location
    }

    if ($Warmup) { return $null }

    $metrics = Get-MetricMap $lines $tag
    [PSCustomObject]@{
        dataset = $DatasetName
        dataset_file = [System.IO.Path]::GetFileName($DatasetPath)
        support = $Support
        absolute_min_support = Read-Unsigned $lines "Absolute min support:" $tag
        run = $Run
        mode = $Mode
        output_sha256 = $hash
        transactions = Read-Unsigned $lines "Transactions processed:" $tag
        frequent_1_items = Read-Unsigned $lines "Frequent 1-items:" $tag
        total_maximals = Read-Unsigned $lines "Total of Maximals*" $tag
        measured_total_time_s = Read-Seconds $lines "Measured total time:" $tag
        preprocessing_time_s = Read-Seconds $lines "Preprocessing time:" $tag
        input_parsing_time_s = Read-IndentedSeconds $lines "Input parsing:" $tag
        frequent_item_setup_time_s = Read-IndentedSeconds $lines "Frequent-item setup:" $tag
        vertical_matrix_time_s = Read-IndentedSeconds $lines "Vertical-matrix construction:" $tag
        other_setup_time_s = Read-IndentedSeconds $lines "Other setup:" $tag
        mining_time_s = Read-Seconds $lines "Mining time:" $tag
        output_time_s = Read-Seconds $lines "Output time:" $tag
        queries = $metrics.queries
        accepted = $metrics.accepted
        rejected = $metrics.rejected
        empty_buckets = $metrics.empty_buckets
        nonempty_buckets = $metrics.nonempty_buckets
        bucket_refs_visited = $metrics.bucket_refs_visited
        refs_skipped_by_length = $metrics.refs_skipped_by_length
        exact_subset_tests = $metrics.exact_subset_tests
        linear_candidate_pool = $metrics.linear_candidate_pool
        exact_test_reduction_pct = $metrics.exact_test_reduction_pct
        indexed_references = $metrics.indexed_references
        allocated_reference_slots = $metrics.allocated_reference_slots
        occupied_buckets = $metrics.occupied_buckets
        index_subset_limit = $metrics.index_subset_limit
        fully_indexed_mfis = $metrics.fully_indexed_mfis
        overflow_mfis = $metrics.overflow_mfis
        overflow_queries = $metrics.overflow_queries
        overflow_candidates_visited = $metrics.overflow_candidates_visited
        overflow_exact_subset_tests = $metrics.overflow_exact_subset_tests
        index_memory_bytes = $metrics.index_memory_bytes
        max_bucket_size = $metrics.max_bucket_size
        max_depth = $metrics.max_depth
        query_time_s = $metrics.query_time
        construction_time_s = $metrics.construction_time
        executable_sha256 = $exeHash
        timestamp = (Get-Date).ToString("o")
    }
}

function Import-CompletedRun(
    [string]$DatasetName,
    [string]$DatasetPath,
    [string]$Support,
    [string]$Mode,
    [int]$Run,
    [string]$ConfigurationRoot
) {
    $tag = "run_${Run}_$Mode"
    $runDir = Join-Path $ConfigurationRoot $tag
    $logPath = Join-Path $runDir "stdout.txt"
    $outputPath = Join-Path $runDir "MFI_CTOut.txt"
    if (-not (Test-Path -LiteralPath $logPath -PathType Leaf) -or
        -not (Test-Path -LiteralPath $outputPath -PathType Leaf)) {
        return $null
    }
    $lines = @(Get-Content -LiteralPath $logPath)
    $metrics = Get-MetricMap $lines $tag
    $hash = (Get-FileHash -LiteralPath $outputPath -Algorithm SHA256).Hash
    return [PSCustomObject]@{
        dataset = $DatasetName
        dataset_file = [System.IO.Path]::GetFileName($DatasetPath)
        support = $Support
        absolute_min_support = Read-Unsigned $lines "Absolute min support:" $tag
        run = $Run
        mode = $Mode
        output_sha256 = $hash
        transactions = Read-Unsigned $lines "Transactions processed:" $tag
        frequent_1_items = Read-Unsigned $lines "Frequent 1-items:" $tag
        total_maximals = Read-Unsigned $lines "Total of Maximals*" $tag
        measured_total_time_s = Read-Seconds $lines "Measured total time:" $tag
        preprocessing_time_s = Read-Seconds $lines "Preprocessing time:" $tag
        input_parsing_time_s = Read-IndentedSeconds $lines "Input parsing:" $tag
        frequent_item_setup_time_s = Read-IndentedSeconds $lines "Frequent-item setup:" $tag
        vertical_matrix_time_s = Read-IndentedSeconds $lines "Vertical-matrix construction:" $tag
        other_setup_time_s = Read-IndentedSeconds $lines "Other setup:" $tag
        mining_time_s = Read-Seconds $lines "Mining time:" $tag
        output_time_s = Read-Seconds $lines "Output time:" $tag
        queries = $metrics.queries; accepted = $metrics.accepted; rejected = $metrics.rejected
        empty_buckets = $metrics.empty_buckets; nonempty_buckets = $metrics.nonempty_buckets
        bucket_refs_visited = $metrics.bucket_refs_visited
        refs_skipped_by_length = $metrics.refs_skipped_by_length
        exact_subset_tests = $metrics.exact_subset_tests
        linear_candidate_pool = $metrics.linear_candidate_pool
        exact_test_reduction_pct = $metrics.exact_test_reduction_pct
        indexed_references = $metrics.indexed_references
        allocated_reference_slots = $metrics.allocated_reference_slots
        occupied_buckets = $metrics.occupied_buckets
        index_subset_limit = $metrics.index_subset_limit
        fully_indexed_mfis = $metrics.fully_indexed_mfis
        overflow_mfis = $metrics.overflow_mfis
        overflow_queries = $metrics.overflow_queries
        overflow_candidates_visited = $metrics.overflow_candidates_visited
        overflow_exact_subset_tests = $metrics.overflow_exact_subset_tests
        index_memory_bytes = $metrics.index_memory_bytes
        max_bucket_size = $metrics.max_bucket_size; max_depth = $metrics.max_depth
        query_time_s = $metrics.query_time; construction_time_s = $metrics.construction_time
        executable_sha256 = $exeHash
        timestamp = (Get-Item -LiteralPath $logPath).LastWriteTime.ToString("o")
    }
}

function Save-ConfigurationRows([object[]]$Rows, [string]$Path) {
    @($Rows) | Sort-Object {[int]$_.run}, mode |
        Export-Csv -LiteralPath $Path -NoTypeInformation -Encoding UTF8
}

$campaignRows = New-Object System.Collections.Generic.List[object]

foreach ($entry in $grid) {
    $datasetPath = (Resolve-Path (Join-Path $dataRoot $entry.File)).Path
    foreach ($support in $entry.Supports) {
        $supportTag = $support.Replace('.', '')
        $configurationName = "{0}_{1}" -f $entry.Dataset, $supportTag
        $configurationRoot = Join-Path $campaignRoot $configurationName
        $resultsPath = Join-Path $configurationRoot "results.csv"
        New-Item -ItemType Directory -Force -Path $configurationRoot | Out-Null

        $configurationRows = New-Object System.Collections.Generic.List[object]
        $startRun = 1
        if ($Resume) {
            if (Test-Path -LiteralPath $resultsPath -PathType Leaf) {
                $existing = @(Import-Csv -LiteralPath $resultsPath)
                foreach ($row in $existing) { $configurationRows.Add($row) }
            } else {
                for ($recoveryRun = 1; $recoveryRun -le $Repetitions; $recoveryRun++) {
                    $recoveredIndexed = Import-CompletedRun $entry.Dataset $datasetPath $support "indexed" $recoveryRun $configurationRoot
                    $recoveredLinear = Import-CompletedRun $entry.Dataset $datasetPath $support "linear" $recoveryRun $configurationRoot
                    if ($null -eq $recoveredIndexed -or $null -eq $recoveredLinear) { break }
                    if ($recoveredIndexed.output_sha256 -ne $recoveredLinear.output_sha256) {
                        throw "Recovered hashes differ for $configurationName, repetition $recoveryRun."
                    }
                    $configurationRows.Add($recoveredIndexed)
                    $configurationRows.Add($recoveredLinear)
                }
                if ($configurationRows.Count -gt 0) {
                    Save-ConfigurationRows $configurationRows $resultsPath
                }
            }
            $completeRuns = @($configurationRows | Group-Object run | Where-Object { $_.Count -eq 2 }).Count
            if ($completeRuns -ge $Repetitions) {
                Write-Host "Resume: keeping completed $configurationName."
                foreach ($row in $configurationRows) { $campaignRows.Add($row) }
                continue
            }
            $startRun = $completeRuns + 1
            Write-Host "Resume: $configurationName continues at pair $startRun/$Repetitions."
        } else {
            Write-Host "Starting $configurationName"
        }

        $warmupIndexedLog = Join-Path $configurationRoot "warmup_indexed\stdout.txt"
        $warmupLinearLog = Join-Path $configurationRoot "warmup_linear\stdout.txt"
        if (-not $Resume -or -not (Test-Path -LiteralPath $warmupIndexedLog -PathType Leaf)) {
            Invoke-MFIRun $entry.Dataset $datasetPath $support "indexed" 0 $true $configurationRoot
        }
        if (-not $Resume -or -not (Test-Path -LiteralPath $warmupLinearLog -PathType Leaf)) {
            Invoke-MFIRun $entry.Dataset $datasetPath $support "linear" 0 $true $configurationRoot
        }

        for ($run = $startRun; $run -le $Repetitions; $run++) {
            $modes = if (($run % 2) -eq 1) { @("indexed", "linear") } else { @("linear", "indexed") }
            $pairRows = New-Object System.Collections.Generic.List[object]
            foreach ($mode in $modes) {
                $row = Invoke-MFIRun $entry.Dataset $datasetPath $support $mode $run $false $configurationRoot
                $pairRows.Add($row)
                $configurationRows.Add($row)
            }
            $uniquePairHashes = @($pairRows.output_sha256 | Select-Object -Unique)
            if ($uniquePairHashes.Count -ne 1) {
                throw "Indexed and linear outputs differ for $configurationName, repetition $run."
            }
            Save-ConfigurationRows $configurationRows $resultsPath
            Write-Host "  validated pair $run/$Repetitions"
        }

        foreach ($row in $configurationRows) { $campaignRows.Add($row) }
        $campaignRows |
            Sort-Object dataset, {[double]$_.support}, {[int]$_.run}, mode |
            Export-Csv -LiteralPath (Join-Path $campaignRoot "campaign_results_checkpoint.csv") -NoTypeInformation -Encoding UTF8
        Write-Host "Completed $configurationName"
    }
}

$campaignResultsPath = Join-Path $campaignRoot "campaign_results.csv"
$campaignRows |
    Sort-Object dataset, {[double]$_.support}, {[int]$_.run}, mode |
    Export-Csv -LiteralPath $campaignResultsPath -NoTypeInformation -Encoding UTF8

Write-Host "Campaign completed: all indexed/linear pairs matched."
Write-Host "Consolidated results: $campaignResultsPath"
