[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateRange(1, 2147483647)]
    [int]$SubmissionId,

    [ValidateRange(1, 64)]
    [int]$TargetRank,

    [ValidateRange(1, 64)]
    [int]$MinTargetRank,

    [ValidateRange(1, 2147483647)]
    [int]$TargetTeamId,

    [switch]$PreferNewOpponent,
    [switch]$PreferLeastRecent,
    [switch]$AvoidRecentOpponents,
    [switch]$SkipLastOpponent,
    [ValidateRange(0, 100000)]
    [double]$MinimumEvaluationScore = 0,

    [ValidateRange(1, 64)]
    [int]$MaximumProjectedTotalRank = 30,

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
    MinimumEvaluationScore = $MinimumEvaluationScore
    MaximumProjectedTotalRank = $MaximumProjectedTotalRank
    PollSeconds = $PollSeconds
    ChallengeTimeoutSeconds = $ChallengeTimeoutSeconds
    OpponentWaitTimeoutSeconds = $OpponentWaitTimeoutSeconds
}
if ($PSBoundParameters.ContainsKey('TargetRank')) {
    $arguments.TargetRank = $TargetRank
}
if ($PSBoundParameters.ContainsKey('MinTargetRank')) {
    $arguments.MinTargetRank = $MinTargetRank
}
if ($PSBoundParameters.ContainsKey('TargetTeamId')) {
    $arguments.TargetTeamId = $TargetTeamId
}
if ($PreferNewOpponent) {
    $arguments.PreferNewOpponent = $true
}
if ($PreferLeastRecent) {
    $arguments.PreferLeastRecent = $true
}
if ($AvoidRecentOpponents) {
    $arguments.AvoidRecentOpponents = $true
}
if ($SkipLastOpponent) {
    $arguments.SkipLastOpponent = $true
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
