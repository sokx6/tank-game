[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateRange(1, 2147483647)]
    [int]$SeriesId,

    [string]$ApiLogPath,

    [ValidateRange(1, 60)]
    [int]$PollSeconds = 10,

    [ValidateRange(30, 7200)]
    [int]$ChallengeTimeoutSeconds = 1800
)

$ErrorActionPreference = 'Stop'
$ladderRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$runnerScript = Join-Path $ladderRoot 'run_ladder_test.ps1'
$arguments = @{
    ResumeSeriesId = $SeriesId
    PollSeconds = $PollSeconds
    ChallengeTimeoutSeconds = $ChallengeTimeoutSeconds
}
if (-not [string]::IsNullOrWhiteSpace($ApiLogPath)) {
    $arguments.ApiLogPath = $ApiLogPath
}

& $runnerScript @arguments
