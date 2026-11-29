# .SYNOPSIS
# Downloads, analyzes and optionally opens one ladder replay.
# .DESCRIPTION
# Uses .local/api.txt for authentication and saves the replay under ladder_bot/results/online_replays.
# .EXAMPLE
# pwsh -File .\ladder_bot\ops\replay\Get-LadderReplay.ps1 -MatchId 59134 -TeamId 80 -Open
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateRange(1, 2147483647)]
    [int]$MatchId,

    [Parameter(Mandatory = $true)]
    [ValidateRange(1, 2147483647)]
    [int]$TeamId,

    [string]$ApiLogPath,
    [switch]$Details,
    [switch]$Open
)

$ErrorActionPreference = 'Stop'
$ladderRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$projectRoot = Split-Path -Parent $ladderRoot
if ([string]::IsNullOrWhiteSpace($ApiLogPath)) {
    $ApiLogPath = Join-Path (Join-Path $projectRoot '.local') 'api.txt'
}

$replayDirectory = Join-Path (Join-Path $ladderRoot 'results') 'online_replays'
$replayPath = Join-Path $replayDirectory "$MatchId.json.gz"
$fetchScript = Join-Path $ladderRoot 'fetch_replay.py'
$analyzeScript = Join-Path $ladderRoot 'analyze_ladder_replay.py'

New-Item -ItemType Directory -Force -Path $replayDirectory | Out-Null
if (-not (Test-Path -LiteralPath $replayPath)) {
    Push-Location $projectRoot
    try {
        & uv run --locked python $fetchScript `
            --match-id $MatchId `
            --api-log $ApiLogPath `
            --output $replayPath
        if ($LASTEXITCODE -ne 0) {
            throw "Replay download failed with exit code $LASTEXITCODE."
        }
    } finally {
        Pop-Location
    }
}

$analysisArguments = @('--team-id', "$TeamId")
if ($Details) {
    $analysisArguments += '--details'
}
$analysisArguments += $replayPath
Push-Location $projectRoot
try {
    & uv run --locked python $analyzeScript @analysisArguments
    if ($LASTEXITCODE -ne 0) {
        throw "Replay analysis failed with exit code $LASTEXITCODE."
    }
} finally {
    Pop-Location
}

$replayUrl = "https://tank.dian.org.cn/replay/$MatchId"
Write-Host "Web replay: $replayUrl"
if ($Open) {
    Start-Process $replayUrl
}
