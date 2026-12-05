[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [int]$SubmissionId,
    [ValidateRange(1,35)]
    [int]$MaxSeries = 1,
    [ValidateRange(1,64)]
    [int]$MinTargetRank = 9,
    [ValidateRange(1,64)]
    [int]$MaxTargetRank = 15,
    [ValidateRange(1,64)]
    [int]$MaximumProjectedTotalRank = 30,
    [switch]$AllowNonpositiveEstimate,
    [switch]$EvaluateFirst,
    [ValidateRange(0,180)]
    [int]$WaitForAvailabilityMinutes = 0,
    [ValidateRange(1,2147483647)]
    [int]$ExpectedActiveSubmissionId
)

$ErrorActionPreference = 'Stop'
$ladderRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$projectRoot = Split-Path -Parent $ladderRoot
$runner = Join-Path $ladderRoot 'run_ladder_test.ps1'
$python = Join-Path $projectRoot '.venv\Scripts\python.exe'
$picker = Join-Path $PSScriptRoot 'rank_opponents.py'
if ($MinTargetRank -gt $MaxTargetRank) { throw 'Invalid rank interval.' }

for ($seriesNumber = 1; $seriesNumber -le $MaxSeries; $seriesNumber++) {
    $deadline = (Get-Date).AddMinutes($WaitForAvailabilityMinutes)
    while ($true) {
        $status = & $runner -CheckStatus
        if ($status.challenge_quota_remaining -le 0 -or $status.goal_met) { return }
        if ($ExpectedActiveSubmissionId -and (
            $status.active_submission_id -notin @($ExpectedActiveSubmissionId, $SubmissionId) -or
            ($status.pending_submission_id -and $status.pending_submission_id -ne $SubmissionId))) {
            Write-Host 'The designated strategy has changed since this challenge was scheduled.'
            return
        }
        if ($EvaluateFirst) {
            & $runner -SubmissionId $SubmissionId -EvaluateOnly
            $resultPath = Join-Path $ladderRoot "results\evaluation_${SubmissionId}.json"
            $evaluation = Get-Content -Raw -LiteralPath $resultPath | ConvertFrom-Json
            if ($evaluation.submission_id -ne $SubmissionId -or !$evaluation.eligible_for_ladder) { return }
            $EvaluateFirst = $false
            continue
        }
        if (!$status.active_series.Count) {
            $json = & $python -X utf8 $picker --min-rank $MinTargetRank --max-rank $MaxTargetRank --json --project-submission $SubmissionId
            if ($LASTEXITCODE -ne 0) { throw 'Opponent lookup failed.' }
            $candidates = @(@($json | ConvertFrom-Json) | Where-Object {
                !$_.busy -and $_.rank -lt $status.ladder_rank -and
                $_.loss_total_rank -ge 1 -and $_.loss_total_rank -le $MaximumProjectedTotalRank -and
                ($AllowNonpositiveEstimate -or $_.estimated_delta -gt 0)
            })
            $opponent = $null
            if ($candidates.Count) {
                # Fractional Elo differences are small relative to the uncertainty of a few series.
                $bestDelta = ($candidates | Measure-Object estimated_delta -Maximum).Maximum
                $opponent = $candidates | Where-Object { $_.estimated_delta -ge $bestDelta - 1.0 } |
                    Sort-Object today, @{ Expression = 'estimated_delta'; Descending = $true } |
                    Select-Object -First 1
            }
            if ($opponent) { break }
            Write-Host "No eligible opponent available in ranks $MinTargetRank to $MaxTargetRank."
        } else {
            Write-Host "Series $($status.active_series.id) is running."
        }
        $seconds = [Math]::Ceiling(($deadline - (Get-Date)).TotalSeconds)
        if ($seconds -le 0) { return }
        Start-Sleep -Seconds ([Math]::Min(45, $seconds))
    }
    Write-Host ("Opponent #{0}, team {1}, estimated Elo {2:+0.00;-0.00;0.00}, quota remaining {3}." -f
        $opponent.rank, $opponent.team_id, $opponent.estimated_delta, $status.challenge_quota_remaining)
    $report = & $runner -SubmissionId $SubmissionId -PassThru -MaximumProjectedTotalRank $MaximumProjectedTotalRank `
        -MinTargetRank $MinTargetRank -TargetRank $MaxTargetRank -TargetTeamId $opponent.team_id -PollSeconds 12
    [pscustomobject]$report | Select-Object series_id, outcome, elo_delta, rank_after, verified_active_submission_id
    if ($report.outcome -eq 'loss') { break }
    if ($report.outcome -notin @('win', 'draw')) { throw "Unsettled outcome for series $($report.series_id)." }
}
