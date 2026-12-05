[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateRange(1,2147483647)]
    [int]$SubmissionId,
    [int[]]$PreferredTeamIds = @(128, 38),
    [int[]]$SkipTeamIds = @(),
    [ValidateRange(1,25)]
    [int]$MaxSeries = 10,
    [ValidateRange(5,60)]
    [int]$PollSeconds = 8
)

$ErrorActionPreference = 'Stop'
$ladderRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$runner = Join-Path $ladderRoot 'run_ladder_test.ps1'
$python = Join-Path (Split-Path -Parent $ladderRoot) '.venv/Scripts/python.exe'
$picker = Join-Path $PSScriptRoot 'rank_opponents.py'
$skip = [System.Collections.Generic.HashSet[int]]::new()
foreach ($teamId in $SkipTeamIds) { [void]$skip.Add($teamId) }
$played = 0
$retriedRefundedSeries = $false
$lastWaitingMessage = ''

while ($played -lt $MaxSeries) {
    $status = & $runner -CheckStatus
    $selected = if ($status.pending_submission_id) { $status.pending_submission_id } else { $status.active_submission_id }
    if ($selected -ne $SubmissionId) {
        Write-Host "Selected submission changed to $selected. Ending the run for submission $SubmissionId."
        return
    }
    if ($status.challenge_quota_remaining -le 0 -or $status.goal_met) { return }

    $waiting = $null
    if ($status.active_series.Count) {
        $waiting = "Waiting for series $($status.active_series.id) to settle."
    } elseif ($status.challenge_cooldown_seconds -gt 0) {
        $waiting = 'Waiting for the global challenge cooldown.'
    } else {
        $lookup = @('--min-rank', '1', '--max-rank', '64', '--json',
            '--project-submission', "$SubmissionId", '--include-last-opponent')
        $json = & $python -X utf8 $picker @lookup
        if ($LASTEXITCODE -ne 0) { throw 'Opponent lookup failed.' }
        $candidates = @($json | ConvertFrom-Json | Where-Object {
            $_.rank -lt $status.ladder_rank -and $_.loss_total_rank -ge 1 -and
            $_.loss_total_rank -le 30 -and !$skip.Contains([int]$_.team_id)
        })
        $preferred = @($candidates | Where-Object { $_.team_id -in $PreferredTeamIds })
        $opponent = $preferred | Where-Object { !$_.busy -and $_.cooldown_seconds -le 0 } |
            Sort-Object today, @{ Expression = 'estimated_win_rate'; Descending = $true } |
            Select-Object -First 1
        if (!$opponent -and $preferred.Count) {
            $waiting = 'Waiting for one of the preferred teams to become available.'
        } elseif (!$opponent -and $skip.Count) {
            $opponent = $candidates | Where-Object { !$_.busy -and $_.cooldown_seconds -le 0 -and
                $_.estimated_delta -gt 0 -and $_.estimated_win_rate -ge 0.5 } |
                Sort-Object @{ Expression = 'estimated_win_rate'; Descending = $true } |
                Select-Object -First 1
        }
        if (!$opponent -and !$waiting) {
            Write-Host 'No eligible opponent with remaining quota and an overall rank within 30 after a loss.'
            return
        }
    }

    if ($waiting) {
        if ($waiting -ne $lastWaitingMessage) { Write-Host $waiting }
        $lastWaitingMessage = $waiting
        Start-Sleep -Seconds $PollSeconds
        continue
    }
    $lastWaitingMessage = ''
    Write-Host ("Challenging {0} (rank {1}) with submission {2}. Projected overall rank after a loss: {3}." -f
        $opponent.name, $opponent.rank, $SubmissionId, $opponent.loss_total_rank)
    $challenge = @{
        SubmissionId = $SubmissionId
        PassThru = $true
        RequireSelectedSubmission = $true
        TargetTeamId = $opponent.team_id
        MaximumProjectedTotalRank = 30
        PollSeconds = $PollSeconds
        OpponentWaitTimeoutSeconds = 30
    }
    try {
        $report = & $runner @challenge
    } catch [System.OperationCanceledException] {
        Write-Host $_.Exception.Message
        if ($retriedRefundedSeries -or $_.Exception.Message -notmatch '已返还发起队伍的挑战次数') {
            Write-Host 'Stopping automatic challenges. Review the voided series before restarting.'
            return
        }
        $retriedRefundedSeries = $true
        continue
    } catch {
        if ($_.Exception.Message -match 'active rank challenge|No ready .+became available|Holding this challenge|Opponent is no longer ranked above us') {
            Write-Host $_.Exception.Message
            Start-Sleep -Seconds $PollSeconds
            continue
        }
        throw
    }
    $played++
    $retriedRefundedSeries = $false
    if ($report.outcome -eq 'loss') {
        $margin = $report.score.defender_wins - $report.score.challenger_wins
        if ($margin -ge 4) {
            [void]$skip.Add([int]$opponent.team_id)
            Write-Host "Series $($report.series_id) lost by $margin games. Skipping $($opponent.name) for the remainder of this run."
        } else {
            Write-Host "Series $($report.series_id) lost. Pausing to review the replay."
            return
        }
    }
}
