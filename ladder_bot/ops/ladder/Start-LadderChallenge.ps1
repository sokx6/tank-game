[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateRange(1, 2147483647)]
    [int]$SubmissionId,

    [ValidateRange(1, 64)]
    [int]$TargetRank,

    [switch]$Route10To5,

    [ValidateRange(1, 64)]
    [int]$StartRank = 10,

    [ValidateRange(1, 64)]
    [int]$FinalRank = 5,

    [string]$ApiLogPath,

    [ValidateRange(1, 60)]
    [int]$PollSeconds = 10,

    [ValidateRange(30, 7200)]
    [int]$ChallengeTimeoutSeconds = 1800,

    [ValidateRange(30, 7200)]
    [int]$OpponentWaitTimeoutSeconds = 1800
)

$ErrorActionPreference = 'Stop'
if ($Route10To5 -and $PSBoundParameters.ContainsKey('TargetRank')) {
    throw 'Use either -TargetRank or -Route10To5.'
}

$ladderRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$runnerScript = Join-Path $ladderRoot 'run_ladder_test.ps1'
$arguments = @{
    SubmissionId = $SubmissionId
    PollSeconds = $PollSeconds
    ChallengeTimeoutSeconds = $ChallengeTimeoutSeconds
    OpponentWaitTimeoutSeconds = $OpponentWaitTimeoutSeconds
}
if ($PSBoundParameters.ContainsKey('TargetRank')) {
    $arguments.TargetRank = $TargetRank
}
if ($Route10To5) {
    $arguments.Route10To5 = $true
    $arguments.StartRank = $StartRank
    $arguments.FinalRank = $FinalRank
}
if (-not [string]::IsNullOrWhiteSpace($ApiLogPath)) {
    $arguments.ApiLogPath = $ApiLogPath
}

& $runnerScript @arguments
