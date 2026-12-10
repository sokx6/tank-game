# 复赛三车策略

本目录实现复赛 C++17 策略，按帧控制侦察、突击和重装坦克。每局以摧毁敌方防御塔为目标，超时比较塔耐久。策略使用共享视野、地图寻路、敌车预测和来弹风险评估，在本方防御塔受到威胁时安排一车回防。复赛赛制和动作协议以官方文档为准。[赛制规则](https://tank.dian.org.cn/semifinal/docs#rules) · [接口协议](https://tank.dian.org.cn/semifinal/docs#protocol)

各版的线上验收、候选选择及正式测评安排见[复赛策略与验证记录](复赛策略与验证记录.md)。

## 目录

- `v0/` 是基础策略入口，`v1/` 开启三车协同，两者使用 `common/bot.hpp`。
- `v2/` 是独立保存的策略源码，增加车辆碰撞绕行和重装近距离炮击。
- `v3/` 在 V2 基础上增加可射击目标选择、敌方炮线预判、交战侧移和持续停滞脱困。
- `v4/` 保留 V3 的交火与移动改进，按当前选中目标的距离决定是否离塔转火，并在敌方进入己塔火力窗口时安排一到两车协同回防。
- `v5/` 撤销 V4 的双车提前回防，沿用 V3 单车回防，并让离塔交火条件使用实际选中目标的距离，避免因近处有敌人却转火到远处目标而偏离拆塔任务。
- `v6/` 基于 V1 实现共享目的地的三车寻路，考虑防御塔锁血后的游戏内击退机制，并在有车辆能够有效攻击敌塔时保持一个拆塔任务。
- `common/picojson.h` 是提交包使用的 JSON 库。
- `testdata/maps.json` 保存官方十张复赛地图的初始数据。
- `tools/build.py` 编译并生成提交包。
- `tools/site_ops.py` 操作提交、版本对练和普通 PvP 约战。
- `tools/analyze_replays.py` 汇总每局和所有完赛小局的胜负、塔耐久、开火、命中事件及敌车附近的静止时间。
- `tools/local_match.py` 使用已下载的官方示例引擎执行本地调试。

## 构建

在仓库根目录执行，环境需提供 `g++` 和 Python。生成文件保存在 `.local/semifinal/build/`。

当前通过版本对练选中的日常出战为 V5（提交 66），以 6 比 2 击败 V1。V6 为实验候选。

```powershell
python semifinal_bot/tools/build.py v5
```

压缩包为 `.local/semifinal/build/semifinal-v5.zip`。每个版本通过根目录下的 `submission.json` 指定 C++ 入口。省略版本参数时构建编号最新的版本。

## 官网操作

脚本依赖 Python 的 `requests`。每次操作后检查返回结果和当前提交状态。

```powershell
python -X utf8 semifinal_bot/tools/site_ops.py status
python -X utf8 semifinal_bot/tools/site_ops.py upload zcy-semifinal-v5-rebuild .local/semifinal/build/semifinal-v5.zip
python -X utf8 semifinal_bot/tools/site_ops.py practice <提交编号>
python -X utf8 semifinal_bot/tools/site_ops.py official <提交编号>
```

`practice` 设置日常出战版本，`official` 由队长提交正式测评版本。两者独立，正式测评按官网赛程锁版。

```powershell
python -X utf8 semifinal_bot/tools/site_ops.py self-play <提交编号1> <提交编号2>
python -X utf8 semifinal_bot/tools/site_ops.py room <房间码>
python -X utf8 semifinal_bot/tools/site_ops.py match <提交编号>
python -X utf8 semifinal_bot/tools/site_ops.py opponents
python -X utf8 semifinal_bot/tools/site_ops.py invite <提交编号> <对手队伍编号>
python -X utf8 semifinal_bot/tools/site_ops.py cancel <请求编号>
```

本队版本对练直接开始。普通 PvP 约战需要匹配成功或对方接受邀请，赛果用于练习。比赛结束后，自对练回放可直接下载。外队练习的逐帧回放需要先申请并得到对方同意。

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
