# 复赛三车策略

本目录实现复赛 C++17 策略，按帧控制侦察、突击和重装坦克。每局以摧毁敌方防御塔为目标，超时比较塔耐久。策略使用共享视野、地图寻路、敌车预测和来弹风险评估，在本方防御塔受到威胁时安排一车回防。复赛赛制和动作协议以官方文档为准。[赛制规则](https://tank.dian.org.cn/semifinal/docs#rules) · [接口协议](https://tank.dian.org.cn/semifinal/docs#protocol)

各版的线上验收、候选选择及正式测评安排见[复赛策略与验证记录](复赛策略与验证记录.md)。

## 现行工作目录与本地对练

`latest/` 是持续开发的目录。历史版本 `vNNN/` 保留完整源码，日常只看战术变化可用 `git diff -- semifinal_bot/latest`。历史基线、上一个编号版本、日常出战选择和正式选择是四个独立概念。

首次运行 `historical_league.py` 在本地官方示例引擎上完成 V100–V421 循环赛。322 个版本两两相遇，每对版本在十图换边各打一局，共 1,033,620 局，每版 6,420 局。胜计 1 分，平计 0.5 分，负计 0 分。同分比较平均塔血差、平均获胜用时，再按版本号从小到大。赛程未完时，各版对手和地图分布不同，临时排名不能作为基线。

每个版本有独立的决策状态。同行动的对局共享战场，任一方指令分歧时分开推进。历史 V403 第 80–160 帧附带调试字符串，本地适配器只对它去掉 `debug` 字段，保留所有控制指令。赛程按批写入 SQLite。中断后再次运行原命令可接续。需要暂停时在运行目录创建名为 `stop` 的文件，当前批结束后停下，续跑前移走该文件。

```powershell
python -X utf8 -u semifinal_bot/tools/historical_league.py --workers 20
python -X utf8 semifinal_bot/tools/watch_local_tournament.py --run-dir .local/semifinal/tournament-v100-v421-final --once
```

第二条只查进度。去掉 `--once` 可在另一个终端持续查看。完整校验通过后将冠军写入 `semifinal_bot/baseline.json` 并首次复制到 `latest/`，已有开发目录保持原样。详细赛果保存在运行目录的 `report.md`。基线固定，后续候选无需重跑全量赛。

每次看完天梯回放后在 `latest/` 修改。下列命令将改动保存为下一个编号并单独编译、打包、对练。每个对手 20 局，分别胜多负少才可以上传。同一版本同时是基线和上一版时只打一次。平局单列。V422 的上一版为 V421。

```powershell
$candidate = python -X utf8 semifinal_bot/tools/versioning.py snapshot
if ($LASTEXITCODE -ne 0) { throw '未创建快照' }
python -X utf8 semifinal_bot/tools/compare_previous.py $candidate
if ($LASTEXITCODE -ne 0) { throw '未通过对练' }
```

打包路径为 `.local/semifinal/build/semifinal-vNNN.zip`。上传时重新读取该包对应的逐局结果，检查源码、程序、引擎及 SHA-256。挑战前核对官网候选的压缩包摘要。一次只发一组，赛后在[日常前五挑战](日常前五挑战.md)记下阵营、地图、攻塔先后手和关键帧。后续主要依据天梯回放改动。

当前源码结构见[代码结构](代码结构.md)。V355 是从 V354 拆分的结构重构版，`bot.hpp` 从 4171 行缩为 479 行，按核心调度、交火、移动、拆塔和协同分类保存实现。战术行为保持不变，尚未上传官网。日常出战使用官网当前选定的提交，可以选用最新通过本地门槛的候选，不再固定 V350。

V356 在 V355 的目录结构上修复近战双发目标进入草丛后的跟踪中断，只在已启动双发、目标最后可见不超过 2 帧时延续瞄准。完整系列的线上验收和局限见[日常前五挑战](日常前五挑战.md)。

V357 在敌塔长护盾期间增加装填末段的近敌预瞄，保留转回塔方向所需时间。候选提交 1649，实际线上结果见同一记录。当时日常与正式选择均为 V350／1606。

V358 增加可见贴身阻挡时的脱困，模拟敌车停车、追击和沿车身方向持续前进或倒车，避免把碰撞导致的静止误判成敌车没有移动指令。仅在突击已受阻、没有当前攻塔射线时介入。定向检查通过，线上结果见[日常前五挑战](日常前五挑战.md)。

V359 在开场识别同行的敌突击与重装，让侦察按地形预测突击的移动并提前截击。已有攻塔射线或绕墙后可较快拆塔时保留拆塔，截击有时间上限，继续使用原开火与避弹模块。候选为 1657，线上系列验收见同一记录。

V360 为月下回廊蓝方和悬空平台红方增加突击分流进场路线，保留原开火、避弹和接触脱困。候选为 1659。新增路线只在开局、尚未伤塔且没有近身阻挡时生效。定向检查与线上验证分别记录在[日常前五挑战](日常前五挑战.md)，日常和正式选择仍保持 1606。

V361 让重装在开场遇到同行的侦察和重装时，先估算绕行和首次伤塔时间，再决定是否提前打一发越墙炮。候选为 1664。定向测试见 `tools/test_crossing_barrage.py`，线上结果见[日常前五挑战](日常前五挑战.md)。

V362／1667 使用 `coordination/paired_gate.hpp` 让突击和重装分工拆除双闸，侦察沿中间通道推进。两侧破门与五段短回放对照见 `tools/test_paired_gate.py`。候选只在主动挑战入队时临时使用，防守仍为 V350／1606。

第 4 轮的全部 100 个小局败局及逐局回放入口见[正式测评败局复盘](第4轮正式测评败局复盘.md)。覆盖 26 个对手，包括赢下系列中的小局失利。事件时间线和关键帧分析与完整视频播放分开记录。

## 目录

- `v0/` 是基础策略入口，`v1/` 开启三车协同，两者使用 `common/bot.hpp`。
- `v2/` 是独立保存的策略源码，增加车辆碰撞绕行和重装近距离炮击。
- `v3/` 在 V2 基础上增加可射击目标选择、敌方炮线预判、交战侧移和持续停滞脱困。
- `v4/` 保留 V3 的交火与移动改进，按当前选中目标的距离决定是否离塔转火，并在敌方进入己塔火力窗口时安排一到两车协同回防。
- `v5/` 撤销 V4 的双车提前回防，沿用 V3 单车回防，并让离塔交火条件使用实际选中目标的距离，避免因近处有敌人却转火到远处目标而偏离拆塔任务。
- `v6/` 基于 V1 实现共享目的地的三车寻路，考虑防御塔锁血后的游戏内击退机制，并在有车辆能够有效攻击敌塔时保持一个拆塔任务。
- `v7/` 从 V5 延伸。直射车检查塔的可见边缘和遮挡物，重装利用溅射从击退范围外拆塔。车辆按炮弹实际到达时刻留弹，护盾结束即可接续伤害。
- `v8/` 在 V7 上调整回防分工。已经能命中敌塔的车继续拆塔，其余车辆根据敌人的攻塔射线和预计拦截时间选定回防目标，接近拆塔位置的车辆提前保留装填。
- `v9/` 的重装按抵达敌塔射程所需的时间留弹。重装和突击选拆塔站位时会检查敌车的射程、墙体遮挡和当前炮口方向。
- `v10/` 将尚可拆除的掩体计入寻路。突击与重装分别攻击能缩短队伍路线的门板，地图更新后重新选路。
- `v11/` 在整条推进路线上考虑坦克占位、对方装填和炮弹到达时间。V12 同时使用这套移动逻辑。
- `v12/` 从线上胜局中提取早期连续对塔开火的位置与进场路线。三车按所在地图、阵营、通行情况和敌车火力选择站位。
- `v16/` 沿用 V15 的开场轨迹。车辆在拆塔射线外受阻时尝试沿墙滑行，并在移动决策中识别己方已经发射的重装炮弹。
- `v20/` 包含 V17 的塔盾开火协调、V18 的拐角寻路和 V19 的回防收益估算。侦察车在抵达拆塔位置前可以掩护推进队友。服务器提交编号为 `291`。
- `v21/` 的三辆车沿同一场线上胜局的路线进场，覆盖十张图。每张图的来源标在 `team_approaches.hpp`。服务器提交编号为 `297`。
- `common/picojson.h` 是提交包使用的 JSON 库。
- `testdata/maps.json` 保存官方十张复赛地图的初始数据。
- `tools/build.py` 编译并生成提交包。
- `tools/versioning.py` 复制版本并更新清单中的所有编译单元，同时比较各 C++ 文件的变化。
- `tools/compare_replay_outputs.py` 将同一份缓存回放逐帧输入两个已编译版本，用于检查代码重构是否改变动作。
- `tools/site_ops.py` 操作提交、版本对练和普通 PvP 约战。
- `tools/analyze_replays.py` 汇总每局和所有完赛小局的胜负、塔耐久、开火、命中事件及敌车附近的静止时间。
- `tools/review_evaluation.py` 读取已公布的正式测评结果，按系列下载回放。逐组改动和局部验证见[日常前五挑战](日常前五挑战.md)。
- `tools/tower_timeline.py` 从官网逐局播放器读取首次伤塔、解盾至下次掉血的间隔和挡弹次数。
- `tools/local_match.py` 使用已下载的官方示例引擎执行本地调试。

## 正式测评回放

在仓库根目录运行。第一条只查最新成绩。第二条下载指定轮次中输掉的系列，保留系列中所有小局。需要完整检查本队输掉的每一小局，包括最终赢下系列时的败局，使用第三条。最后一条按对手当轮名次筛选，不能与败局选项同用。

```powershell
python -X utf8 semifinal_bot/tools/review_evaluation.py
python -X utf8 semifinal_bot/tools/review_evaluation.py --round 3 --losses
python -X utf8 semifinal_bot/tools/review_evaluation.py --round 3 --all-losses
python -X utf8 semifinal_bot/tools/review_evaluation.py --round 3 --ranks 1 6
python -X utf8 semifinal_bot/tools/evaluation_losses.py --round 3 --markdown
```

逐帧缓存位于 `.local/semifinal/review/`，统计结果保存在 `.local/semifinal/evaluation-reviews/`。`evaluation_losses.py` 从官网结果索引和完整回放缓存生成逐场败局表，按系列结果分组。它会检查漏下载、帧缺失和回放比分不符。塔差为本队减对手。朝塔开火按方向估计。接触时长为前 190 帧内本方突击和对方侦察均存活、间距不超过 1.35 格的帧数。

局部测试使用已下载的官方示例引擎。第二个脚本的完整回放用例依赖本队日常系列缓存，缺少回放时会标记跳过。

```powershell
python -X utf8 semifinal_bot/tools/test_crossing.py -v
python -X utf8 semifinal_bot/tools/test_daily_replays.py -v
```

## 构建

在仓库根目录执行，环境需提供 `g++` 和 Python。生成文件保存在 `.local/semifinal/build/`。

查看当前日常出战提交可用 `site_ops.py status`。官网在榜单挑战入队时锁定双方版本，之后切换日常出战不会改变该系列。赛果与版本对应关系见[线上验证记录](复赛策略与验证记录.md)。

```powershell
python semifinal_bot/tools/build.py v20
```

压缩包为 `.local/semifinal/build/semifinal-v20.zip`。每个版本通过根目录下的 `submission.json` 指定 C++ 入口。省略版本参数时构建编号最新的版本。

V355 保持 `main.cpp` 为唯一编译入口，`strategy.hpp` 汇集实现，`bot.hpp` 只保留状态和方法声明。各实现头文件自行包含 `bot.hpp` 并声明 `zcy` 命名空间，修改时直接定位对应职责目录。更早版本保持原样，便于复盘和比较。

```text
v355/
├── main.cpp          进程入口
├── strategy.hpp      实现头文件汇集
├── types.hpp         JSON 工具、几何和战斗数据类型
├── bot.hpp           Bot 状态和方法声明
├── core/             观测、几何和决策调度
├── combat/           敌车瞄准、威胁和开火
├── navigation/       寻路、驾驶、避弹和脱困
├── siege/            拆塔站位、锁血阶段和齐射
├── coordination/     侦察牵制、协同和回防
├── data/             路线及站位表
└── submission.json   唯一编译入口清单
```

部分 `data/` 表由对应的 `tools/export_*.py` 脚本从回放生成，路径保持不变。V355 通过 `types.hpp` 在 `zcy` 命名空间内包含这些数据头文件。新增战术实现放入相应目录，并加入 `strategy.hpp`。V99 等历史多编译单元版本仍由构建工具支持，额外 `.cpp` 必须列入清单的 `sources`。

创建后续版本时，可以使用 `python semifinal_bot/tools/versioning.py copy v355 v356`。脚本会递归复制全部文件，并将入口与各编译单元路径更新为新版本。目标版本已存在时脚本会停止，避免覆盖现有代码。修改策略后再执行 `build.py` 编译打包。复制与差异检测的回归检查可用 `python semifinal_bot/tools/test_versioning.py`。

比较重构前后的动作时，先编译两个版本，再将已缓存的官网回放传入比较脚本。下面的示例比较指定系列的四场回放，默认分别以红蓝双方运行。

```powershell
python semifinal_bot/tools/build.py v98 v99
python semifinal_bot/tools/compare_replay_outputs.py v98 v99 '.local/semifinal/review/<比赛ID>-[1234].json'
```

脚本对同一帧给两个进程完全相同的输入，并统计输出不同的帧数。回放缓存来自观战画面，和比赛时的队伍观测有差异，比较结果可用于检查行为是否一致，不能用于评估策略胜率。比赛前仍须在线上确认编译与运行状态。

## 官网操作

脚本依赖 Python 的 `requests`。每次操作后检查返回结果和当前提交状态。

```powershell
python -X utf8 semifinal_bot/tools/site_ops.py status
python -X utf8 semifinal_bot/tools/site_ops.py upload zcy-semifinal-v5-rebuild .local/semifinal/build/semifinal-v5.zip
python -X utf8 semifinal_bot/tools/site_ops.py practice <提交编号>
python -X utf8 semifinal_bot/tools/site_ops.py official <提交编号>
```

`practice` 设置日常出战版本，`official` 由队长提交正式测评版本。两者独立，正式测评按官网赛程锁版。每次执行 `upload`，脚本都会比对本地包与官网提交的 SHA-256 和入口，自动切到该提交并回读核验日常与正式选择。重复执行同一包会复用已有提交，可用于上传成功但切换中断后的恢复。已入队系列沿用入队时锁定的版本。

### 主动挑战后恢复 V350

`challenge` 先查名次、额度、锁定与冷却，再临时选择候选。切换前记录当前日常出战提交，官网接受入队后立即恢复并查询确认该提交，无须等 BO11 结束。入队被拒、网络超时和 Ctrl+C 也会执行恢复。挑战 POST 只发送一次，超时后先查询官网，避免重复消耗额度。手动指定其他版本时，可用 `practice <提交编号>` 设为新的日常出战。

本队已在前五，继续向前验证可用 `--goal-rank 1`。对手仍须在前五且高于本队，参数中的提交编号是候选编号。

```powershell
uv run --offline --with requests --with websocket-client python -X utf8 semifinal_bot/tools/site_ops.py challenge <候选提交编号> <对手队伍编号> --goal-rank 1
uv run --offline --with requests --with websocket-client python -X utf8 semifinal_bot/tools/site_ops.py status
```

切换过程和服务器回执保存在 `.local/semifinal/daily-submission/last.json`。本机多个挑战入口通过文件锁串行操作。恢复 PUT 可以重试，并用官网查询确认结果。强杀进程、断电或持续断网时无法保证立即恢复，下次挑战启动会先恢复上次未完成的切换。也可单独执行恢复命令，它不会发起或重复挑战。

```powershell
uv run --offline --with requests --with websocket-client python -X utf8 semifinal_bot/tools/site_ops.py restore-defense
```

复测时优先第五轮前五中输掉系列的对手，然后是该轮其余系列败局，最后是其他败局。各组内部按[复赛日常 Elo 榜](https://tank.dian.org.cn/semifinal/rankings)从高到低，跳过不可挑战或已主动达标的队伍。查询和入队都带 `--round-five-first`。脚本在临时换版前和入队前再次检查；若优先目标变动，会中止并恢复 V350。

每组结束后先核对回执、登记实际出战提交、人工复盘和改版，再从榜首重新检查。完整 BO11 需主动赢到 6 胜且至多 3 负，6 比 4、6 比 5 和 V350 被动应战不计主动达标。

```powershell
python -X utf8 semifinal_bot/tools/site_ops.py retest-order --round-five-first
uv run --offline --with requests --with websocket-client python -X utf8 semifinal_bot/tools/site_ops.py challenge <候选提交编号> <败局对手编号> --retest-loss --round-five-first
uv run --offline --with requests --with websocket-client python -X utf8 semifinal_bot/tools/loss_retests.py
uv run --offline --with requests --with websocket-client python -X utf8 semifinal_bot/tools/loss_retests.py <已结算比赛编号> --submission <实际锁定提交编号>
```

目标清单在 `loss_retest_targets.json`，逐组成绩保存在忽略提交的 `.local/semifinal/loss-retests/progress.json`。清单包含第 4 轮有小局失利的 26 队，以及前几轮正式或近期日常曾输掉整组的另外 5 队。统计按队伍去重，V350／1606 单列为防守成绩。仅统计本轮复测登记过的完整系列。历史正式胜场可供参考。

从 R2K4RL 起，主动挑战回执按房间码保存在 `.local/semifinal/daily-submission/<房间码>.json`，登记时自动核对提交编号和对手。更早的系列及被动应战仍需核对实际出战，不能把恢复后的 V350 记为主动候选。

这些操作不更换正式测评版本。Git 仅本地 commit，暂不 push。脚本测试使用模拟请求，测试不会消耗线上额度。

```powershell
python -X utf8 semifinal_bot/tools/site_ops.py self-play <提交编号1> <提交编号2>
python -X utf8 semifinal_bot/tools/site_ops.py room <房间码>
python -X utf8 semifinal_bot/tools/site_ops.py match <提交编号>
python -X utf8 semifinal_bot/tools/site_ops.py opponents
python -X utf8 semifinal_bot/tools/site_ops.py invite <提交编号> <对手队伍编号>
python -X utf8 semifinal_bot/tools/site_ops.py cancel <请求编号>
```

本队版本对练直接开始。普通 PvP 约战需要匹配成功或对方接受邀请，赛果用于练习。比赛结束后，自对练回放可直接下载。外队练习的逐帧回放需要先申请并得到对方同意。

单局官方人机房可指定提交和地图编号。在选手中心进入脚本返回的房间并点击「开始」，三车均交给策略。日常积分挑战使用两队当时的日常出战版本，对方离线也能开打。脚本在排队前核对己方提交、双方名次与占用状态，官网结算一整组 BO11 后更新 Elo。[选手中心](https://tank.dian.org.cn/team) · [日常积分榜](https://tank.dian.org.cn/semifinal/rankings)

```powershell
python -X utf8 semifinal_bot/tools/site_ops.py pve <提交编号> <地图编号>
python -X utf8 semifinal_bot/tools/site_ops.py rankings
python -X utf8 semifinal_bot/tools/site_ops.py challenge <候选提交编号> <对手队伍编号>
python -X utf8 semifinal_bot/tools/review_ranked.py <已结算的房间码或32位比赛ID>
python -X utf8 semifinal_bot/tools/tower_timeline.py <回放链接中的32位比赛ID> 1 2
python -X utf8 semifinal_bot/tools/compare_replay_opening.py <比赛ID> v16 v20 --games 1 3 6
```

时间线工具依赖 `websocket-client`。局号从 1 开始。每次连接一个官方播放器，只汇总事件。同一护盾结束后仍未观察到塔掉血时，对应间隔为 `null`。

逐组复盘工具可在房间码后指定小局号，如 `review_ranked.py CXR8QR 1 5`。输出按当局红蓝方列出首次伤塔、三次锁血和各车型的首次朝塔开火帧。10 帧等于 1 秒。朝塔开火按实际开火事件、射程和炮口朝向估算。近距离掉血统计的是 4 格内有敌车时的血量损失。逐帧回放暂不可读时工具会重试，将仍缺少的局号和错误保留在结果中。

V47 起保留了从已知房间启动的历史逐组迭代工具。当前要求每组由助手亲自复盘，不运行无人值守的连续挑战。以下命令仅供维护参考，提交参数指候选提交。日常切换以当前用户选择为准，挑战脚本应恢复切换前的日常提交，归档只做本地 commit。

```powershell
python -u -X utf8 semifinal_bot/tools/iterate_ranked.py --after <房间码> --submission <当前提交编号>
Get-Content .local/semifinal/ranked-iterations/events.jsonl -Encoding utf8 -Tail 10 -Wait
```

每组结算后，程序保存各局的攻塔与受压统计，重新学习突击进场路线和三车锁血前后的射击站位，并将改变的路线、站位条目数写进日志。若学习结果没有改变实际动作选项，程序结束并报告需要手动修改 C++。新版本各自编译打包，官网 SHA-256 和日常版本核验均通过后才发起下一组。候选对手须排名更高、有近期胜例且额度可用。完整报告保存在 `.local/semifinal/ranked-iterations/<比赛ID>.json`。在该目录创建空文件 `stop` 可阻止后续自动发起，已经入队的系列由官网结算。

已有待合入的本地 C++ 策略时，恢复运行可加 `--base-version v60`。下一版保留该版本的 C++ 决策，重新用线上回放导出突击路线和射击站位。登录或查询遇到短暂故障时，脚本延长重试间隔，期间仍可用 `stop` 停止。

有挑战排队期间切换过版本时，可以用开场比对工具核对归属。先编译要比较的版本。工具用已下载的官方示例引擎重放开局，到双方可能接触时截止，输出各候选与线上轨迹的平均及最大位置误差，单位为格。多个候选的开局完全一致时，需要结合其他地图或服务器回执辨别。

```powershell
python -X utf8 semifinal_bot/tools/site_ops.py download-request <房间码>
python -X utf8 semifinal_bot/tools/site_ops.py download <房间码>
python -X utf8 semifinal_bot/tools/analyze_replays.py .local/semifinal/practice-<房间码>.zip
```

回放输出的 `sides` 按每局的红方 `0`、蓝方 `1` 显示，系列赛中双方会换边。末行按队伍或版本名称汇总完赛小局。`tank_hits_per_100_shots` 是每百次发射对应的命中敌车事件数，重装范围伤害和散射弹可能产生多个命中事件。BO11 的累计实际伤害以官网回执为准，统计的是敌方坦克伤害。塔耐久决定小局胜负。

## 本地调试

将官方示例包解压至 `.local/semifinal/example/`，编译后可使用示例引擎运行一局。此命令中的 `--map` 接受官方地图编号。

```powershell
python semifinal_bot/tools/local_match.py --left .local/semifinal/build/v2.exe --right .local/semifinal/build/v1.exe --map 0
```

示例引擎和线上练习均用于验证策略运行及对局表现。正式全量测评由平台按照锁版时所选版本运行。[选手手册](https://tank.dian.org.cn/semifinal/docs#guide)
