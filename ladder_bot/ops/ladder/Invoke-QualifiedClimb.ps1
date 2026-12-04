[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [int[]]$SubmissionIds,

    [ValidateRange(1, 10)]
    [int]$GoalRank = 5,

    [ValidateRange(0, 100000)]
    [double]$MinimumScore = 0,

    [ValidateRange(2, 60)]
    [int]$PollSeconds = 10
)

$ErrorActionPreference = 'Stop'
$ladderRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$runner = Join-Path $ladderRoot 'run_ladder_test.ps1'
foreach ($submissionId in $SubmissionIds) {
    do {
        $state = & $runner -CheckStatus -MinimumEvaluationScore $MinimumScore
        if ($state.ladder_rank -le $GoalRank -and $state.active_evaluation_score -ge $state.minimum_evaluation_score) {
            Write-Host "Reached rank $($state.ladder_rank) with active submission $($state.active_submission_id), score $($state.active_evaluation_score)."
            return
        }
        if ($state.challenge_quota_remaining -le 0) {
            Write-Host "Daily active challenge quota exhausted at rank $($state.ladder_rank)."
            return
        }
        if (@($state.active_series).Count) {
            Start-Sleep -Seconds $PollSeconds
            continue
        }
        if ($state.ladder_rank -le $GoalRank) {
            throw "At rank $($state.ladder_rank) with active score $($state.active_evaluation_score). No higher opponent within the requested rank interval."
        }
        $targetRank = if ($state.ladder_rank -le 10) { $GoalRank } else { 10 }
        try {
            $report = & $runner -SubmissionId $submissionId -MinTargetRank $GoalRank -TargetRank $targetRank `
                -MinimumEvaluationScore $MinimumScore -PreferNewOpponent -PollSeconds $PollSeconds -PassThru
            if ($report.outcome -eq 'loss') { break }
            if ($report.outcome -notin @('win', 'draw')) { throw "Unsettled outcome for series $($report.series_id)." }
        } catch [System.OperationCanceledException] {
            if ($_.Exception.Message -notlike 'Series * ended (void).*') { throw }
            Write-Host $_.Exception.Message
            Write-Host "Waiting for tournament availability to retry submission $submissionId."
            Start-Sleep -Seconds $PollSeconds
        }
    } while ($true)
}
$state = & $runner -CheckStatus
$state | Select-Object ladder_rank, active_submission_id, active_version, active_evaluation_score
