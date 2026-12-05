# 天梯操作脚本

所有命令都从仓库根目录运行。

| 类别 | 脚本 | 用途 |
| --- | --- | --- |
| 打包 | `package/New-LadderPackage.ps1` | 检查 C++ 提交结构并生成 ZIP |
| 提交与评测 | `submission/Submit-LadderBot.ps1` | 打包或使用现有 ZIP，上传归档并完成人机评测 |
| 天梯 | `ladder/Start-LadderChallenge.ps1` | 使用归档提交发起指定名次挑战或 10→5 路线 |
| 天梯 | `ladder/rank_opponents.py` | 用当前 Elo、官方循环赛和近期交手结果估算指定名次区间各队的单组 Elo 收益，默认第 9～15 名 |
| 天梯 | `ladder/Invoke-EloClimb.ps1` | 按实时排名和对局记录逐组挑战，达到本次局数上限、失利或没有合适对手时返回 |
| 天梯 | `ladder/Invoke-PreferredLadderSeries.ps1` | 轮换挑战 pipi 和「请输入队伍名称」，每组结算后更新名次、冷却和额度 |
| 天梯 | `ladder/Continue-LadderSeries.ps1` | 恢复轮询已有系列直到结算 |
| 天梯 | `ladder/Invoke-QualifiedClimb.ps1` | 按提交编号逐个验证人机分、等待上场结算并进行一次排位挑战 |
| 状态 | `status/Get-LadderStatus.ps1` | 查询当前出战版本、评测、冷却、系列和榜单 |
| 回放 | `replay/Get-LadderReplay.ps1` | 下载线上回放、分析并可打开网页回放 |
| 直播采集与训练 | `replay/watch_top10_and_train.py` | 跟随前十天梯队伍的公开对局，用逐帧记录更新 MotionForecast。服务器状态和模型路径见[运行记录](../../docs/MotionForecast天梯回放训练记录.md) |
| 练习 | `replay/play_uploaded_practice.py` | 用指定的已上传提交打一次官方评测模式练习，保存回放 |

## 打包

```powershell
pwsh -File .\ladder_bot\ops\package\New-LadderPackage.ps1 `
  -SourceDirectory .\ladder_bot\v36 `
  -OutputPath .\ladder_bot\packages\candidate.zip
```

## 提交并做人机评测

```powershell
pwsh -File .\ladder_bot\ops\submission\Submit-LadderBot.ps1 `
  -Version ladder-v37-my-change `
  -SourceDirectory .\ladder_bot\v37
```

正式人机额度用完时，可以在上面的上传命令加 `-ArchiveOnly`，用返回的提交编号开线上练习房。额度恢复后，对相同归档运行 `& .\ladder_bot\run_ladder_test.ps1 -EvaluateOnly -SubmissionId <提交编号>` 即可启动正式评测。

## 天梯挑战

12 月 3 日起，本队天梯和交付门槛为官方正式人机总分 **10200**。挑战脚本按将要出战的提交编号检查分数，再选择版本和发起系列。状态输出的 `minimum_evaluation_score` 显示实际门槛。下列命令以提交 16929（V144，10221.1 分）为例，使用时换成自己的过线提交。

```powershell
pwsh -File .\ladder_bot\ops\ladder\Start-LadderChallenge.ps1 `
  -SubmissionId 16929 `
  -TargetRank 10
```

指定一个名次区间时，可以优先挑战最近 12 个主动系列里交手次数较少的空闲队伍。同次数优先从第 10 名方向选起。每次运行只开一个系列。

```powershell
pwsh -File .\ladder_bot\ops\ladder\Start-LadderChallenge.ps1 -SubmissionId 16929 -MinTargetRank 5 -TargetRank 10 -PreferNewOpponent
```

`-AvoidRecentOpponents` 根据最近 12 场已结算的系列排除交手过的队伍，主动挑战和防守都计入。有资格的队伍被锁定时，脚本等待空位。目标名次上限需高于本队当前名次，例如本队第 9，使用以下命令。

```powershell
pwsh -File .\ladder_bot\ops\ladder\Start-LadderChallenge.ps1 -SubmissionId 16929 -MinTargetRank 5 -TargetRank 8 -AvoidRecentOpponents -MinimumEvaluationScore 10200
```

区间内允许复测时，用 `-PreferLeastRecent` 优先选官网历史中未交手的队伍，其次选上次结算时间最早的队伍。它同时考虑主动和防守系列，排除已达单队日额度的对手。目标正在对局或冷却时等待，有多个同等优先的目标时选其中空闲的一队。下列命令仅发起一组 BO11，结算后返回。

```powershell
pwsh -File .\ladder_bot\ops\ladder\Start-LadderChallenge.ps1 -SubmissionId 16929 -MinTargetRank 5 -TargetRank 8 -PreferLeastRecent -MinimumEvaluationScore 10200
```

12 月 3 日中午起试打第 9～15 名。表中预计 Elo 是用双方当前分差、初始循环赛和最近三个系列估算的每组净变化。选定对手后同时给出队伍 ID 和允许的名次区间，可避免榜单换位时打错队。查询只读取数据。

```powershell
& .\.venv\Scripts\python.exe -X utf8 ladder_bot/ops/ladder/rank_opponents.py
& .\ladder_bot\ops\ladder\Start-LadderChallenge.ps1 -SubmissionId 16956 -TargetTeamId 38 -MinTargetRank 9 -TargetRank 15 -MinimumEvaluationScore 10200
```

连续积累 Elo 时，赢或平一组就用同一个提交重新选对手，输一组就返回，供复盘改版。每组结算并保存回放后重新读取榜单。单次调用可用 `-MaxSeries` 指定挑战额度，默认一组。

主动挑战只选天梯排名高于本队的对手，总积分须保持前 30。查询时指定候选提交，脚本会取其正式人机分，按输掉一组后的双方 Elo 重新排列所有参榜队伍，再计算总积分名次。Elo 只显示整数，预测会考虑舍入范围内对本队最不利的名次。此结果假设其他队伍成绩维持查询时的数值。挑战脚本在发起每一组前复查双方排名，预计跌出总榜前 30 就停。

2026-12-05 用户授权总榜第 31 时继续恢复排名，无需逐次确认。此阶段可在 `Start-LadderChallenge.ps1` 或 `Invoke-EloClimb.ps1` 加 `-MaximumProjectedTotalRank 31`，按同一边界筛选和入队复查。回到前 30 后使用默认值 30。

本轮在总榜回升至第 25 名左右时停止并报告。用户允许战胜一队后重复挑战该队积累 Elo，可向 `Start-LadderChallenge.ps1` 继续传同一 `-TargetTeamId`。每组结算后刷新榜单，仍须满足对手排在本队前方、官网同队额度和冷却限制。

```powershell
# 只查对手和负场后的总榜名次
& .\.venv\Scripts\python.exe -X utf8 ladder_bot/ops/ladder/rank_opponents.py --min-rank 9 --max-rank 30 --project-submission 17423
# 从本队前方轮换对手，发起一组
& .\ladder_bot\ops\ladder\Invoke-EloClimb.ps1 -SubmissionId 17423 -MinTargetRank 9 -MaxTargetRank 30 -MaxSeries 1
```

已上传归档需要先取得正式成绩时，给 `Invoke-EloClimb.ps1` 加 `-EvaluateFirst`。脚本按该提交编号保存四档正式成绩，达到 10200 后重新读取出战状态并选对手。已有正式成绩时直接读取该成绩。

脚本从指定区间中选择排名高于本队、目前空闲且预计能增加 Elo 的队伍。它按系列 ID 合并官网近场列表和本地结算回执，从中选取双方最近三组有效交手。若几支队伍的预计收益距最高值在 1 Elo 以内，优先当天较少交手的队伍，再按预计收益选人。试打更高名次时，`-AllowNonpositiveEstimate` 允许把预计收益为零或负数的队伍也列入候选。

```powershell
& .\ladder_bot\ops\ladder\Invoke-EloClimb.ps1 -SubmissionId 16929 -MaxSeries 2
```

定时执行一组时，`-WaitForAvailabilityMinutes 30` 允许助手在本队对局中或候选对手暂时不可用时等待并重新选人。`-ExpectedActiveSubmissionId` 接受安排任务时的出战提交号。执行时如果官网已经换成其他版本或另有待生效提交，脚本退出。每个已结算系列的回执包含所用提交、Elo 和回放文件。

逐名挑战时，加 `-TargetRank 10 -SkipLastOpponent` 会等待第 10 名出现与上一次主动挑战不同的队伍。更早交手过的队伍仍可参赛，适合在同一名次连续测试。

在 PowerShell 会话中可以传入已评测的提交。脚本用同一提交继续赢局和平局后的挑战，整个系列落败后才使用列表里的下一个提交。只传一个提交时，系列落败就返回，便于先看回放再做下一版。未进前十时可挑战第 5～10 名，进前十后直接约第 5 名。官网确认目标名次和生效版本分数，或当日主动额度用完时，脚本结束。

```powershell
& .\ladder_bot\ops\ladder\Invoke-QualifiedClimb.ps1 -SubmissionIds 16929 -GoalRank 5 -MinimumScore 10200
```

指定对手连续对战时，传入已经选为出战的达标提交。脚本以官网当日次数为准，也会计入手动挑战和官网扣次的作废系列。两队都空闲时，优先当日交手较少的一队。预计负场后的总榜须在前 30，对手的天梯排名须高于本队。

```powershell
& .\ladder_bot\ops\ladder\Invoke-PreferredLadderSeries.ps1 -SubmissionId 18049
```

本次运行中，单组净输至少 4 小局会跳过该队。重启时可通过 `-SkipTeamIds` 传入当天已决定跳过的队伍编号。优先对手中没有合适的人选时，脚本可从排名更高的队伍中选择近期预计胜率至少一半、预计 Elo 收益为正的对手。较小比分的失利会结束脚本，供回放复盘。有作废回执且官网明确返还次数时，等冷却后允许重试一次。官网扣次或连续作废时结束运行。

```powershell
pwsh -File .\ladder_bot\ops\ladder\Start-LadderChallenge.ps1 `
  -SubmissionId 16929 `
  -Route10To5
```

## 查询线上状态

```powershell
pwsh -File .\ladder_bot\ops\status\Get-LadderStatus.ps1
```

## 继续或查看回放

在官网手动发起的本队系列也可直接传入系列编号。脚本读取官网比分，等待结算并下载本队回放。对于没有本地入队记录的历史系列，官网未提供的赛前名次和参赛提交留空。

系列作废时，脚本仍下载此前已经打完的小局，并把路径写到该系列回执的 `replay_files`。

```powershell
pwsh -File .\ladder_bot\ops\ladder\Continue-LadderSeries.ps1 -SeriesId 3421
```

```powershell
pwsh -File .\ladder_bot\ops\replay\Get-LadderReplay.ps1 `
  -MatchId 59134 `
  -TeamId 80 `
  -Open
```

按相同距离比较系列双方的命中和瞄准机会，可以在回放下载完成后运行以下命令。最后两列分别统计双方装填就绪且看得到对方车体中心的帧，其中分子为考虑单帧转向上限和车体命中半径后仍无法转到目标的帧。

```powershell
$series = Get-Content -Raw -Encoding utf8 ladder_bot/results/series_3817.json | ConvertFrom-Json
$replays = @($series.series.games | ForEach-Object {
    Join-Path 'ladder_bot/results/online_replays' "$($_.match_id).json.gz"
})
& .\.venv\Scripts\python.exe ladder_bot/analyze_ladder_replay.py --team-id 80 --close-duel @replays
& .\.venv\Scripts\python.exe ladder_bot/analyze_ladder_replay.py --team-id 80 --shot-timing @replays
& .\.venv\Scripts\python.exe ladder_bot/analyze_ladder_replay.py --team-id 80 --release-motion @replays
```

`--shot-timing` 比较双方在两格至四格以内的出手。每行按距对手上次开火的帧数分组，显示命中数、发射数和当帧命中数。两人同时开火计为第 0 帧，尚未观察到对方开火的记录单列。

`--release-motion` 比较两格至三格内，目标在开火当帧反向、继续横移或横向移动较慢时各自中弹的次数。横移按垂直于视线的位移计算。开火帧或前一帧的横移小于 0.06 格时计入较慢一组，以减少回放坐标取整的影响。括号内是开火帧的平均横移格数。

参数、结果路径和仓库状态见 [`docs/仓库与操作手册.md`](../../docs/仓库与操作手册.md)。规则摘要见 [`docs/比赛规则与计分.md`](../../docs/比赛规则与计分.md)，官方原文保存在 [`docs/reference/official`](../../docs/reference/official/)。

同距离统计末尾还列出双方进入一帧弹程后的开火、命中和发射当帧命中次数。距离取双方在开火帧移动后的中心位置。只打一次终极人机练习并保存这场回放，可用以下命令。

```powershell
& .\.venv\Scripts\python.exe -X utf8 ladder_bot/ops/replay/play_uploaded_practice.py --submission-id 13473 --level boss
```
