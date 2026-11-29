# 客户端接口协议

Python 选手可用 SDK 开发策略。选手可按下述协议接入在线练习。使用 `seedcup-local` 时，入门人机由本机运行。

## 正式初赛策略进程

将 `submission.json` 放在 ZIP 根目录，或放在唯一的外层文件夹内。入口文件路径相对于它所在目录。
Python SDK 策略可写
`{"runtime":"python","entrypoint":"my_bot.py:MyBot"}`。直接使用标准输入输出的 Python 入口写为
`{"runtime":"python","entrypoint":"main.py"}`。C++17 入口例如
`{"runtime":"cpp","entrypoint":"main.cpp","sources":["src/navigation.cpp"]}`，额外编译单元填在 `sources`。

非 SDK 策略逐行读取 UTF-8 JSON。开局收到 `match_start`，每帧收到 `obs`，结束收到 `match_end`。字段见后文。正式评测的动作回复不需要联机用的 `match_id`。
每个 `obs` 应通过标准输出回复一行：

```json
{"type":"action","frame":0,"forward":0.5,"turn":0,"fire":false}
```

`frame` 必须等于本帧观测的编号。每行输出最多 4 KiB，日志写标准错误。正式评测提供本局网格，地图种子由组委会留存。
每局重新启动策略。正式评测使用 Python 3.12、SeedCup SDK 0.4.3、NumPy 2.2.6 和 GNU C++17。
模型权重和所需源码可随 ZIP 提交。C++ 可随源码附带头文件，评测器仅编译声明的 C++ 源文件。
ZIP 必须小于 10,000,000 字节，解压后不超过 32 MiB，最多 128 个文件或目录。
服务器使用预装依赖，评测期间不联网安装包。初赛种子和逐局记录由组委会留存。

从下发开局信息起，首帧最多等待 3 秒。后续每帧最多等待 100 毫秒，单局策略运行上限为 15 秒墙钟和 10 秒 CPU 时间。
启动失败、超时或无法读取对应帧的动作时，本次正式评测中止。动作值越界或类型不符时，按动作校验规则计违规。

## 联机练习连接

- WebSocket 地址为 `wss://tank.dian.org.cn/ws/client`。
- 每条消息是一个 JSON 对象，用 WebSocket 文本帧发送，客户端单条消息最多 4 KiB。
- 连上后 15 秒内必须先发登录消息，否则会被断开。

## 登录

`username` 填队长学号，`password` 填报名站密码。登录成功消息中的 `team.username` 是比赛站内部队伍编号。报名站暂时不可用时，连接以 `1013` 关闭，客户端可稍后重连。

客户端发：

```json
{"type": "login", "username": "team001", "password": "你的密码", "sdk": "my-cpp-client/1.0"}
```

成功时服务器回：

```json
{"type": "welcome", "team": {"id": 3, "username": "team001", "name": "东九夜猫子"}, "rules": {...}, "server_time": 1793770000.0}
```

失败时服务器回一条 `error` 后断开，`code` 取值：

| code | 原因 |
| --- | --- |
| `auth` | 账号或密码不对、不是队伍账号、失败次数太多 |
| `must_change` | 还没在网页上改初始密码 |
| `protocol` | 第一条消息不是 login |

连上之后，如果同一账号在别处又连了一个客户端，旧连接会收到 `{"type": "error", "code": "replaced"}` 并被断开；账号被管理员停用时收到 `code` 为 `disabled` 的消息。

## 共享对局消息

### 开局

```json
{
  "type": "match_start", "match_id": 128, "kind": "official", "round": 2, "game": 0, "table": 5,
  "side": "red", "opponent": "韵苑坦克连",
  "map": {"width": 32, "height": 24, "seed": 815922787,
          "grid": [[1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1],
                   [1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1],
                   ...]},
  "spawn": {"x": 2.5, "y": 12.5, "heading": 0.0},
  "rules": {...}
}
```

上例是联机消息，`type` 和 `match_id` 由传输层提供。正式初赛策略不依赖 `kind`、`round`、`game` 或 `table`。比赛是全知的：`map.grid` 是整张地图，24 行、每行 32 个数，`grid[y][x]` 为 1 是墙、0 是空地；只在开局发这一次，每帧不再重复。`rules.full_information` 为 true 表示全知。

`rules` 是规则摘要。`rules.protocol_version` 标记控制接口版本，`rules.version` 标记游戏规则版本。
`hit_radius` 为判定炮弹命中的半径，`muzzle_offset` 为炮口到坦克中心的距离，单位均为格。
同一帧先转向，再移动，最后按更新后的位置和朝向开火。其中 `rules.zone` 是毒圈参数：

```json
"zone": {"x": 16.0, "y": 12.0, "start_radius": 20.0, "final_radius": 3.0,
         "shrink_start": 40.0, "shrink_end": 75.0, "damage_per_second": 6.0, "kill_scores": true}
```

半径从 `start_radius` 在第 `shrink_start` 秒到第 `shrink_end` 秒之间匀速缩到 `final_radius`；`kill_scores` 为 true 表示被毒死时对方得击毁分。

### 每帧

服务器每 0.1 秒发一条观测：

```json
{
  "type": "obs", "match_id": 128, "frame": 37, "time_left": 86.3,
  "self": {"x": 5.12, "y": 12.5, "heading": 12.6, "hp": 80.0, "alive": true, "reload": 0.4, "still": 0.0, "repairing": false,
           "in_zone": true},
  "enemy": {"x": 13.0, "y": 11.2, "heading": 190.0, "hp": 100.0, "alive": true},
  "shells": [{"x": 8.43, "y": 12.31, "dx": 0.9744, "dy": -0.2249, "mine": true},
             {"x": 10.9, "y": 11.66, "dx": -0.9763, "dy": 0.2164, "mine": false}],
  "collision": false,
  "zone": {"x": 16.0, "y": 12.0, "radius": 20.0, "final_radius": 3.0, "shrink_start": 40.0, "shrink_end": 75.0,
           "damage_per_second": 6.0}
}
```

| 字段 | 含义 |
| --- | --- |
| `frame`、`time_left` | 从 0 开始的帧号和剩余秒数 |
| `self` | 本方状态。`reload` 为剩余装填秒数，`still` 为连续静止秒数，`repairing` 表示正在维修 |
| `enemy` | 敌方位置、朝向、生命值及是否存活。隔墙可读取，装填状态不公开 |
| `shells` | 全部炮弹的位置、飞行方向单位向量和归属。`mine` 表示本方发射 |
| `collision` | 本方上一帧移动是否碰撞 |
| `zone` | 安全区圆心、当前半径和缩圈参数 |

`x` 向右增大，`y` 向下增大，距离单位为格。朝向 0 度朝右，90 度朝下。坦克中心在圈内时 `self.in_zone` 为真。
程序打包与联机操作见[选手手册](选手手册.md)。

`last_action` 是本方上一帧实际执行的动作，包含 `frame`、`source_frame` 和三个动作值。第一帧为 `null`。
沿用旧动作时，`source_frame` 小于执行帧 `frame`。初始及断线期间的默认停稳动作，`source_frame` 为 `null`。

客户端回一条动作：

```json
{"type": "action", "match_id": 128, "frame": 37, "forward": 1.0, "turn": -0.25, "fire": false}
```

`forward` 和 `turn` 是 `[-1, 1]` 内的有限数值。前者正值前进、负值倒车，后者正值顺时针转、负值逆时针转。
`fire` 是布尔值，发射由引擎按装填状态决定。

- `frame` 填你回应的那条观测的帧号。服务器发出第 N 帧观测后最多等 60 毫秒，期间收到 `frame` 为 N 的第一条合法格式动作就在第 N 帧生效；没收到就沿用最近一次收到的动作。
- 每方每帧只接受一条动作。仅当前连接在响应窗口内发来、且对局编号和帧号都匹配的动作才会生效。断线后停车，重连后等待新动作。
- 被接收的动作中，越界数值会截断。缺少字段、类型错误或非有限数值时，相应字段归零或关闭开火。每条无效动作记一次违规。无法归属到当前帧的消息直接丢弃。

### 结束

```json
{
  "type": "match_end", "match_id": 128, "side": "red",
  "result": {
    "reason": "kill", "ticks": 412, "seconds": 41.2, "winner": 0, "winner_side": "red", "tiebreak": null,
    "zone_deaths": [false, false],
    "scores": [{"kill": 50, "damage": 50, "survive": 40, "time": 48.8, "total": 188.8},
               {"kill": 0, "damage": 50, "survive": 0, "time": 0, "total": 50}],
    "stats": [{"shots": 12, "hits": 10, "damage": 100, "healed": 0, "zone_damage": 0, "hp": 40},
              {"shots": 11, "hits": 6, "damage": 60, "healed": 0, "zone_damage": 0, "hp": 0}]
  }
}
```

`reason` 为 `kill`（有坦克被击毁）、`zone`（有坦克被毒圈毒死）或 `time`（打满 90 秒）；`zone_deaths` 先红后蓝，表示谁是被毒死的；`stats` 里的 `zone_damage` 是在圈外掉的血；`winner` 为 0（红方）、1（蓝方）或 -1（平局）。`tiebreak` 平时是 `null`；同一帧双方都被击毁、按先命中对方判出胜负时是 `"first_blood"`，这时后命中的一方 `kill` 记 0。`scores` 和 `stats` 都是先红后蓝。

`scores.survive` 为剩余血量分，`scores.time` 为速胜分。`stats.damage` 是实际累计伤害，`scores.damage` 是计算上限后的伤害分。各项与胜负判定见[比赛规则](/docs#rules)。

管理员终止比赛或房主关闭房间时，会收到 `{"type": "match_abort", "match_id": 128, "reason": "..."}`，这局不计成绩。

## 公告

组委会在网页后台发布公告（或把撤下的公告重新发布）时，所有已连上的客户端都会收到一条：

```json
{"type": "notice", "kind": "notice", "id": 3, "title": "第 2 场推迟到 19:30", "body": "原因见群公告。\n参加对局的队伍可在选手中心看回放。", "pinned": true, "published_at": 1762412400.0}
```

组委会公开回复一条选手提问或申诉、或者发布公开说明时，也会收到同样格式的消息，`kind` 为 `"clarification"`（`id` 是答疑的编号，和公告编号各自独立），`title` 是问题，`body` 形如 `"问：……\n答：……"`（公开说明直接是说明内容），`pinned` 总是 `false`。

`kind` 是 `notice`（公告）或 `clarification`（公开答疑）；`body` 是纯文本，换行用 `\n`，可能带 `http(s)://` 链接或 `[文字](链接)` 形式的链接；`pinned` 表示是否置顶；`published_at` 是 Unix 秒。公告和对局无关，任何时候都可能到，可能夹在两帧观测之间，客户端不用回复。官方 Python SDK 收到后直接打印到终端。离线期间发布的公告不会补发，可以在网页 `/notices` 查看全部公告。

## 心跳和重连

- 客户端可以随时发 `{"type": "ping"}`，服务器回 `{"type": "pong", "time": ...}`；也可以用 WebSocket 自带的 ping。
- 断线后重新连接并登录；如果原来那局还没打完，服务器会重发 `match_start`，之后继续发观测。
