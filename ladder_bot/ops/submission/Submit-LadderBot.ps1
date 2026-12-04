[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidatePattern('^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$')]
    [string]$Version,

    [string]$SourceDirectory = 'ladder_bot\v36',
    [string]$PackagePath,
    [string]$Note,
    [string]$ApiLogPath,

    [switch]$Force,
    [switch]$ArchiveOnly,

    [ValidateRange(1, 60)]
    [int]$PollSeconds = 10,

    [ValidateRange(30, 900)]
    [int]$TimeoutSeconds = 900
)

$ErrorActionPreference = 'Stop'
$opsRoot = Split-Path -Parent $PSScriptRoot
$ladderRoot = Split-Path -Parent $opsRoot
$projectRoot = Split-Path -Parent $ladderRoot
$packageScript = Join-Path $opsRoot 'package\New-LadderPackage.ps1'
$runnerScript = Join-Path $ladderRoot 'run_ladder_test.ps1'

if ([string]::IsNullOrWhiteSpace($PackagePath)) {
    $PackagePath = Join-Path $ladderRoot ("packages\{0}.zip" -f $Version)
    $packageArguments = @{
        SourceDirectory = $SourceDirectory
        OutputPath = $PackagePath
    }
    if ($Force) {
        $packageArguments.Force = $true
    }
    & $packageScript @packageArguments
} elseif (-not [IO.Path]::IsPathRooted($PackagePath)) {
    $PackagePath = Join-Path $projectRoot $PackagePath
}

$PackagePath = (Resolve-Path -LiteralPath $PackagePath).Path
$submissionArguments = @{
    PackagePath = $PackagePath
    Version = $Version
    EvaluateOnly = !$ArchiveOnly
    ArchiveOnly = $ArchiveOnly
    PollSeconds = $PollSeconds
    StrategyTimeoutSeconds = $TimeoutSeconds
}
if (-not [string]::IsNullOrWhiteSpace($Note)) {
    $submissionArguments.Note = $Note
}
if (-not [string]::IsNullOrWhiteSpace($ApiLogPath)) {
    $submissionArguments.ApiLogPath = $ApiLogPath
}

& $runnerScript @submissionArguments
