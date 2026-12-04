[CmdletBinding()]
param(
    [string]$ApiLogPath,
    [string]$OutputPath
)

$ErrorActionPreference = 'Stop'
$ladderRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$projectRoot = Split-Path -Parent $ladderRoot
$runnerScript = Join-Path $ladderRoot 'run_ladder_test.ps1'

$arguments = @{ CheckStatus = $true }
if (-not [string]::IsNullOrWhiteSpace($ApiLogPath)) {
    $arguments.ApiLogPath = $ApiLogPath
}
$status = & $runnerScript @arguments
if (-not $status) {
    throw 'The ladder status query returned no data.'
}

$status | Select-Object `
    checked_at,
    active_submission_id,
    active_version,
    active_evaluation_status,
    active_evaluation_score,
    minimum_evaluation_score,
    pending_submission_id,
    pending_version,
    pending_evaluation_status,
    pending_evaluation_score,
    ladder_rank,
    ladder_elo,
    fifth_ladder_elo,
    total_rank,
    total_score,
    fifth_total_score,
    challenge_cooldown_seconds,
    challenge_quota_remaining,
    evaluation_quota_remaining,
    goal_met | Format-List

if (@($status.active_series).Count -gt 0) {
    Write-Host 'Active ladder series'
    $status.active_series |
        Select-Object id, status, challenger, defender, challenger_wins, defender_wins,
            challenger_damage, defender_damage, finished_games, max_games |
        Format-Table -AutoSize
} else {
    Write-Host 'Active ladder series: none'
}

if (-not [string]::IsNullOrWhiteSpace($OutputPath)) {
    if (-not [IO.Path]::IsPathRooted($OutputPath)) {
        $OutputPath = Join-Path $projectRoot $OutputPath
    }
    $output = [IO.Path]::GetFullPath($OutputPath)
    $outputDirectory = Split-Path -Parent $output
    New-Item -ItemType Directory -Force -Path $outputDirectory | Out-Null
    $status | ConvertTo-Json -Depth 20 | Set-Content -LiteralPath $output -Encoding utf8
    Write-Host "Status saved to $output"
}
