# 新手教程

使用 Python 和 SeedCup SDK 在本地调试策略，或连接比赛服务器进行在线练习。

## 1. 准备示例

从[选手中心](/team)下载 Python 示例 ZIP，解压到一个工作目录。进入含 `my_bot.py` 的目录。文件里的 `MyBot` 是控制坦克的类。

只想试试上传流程时，可以保留原始示例 ZIP，操作见[选手手册](选手手册.md)。

## 2. 安装 SDK

正式评测使用 Python 3.12。本地开发也可以使用 Python 3.10 及更新版本。
先登录比赛站，在选手文档下载 SDK 安装包，并把下载的 wheel 放到工作目录。

### 用 uv

在工作目录还没有 `pyproject.toml` 时，先运行 `uv init --bare`。然后安装并运行：

```bash
uv add ./seedcup-0.4.5-py3-none-any.whl
uv run seedcup-local my_bot.py:MyBot
```

`uv init` 建立项目，`uv add` 创建虚拟环境并安装 SDK。当前终端没有激活虚拟环境时，用 `uv run` 启动 SDK 命令。

### 用 Python 虚拟环境

先在工作目录执行 `python -m venv .venv`，macOS 和 Linux 也可用 `python3`。然后激活环境。

| 系统 | 激活命令 |
| --- | --- |
| Windows PowerShell | `.\.venv\Scripts\Activate.ps1` |
| macOS、Linux | `source .venv/bin/activate` |

```bash
python -m pip install ./seedcup-0.4.5-py3-none-any.whl
seedcup-local my_bot.py:MyBot
```

没有网络时，从选手中心的 SDK 离线包取出 wheel，运行 `python -m pip install --no-deps seedcup-0.4.5-py3-none-any.whl`。本地对战和回放可立即使用，在线练习需要另装 `websockets`。

## 3. 看懂输出

`my_bot.py:MyBot` 指定文件和其中的类。工具在本机同时运行游戏引擎和 SDK 自带的入门人机。默认使用 3 张地图，每张分别打一次红方、蓝方。

- 比分按本方、对手的顺序显示。汇总行显示平均单局分。
- `命中 10/10` 表示共发射 10 次，命中 10 次。
- `违规 0` 表示该局没有记录到动作格式错误。
- 单局用时是游戏内时间，最后一行的总耗时是电脑实际计算时间。因为本地工具加速运行，几十秒的对局可能很快算完。

需要回看画面时，在当前命令后加 `--watch`：

```bash
uv run seedcup-local my_bot.py:MyBot --watch
```

## 4. 修改一次策略

打开 `my_bot.py`，找出 `decide(self, obs)`。它读取当前观测，每次返回三个动作值。可以在方法内取得 `me` 后插入下面两行，确认策略收到第一帧。

```python
        if obs["frame"] == 0:
            print(f'帧 0 位置 {me["x"]}, {me["y"]}')
```

在文件顶部的导入语句后添加角度容差，将开火条件中的 `abs(diff) < 5` 改为 `abs(diff) < FIRE_ANGLE`，对比命中率变化。提交前可删除调试输出。字段和取值见[接口协议](接口协议.md)。

```python
FIRE_ANGLE = 3
```

修改前复制一份 `old_bot.py`。在相同的地图种子上对比改动前后的结果：

```bash
uv run seedcup-local old_bot.py:MyBot --seed 42 --maps 10 -q
uv run seedcup-local my_bot.py:MyBot --seed 42 --maps 10 -q
```

建议用回放检查有代表性的败局，再换几批地图复测。一次模拟的胜率主要用于调试。

## 5. 连接比赛服务器

先在[报名站](https://seedcup.dian.org.cn/)完成赛事报名和组队，确认自己是队长。
在 `my_bot.py` 所在目录运行，把 `YOUR_STUDENT_ID` 换成队长学号。

```bash
uv run seedcup-client my_bot.py:MyBot --server wss://tank.dian.org.cn --username YOUR_STUDENT_ID
```

已经激活 Python 虚拟环境时，可直接运行 `seedcup-client` 开头的部分。根据终端提示输入报名密码并回车，输入时终端不会显示字符。看到「已登录，等待对局」后，保持终端运行，到[选手中心](/team)的「自建房」选择「快速测试房间」开始练习。若要在服务器上运行已上传的版本，可选择「评测模式房间」。

## 6. 提交前检查

- `seedcup-local：未找到命令` 时，检查是否完成 `uv add`，并使用 `uv run`。
- 报找不到 `my_bot.py` 时，先进入解压后的策略目录，或改为该文件的实际路径。
- 报找不到 `MyBot` 时，核对文件中的类名与冒号后的名称。
- 本地跑通后，按[选手手册](选手手册.md)打包和提交。正式成绩请在[正式排行榜](/rankings)查看。初赛总积分见[实时看板](/)右侧。
