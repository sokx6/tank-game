# 复赛接口协议

离线示例、官网本地 SDK 调试房和 Python 正式测评共用 `decide(frame, field, side)`。C++ 使用逐行 JSON，见[正式测评运行协议](/semifinal/docs#protocol/section-6)。

## 1. Python 策略入口

入口每帧接收本队观测、当局地图和当前阵营，返回 `dict[int, Action]`。字典键是当前局的坦克 ID。每帧可分别给三辆车发送指令，未返回动作的坦克按无指令处理。地图坐标以格为单位，向右和向下分别为 x、y 正方向。

下面的例子让存活己方坦克朝最近的已发现敌车瞄准开火。没有可见敌车时，该车本帧不下指令。

```python
import math

from arena import Action


def decide(frame, field, side):
    actions = {}
    enemies = [
        t for t in frame["tanks"]
        if t["side"] != side and t["hp"] > 0
    ]
    for tank in frame["tanks"]:
        if tank["side"] != side or tank["hp"] <= 0 or not enemies:
            continue
        def distance_to(target):
            return math.hypot(
                target["x"] - tank["x"],
                target["y"] - tank["y"],
            )
        enemy = min(enemies, key=distance_to)
        dx, dy = enemy["x"] - tank["x"], enemy["y"] - tank["y"]
        distance = math.hypot(dx, dy)
        if tank["role"] == "heavy" and not 1 <= distance <= 9:
            continue
        actions[tank["id"]] = Action(
            aim=math.atan2(dy, dx),
            fire=True,
            range=distance if tank["role"] == "heavy" else None,
        )
    return actions
```

BO11 会换边。每局以收到的 `side` 和当局坦克 ID 为准。视野外的敌车不会出现在本队观测里，通过热成像发现的敌车会出现。

策略输入只提供红蓝阵营、坦克 ID、地图和本队观测。SDK 和正式测评均不提供对手队名、队伍账号或其他跨局身份标识。

### 混合接管如何分配动作

支持混合操控的房间中，策略每帧仍收到本队观测，可以为全部存活己方坦克返回动作。服务器逐车分配控制权，有有效键鼠指令的坦克用键鼠动作，其余用开局时固定的日常出战版本。未设置日常出战版本时，未被手动控制的坦克由官方人机接管。日常策略主动省略某辆车的动作时，该车按无指令结算。

把读文件和载入固定数据放在初始化阶段。可复用网格、寻路等地图计算，收到地图更新时再重建相关缓存。每帧只做当下需要的决策，避免在 `decide` 里读盘、联网或逐帧输出大量日志。正式测评沿用同一份输入输出协议，各车的动作全部由锁版策略提供。

[下载复赛 Python 策略模板](/semifinal/docs/example.zip) · [离线试跑与官网调试](/semifinal/docs#tutorial)

## 2. 地图与每帧观测

### 2.1 地图 `field`

| 字段 | 含义 |
| --- | --- |
| `name`、`width`、`height` | 地图名称、宽度和高度。边界以当局字段为准 |
| `walls`、`voids`、`grass` | 实墙、挡车地形、草丛。每项是 `[x, y, 宽, 高]`，x、y 为左上角坐标 |
| `spawns` | 出生点，条目包含 `x`、`y` 和 `side` |
| `supply_points`、`resource_points` | 普通补给点、红蓝补给站坐标。每项是 `[x, y]`，补给站按红、蓝顺序列出 |
| `cover`、`cover_revision` | 有可拆掩体的地图提供。掩体含 `id`、`rect`、`hp`、`max_hp`，拆除后地图版本变化，该段墙体从 `walls` 移除 |

选手可从[复赛地图资料 ZIP](/semifinal/docs/maps.zip)读取初始地图的 `maps.json`。`id` 与 SDK 选图编号一致，`towers` 为防御塔位置，`spawns` 为坦克出生及重生位置，`backup_spawns` 为旧版地图兼容标记。可拆掩体的实时状态以对局消息为准。

### 2.2 对局状态 `frame`

| 字段 | 含义 |
| --- | --- |
| `tick`、`hz`、`remaining` | 当前帧号、每秒帧数（10）和剩余秒数 |
| `tanks` | 所有己方坦克及已发现的敌方坦克 |
| `towers` | 按阵营列出的两个防御塔。含位置、`hp`、`max_hp`、`shield_ticks` 和剩余锁血次数 `locks` |
| `shots` | 可见直射炮弹，每项为 `[x, y, 阵营, 方向 x 分量, 方向 y 分量]` |
| `artillery` | 可见普通炮击预警，每项为 `[x, y, 落地剩余帧]` |
| `smoke_incoming`、`smoke_zones` | 烟雾弹预警 `[x, y, 落地剩余帧, 半径]`，烟区 `[x, y, 阵营, 剩余帧, 半径]` |
| `items` | 可见地面道具，每项为 `[x, y, 道具类型]`。类型为 `repair`、`thermal`、`guard`、`scatter`、`ricochet` |
| `resources` | 可见补给站，`id` 为 0（红）或 1（蓝），`hp` 与 `max_hp` 为耐久，`respawn` 为距激活或重生的秒数。耐久和重生秒数均为 0 时，该站已耗尽 |
| `events`、`result` | 本队可见的事件及小局结果。进行中 `result` 为 `null` |

`side` 为 0（红）或 1（蓝）。正常完赛时，先读取 `winner`，再按 `tower_hp` 和 `reason` 核对赛果。取消只提供 `cancelled`，应优先判断该字段。

```json
{"winner":0,"tower_hp":[150,0],"reason":"destroyed"}
{"winner":null,"tower_hp":[150,150],"reason":"time"}
{"cancelled":true}
```

### 2.3 单辆坦克字段

| 字段 | 含义 |
| --- | --- |
| `id`、`side`、`role` | 坦克 ID、所属阵营及兵种 `scout`、`assault`、`heavy` |
| `x`、`y`、`hp`、`max_hp` | 车体位置、当前生命和最大生命 |
| `angle`、`heading`、`turret_heading` | `angle` 是车身弧度值，另外两个字段为车身和炮塔朝向的角度值 |
| `reload`、`skill_ready`、`skill_cooldown` | 普通炮装填剩余帧数、技能是否可用、技能冷却剩余帧数 |
| `move_speed`、`boost_cooldown`、`respawn` | 当前满推杆速度（格/秒）、加速冷却（帧）、重生等待（秒） |
| `item`、`ammo`、`effects` | 持有道具、特殊弹药、仍有效的状态及剩余帧数。例 `effects.burst` 为第二发剩余帧数，`effects.thermal` 为热成像剩余帧数 |
| `shield_hp`、`guard`、`guard_hp` | 车身护盾剩余耐久（初始 80）、推进盾两端点 `[x1, y1, x2, y2]` 或空值、推进盾剩余耐久（初始 80） |
| `in_grass`、`thermal_revealed` | 己方坦克是否在草丛内、敌方坦克是否被本队热成像发现 |

技能冷却、道具、盾耐久和重生等细节主要供本队读取，处理可见敌车时请考虑相应字段缺省。10 帧为 1 秒，例 `reload=6` 表示约 0.6 秒后装填完成。

## 3. 动作 `Action`

| 字段 | 用法 |
| --- | --- |
| `x`、`y` | 用地图坐标方向控制行驶，联机动作的每个分量取 −1 至 1。SDK 会先按较大分量等比缩放 |
| `forward`、`turn` | 显式控制油门和转向，各取 −1 至 1。给出任一字段时以这组车身控制为准，缺省项取 0 |
| `aim` | 炮塔目标朝向，单位为弧度。通常用 `atan2(目标 y − 本车 y, 目标 x − 本车 x)` |
| `fire` | 请求普通开火，炮口对准且装填完成时发射 |
| `skill` | 侦察开盾、突击双发连射、重装发射烟雾弹。突击首发、重装烟雾弹需要同时满足瞄准和装填条件 |
| `range` | 重装炮击与烟雾弹距车体中心的落点距离，取 1–9 格。省略时取 9 格。普通炮击飞行 5–10 帧，烟雾弹预警至少 9 帧 |
| `boost` | 请求当前车辆加速，可与专属技能一起发送 |
| `use_item` | 使用推进盾或热成像。推进盾持续跟随炮塔的实际朝向，`aim` 指定炮塔的目标朝向 |

## 4. 官网本地 SDK 调试

用 `seedcup-client` 加 `--room` 连接复赛调试房，模板内的 `sdk.py` 也提供相同连接方式。连接器完成登录，在房间 WebSocket 接收 `state`，用当局 `map`、`frame`、`side` 调用策略，再发送动作。紧凑地图模式下，部分消息省略 `map`，连接器会保留最近收到的地图。[安装与连接步骤](/semifinal/docs#tutorial/section-3)

下例表示向坦克 0 下达「向右行驶并对准东向开火」。

```json
{
  "op": "actions",
  "assist": false,
  "actions": [{"id": 0, "x": 1, "y": 0, "aim": 0, "fire": true}]
}
```

收到 `state` 且 `status` 为 `finished` 时，读取 `frame.result`。收到 `error` 或 `expired` 时，先核对登录账号、房间码和房间状态。

## 5. 源码包格式

ZIP **小于 10,000,000 字节**，解压后最多 **32 MiB**，最多 **128 个文件或目录**。把 `submission.json` 放在根目录，或唯一外层目录的根目录。入口路径和列出的编译单元必须在包内。使用相对路径，避免链接文件、绝对路径和 `..` 路径段。

**Python 示例**

```text
submission.json
run.py
arena/
  __init__.py
  rehearsal.py
  ...
```

```json
{"runtime": "python", "entrypoint": "run.py:decide"}
```

保留较新的示例包中策略依赖的模块。上传时保留 `decide` 函数及其运行所需源码。

**C++17 示例**

```json
{"runtime": "cpp", "entrypoint": "main.cpp", "sources": ["src/navigation.cpp"]}
```

入口和额外编译单元可用 `.cpp`、`.cc` 或 `.cxx`，`sources` 最多列出 16 份不同的源码。上传通过静态校验后可在选手中心保存和选择版本。

## 6. 正式测评运行协议

每小局以锁版 ZIP 启动独立策略进程。Python 入口填写 `文件.py:函数名`，例如 `run.py:decide`。评测器自动调用该函数，选手无需处理标准输入输出。每一小局重新加载模块，模块级状态可在本小局的各帧之间保留。

C++ 以 `g++ -std=c++17 -O2` 编译。程序从标准输入逐行读取 JSON，每个观测必须在标准输出回复一行 JSON 并立即刷出。第一帧 `frame=0` 包含 `map`，后续只在地图变化时再次提供。字段缺省时沿用上一份地图。观察内容 `state` 与 Python 函数的 `frame` 结构一致，下例省略了地图和观测中的其他字段。

```json
{"type":"state","frame":0,"side":0,"map":{"width":36,"height":24},
 "state":{"tick":0,"tanks":[]}}
```

回复中的帧号对应当前输入。每帧最多给己方三个不同的坦克 ID 下指令。空数组表示该帧无动作。调试日志写标准错误输出。

```json
{"type":"action","frame":0,"actions":[{"id":0,"x":1,"y":0}]}
```

内测使用 Linux 隔离环境、Python 3.12 和预装 NumPy 2.2.6。策略进程不可联网，源码目录为只读，临时文件可写入 `/tmp`。运行内存限制为 512 MiB。首帧启动及动作限时 3 秒，后续每帧限时 0.2 秒，单条 C++ 回复最多 4 KiB。
