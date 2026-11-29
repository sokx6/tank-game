# 天梯操作脚本

所有命令都从仓库根目录运行。线上命令需要 `.local/api.txt` 中存在有效的 Bearer token。脚本不打印令牌。

| 类别 | 脚本 | 用途 |
| --- | --- | --- |
| 打包 | `package/New-LadderPackage.ps1` | 检查 C++ 提交结构并生成 ZIP |
| 提交与评测 | `submission/Submit-LadderBot.ps1` | 打包或使用现有 ZIP，上传归档并完成人机评测 |
| 天梯 | `ladder/Start-LadderChallenge.ps1` | 使用归档提交发起指定名次挑战或 10→5 路线 |
| 天梯 | `ladder/Continue-LadderSeries.ps1` | 恢复轮询已有系列直到结算 |
| 状态 | `status/Get-LadderStatus.ps1` | 查询当前出战版本、评测、冷却、系列和榜单 |
| 回放 | `replay/Get-LadderReplay.ps1` | 下载线上回放、分析并可打开网页回放 |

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

## 天梯挑战

```powershell
pwsh -File .\ladder_bot\ops\ladder\Start-LadderChallenge.ps1 `
  -SubmissionId 11820 `
  -TargetRank 10
```

```powershell
pwsh -File .\ladder_bot\ops\ladder\Start-LadderChallenge.ps1 `
  -SubmissionId 11820 `
  -Route10To5
```

## 查询线上状态

```powershell
pwsh -File .\ladder_bot\ops\status\Get-LadderStatus.ps1
```

## 继续或查看回放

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
```

参数、结果路径和仓库状态见 [`docs/仓库与操作手册.md`](../../docs/仓库与操作手册.md)。规则摘要见 [`docs/比赛规则与计分.md`](../../docs/比赛规则与计分.md)，官方原文保存在 [`docs/reference/official`](../../docs/reference/official/)。
