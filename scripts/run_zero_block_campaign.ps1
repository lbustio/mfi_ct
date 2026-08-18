[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$ExecutableDiscard,
    [Parameter(Mandatory=$true)][string]$ExecutableKeep,
    [Parameter(Mandatory=$true)][string]$DatasetDirectory,
    [Parameter(Mandatory=$true)][string]$OutputDirectory,
    [ValidateRange(1,100)][int]$Runs=10
)

Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
$exeDiscard=(Resolve-Path -LiteralPath $ExecutableDiscard).Path
$exeKeep=(Resolve-Path -LiteralPath $ExecutableKeep).Path
$datasetRoot=(Resolve-Path -LiteralPath $DatasetDirectory).Path
$outputRoot=[IO.Path]::GetFullPath($OutputDirectory)
[IO.Directory]::CreateDirectory($outputRoot)|Out-Null

$configurations=@(
 [pscustomobject]@{Name='connect_092';File='connect.dat';Support='0.92'},
 [pscustomobject]@{Name='connect_093';File='connect.dat';Support='0.93'},
 [pscustomobject]@{Name='connect_094';File='connect.dat';Support='0.94'},
 [pscustomobject]@{Name='connect_095';File='connect.dat';Support='0.95'},
 [pscustomobject]@{Name='elpais_006';File='elpais.dat';Support='0.06'},
 [pscustomobject]@{Name='elpais_007';File='elpais.dat';Support='0.07'},
 [pscustomobject]@{Name='elpais_008';File='elpais.dat';Support='0.08'},
 [pscustomobject]@{Name='elpais_009';File='elpais.dat';Support='0.09'},
 [pscustomobject]@{Name='tdt_003';File='tdt.dat';Support='0.03'},
 [pscustomobject]@{Name='tdt_004';File='tdt.dat';Support='0.04'},
 [pscustomobject]@{Name='tdt_005';File='tdt.dat';Support='0.05'},
 [pscustomobject]@{Name='tdt_006';File='tdt.dat';Support='0.06'},
 [pscustomobject]@{Name='webdocs_013';File='webdocs.dat';Support='0.13'},
 [pscustomobject]@{Name='webdocs_015';File='webdocs.dat';Support='0.15'},
 [pscustomobject]@{Name='webdocs_017';File='webdocs.dat';Support='0.17'},
 [pscustomobject]@{Name='webdocs_020';File='webdocs.dat';Support='0.20'}
)

function Get-Metric([string]$Text,[string]$Pattern,[string]$Label) {
 $m=[regex]::Match($Text,$Pattern,[Text.RegularExpressions.RegexOptions]::Multiline)
 if(-not $m.Success){throw "Required metric '$Label' was not found."}
 $m.Groups[1].Value
}

function Invoke-MfiRun {
 param([string]$Executable,[string]$Policy,[int]$ExpectedStoreZero,
       [string]$Dataset,[string]$Support,[string]$RunDirectory,
       [string]$Configuration,[int]$RunNumber,[bool]$Warmup)
 [IO.Directory]::CreateDirectory($RunDirectory)|Out-Null
 Push-Location $RunDirectory
 try {
   $text=(& $Executable $Dataset $Support indexed 2>&1|Out-String)
   $exitCode=$LASTEXITCODE
 } finally {Pop-Location}
 $stdoutPath=Join-Path $RunDirectory 'stdout.txt'
 [IO.File]::WriteAllText($stdoutPath,$text,[Text.UTF8Encoding]::new($false))
 if($exitCode -ne 0){throw "Failure in ${Configuration}/${Policy}/run ${RunNumber}; see $stdoutPath"}
 $mfiPath=Join-Path $RunDirectory 'MFI_CTOut.txt'
 if(-not(Test-Path -LiteralPath $mfiPath)){throw "Missing MFI output for ${Configuration}/${Policy}."}
 $width=[int](Get-Metric $text '^SUPPORT_REPRESENTATION\s+bitmap_word_bits=(\d+)' 'bitmap_word_bits')
 $storeZero=[int](Get-Metric $text '^SUPPORT_REPRESENTATION.*\bstore_zero_blocks=(\d+)' 'store_zero_blocks')
 if($width -ne 32){throw "${Policy} executable reported ${width}-bit words; 32 required."}
 if($storeZero -ne $ExpectedStoreZero){throw "${Policy} executable reported store_zero_blocks=${storeZero}."}
 if($Warmup){return $null}
 [pscustomobject][ordered]@{
  configuration=$Configuration; dataset=[IO.Path]::GetFileName($Dataset)
  relative_support=$Support; run=$RunNumber; policy=$Policy
  store_zero_blocks=$storeZero; bitmap_word_bits=$width
  absolute_min_support=Get-Metric $text '^Absolute min support:\s+(\d+)' 'absolute_min_support'
  maximal_count=Get-Metric $text '^Total of Maximals\s+(\d+)' 'maximal_count'
  support_words_examined=Get-Metric $text '^ZERO_BLOCK_METRICS.*\bsupport_words_examined=(\d+)' 'support_words_examined'
  generated_nonzero_words=Get-Metric $text '^ZERO_BLOCK_METRICS.*\bgenerated_nonzero_words=(\d+)' 'generated_nonzero_words'
  propagated_words_stored=Get-Metric $text '^ZERO_BLOCK_METRICS.*\bpropagated_words_stored=(\d+)' 'propagated_words_stored'
  propagated_zero_words_stored=Get-Metric $text '^ZERO_BLOCK_METRICS.*\bpropagated_zero_words_stored=(\d+)' 'propagated_zero_words_stored'
  preprocessing_seconds=Get-Metric $text '^Preprocessing time:\s+([0-9.]+)' 'preprocessing_seconds'
  mining_seconds=Get-Metric $text '^Mining time:\s+([0-9.]+)' 'mining_seconds'
  output_seconds=Get-Metric $text '^Output time:\s+([0-9.]+)' 'output_seconds'
  measured_total_seconds=Get-Metric $text '^Measured total time:\s+([0-9.]+)' 'measured_total_seconds'
  mfi_sha256=(Get-FileHash -LiteralPath $mfiPath -Algorithm SHA256).Hash
  executable_sha256=(Get-FileHash -LiteralPath $Executable -Algorithm SHA256).Hash
  stdout_path=$stdoutPath; mfi_output_path=$mfiPath
 }
}

$resultsPath=Join-Path $outputRoot 'zero_block_results.csv'
$completed=@{}
if(Test-Path -LiteralPath $resultsPath){
 foreach($row in @(Import-Csv -LiteralPath $resultsPath)){
  $completed[('{0}|{1}|{2}' -f $row.configuration,$row.run,$row.policy)]=$true
 }
}

[pscustomobject][ordered]@{
 created_utc=[DateTime]::UtcNow.ToString('o'); runs=$Runs; mode='indexed'
 bitmap_word_bits=32; pair_order='alternating by run parity'
 executable_discard=$exeDiscard
 executable_discard_sha256=(Get-FileHash -LiteralPath $exeDiscard -Algorithm SHA256).Hash
 executable_keep=$exeKeep
 executable_keep_sha256=(Get-FileHash -LiteralPath $exeKeep -Algorithm SHA256).Hash
} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $outputRoot 'campaign_manifest.json') -Encoding UTF8

foreach($configuration in $configurations){
 $dataset=Join-Path $datasetRoot $configuration.File
 if(-not(Test-Path -LiteralPath $dataset)){throw "Dataset not found: $dataset"}
 $configurationRoot=Join-Path $outputRoot $configuration.Name
 [IO.Directory]::CreateDirectory($configurationRoot)|Out-Null
 Write-Host "Starting $($configuration.Name)"
 $variants=@(
  [pscustomobject]@{Policy='discard';Store=0;Exe=$exeDiscard},
  [pscustomobject]@{Policy='keep';Store=1;Exe=$exeKeep})
 foreach($v in $variants){
  $dir=Join-Path $configurationRoot ("warmup_{0}" -f $v.Policy)
  if(-not(Test-Path -LiteralPath (Join-Path $dir 'MFI_CTOut.txt'))){
   [void](Invoke-MfiRun $v.Exe $v.Policy $v.Store $dataset $configuration.Support $dir $configuration.Name 0 $true)
  }
 }
 for($run=1;$run -le $Runs;$run++){
  $ordered=if(($run%2)-eq 1){@($variants[0],$variants[1])}else{@($variants[1],$variants[0])}
  foreach($v in $ordered){
   $key='{0}|{1}|{2}' -f $configuration.Name,$run,$v.Policy
   if($completed.ContainsKey($key)){continue}
   $dir=Join-Path $configurationRoot ("run_{0}_{1}" -f $run,$v.Policy)
   $result=Invoke-MfiRun $v.Exe $v.Policy $v.Store $dataset $configuration.Support $dir $configuration.Name $run $false
   $result|Export-Csv -LiteralPath $resultsPath -NoTypeInformation -Append
   $completed[$key]=$true
   Write-Host ("  run {0}/{1}: total={2}s mining={3}s" -f $run,$v.Policy,$result.measured_total_seconds,$result.mining_seconds)
  }
  $discardOut=Join-Path $configurationRoot ("run_{0}_discard\MFI_CTOut.txt" -f $run)
  $keepOut=Join-Path $configurationRoot ("run_{0}_keep\MFI_CTOut.txt" -f $run)
  if((Test-Path -LiteralPath $discardOut)-and(Test-Path -LiteralPath $keepOut)){
   $hd=(Get-FileHash -LiteralPath $discardOut -Algorithm SHA256).Hash
   $hk=(Get-FileHash -LiteralPath $keepOut -Algorithm SHA256).Hash
   if($hd -ne $hk){throw "Output mismatch for $($configuration.Name), run ${run}: discard=$hd keep=$hk"}
  }
 }
}
Write-Host "Campaign completed. Results: $resultsPath"
