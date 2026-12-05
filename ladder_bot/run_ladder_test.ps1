[CmdletBinding()]
param(
    [ValidatePattern('^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$')]
    [string]$Version,

    [string]$PackagePath,

    [ValidateRange(1, 2147483647)]
    [int]$SubmissionId,

    [ValidateRange(1, 2147483647)]
    [int]$ResumeSeriesId,

    [Alias('CheckStatus')]
    [switch]$CheckStandings,

    [switch]$EvaluateOnly,
    [switch]$ArchiveOnly,
    [switch]$PassThru,
    [switch]$RequireSelectedSubmission,

    [string]$Entrypoint,
    [string]$Note,
    [string]$ApiLogPath,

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

    [ValidateRange(1, 60)]
    [int]$PollSeconds = 10,

    [ValidateRange(30, 3600)]
    [int]$StrategyTimeoutSeconds = 900,

    [ValidateRange(30, 7200)]
    [int]$ChallengeTimeoutSeconds = 1800,

    [ValidateRange(30, 7200)]
    [int]$OpponentWaitTimeoutSeconds = 1800
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$serverUrl = 'https://tank.dian.org.cn'
$projectRoot = Split-Path -Parent $PSScriptRoot
$MinimumEvaluationScore = [Math]::Max(10200.0, $MinimumEvaluationScore)

if ($Route10To5 -and $StartRank -le $FinalRank) {
    throw "StartRank must be higher than FinalRank for a descending route."
}
if ($Route10To5 -and $TargetRank -gt 0) {
    throw 'Do not combine -Route10To5 with -TargetRank.'
}
if ($MinTargetRank -gt 0 -and ($TargetRank -le 0 -or $MinTargetRank -gt $TargetRank)) {
    throw 'Pass a -TargetRank at least as large as -MinTargetRank for an entry challenge.'
}
if ([string]::IsNullOrWhiteSpace($ApiLogPath)) {
    $ApiLogPath = Join-Path (Join-Path $projectRoot '.local') 'api.txt'
}
if (($EvaluateOnly -and $ArchiveOnly) -or (($EvaluateOnly -or $ArchiveOnly) -and
        ($CheckStandings -or $ResumeSeriesId -gt 0 -or $Route10To5 -or $TargetRank -gt 0))) {
    throw 'Use one submission mode with -PackagePath or -SubmissionId.'
}
if (!$CheckStandings -and $SubmissionId -le 0 -and $ResumeSeriesId -le 0 -and [string]::IsNullOrWhiteSpace($PackagePath)) {
    throw 'Pass -PackagePath to upload a new version or -SubmissionId to reuse an archived version.'
}

$apiLog = (Resolve-Path -LiteralPath $ApiLogPath).Path
$package = $null
if (-not [string]::IsNullOrWhiteSpace($PackagePath)) {
    $package = (Resolve-Path -LiteralPath $PackagePath).Path
}

$apiLogText = Get-Content -LiteralPath $apiLog -Raw
$tokenMatches = [regex]::Matches($apiLogText, '(?i)Authorization:\s*Bearer\s+([A-Za-z0-9._~-]+)')
if ($tokenMatches.Count -eq 0) {
    throw "No Bearer token found in $apiLog. Capture an authenticated API request into that file."
}
$token = $tokenMatches[$tokenMatches.Count - 1].Groups[1].Value
$headers = @{
    Authorization = "Bearer $token"
    Accept = 'application/json'
}

function Invoke-Api {
    param(
        [Parameter(Mandatory = $true)]
        [string]$Path,
        [ValidateSet('GET', 'POST')]
        [string]$Method = 'GET',
        [object]$Body,
        [switch]$ReturnConflict
    )

    $request = @{
        Uri = $serverUrl.TrimEnd('/') + $Path
        Method = $Method
        Headers = $headers
        TimeoutSec = 30
    }
    if ($PSBoundParameters.ContainsKey('Body')) {
        $request.Body = $Body | ConvertTo-Json -Depth 20 -Compress
        $request.ContentType = 'application/json'
    }

    for ($attempt = 1; ; ++$attempt) {
        try {
            return Invoke-RestMethod @request
        } catch {
            $statusCode = 0
            if ($_.Exception.Response -and $_.Exception.Response.StatusCode) {
                $statusCode = [int]$_.Exception.Response.StatusCode
            }
            if ($Method -eq 'GET' -and $attempt -lt 4 -and $statusCode -in @(0, 502, 503, 504)) {
                Start-Sleep -Seconds (2 * $attempt)
                continue
            }
            $detail = $_.ErrorDetails.Message
            if ([string]::IsNullOrWhiteSpace($detail)) { $detail = $_.Exception.Message }
            if ($ReturnConflict -and $statusCode -eq 409) {
                return [pscustomobject]@{ http_status = 409; error = $detail }
            }
            if ($statusCode -gt 0) {
                throw "API $Method $Path failed with HTTP $statusCode. $detail"
            }
            throw
        }
    }
}

function Get-Number {
    param(
        [object]$Value,
        [double]$Default = 0
    )
    if ($null -eq $Value -or [string]::IsNullOrWhiteSpace([string]$Value)) {
        return $Default
    }
    try {
        return [double]$Value
    } catch {
        return $Default
    }
}

function Get-OwnRank {
    param([object]$State, [int]$TeamId)
    $row = @($State.rankings | Where-Object { [int]$_.team_id -eq $TeamId }) | Select-Object -First 1
    if (-not $row) {
        throw "Team $TeamId is missing from the rank table."
    }
    return [int]$row.rank
}

function Get-ActiveOwnSeries {
    param([object]$State, [int]$TeamId)
    return @($State.series | Where-Object {
        $_.status -notin @('finished', 'completed', 'cancelled', 'canceled', 'void') -and
        ([int]$_.challenger -eq $TeamId -or [int]$_.defender -eq $TeamId)
    })
}

function Get-Standings {
    param([int]$TeamId, [object]$State, [object]$Archive)

    $team = $State.rankings | Where-Object { [int]$_.team_id -eq $TeamId } | Select-Object -First 1
    $fifthTeam = $State.rankings | Where-Object { [int]$_.rank -eq 5 } | Select-Object -First 1
    $active = $Archive.submissions | Where-Object { $_.id -eq $Archive.rank_strategy.id } | Select-Object -First 1
    $pending = $Archive.submissions | Where-Object { $_.id -eq $Archive.pending_final_id } | Select-Object -First 1
    $board = Invoke-Api -Path '/api/public/competition/qualification'
    $rows = @($board.rows | Where-Object { $_.name -ceq $team.name })
    $row = if ($rows.Count -eq 1) { $rows[0] }
    $fifth = $board.rows | Where-Object { $_.rank -eq 5 } | Select-Object -First 1
    $activeSeries = @(Get-ActiveOwnSeries -State $State -TeamId $TeamId | ForEach-Object {
        [pscustomobject]@{
            id = $_.id
            status = $_.status
            challenger = $_.challenger
            defender = $_.defender
            challenger_wins = $_.challenger_wins
            defender_wins = $_.defender_wins
            challenger_damage = $_.challenger_damage
            defender_damage = $_.defender_damage
            finished_games = @($_.games | Where-Object { $_.status -eq 'finished' }).Count
            max_games = $_.max_games
        }
    })
    $confirmed = $row -and $row.state -eq 'ranked' -and $row.rank -gt 0 -and
        $row.ladder_rank -eq $team.rank -and $active.evaluation.status -eq 'completed' -and
        $row.human_raw -eq $active.evaluation.score
    [pscustomobject]@{
        checked_at = [DateTimeOffset]::Now.ToString('o')
        team_id = $TeamId
        active_submission_id = $active.id
        active_version = $active.version
        active_evaluation_status = $active.evaluation.status
        active_evaluation_score = $active.evaluation.score
        minimum_evaluation_score = $MinimumEvaluationScore
        pending_submission_id = $Archive.pending_final_id
        pending_version = $pending.version
        pending_evaluation_status = $pending.evaluation.status
        pending_evaluation_score = $pending.evaluation.score
        version = $active.version
        evaluation_score = $active.evaluation.score
        ladder_rank = $team.rank
        ladder_elo = $team.rating
        fifth_ladder_elo = $fifthTeam.rating
        effective_ladder_rank = $row.effective_ladder_rank
        total_rank = $row.rank
        total_score = $row.total
        fifth_total_score = $fifth.total
        historical_high = $board.historical_high
        challenge_cooldown_seconds = Get-Number $State.cooldown_remaining
        challenge_quota_remaining = if ($State.challenge_quota) { $State.challenge_quota.limit - $State.challenge_quota.used }
        evaluation_quota_remaining = $Archive.evaluation_quota.remaining
        active_series = $activeSeries
        goal_met = [bool]($confirmed -and $team.rank -le 5 -and $row.rank -le 5 -and $active.evaluation.score -ge $MinimumEvaluationScore)
    }
}

function Get-OpponentCooldownSeconds {
    param([object]$State, [int]$TeamId)
    if ($null -eq $State.opponent_cooldowns) {
        return 0.0
    }

    $property = $State.opponent_cooldowns.PSObject.Properties |
        Where-Object { $_.Name -eq [string]$TeamId } |
        Select-Object -First 1
    if ($property) {
        return (Get-Number $property.Value)
    }

    if ($State.opponent_cooldowns -is [System.Collections.IDictionary] -and
        $State.opponent_cooldowns.Contains($TeamId)) {
        return (Get-Number $State.opponent_cooldowns[$TeamId])
    }

    foreach ($entry in @($State.opponent_cooldowns)) {
        if ($null -ne $entry.team_id -and [int]$entry.team_id -eq $TeamId) {
            return (Get-Number $entry.remaining_seconds (Get-Number $entry.remaining))
        }
    }
    return 0.0
}

function Wait-RateLimit {
    param(
        [object]$State,
        [int]$OpponentId,
        [object]$LocalNextChallenge,
        [hashtable]$LocalOpponentNextChallenge,
        [int]$PollSeconds
    )

    while ($true) {
        $waitSeconds = Get-Number $State.cooldown_remaining
        if ($LocalNextChallenge -and $LocalNextChallenge -gt (Get-Date)) {
            $waitSeconds = [math]::Max($waitSeconds, ($LocalNextChallenge - (Get-Date)).TotalSeconds)
        }
        if ($OpponentId -gt 0) {
            $remoteOpponentWait = Get-OpponentCooldownSeconds -State $State -TeamId $OpponentId
            $waitSeconds = [math]::Max($waitSeconds, $remoteOpponentWait)
            if ($LocalOpponentNextChallenge.ContainsKey($OpponentId) -and
                $LocalOpponentNextChallenge[$OpponentId] -gt (Get-Date)) {
                $localOpponentWait = ($LocalOpponentNextChallenge[$OpponentId] - (Get-Date)).TotalSeconds
                $waitSeconds = [math]::Max($waitSeconds, $localOpponentWait)
            }
        }

        if ($waitSeconds -le 0.1) {
            return $State
        }

        $sleepSeconds = [math]::Max(1, [math]::Min($PollSeconds, [math]::Ceiling($waitSeconds)))
        Write-Host ("Challenge cooldown: waiting {0}s." -f $sleepSeconds)
        Start-Sleep -Seconds $sleepSeconds
        $State = Invoke-Api -Path '/api/rank-challenge'
    }
}

function Get-SeriesOutcome {
    param([object]$Series, [int]$TeamId)

    $challengerWins = [int](Get-Number $Series.challenger_wins)
    $defenderWins = [int](Get-Number $Series.defender_wins)
    $challengerDamage = Get-Number $Series.challenger_damage
    $defenderDamage = Get-Number $Series.defender_damage
    $isChallenger = [int]$Series.challenger -eq $TeamId

    if ($challengerWins -gt $defenderWins) {
        $winner = 'challenger'
        $decidingRule = 'wins'
    } elseif ($challengerWins -lt $defenderWins) {
        $winner = 'defender'
        $decidingRule = 'wins'
    } elseif ($challengerDamage -gt $defenderDamage) {
        $winner = 'challenger'
        $decidingRule = 'damage'
    } elseif ($challengerDamage -lt $defenderDamage) {
        $winner = 'defender'
        $decidingRule = 'damage'
    } else {
        $winner = 'draw'
        $decidingRule = 'draw'
    }

    $outcome = if ($winner -eq 'draw') {
        'draw'
    } elseif (($winner -eq 'challenger') -eq $isChallenger) {
        'win'
    } else {
        'loss'
    }

    return [pscustomobject]@{
        outcome = $outcome
        deciding_rule = $decidingRule
        winner = $winner
        challenger_wins = $challengerWins
        defender_wins = $defenderWins
        challenger_damage = $challengerDamage
        defender_damage = $defenderDamage
        max_games = [int](Get-Number $Series.max_games 11)
    }
}

function Save-Json {
    param([object]$Value, [string]$Path)
    $Value | ConvertTo-Json -Depth 40 | Set-Content -LiteralPath $Path -Encoding utf8
}

function Wait-SubmissionEvaluation {
    param(
        [Parameter(Mandatory = $true)] [int]$SubmissionId,
        [Parameter(Mandatory = $true)] [int]$TimeoutSeconds,
        [Parameter(Mandatory = $true)] [int]$PollSeconds
    )

    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    while ((Get-Date) -lt $deadline) {
        $state = Invoke-Api -Path '/api/team/submissions'
        $submission = @($state.submissions |
            Where-Object { [int]$_.id -eq $SubmissionId }) | Select-Object -First 1
        if (-not $submission) {
            throw "Submission $SubmissionId disappeared while waiting for evaluation."
        }
        $evaluation = $submission.evaluation
        if (-not $evaluation) {
            throw "No human evaluation exists for submission $SubmissionId."
        }
        if ($evaluation.status -eq 'completed') {
            Write-Host ("Human evaluation completed for submission {0}: score {1}." -f $SubmissionId, $evaluation.score)
            return $submission
        }
        if ($evaluation.status -in @('failed', 'cancelled', 'canceled')) {
            throw "Human evaluation failed for submission $SubmissionId. $($evaluation.error)"
        }
        Write-Host "Waiting for human evaluation: $($evaluation.status)."
        Start-Sleep -Seconds $PollSeconds
    }
    throw "Timed out waiting for human evaluation for submission $SubmissionId."
}

function Save-SeriesReplays {
    param([object]$Series, [string]$ReplayDirectory)

    $files = @()
    foreach ($game in @($Series.games)) {
        if (-not $game.match_id -or $game.status -ne 'finished') {
            continue
        }
        $matchId = [int]$game.match_id
        $replayPath = Join-Path $ReplayDirectory "$matchId.json.gz"
        if (-not (Test-Path -LiteralPath $replayPath)) {
            try {
                & uv run --quiet python (Join-Path $PSScriptRoot 'fetch_replay.py') `
                    --match-id $matchId `
                    --api-log $apiLog `
                    --output $replayPath | ForEach-Object { Write-Host $_ }
                if ($LASTEXITCODE -ne 0) {
                    throw "Replay downloader exited with code $LASTEXITCODE."
                }
            } catch {
                Write-Warning "Could not download replay $matchId. $($_.Exception.Message)"
                continue
            }
        }
        $files += $replayPath
    }
    return ,$files
}

function Invoke-LadderSeries {
    param(
        [Parameter(Mandatory = $true)] [int]$TeamId,
        [Parameter(Mandatory = $true)] [int]$SubmissionId,
        [Parameter(Mandatory = $true)] [string]$Version,
        [Parameter(Mandatory = $true)] [int]$DesiredRank,
        [Parameter(Mandatory = $true)] [string]$Mode,
        [Parameter(Mandatory = $true)] [string]$ResultsDirectory,
        [Parameter(Mandatory = $true)] [string]$ReplayDirectory,
        [Parameter(Mandatory = $true)] [hashtable]$Context
    )

    $attemptedTeamIds = [System.Collections.Generic.HashSet[int]]::new()
    $seriesId = $null
    $defender = $null
    $rankBefore = $null
    $opponentDeadline = (Get-Date).AddSeconds($OpponentWaitTimeoutSeconds)
    $state = Invoke-Api -Path '/api/rank-challenge'

    while (-not $seriesId) {
        $state = Wait-RateLimit `
            -State $state `
            -OpponentId 0 `
            -LocalNextChallenge $Context.next_challenge_not_before `
            -LocalOpponentNextChallenge $Context.opponent_next_challenge `
            -PollSeconds $PollSeconds

        $active = Get-ActiveOwnSeries -State $state -TeamId $TeamId
        $canActivate = !$state.elo -and $state.can_activate_while_defending -and [int]$state.pending_strategy.id -eq $SubmissionId -and
            !@($active | Where-Object { [int]$_.challenger -eq $TeamId }).Count
        if ($active.Count -gt 0 -and !$canActivate) {
            if (!@($active | Where-Object { [int]$_.challenger -eq $TeamId }).Count -and (Get-Date) -lt $opponentDeadline) {
                Write-Host "Our team is defending series $($active[0].id). Waiting for settlement."
                Start-Sleep -Seconds $PollSeconds
                $state = Invoke-Api -Path '/api/rank-challenge'
                continue
            }
            $activeIds = ($active | ForEach-Object { $_.id }) -join ', '
            throw "An active rank challenge already exists: $activeIds."
        }

        $rankBefore = Get-OwnRank -State $state -TeamId $TeamId
        $quota = $state.challenge_quota
        if ($null -ne $quota.limit -and [int]$quota.used -ge [int]$quota.limit) {
            throw "Daily ladder quota exhausted ($($quota.used)/$($quota.limit))."
        }
        $exhaustedPairs = @()
        if ($null -ne $quota.pair_limit -and $null -ne $quota.pairs) {
            $exhaustedPairs = @($quota.pairs.PSObject.Properties |
                Where-Object { [int]$_.Value -ge [int]$quota.pair_limit } |
                ForEach-Object { [int]$_.Name })
        }
        $firstEligibleRank = if ($MinTargetRank -gt 0) { $MinTargetRank } else { $DesiredRank }
        if ($DesiredRank -gt 0 -and $rankBefore -le $firstEligibleRank) {
            throw "Team $TeamId is rank $rankBefore, with no higher opponent in ranks $firstEligibleRank to $DesiredRank."
        }

        $readyIds = @($state.ready_teams | ForEach-Object { [int]$_ })
        $lockedIds = @($state.locked_teams | ForEach-Object { [int]$_ })
        $previousOpponent = 0
        $recentCounts = @{}
        $lastGame = @{}
        if ($PreferLeastRecent) {
            foreach ($past in $state.series) {
                if ($past.status -notin @('finished','completed') -or $TeamId -notin @($past.challenger,$past.defender)) { continue }
                $other = if ([int]$past.challenger -eq $TeamId) { [int]$past.defender } else { [int]$past.challenger }
                $lastGame[$other] = [Math]::Max([double]$lastGame[$other], [double]$past.ended_at)
            }
        }
        if ($firstEligibleRank -lt $DesiredRank -or $AvoidRecentOpponents -or $SkipLastOpponent) {
            $recent = @($state.series | Where-Object {
                ($_.status -in @('finished','completed')) -and
                ([int]$_.challenger -eq $TeamId -or ($AvoidRecentOpponents -and [int]$_.defender -eq $TeamId))
            } | Sort-Object id -Descending | Select-Object -First 12)
            if ($recent.Count -and !$AvoidRecentOpponents -and !$PreferLeastRecent -and
                ($TargetTeamId -le 0 -or $SkipLastOpponent)) { $previousOpponent = [int]$recent[0].defender }
            if ($PreferNewOpponent -or $AvoidRecentOpponents) {
                foreach ($past in $recent) {
                    $opponentId = if ([int]$past.challenger -eq $TeamId) { [int]$past.defender } else { [int]$past.challenger }
                    $recentCounts[$opponentId] = 1 + [int]$recentCounts[$opponentId]
                }
            }
        }
        $eligible = @($state.rankings |
            Where-Object {
                [int]$_.team_id -ne $TeamId -and [int]$_.rank -lt $rankBefore -and
                ($TargetTeamId -le 0 -or [int]$_.team_id -eq $TargetTeamId) -and
                ($DesiredRank -le 0 -or ([int]$_.rank -ge $firstEligibleRank -and [int]$_.rank -le $DesiredRank)) -and
                [int]$_.team_id -ne $previousOpponent -and
                (!$AvoidRecentOpponents -or !$recentCounts.ContainsKey([int]$_.team_id)) -and
                $readyIds -contains [int]$_.team_id -and
                $exhaustedPairs -notcontains [int]$_.team_id
            })
        if ($PreferLeastRecent -and $eligible.Count -gt 0) {
            $oldest = ($eligible | ForEach-Object { [double]$lastGame[[int]$_.team_id] } |
                Measure-Object -Minimum).Minimum
            $eligible = @($eligible | Where-Object { [double]$lastGame[[int]$_.team_id] -eq $oldest })
        }
        $candidate = $eligible |
            Where-Object {
                $lockedIds -notcontains [int]$_.team_id -and
                ($firstEligibleRank -eq $DesiredRank -or (Get-OpponentCooldownSeconds -State $state -TeamId ([int]$_.team_id)) -le 0.1) -and
                -not $attemptedTeamIds.Contains([int]$_.team_id)
            } |
            Sort-Object @{ Expression = { [double]$lastGame[[int]$_.team_id] } },
                        @{ Expression = { [int]$recentCounts[[int]$_.team_id] } },
                        @{ Expression = { [int]$_.rank }; Descending = $true } |
            Select-Object -First 1

        if (-not $candidate) {
            if ((Get-Date) -ge $opponentDeadline) {
                $targetDescription = if ($DesiredRank -gt 0) { "rank $DesiredRank" } else { 'a higher-ranked team' }
                throw "No ready $targetDescription became available within $OpponentWaitTimeoutSeconds seconds."
            }
            $waitingFor = if ($firstEligibleRank -lt $DesiredRank) { "opponent in ranks $firstEligibleRank to $DesiredRank" }
                          elseif ($DesiredRank -gt 0) { "rank $DesiredRank" } else { 'a higher-ranked opponent' }
            if ($AvoidRecentOpponents) { $waitingFor = "$waitingFor outside the last 12 completed series" }
            elseif ($SkipLastOpponent) { $waitingFor = "$waitingFor other than the last team challenged" }
            Write-Host "No available $waitingFor. Retrying in $PollSeconds seconds."
            $attemptedTeamIds.Clear()
            Start-Sleep -Seconds $PollSeconds
            $state = Invoke-Api -Path '/api/rank-challenge'
            continue
        }

        $candidateId = [int]$candidate.team_id
        $remoteOpponentWait = Get-OpponentCooldownSeconds -State $state -TeamId $candidateId
        $localOpponentWait = 0.0
        if ($Context.opponent_next_challenge.ContainsKey($candidateId) -and
            $Context.opponent_next_challenge[$candidateId] -gt (Get-Date)) {
            $localOpponentWait = ($Context.opponent_next_challenge[$candidateId] - (Get-Date)).TotalSeconds
        }
        if ([math]::Max($remoteOpponentWait, $localOpponentWait) -gt 0.1) {
            $state = Wait-RateLimit `
                -State $state `
                -OpponentId $candidateId `
                -LocalNextChallenge $Context.next_challenge_not_before `
                -LocalOpponentNextChallenge $Context.opponent_next_challenge `
                -PollSeconds $PollSeconds
            continue
        }

        $null = $attemptedTeamIds.Add($candidateId)
        $activeVersion = if ($state.pending_strategy) { $state.pending_strategy } else { $state.strategy }
        if ([int]$activeVersion.id -ne $SubmissionId) {
            throw "Submission $SubmissionId is no longer the selected version for the next challenge."
        }
        if ($state.elo) {
            $picker = Join-Path $PSScriptRoot 'ops/ladder/rank_opponents.py'
            $python = Join-Path $projectRoot '.venv/Scripts/python.exe'
            $projectionJson = & $python -X utf8 $picker --check-team $candidateId --api-log $apiLog --candidate-score $submission.evaluation.score
            if ($LASTEXITCODE -ne 0) { throw 'Unable to project the overall rank before queuing the challenge.' }
            $projection = $projectionJson | ConvertFrom-Json
            if (!$projection.opponent_rank -or !$projection.own_rank -or $projection.opponent_rank -ge $projection.own_rank) {
                throw "Opponent is no longer ranked above us. Our rank: $($projection.own_rank), opponent: $($projection.opponent_rank)."
            }
            if (!$projection.loss_total_rank -or $projection.loss_total_rank -gt $MaximumProjectedTotalRank) {
                throw "Holding this challenge: a loss projects to overall rank $($projection.loss_total_rank)."
            }
            Write-Host "Projected overall rank after a loss: $($projection.loss_total_rank), score $($projection.loss_total_score)."
        }
        $challengeResponse = Invoke-Api `
            -Path '/api/rank-challenge' `
            -Method POST `
            -Body @{ defender = $candidateId } `
            -ReturnConflict
        if ($challengeResponse.http_status -eq 409) {
            Write-Host "Challenge for rank $($candidate.rank) team $candidateId was declined (409): $($challengeResponse.error)"
            if ($DesiredRank -gt 0) {
                Start-Sleep -Seconds $PollSeconds
            }
            $state = Invoke-Api -Path '/api/rank-challenge'
            continue
        }

        $seriesId = [int](Get-Number $challengeResponse.id)
        if (-not $seriesId) {
            $seriesId = [int](Get-Number $challengeResponse.series_id)
        }
        if (-not $seriesId) {
            throw 'Rank challenge request returned no series ID.'
        }
        $defender = [pscustomobject]@{
            team_id = $candidateId
            rank = [int]$candidate.rank
            name = [string]$candidate.name
        }
        Write-Host "Started $Mode series $seriesId against rank $($defender.rank) $($defender.name)."
    }

    $null = New-Item -ItemType Directory -Force -Path $ResultsDirectory
    $null = New-Item -ItemType Directory -Force -Path $ReplayDirectory
    $resultPath = Join-Path $ResultsDirectory "series_$seriesId.json"
    $report = [ordered]@{
        schema_version = 2
        ladder_format = 'BO11'
        max_games = 11
        version = $Version
        submission_id = $SubmissionId
        series_id = $seriesId
        mode = $Mode
        rank_before = $rankBefore
        rank_after = $null
        opponent = $defender
        status = 'running'
        series = $null
        score = $null
        outcome = $null
        deciding_rule = $null
        rank_move = $null
        replay_files = @()
        cooldown_policy = [ordered]@{
            after_unlock_seconds = 30
            same_opponent_seconds = 180
        }
    }
    Save-Json -Value $report -Path $resultPath

    return Wait-LadderSeries $report $resultPath $TeamId $ReplayDirectory $Context
}

function Wait-LadderSeries {
    param($Report, [string]$ResultPath, [int]$TeamId, [string]$ReplayDirectory, [hashtable]$Context)
    $seriesId = [int]$Report.series_id
    $rankBefore = $Report.rank_before
    $defender = $Report.opponent
    $challengeDeadline = (Get-Date).AddSeconds($ChallengeTimeoutSeconds)
    $finalState = $null
    $series = $null
    while ((Get-Date) -lt $challengeDeadline) {
        $finalState = Invoke-Api -Path '/api/rank-challenge'
        $series = @($finalState.series | Where-Object { [int]$_.id -eq $seriesId }) | Select-Object -First 1
        if (-not $series) {
            Start-Sleep -Seconds $PollSeconds
            continue
        }

        $report.status = [string]$series.status
        $report.series = $series
        Save-Json -Value $report -Path $resultPath
        if ($series.status -in @('void', 'cancelled', 'canceled')) {
            $report.replay_files = Save-SeriesReplays -Series $series -ReplayDirectory $ReplayDirectory
            Save-Json -Value $report -Path $resultPath
            throw [System.OperationCanceledException]::new(
                "Series $seriesId ended ($($series.status)). $($series.note) Receipt: $resultPath")
        }
        $score = Get-SeriesOutcome -Series $series -TeamId $TeamId
        Write-Host ("Series {0}: {1}-{2} draws {3}, damage {4}:{5}, {6}" -f `
            $seriesId, $score.challenger_wins, $score.defender_wins, $series.draws, `
            $score.challenger_damage, $score.defender_damage, $series.status)

        if ($series.status -in @('finished', 'completed')) {
            break
        }
        Start-Sleep -Seconds $PollSeconds
    }
    if (-not $series -or $series.status -notin @('finished', 'completed')) {
        throw "Timed out waiting for series $seriesId. Latest result is saved at $resultPath."
    }

    $score = Get-SeriesOutcome -Series $series -TeamId $TeamId
    $rankAfter = if ($report.mode -ne 'observed' -or $report.rank_when_running) {
        Get-OwnRank -State $finalState -TeamId $TeamId
    }
    $rankMove = @($finalState.rank_moves |
        Where-Object { [int]$_.series_id -eq $seriesId -and [int]$_.team_id -eq $TeamId }) | Select-Object -First 1
    if ($rankMove.current_rank) {
        if ($null -eq $rankBefore) {
            $rankBefore = $rankMove.previous_rank
            $report.rank_before = $rankBefore
        }
        $rankAfter = [int]$rankMove.current_rank
    } elseif ($report.rank_after) {
        $rankAfter = [int]$report.rank_after
        $rankMove = $report.rank_move
    }
    $report.rank_after = $rankAfter
    $report.series = $series
    $report.max_games = $score.max_games
    $report.score = [ordered]@{
        challenger_wins = $score.challenger_wins
        defender_wins = $score.defender_wins
        draws = [int](Get-Number $series.draws)
        challenger_damage = $score.challenger_damage
        defender_damage = $score.defender_damage
    }
    $report.outcome = $score.outcome
    $report.deciding_rule = $score.deciding_rule
    $report.rank_move = $rankMove
    if ($null -ne $series.elo_delta) {
        $report.elo_delta = if ([int]$series.challenger -eq $TeamId) {
            [double]$series.elo_delta
        } else {
            -[double]$series.elo_delta
        }
    }
    Save-Json -Value $report -Path $resultPath

    $archive = Invoke-Api -Path '/api/team/submissions'
    $tested = $archive.submissions | Where-Object { [int]$_.id -eq [int]$report.submission_id } | Select-Object -First 1
    $report.official_evaluation = $tested.evaluation
    $report.verified_active_submission_id = $archive.rank_strategy.id
    $report.strategy_verified_at = [DateTimeOffset]::Now.ToString('o')
    Save-Json -Value $report -Path $resultPath

    $Context.next_challenge_not_before = (Get-Date).AddSeconds(30)
    $Context.opponent_next_challenge[$defender.team_id] = (Get-Date).AddSeconds(180)

    Write-Host ("Finished series {0}: {1}-{2}, damage {3}:{4}, outcome={5} by {6}, rank {7}->{8}." -f `
        $seriesId, $score.challenger_wins, $score.defender_wins, `
        $score.challenger_damage, $score.defender_damage, $score.outcome, $score.deciding_rule, `
        $rankBefore, $rankAfter)
    if ($null -ne $report.elo_delta) {
        Write-Host ("Team Elo change: {0:+0.00;-0.00;0.00}." -f $report.elo_delta)
    }
    Write-Host "Result: $resultPath"
    $report.replay_files = Save-SeriesReplays -Series $series -ReplayDirectory $ReplayDirectory
    Save-Json -Value $report -Path $resultPath
    if ($finalState.qualification) {
        $currentState = Invoke-Api -Path '/api/rank-challenge'
        $currentArchive = Invoke-Api -Path '/api/team/submissions'
        $report.standings = Get-Standings -TeamId $TeamId -State $currentState -Archive $currentArchive
        Save-Json -Value $report -Path $resultPath
    }

    return [pscustomobject]@{
        report = $report
        state = $finalState
        rank_before = $rankBefore
        rank_after = $rankAfter
        outcome = $score.outcome
        defender = $defender
        result_path = $resultPath
    }
}

$resultsDirectory = Join-Path $PSScriptRoot 'results'
$replayDirectory = Join-Path $resultsDirectory 'online_replays'
$context = @{ next_challenge_not_before = $null; opponent_next_challenge = @{} }
if ($CheckStandings) {
    $teamId = [int](Invoke-Api -Path '/api/me').user.id
    $state = Invoke-Api -Path '/api/rank-challenge'
    $archive = Invoke-Api -Path '/api/team/submissions'
    Get-Standings -TeamId $teamId -State $state -Archive $archive
    return
}
if ($ResumeSeriesId -gt 0) {
    $resultPath = Join-Path $resultsDirectory "series_$ResumeSeriesId.json"
    $teamId = [int](Invoke-Api -Path '/api/me').user.id
    if (Test-Path -LiteralPath $resultPath) {
        $report = Get-Content -LiteralPath $resultPath -Raw | ConvertFrom-Json -AsHashtable
    } else {
        $state = Invoke-Api -Path '/api/rank-challenge'
        $series = $state.series | Where-Object {
            $_.id -eq $ResumeSeriesId -and $teamId -in @($_.challenger, $_.defender)
        } | Select-Object -First 1
        if (-not $series) { throw "Series $ResumeSeriesId is absent from this team's online history." }
        $opponentId = if ($series.challenger -eq $teamId) { $series.defender } else { $series.challenger }
        $opponentName = if ($series.challenger -eq $teamId) { $series.defender_name } else { $series.challenger_name }
        $running = $series.status -in @('queued', 'running')
        # A finished series alone does not identify the strategy active when it was played.
        $strategy = if ($running -and -not $series.activation) { $state.strategy }
        $report = [ordered]@{
            schema_version = 2
            ladder_format = 'BO11'
            series_id = $ResumeSeriesId
            mode = 'observed'
            observed_at = [DateTimeOffset]::Now.ToString('o')
            submission_id = $strategy.id
            version = $strategy.version
            rank_before = $null
            rank_when_running = if ($running) { Get-OwnRank -State $state -TeamId $teamId }
            opponent = @{ team_id = $opponentId; name = $opponentName }
        }
        $null = New-Item -ItemType Directory -Force -Path $replayDirectory
    }
    $null = Wait-LadderSeries $report $resultPath $teamId $replayDirectory $context
    return
}

if ($package -and [string]::IsNullOrWhiteSpace($Entrypoint)) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $archive = [System.IO.Compression.ZipFile]::OpenRead($package)
    try {
        $specEntry = $archive.Entries |
            Where-Object {
                $_.FullName -eq 'submission.json' -or
                $_.FullName.EndsWith('/submission.json', [StringComparison]::OrdinalIgnoreCase)
            } |
            Select-Object -First 1
        if ($specEntry) {
            $reader = [System.IO.StreamReader]::new($specEntry.Open())
            try {
                $spec = $reader.ReadToEnd() | ConvertFrom-Json
                $Entrypoint = [string]$spec.entrypoint
            } finally {
                $reader.Dispose()
            }
        }
    } finally {
        $archive.Dispose()
    }
}
if ($package -and [string]::IsNullOrWhiteSpace($Entrypoint)) {
    throw 'Entrypoint is missing. Pass -Entrypoint or include it in submission.json inside the ZIP.'
}

$submissionState = Invoke-Api -Path '/api/team/submissions'
$submission = $null
if ($SubmissionId -gt 0) {
    $submission = @($submissionState.submissions |
        Where-Object { [int]$_.id -eq $SubmissionId }) | Select-Object -First 1
    if (-not $submission) {
        throw "Submission $SubmissionId is not present in the account's archive."
    }
    if (-not [string]::IsNullOrWhiteSpace($Version) -and $Version -ne $submission.version) {
        throw "Submission $SubmissionId is version $($submission.version), not $Version."
    }
    $Version = $submission.version
    Write-Host "Reusing archived submission $SubmissionId for $Version."
} else {
    if ([string]::IsNullOrWhiteSpace($Version)) {
        throw 'Pass -Version when uploading a new package.'
    }
    $matchingVersions = @($submissionState.submissions | Where-Object { $_.version -eq $Version })
    if ($matchingVersions.Count -gt 0) {
        throw "Version $Version is already archived. Choose a new version name or pass its -SubmissionId."
    }
    $form = @{
        file = Get-Item -LiteralPath $package
        version = $Version
        entrypoint = $Entrypoint
        note = $Note
        purpose = 'archive'
    }
    try {
        $uploadResponse = Invoke-RestMethod `
            -Uri ($serverUrl + '/api/team/submissions') `
            -Method Post `
            -Headers $headers `
            -Form $form `
            -TimeoutSec 120
    } catch {
        $statusCode = 0
        if ($_.Exception.Response -and $_.Exception.Response.StatusCode) {
            $statusCode = [int]$_.Exception.Response.StatusCode
        }
        $detail = $_.ErrorDetails.Message
        if ([string]::IsNullOrWhiteSpace($detail)) {
            $detail = $_.Exception.Message
        }
        throw "Submission upload failed with HTTP $statusCode. $detail"
    }
    $submission = $uploadResponse.submission
    if (-not $submission) {
        throw 'Submission upload returned no submission record.'
    }
    Write-Host "Uploaded $Version as submission $($submission.id)."
}

$submissionId = [int]$submission.id
if ($ArchiveOnly) {
    if ($PassThru) { $submission }
    return
}
if (-not $submission.evaluation) {
    $evaluationRequest = Invoke-Api -Path "/api/team/submissions/$submissionId/evaluate" -Method POST -ReturnConflict
    if ($evaluationRequest.http_status -eq 409) {
        $submissionState = Invoke-Api -Path '/api/team/submissions'
        $submission = $submissionState.submissions | Where-Object { [int]$_.id -eq $submissionId } | Select-Object -First 1
        if (-not $submission.evaluation) {
            throw "Unable to queue human evaluation for submission $submissionId. $($evaluationRequest.error)"
        }
    } else {
        Write-Host "Queued human evaluation for submission $submissionId."
    }
}
$evaluationReady = $submission.evaluation -and $submission.evaluation.status -eq 'completed'
if (-not $evaluationReady) {
    $submission = Wait-SubmissionEvaluation `
        -SubmissionId $submissionId `
        -TimeoutSeconds $StrategyTimeoutSeconds `
        -PollSeconds $PollSeconds
    $submissionState = Invoke-Api -Path '/api/team/submissions'
}

if ($EvaluateOnly) {
    $evaluation = $submission.evaluation
    $qualified = $evaluation.status -eq 'completed' -and $null -ne $evaluation.score -and
        [double]$evaluation.score -ge $MinimumEvaluationScore
    $evaluationReport = [ordered]@{
        checked_at = [DateTimeOffset]::Now.ToString('o')
        submission_id = $submissionId
        version = $Version
        evaluation_status = $evaluation.status
        evaluation_score = $evaluation.score
        minimum_evaluation_score = $MinimumEvaluationScore
        eligible_for_ladder = $qualified
        evaluation_breakdown = $evaluation.breakdown
        error = $evaluation.error
    }
    $evaluationPath = Join-Path $resultsDirectory "evaluation_$submissionId.json"
    Save-Json -Value $evaluationReport -Path $evaluationPath
    Write-Host ("Human evaluation completed for {0} (submission {1}): {2}." -f $Version, $submissionId, $evaluation.score)
    $verdict = if ($qualified) { 'qualified' } else { 'ineligible' }
    Write-Host "Ladder eligibility: $verdict (minimum official score $MinimumEvaluationScore)."
    Write-Host "Evaluation result: $evaluationPath"
    $tierPath = Join-Path $resultsDirectory "evaluation_${submissionId}_tiers.json"
    try {
        $summary = Invoke-Api -Path "/api/team/submissions/$submissionId/evaluation-summary"
        Save-Json -Value $summary -Path $tierPath
        foreach ($tier in $summary.tiers) {
            Write-Host ("  {0}: {1} points, {2}W/{3}D/{4}L, hit rate {5}%." -f
                $tier.tier, $tier.total, $tier.wins, $tier.draws, $tier.losses, $tier.hit_rate)
        }
    } catch {
        Write-Warning "Couldn't retrieve evaluation tiers for submission $submissionId. $($_.Exception.Message)"
    }
    return
}

if ($submission.evaluation.status -ne 'completed' -or $null -eq $submission.evaluation.score -or
    [double]$submission.evaluation.score -lt $MinimumEvaluationScore) {
    throw "Submission $submissionId scored $($submission.evaluation.score). Required score: $MinimumEvaluationScore."
}

$me = Invoke-Api -Path '/api/me'
$teamId = [int]$me.user.id
$initialState = Invoke-Api -Path '/api/rank-challenge'
$initialActive = Get-ActiveOwnSeries -State $initialState -TeamId $teamId
$defenseDeadline = (Get-Date).AddSeconds($OpponentWaitTimeoutSeconds)
while ($initialActive.Count -gt 0 -and !$initialState.can_activate_while_defending -and
       !@($initialActive | Where-Object { [int]$_.challenger -eq $teamId }).Count -and (Get-Date) -lt $defenseDeadline) {
    Write-Host "Our team is defending series $($initialActive[0].id). Waiting for settlement."
    Start-Sleep -Seconds $PollSeconds
    $initialState = Invoke-Api -Path '/api/rank-challenge'
    $initialActive = Get-ActiveOwnSeries -State $initialState -TeamId $teamId
}
if ($initialActive.Count -gt 0 -and (!$initialState.can_activate_while_defending -or
    @($initialActive | Where-Object { [int]$_.challenger -eq $teamId }).Count)) {
    $activeIds = ($initialActive | ForEach-Object { $_.id }) -join ', '
    throw "Team $teamId already has an active rank challenge: $activeIds."
}

$nextSubmission = if ($submissionState.pending_final_id) { $submissionState.pending_final_id } else { $submissionState.rank_strategy.id }
$needsSelect = [int]$nextSubmission -ne $submissionId
if ($needsSelect) {
    if ($RequireSelectedSubmission) {
        throw 'The selected ladder submission has changed.'
    }
    $selection = if ($submissionState.qualification) { 'final' } else { 'select' }
    $null = Invoke-Api -Path "/api/team/submissions/$submissionId/$selection" -Method POST
    Write-Host "Selected submission $submissionId for the next ladder challenge."
}

$strategyDeadline = (Get-Date).AddSeconds($StrategyTimeoutSeconds)
while ($true) {
    $submissionState = Invoke-Api -Path '/api/team/submissions'
    $strategy = $submissionState.rank_strategy
    if ([int]$submissionState.pending_final_id -eq $submissionId) {
        if ($initialState.elo) {
            Write-Host "Pending submission $submissionId will be used for this challenge. A normally settled series activates it for defense."
        } else {
            Write-Host "Pending submission $submissionId will be used for this challenge. A qualifying win activates it for defense."
        }
        break
    }
    if ($strategy -and [int]$strategy.id -eq $submissionId) {
        if ($strategy.status -eq 'completed') {
            break
        }
        if ($strategy.status -eq 'failed') {
            throw "Ladder strategy check failed for $Version. $($strategy.error)"
        }
    }
    if ((Get-Date) -ge $strategyDeadline) {
        throw "Timed out waiting for the ladder strategy check for $Version."
    }
    Write-Host "Waiting for strategy check: $($strategy.status)."
    Start-Sleep -Seconds $PollSeconds
}
Write-Host "$Version is ready to challenge."

if ($Route10To5) {
    $routePath = Join-Path $resultsDirectory ("route_{0}_to_{1}_{2}.json" -f $StartRank, $FinalRank, (Get-Date -Format 'yyyyMMdd_HHmmss'))
    $routeReport = [ordered]@{
        schema_version = 2
        ladder_format = 'BO11'
        route = "rank $StartRank to rank $FinalRank"
        version = $Version
        submission_id = $submissionId
        team_id = $teamId
        status = 'running'
        start_rank = $null
        final_rank = $null
        steps = @()
    }
    $currentState = Invoke-Api -Path '/api/rank-challenge'
    $currentRank = Get-OwnRank -State $currentState -TeamId $teamId
    $routeReport.start_rank = $currentRank
    Save-Json -Value $routeReport -Path $routePath

    if ($currentRank -gt $StartRank) {
        $routeReport.status = 'not_started'
        $routeReport.reason = "Current rank $currentRank is below the required route start rank $StartRank."
        Save-Json -Value $routeReport -Path $routePath
        throw "Route 10-to-5 requires entering rank $StartRank first. Current rank is $currentRank."
    }

    while ($currentRank -gt $FinalRank) {
        $desiredRank = $currentRank - 1
        $step = Invoke-LadderSeries `
            -TeamId $teamId `
            -SubmissionId $submissionId `
            -Version $Version `
            -DesiredRank $desiredRank `
            -Mode 'route-10-to-5' `
            -ResultsDirectory $resultsDirectory `
            -ReplayDirectory $replayDirectory `
            -Context $context
        $routeReport.steps += $step.report
        $currentRank = [int]$step.rank_after
        $routeReport.final_rank = $currentRank
        Save-Json -Value $routeReport -Path $routePath

        if ($step.outcome -ne 'win') {
            $routeReport.status = 'stopped'
            $routeReport.reason = "Series $($step.report.series_id) ended with $($step.outcome)."
            Save-Json -Value $routeReport -Path $routePath
            throw "Route stopped after series $($step.report.series_id): $($step.outcome)."
        }
        if ($currentRank -gt $desiredRank) {
            $routeReport.status = 'rank_not_advanced'
            $routeReport.reason = "Series won but rank remained $currentRank instead of reaching $desiredRank."
            Save-Json -Value $routeReport -Path $routePath
            throw $routeReport.reason
        }
        Write-Host "Route progress: rank $currentRank, target finish rank $FinalRank."
    }

    $routeReport.status = 'completed'
    $routeReport.final_rank = $currentRank
    Save-Json -Value $routeReport -Path $routePath
    Write-Host "Route complete: rank $($routeReport.start_rank)->$currentRank."
    Write-Host "Route result: $routePath"
} else {
    $singleTarget = if ($TargetRank -gt 0) { $TargetRank } else { 0 }
    $step = Invoke-LadderSeries `
        -TeamId $teamId `
        -SubmissionId $submissionId `
        -Version $Version `
        -DesiredRank $singleTarget `
        -Mode 'single' `
        -ResultsDirectory $resultsDirectory `
        -ReplayDirectory $replayDirectory `
        -Context $context
    if ($PassThru) { $step.report }
}
