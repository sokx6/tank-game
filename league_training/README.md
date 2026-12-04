# 天梯神经策略训练

训练器使用官方 SeedCup 本地引擎，与历史 C++ Bot 归档对局。网络每帧选择前进、转向和开火动作。历史 Bot 是固定对手，采样会逐渐偏向较难战胜的版本。训练先从多个历史版本收集示范动作，再进行 PPO 更新。

## league_021 胜率训练

12 月 4 日 11:19（北京时间），服务器从 `league_020/selected.npz` 开始 8 小时 PPO 训练。对手共 12 个，包含新加入的 C++ V166、V174，以及官方 SDK 入门人机。官方四档人机成绩和逐档分项目标见下文。

上一轮在第 24,576 局因连续三次筛选未通过而停训。该检查点最后一次筛选比当时的基准多得 10.88 分/局。开训前用两个独立的地图种子组复核，每组 24 张地图、每张图对 12 个对手红蓝换边。结果如下。

| 地图组 | 已发布权重胜局 | 第 24,576 局权重胜局 | 已发布权重场均分 | 第 24,576 局权重场均分 |
|---|---:|---:|---:|---:|
| 240721 | 322/576 | 295/576 | 132.41 | 128.12 |
| 340731 | 320/576 | 351/576 | 133.29 | 142.10 |

两组结果方向相反，本轮沿用已发布权重作起点。逐对手记录保存在服务器 `league_training/.cache/league_021/starting_comparison/`。

- **训练对手**。训练保留均匀抽样，再按每个对手距离 50% 和 90% 胜率目标的差距分配局数。单个对手最高占均匀份额的 2.5 倍。每次阶段评测后更新概率。
- **动作和奖励**。训练时仍随机探索，但更常执行比赛时最可能选择的动作。采样和 PPO 更新使用相同的温度 0.65。在 665 个留出近战帧上，起始模型抽到比赛首选动作的平均概率从 31.9% 升到 47.8%。每帧以双方官方四项得分变化和实际伤害差计算奖励，近身装填期受击另计代价，终局胜负额外加减 1 个奖励单位。V136 的示范用于开局和近身动作监督。
- **阶段评测**。每 4,096 局取 24 张新地图，与当前最佳权重同图换边，每份权重打 576 局。单轮落后时继续学习，连续三轮落后才回到最佳权重，降低学习率并继续本轮训练。
- **最终选包**。先用另外 32 张地图复测入围模型与起始权重，再对通过者用 64 张新地图复核。两批都要求平均胜率及场均四项总分至少持平，综合胜率目标排名提高。该排名同时考虑平均胜率与最差对手的胜率缺口，以及达到 90% 的对手数。最终选择、分项成绩和比赛包写入 `league_training/runs/league_021/`。

在本机 PowerShell 查看实时进度。每 256 局输出一次训练数据。`Paired fresh-map comparison` 显示同图实测胜率和分数，两个数依次对应候选和当期最佳，`game 0` 表示起始模型。最终对起始模型的比较见 `release_selection.json` 的 `verification`。

```powershell
ssh raincloud-locxl "journalctl --user -u tank-league-021.service -n 12 -f -o cat"
```

启动入口为 [run_win_frontier.sh](run_win_frontier.sh)。

## league_016 人机训练

本轮从官方 8,679.3 分、终极 9 胜的 `league_015` 速胜组第 30,000 局续训。入门练习在 4.4 秒先中弹，10.4 秒才开第一枪。终极练习在约 2～3 格内中 9 发，其中 7 发发生在装填期间。[官方分档成绩](https://tank.dian.org.cn/api/team/submissions/16560/evaluation-summary) · [入门回放](https://tank.dian.org.cn/replay/93331) · [终极回放](https://tank.dian.org.cn/replay/93339)

用官方 10,176.8 分的 C++ V136 重标 375 场练习回放，并把 V136 加入固定陪练池。训练将教师示范集中在开局首次命中前，以及装填中弹前的约 0.6 秒。PPO 以官方四项计分为主体，另外奖励早命中和伤害分封顶后的实际伤害，对实际掉血更早扣分。每 8,192 局在固定地图换边评估，跟踪首命中、速胜、剩余血量和近身装填中弹。[V136 官方成绩](https://tank.dian.org.cn/api/team/submissions/16534/evaluation-summary)

服务 `tank-league-016.service` 使用 8 核 CPU，训练满 8 小时后自动复测和打包。启动入口为 `league_training/run_score_tempo.sh`。正式验收使用四档官方人机评测。

```powershell
ssh raincloud-locxl "journalctl --user -u tank-league-016.service -n 12 -f -o cat"
```

## league_015 人机训练对照

三组各跑 30,000 局，从同一份 `league_013/selected.npz` 开始，使用相同的 PPO 奖励、种子和对手池。对照组使用上一轮回放监督。速胜组增加按地图均衡抽样的快开局示范。新增基础练习使用 C++ V111 的提交 14995，五局全胜且剩余血量 100，其中两局达到基础速胜目标。[达标回放 90335](https://tank.dian.org.cn/replay/90335) · [达标回放 90340](https://tank.dian.org.cn/replay/90340)

近战组用 SDK 从回放状态推演不同的移动速度和转向，优先降低中弹和毒圈伤害，再看装填后的还击能否命中。三组都将 40% 的训练局分给 SDK 入门和低强度 C++ 陪练，按剩余血量和速胜缺口分配。其余 60% 按击毁和剩余血量缺口分给较强的陪练。

各组分别在相同的 48 张留出地图上，对每个对手红蓝换边复测。报告同时记录安全射击机会、实际首发和首命中时间。安全机会由弹道预测、当帧可见来弹和毒圈位置估计。局后报告位于 `league_training/runs/league_015_experiments/`。脚本根据 `comparison.json` 中的分项变化决定 8 小时长训使用的监督数据。长训完成后复测打包。正式验收使用官方四档成绩和各项下限，总分目标为 10,268.4。

```powershell
ssh raincloud-locxl "journalctl --user -u tank-league-015.service -n 12 -f -o cat"
```

## league_014 人机训练

本轮从 `league_013/selected.npz` 接续，即第 303,104 局、官方 8,717 分的模型。四档人机 38 胜 2 负，伤害分全部拿满，终极剩余血量得分为 280，目标为 940。总分目标为 10,268.4，四档及其各项下限见下表。[起始模型官方评测](https://tank.dian.org.cn/api/team/submissions/16055/evaluation-summary)

终极练习局的四次中弹全部发生在我方装填期间，双方相距 2.04 至 2.63 格。入门练习局满血获胜、10 发全中，第 9 秒才第一次开火。[终极练习](https://tank.dian.org.cn/replay/86103) · [入门练习](https://tank.dian.org.cn/replay/86119)

训练使用 368 场线上回放。在装填帧上固定示范转向，用墙体、可见来弹和随后两帧的实测开火轨迹比较五种移动速度，最长向前推演四帧。同时存在明确中弹和避开的动作时，训练让模型把概率分给能避开的动作。入门和基础从达到本档满血、速胜目标的胜局中提取首次命中前的可辨识动作。另在 128 张新地图上让 V112 与官方 SDK 入门人机换边对局，256 局中有 124 局满足条件。未来帧只参与制作标签。

按整张地图划分后，训练集含 7,414 个装填期闪避样本和 5,246 个满血速胜开场样本。日志中的 `Held-out reload frames` 是在留出回放上、固定示范转向时，模型所选速度能避开回放弹道的比例。PPO 对局奖励沿用击毁、伤害、剩余血量和速胜四项。每 8,192 局在固定地图上与起始模型比较，训练结束后用另外两批地图筛选和复核比赛包。

服务 `tank-league-014.service` 使用服务器的 8 核 CPU。本轮于北京时间 2026-12-01 21:20 启动，训练至 2026-12-02 08:00。到点完成当前批次后自动复测和打包。中途重启会从本轮检查点续训至同一截止时间。查看实时进度可运行

```powershell
ssh raincloud-locxl "journalctl --user -u tank-league-014.service -n 8 -f -o cat"
```

## league_013 人机训练

这一轮从 `league_011/selected.npz` 开始，用 C++ V112 在四档线上练习回放上的动作作为示范。比赛包使用 PPO 权重和 Python 控制器。网络从可见炮弹估计对手装填进度，并结合对手转速、瞄准方向、我方移动速度和毒圈边距决策。5 格内会保留弹道预测支持的网络瞄准方向，闪避控制器可以调整动作。

上一轮 `league_011` 正式得分 6,535.8。`league_012` 第 512 局权重直接控制近身动作时得 4,731.9，加入上述弹道和闪避辅助后得 6,377.6。两次均为官方每档 10 局评测。根据这次对照，停止直接控制的实验。`league_013` 重新从已发布权重训练，在接敌前加大对原策略的约束。[直接控制评测](https://tank.dian.org.cn/api/team/submissions/15668/evaluation-summary) · [辅助控制评测](https://tank.dian.org.cn/api/team/submissions/15673/evaluation-summary)

366 场线上练习共提供 132,202 个决策帧。对 V112 建议近身开火的 5,657 个时刻，训练脚本用其后最多六帧的实测敌方位置和地图墙体回算弹道。在能命中的邻近角度中选择改动最小的角度，共修正 787 个标签，其中 510 个用于训练。未来位置仅用于生成标签，比赛推理使用当前及此前已经收到的观测。

训练从每档回放中分别抽取普通帧、近身装填就绪帧和受威胁帧，同一地图只用于训练或留出验证。PPO 对局奖励仍取击毁、伤害、剩余血量和速胜四项。候选与起始 PPO 使用相同地图、相同对手、红蓝换边比较。在任一对手上，某项得分或胜率降幅超过容差都会降低候选优先级。容差取该项满分的 5% 与一局满分对场均值的影响中的较大者。最终候选还要在另一批地图上复测。

官方验收使用每档 10 局的分项累计值。四档合计目标为 10,268.4，每档的总分与四项得分都需达到给定下限。基准为提交 15008，上一轮 PPO 为提交 15662。[V112 官方成绩](https://tank.dian.org.cn/api/team/submissions/15008/evaluation-summary) · [league_011 官方成绩](https://tank.dian.org.cn/api/team/submissions/15662/evaluation-summary)

| 人机 | 总分 | 击毁 | 伤害 | 剩余血量 | 速胜 |
|---|---:|---:|---:|---:|---:|
| 入门 | 2691.3 | 500 | 500 | 1000 | 691.3 |
| 基础 | 2732.6 | 500 | 500 | 1000 | 732.6 |
| 进阶 | 2284.3 | 500 | 500 | 780 | 504.3 |
| 终极 | 2560.2 | 500 | 500 | 940 | 620.2 |

查看服务器日志，以及比较某次正式人机评测与目标的差额（将提交编号换成需要核对的版本）。

```powershell
ssh raincloud-locxl "journalctl --user -u tank-league-013.service -n 8 -f -o cat"
python -m league_training.official_targets ladder_bot/results/evaluation_15673_tiers.json
```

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
