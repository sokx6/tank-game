# 复赛新手教程

准备 Python **3.10 或更高版本**。以下用 Python 示例走一遍「离线试跑 → 修改策略 → 官网调试 → 打包提交」。

## 1. 下载并离线试跑

下载[复赛策略模板 ZIP](/semifinal/docs/example.zip)和 [SDK 安装包](/sdk/seedcup-0.5.0-py3-none-any.whl)。解压模板，把安装包放在 `run.py` 所在目录，再打开终端执行下列命令。从初赛升级时请使用同一个 Python 环境。

```bash
python --version
python -m pip install --upgrade ./seedcup-0.5.0-py3-none-any.whl
seedcup-local run.py:decide --semifinal --map 0
```

`--map 0` 对应喻家山·梧桐道，1 至 9 对应其余固定地图。终端会输出胜负及双方塔的剩余耐久，离线示例操控红方。直接执行 `python run.py zone --map 0` 也可试跑，无需安装依赖。[地图预览](/semifinal/docs/maps) · [地图资料 ZIP](/semifinal/docs/maps.zip)

## 2. 修改一次策略

打开 `run.py` 找到 `decide(frame, field, side)`。它会在每个逻辑帧读取本队观测，返回以己方坦克 ID 为键、`Action` 为值的字典。遍历 `frame["tanks"]` 时，先选出本队且仍存活的坦克。再分别决定移动、瞄准、开火和技能。用 `side` 识别己方，用 `role` 区分三种坦克，用当局 `id` 提交动作。

例如，在示例原有循环中为本车的技能决策加入这一行。

```python
use_shield = tank["role"] == "scout" and tank["skill_ready"] and tank["hp"] <= 45
```

将 `use_shield` 传给侦察车的 `Action(skill=...)`，保留示例中车体移动和炮口瞄准参数。用同一张地图试跑修改前后的版本，查看塔耐久和胜负，再换一张地图验证。这个例子只演示读字段和发动作，更完整的输入输出见[接口协议](/semifinal/docs#protocol)。

同一个 `decide` 可以离线试跑、连入官网调试房，也可以随源码 ZIP 上传。混合房中，继续为三辆车出动作即可，服务端会逐车选用键鼠或策略动作。[混合接管动作规则](/semifinal/docs#protocol/section-1-1)

## 3. 把本地策略接到官网房间

1. 登录[选手中心](/team)，在「接入比赛服务器」选择联调地图，点击「准备联调」。
2. 在包含 `run.py` 的目录运行连接命令。把示例中的房间码和账号换成自己的，或直接复制「接入比赛服务器」生成的命令。

```bash
seedcup-client run.py:decide --server wss://tank.dian.org.cn \
  --room ABC234 --username team001
```

终端会提示输入密码。省略 `--username` 时也会提示输入账号。请使用准备联调时的网站登录账号。连接成功后自动开局，本机策略操控本队三辆坦克，可点击「查看联调对局」同步观看。复赛调试房打一局后退出。

初赛仍可使用 `seedcup-client my_bot.py:MyBot --server wss://tank.dian.org.cn --username team001`。复赛策略入口为 `decide(frame, field, side)`。如果使用模板自带的连接脚本，安装 `websockets>=12` 后可执行 `python sdk.py --room ABC234`。

- **找不到文件。** 回到含 `run.py`、`sdk.py` 和 `arena/` 的解压目录运行。
- **找不到 `seedcup-client`，或提示不识别 `--room`。** 在当前 Python 环境安装上方的 0.5.0 安装包。使用 `sdk.py` 的选手可先检查同一环境是否已安装 `websockets`。
- **房间无法加入。** 核对房间类型、房间码和开房账号。房间已关闭时重新开房。

## 4. 打包、上传与换版

保留示例的 `submission.json`、`run.py`、`arena/` 以及自己新增且运行必需的源码，压缩为 ZIP。压缩包根目录或唯一外层目录内应能找到 `submission.json`。请遵守[源码包要求](/semifinal/docs#protocol)。

队长或队员在[选手中心「作品提交」](/team#semifinalSubmission)上传，保存后可点击「设为日常出战」。晋级队伍由队长在[赛程](/semifinal/schedule)标出的锁版时间前点击「提交正式测评」，并核对「正式测评版本」。
