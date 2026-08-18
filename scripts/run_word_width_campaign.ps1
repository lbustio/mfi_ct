[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$Executable32,

    [Parameter(Mandatory = $true)]
    [string]$Executable64,

    [Parameter(Mandatory = $true)]
    [string]$DatasetDirectory,

    [Parameter(Mandatory = $true)]
    [string]$OutputDirectory,

    [ValidateRange(1, 100)]
    [int]$Runs = 10,

    [switch]$Reduced
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$exe32 = (Resolve-Path -LiteralPath $Executable32).Path
$exe64 = (Resolve-Path -LiteralPath $Executable64).Path
$datasetRoot = (Resolve-Path -LiteralPath $DatasetDirectory).Path
$outputRoot = [System.IO.Path]::GetFullPath($OutputDirectory)
[System.IO.Directory]::CreateDirectory($outputRoot) | Out-Null

$configurations = @(
    [pscustomobject]@{ Name='chess_066';   File='chess.dat';   Support='0.66' },
    [pscustomobject]@{ Name='chess_069';   File='chess.dat';   Support='0.69' },
    [pscustomobject]@{ Name='chess_072';   File='chess.dat';   Support='0.72' },
    [pscustomobject]@{ Name='chess_075';   File='chess.dat';   Support='0.75' },
    [pscustomobject]@{ Name='connect_092'; File='connect.dat'; Support='0.92' },
    [pscustomobject]@{ Name='connect_093'; File='connect.dat'; Support='0.93' },
    [pscustomobject]@{ Name='connect_094'; File='connect.dat'; Support='0.94' },
    [pscustomobject]@{ Name='connect_095'; File='connect.dat'; Support='0.95' },
    [pscustomobject]@{ Name='elpais_006';  File='elpais.dat';  Support='0.06' },
    [pscustomobject]@{ Name='elpais_007';  File='elpais.dat';  Support='0.07' },
    [pscustomobject]@{ Name='elpais_008';  File='elpais.dat';  Support='0.08' },
    [pscustomobject]@{ Name='elpais_009';  File='elpais.dat';  Support='0.09' },
    [pscustomobject]@{ Name='kosarak_0008';File='kosarak.dat'; Support='0.008' },
    [pscustomobject]@{ Name='kosarak_0009';File='kosarak.dat'; Support='0.009' },
    [pscustomobject]@{ Name='kosarak_0010';File='kosarak.dat'; Support='0.010' },
    [pscustomobject]@{ Name='kosarak_0011';File='kosarak.dat'; Support='0.011' },
    [pscustomobject]@{ Name='tdt_003';     File='tdt.dat';     Support='0.03' },
    [pscustomobject]@{ Name='tdt_004';     File='tdt.dat';     Support='0.04' },
    [pscustomobject]@{ Name='tdt_005';     File='tdt.dat';     Support='0.05' },
    [pscustomobject]@{ Name='tdt_006';     File='tdt.dat';     Support='0.06' },
    [pscustomobject]@{ Name='webdocs_013'; File='webdocs.dat'; Support='0.13' },
    [pscustomobject]@{ Name='webdocs_015'; File='webdocs.dat'; Support='0.15' },
    [pscustomobject]@{ Name='webdocs_017'; File='webdocs.dat'; Support='0.17' },
    [pscustomobject]@{ Name='webdocs_020'; File='webdocs.dat'; Support='0.20' }
)

if ($Reduced) {
    $reducedNames = @('chess_069', 'tdt_004', 'webdocs_015')
    $configurations = @($configurations | Where-Object {
        $reducedNames -contains $_.Name
    })
}

function Get-RequiredMetric {
    param([string]$Text, [string]$Pattern, [string]$Label)
    $match = [regex]::Match($Text, $Pattern,
        [System.Text.RegularExpressions.RegexOptions]::Multiline)
    if (-not $match.Success) {
        throw "Required metric '$Label' was not found in program output."
    }
    return $match.Groups[1].Value
}

function Invoke-MfiRun {
    param(
        [string]$Executable,
        [int]$ExpectedWidth,
        [string]$Dataset,
        [string]$Support,
        [string]$RunDirectory,
        [string]$Configuration,
        [int]$RunNumber,
        [bool]$Warmup
    )

    [System.IO.Directory]::CreateDirectory($RunDirectory) | Out-Null
    Push-Location $RunDirectory
    try {
        $text = (& $Executable $Dataset $Support indexed 2>&1 | Out-String)
        $exitCode = $LASTEXITCODE
    }
    finally {
        Pop-Location
    }

    $stdoutPath = Join-Path $RunDirectory 'stdout.txt'
    [System.IO.File]::WriteAllText($stdoutPath, $text,
        [System.Text.UTF8Encoding]::new($false))

    if ($exitCode -ne 0) {
        throw "Execution failed for ${Configuration}, width ${ExpectedWidth}, run ${RunNumber}; see $stdoutPath"
    }

    $mfiPath = Join-Path $RunDirectory 'MFI_CTOut.txt'
    if (-not (Test-Path -LiteralPath $mfiPath)) {
        throw "MFI output was not created for ${Configuration}, width ${ExpectedWidth}, run ${RunNumber}."
    }

    $reportedWidth = [int](Get-RequiredMetric $text `
        '^SUPPORT_REPRESENTATION\s+bitmap_word_bits=(\d+)' 'bitmap_word_bits')
    if ($reportedWidth -ne $ExpectedWidth) {
        throw "Executable expected as ${ExpectedWidth}-bit reported ${reportedWidth}-bit words."
    }

    if ($Warmup) { return $null }

    return [pscustomobject][ordered]@{
        configuration       = $Configuration
        dataset             = [System.IO.Path]::GetFileName($Dataset)
        relative_support    = $Support
        run                  = $RunNumber
        bitmap_word_bits     = $reportedWidth
        absolute_min_support = Get-RequiredMetric $text '^Absolute min support:\s+(\d+)' 'absolute_min_support'
        maximal_count        = Get-RequiredMetric $text '^Total of Maximals\s+(\d+)' 'maximal_count'
        vertical_words       = Get-RequiredMetric $text '^SUPPORT_REPRESENTATION.*\bvertical_words=(\d+)' 'vertical_words'
        vertical_bitmap_bytes= Get-RequiredMetric $text '^SUPPORT_REPRESENTATION.*\bvertical_bitmap_bytes=(\d+)' 'vertical_bitmap_bytes'
        positional_block_bytes=Get-RequiredMetric $text '^SUPPORT_REPRESENTATION.*\bpositional_block_bytes=(\d+)' 'positional_block_bytes'
        preprocessing_seconds= Get-RequiredMetric $text '^Preprocessing time:\s+([0-9.]+)' 'preprocessing_seconds'
        mining_seconds       = Get-RequiredMetric $text '^Mining time:\s+([0-9.]+)' 'mining_seconds'
        output_seconds       = Get-RequiredMetric $text '^Output time:\s+([0-9.]+)' 'output_seconds'
        measured_total_seconds=Get-RequiredMetric $text '^Measured total time:\s+([0-9.]+)' 'measured_total_seconds'
        mfi_sha256           = (Get-FileHash -LiteralPath $mfiPath -Algorithm SHA256).Hash
        executable_sha256    = (Get-FileHash -LiteralPath $Executable -Algorithm SHA256).Hash
        stdout_path          = $stdoutPath
        mfi_output_path      = $mfiPath
    }
}

$resultsPath = Join-Path $outputRoot 'wordwidth_results.csv'
$completed = @{}
if (Test-Path -LiteralPath $resultsPath) {
    foreach ($row in @(Import-Csv -LiteralPath $resultsPath)) {
        $key = '{0}|{1}|{2}' -f $row.configuration, $row.run, $row.bitmap_word_bits
        $completed[$key] = $true
    }
}

$campaignScope = if ($Reduced) {
    'reduced: chess_069, tdt_004, webdocs_015'
}
else {
    'full: 24 configurations'
}

$manifest = [pscustomobject][ordered]@{
    created_utc       = [DateTime]::UtcNow.ToString('o')
    executable_32     = $exe32
    executable_64     = $exe64
    executable_32_sha256 = (Get-FileHash -LiteralPath $exe32 -Algorithm SHA256).Hash
    executable_64_sha256 = (Get-FileHash -LiteralPath $exe64 -Algorithm SHA256).Hash
    runs              = $Runs
    mode              = 'indexed'
    pair_order        = 'alternating by run parity'
    campaign_scope    = $campaignScope
}
$manifest | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $outputRoot 'campaign_manifest.json') -Encoding UTF8

foreach ($configuration in $configurations) {
    $dataset = Join-Path $datasetRoot $configuration.File
    if (-not (Test-Path -LiteralPath $dataset)) {
        throw "Dataset not found: $dataset"
    }

    $configurationRoot = Join-Path $outputRoot $configuration.Name
    [System.IO.Directory]::CreateDirectory($configurationRoot) | Out-Null
    Write-Host "Starting $($configuration.Name)"

    foreach ($variant in @(
        [pscustomobject]@{ Width=32; Exe=$exe32 },
        [pscustomobject]@{ Width=64; Exe=$exe64 }
    )) {
        $warmupDirectory = Join-Path $configurationRoot ("warmup_w{0}" -f $variant.Width)
        $warmupMarker = Join-Path $warmupDirectory 'MFI_CTOut.txt'
        if (-not (Test-Path -LiteralPath $warmupMarker)) {
            [void](Invoke-MfiRun $variant.Exe $variant.Width $dataset $configuration.Support `
                $warmupDirectory $configuration.Name 0 $true)
        }
    }

    for ($run = 1; $run -le $Runs; $run++) {
        if (($run % 2) -eq 1) {
            $orderedVariants = @(
                [pscustomobject]@{ Width=32; Exe=$exe32 },
                [pscustomobject]@{ Width=64; Exe=$exe64 })
        }
        else {
            $orderedVariants = @(
                [pscustomobject]@{ Width=64; Exe=$exe64 },
                [pscustomobject]@{ Width=32; Exe=$exe32 })
        }

        foreach ($variant in $orderedVariants) {
            $key = '{0}|{1}|{2}' -f $configuration.Name, $run, $variant.Width
            if ($completed.ContainsKey($key)) { continue }

            $runDirectory = Join-Path $configurationRoot `
                ("run_{0}_w{1}" -f $run, $variant.Width)
            $result = Invoke-MfiRun $variant.Exe $variant.Width $dataset `
                $configuration.Support $runDirectory $configuration.Name $run $false
            $result | Export-Csv -LiteralPath $resultsPath -NoTypeInformation -Append
            $completed[$key] = $true
            Write-Host ("  run {0}/w{1}: total={2}s mining={3}s" -f `
                $run, $variant.Width, $result.measured_total_seconds, $result.mining_seconds)
        }

        $out32 = Join-Path $configurationRoot ("run_{0}_w32\MFI_CTOut.txt" -f $run)
        $out64 = Join-Path $configurationRoot ("run_{0}_w64\MFI_CTOut.txt" -f $run)
        if ((Test-Path -LiteralPath $out32) -and (Test-Path -LiteralPath $out64)) {
            $hash32 = (Get-FileHash -LiteralPath $out32 -Algorithm SHA256).Hash
            $hash64 = (Get-FileHash -LiteralPath $out64 -Algorithm SHA256).Hash
            if ($hash32 -ne $hash64) {
                throw "Output mismatch for $($configuration.Name), run ${run}: w32=$hash32 w64=$hash64"
            }
        }
    }
}

Write-Host "Campaign completed. Results: $resultsPath"
