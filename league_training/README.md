# 天梯神经策略训练

训练器使用官方 SeedCup 本地引擎，与历史 C++ Bot 归档对局。网络每帧选择前进、转向和开火动作。历史 Bot 是固定对手，采样会逐渐偏向较难战胜的版本。训练先从多个历史版本收集示范动作，再进行 PPO 更新。

## 启动训练

项目用 uv 管理根目录下的 `.venv`。Python 固定使用 3.12，锁文件记录了 PyTorch 的 CUDA 13.0 版本和 NumPy 2.2.6。SeedCup SDK 0.4.3 来自项目内保存的比赛官方 wheel。

```powershell
uv sync --locked
uv run --locked python -c "import torch; print(torch.__version__, torch.version.cuda, torch.cuda.get_device_name(0))"
```

地图模拟、历史 Bot 和逐帧动作采样由 CPU 执行。模仿学习和 PPO 的网络参数更新使用 GPU。

在项目根目录的 PowerShell 中，可以从 `league_001` 的最佳权重启动 V2 训练。V2 将旧策略扩展到含预测拦截点的 79 维观测，并用新优化器开始训练。

```powershell
uv run --locked python -m league_training.train --episodes 160000 --device cpu --workers 32 --report-every 256 --eval-every 20000 --screen-games 5 --final-eval-games 200 --imitation-games 0 --initial-weights league_training/runs/league_001/best.npz --run-dir league_training/runs/league_002
```

首次启动会把 `league_training/opponents/archives/*.zip` 和 `ladder_bot/packages/*.zip` 编译成历史对手。编译结果会缓存在 `league_training/.cache/opponents`，后续续训会复用。需要 MinGW-w64 的 `g++`。

使用 `--hybrid` 训练时，会自动加载同级历史训练目录中的同名 ZIP，例如 `runs/league_003/league_003.zip`。有归档包时，约 20% 的训练局从归档版本和本轮最近三份快照中抽取对手。归档对手按包内的策略入口、代码和权重出战。可通过 `--self-play-checkpoints` 额外指定 Python 策略 ZIP 或纯神经策略的 NPZ。

服务器命令每 256 局输出一行并保存检查点。终端显示局部胜率、总分差、四项得分差、命中率、拦截瞄准误差、首次命中时间、速度和 ETA。每 20,000 局对每个历史版本打 10 局评测。最终每个版本打 400 局验收。`progress.csv`、`progress.jsonl` 和 `opponent_eval.csv` 保存训练进度与逐版本诊断。

中断后加上 `--resume` 并重跑命令，从最近保存的位置继续。新一轮训练使用不同的 `--run-dir`，可用 `--initial-weights` 从旧版策略初始化。

加上 `--official-score` 后，训练奖励取我方击毁、伤害、剩余血量和速胜四项实得分，每 100 分对应 1 单位奖励。新训练默认使用逐帧 `--gae-lambda 0.95`。每个候选模型在相同的 5 张地图上对每个历史对手换边各打一局，按场均总分保存最佳模型。可用 `--screen-games` 调整地图数。

`--win-bonus-points N` 可在终局胜负时额外加减 `N/100` 奖励，但不改变按四项官方总分筛选检查点的规则。检查点会记录该值，续训时必须使用相同设置。使用 `--opponent-prior` 指向上一轮 `final_evaluation.json`，可按逐对手胜率提高难对手的采样概率。

续训会读取检查点记录的 λ 和地图数，也可以在命令中显式覆盖。旧检查点缺少 λ 时沿用 0.95。官方计分模式下更换筛选地图数或种子后，会用同一批地图重新评测旧最佳与当前模型。`progress.jsonl` 的 `screen_incumbent` 表示对旧最佳的重测。

从上一轮最佳权重微调时，可用 `--learning-rate 0.0001` 调小 PPO 的更新步长，用 `--rollout-seed` 更换训练地图和采样序列。保持评测用的 `--seed` 与 `--screen-games` 一致，再用 `--reference-run` 指向上一轮训练目录。每次 `Screen at` 记录的 `vs_reference` 是当前模型比上一轮最佳模型多得的场均分，进度行中的 `best_vs_reference` 则比较两轮各自的最高分。

`--reference-episode` 可指定上一轮的续训起点作为对照。使用 `--weak-opponents` 时，20% 的训练局从指定对手中均匀抽取，60% 从全部历史版本中均匀抽取，20% 用于自博弈。`progress.jsonl` 中每次训练报告的 `opponent_mix` 是三种采样的实际局数。`Screen at` 同时显示弱对手胜场 `weak_wins`、我方先命中场次 `weak_first`，以及对方先命中之后的胜场 `weak_recovered`。

`league_007` 从 `league_006` 第 233,472 局权重开始。首次交火时，装填中的来弹预判延长至 8 帧，装填结束前恢复为 5 帧。训练结束后，`league_training.finalize_run` 将筛选得分最高的三个训练检查点与起始策略、原版策略一起复测。每个版本对每个历史对手用 10 张留出的地图换边评测。按场均四项总分选择比赛包，同分时优先选择达到 90% 胜率的对手数更多的版本。结果写入 `release_selection.json` 和 `final_evaluation.json`。

```powershell
uv run --locked python -m league_training.train --episodes 160000 --device cpu --workers 32 --batch-games 32 --report-every 256 --eval-every 20000 --screen-games 5 --final-eval-games 200 --imitation-games 0 --resume --run-dir league_training/runs/league_002
```

训练进程按进度报告间隔保存。`latest.npz` 是最新权重，`best.npz` 是中期逐版本评测综合结果最佳的权重，`latest.pt` 包含优化器状态和续训进度。

## 线上人机验收和回放

线上验证时显式传入权重文件，脚本会先校验 NPZ，再打印 SeedCup 客户端日志：

```powershell
python online_validation.py --bot league_training.league_bot:HybridLeagueBot --policy league_training/runs/league_008/selected.npz --level boss --games 2 --output league_training/runs/league_008/online_boss.json
```

要保存结果文件里的线上对局回放，使用 `online_eval.py --download-replays --results-file <结果 JSON>`。回放帧来自官网 `/ws/replay/{match_id}`，可在官网 `/replay/{match_id}` 播放。

若要在 CPU 上运行，显式传入 `--device cpu`。

如果 `torch.cuda.is_available()` 为 `False`，脚本会拒绝以 CUDA 模式启动。

## raincloud-locxl 上的 CPU 训练

服务器用 uv 环境中的 CPU 版 PyTorch 训练。`tank-league-cpu-v2` 用户服务在 SSH 断开后继续运行。32 个采样进程与 8 个更新线程共享 8 核 CPU。每 256 局保存一次检查点。阶段评测和最终验收也使用同一组进程。

在本机 PowerShell 中查看实时进度，每行会显示已完成局数、胜率、速度和 ETA。按 Ctrl+C 退出日志。

```powershell
ssh raincloud-locxl "journalctl --user -u tank-league-cpu-v2 -n 5 -f -o cat"
```

训练文件存放在服务器的 `~/tank-game/league_training/runs/league_002/`。需要从最近存档重新启动已停止的服务时运行以下命令。

```powershell
ssh raincloud-locxl "systemctl --user start tank-league-cpu-v2"
```

## 90% 验收

训练结束后会对所有历史包逐一使用 200 张未参与训练的地图，每张图红蓝换边各打一局。只有每个历史版本的胜率都达到 90% 才显示全部达标。完整结果写入 `final_evaluation.json`。单个版本的胜率、分差及四项计分差异写入 `opponent_eval.csv`。

若只想重跑完整验收：

```powershell
uv run python -m league_training.train --evaluate-only --device cpu --run-dir league_training/runs/league_001 --final-eval-games 200
```

## 打包和本地复测

使用最佳策略权重打包：

```powershell
uv run python -m league_training.package --checkpoint league_training/runs/league_001/best.npz
```

生成的 `league_training/packages/league_policy.zip` 包含 NumPy 推理入口、权重和 `submission.json`，不包含训练依赖。也可以在本地评测器里直接加载 checkpoint：

```powershell
$env:LEAGUE_POLICY_PATH = (Resolve-Path .\league_training\runs\league_001\best.npz).Path
uv run python .\local_eval.py --bot league_training.league_bot:LeagueBot --opponent seedcup.game.bots:BaselineBot --games 20
```

训练完成的混合策略可按训练目录名归档。下一轮会自动把该版本纳入自博弈。

```powershell
uv run python -m league_training.package --hybrid --checkpoint league_training/runs/league_003/best.npz --output league_training/runs/league_003/league_003.zip
```
