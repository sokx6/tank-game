"""Full-information tank strategy for the SeedCup evaluation runtime."""

import math
import random
from collections import deque
from pathlib import Path

from seedcup import Bot
from rl_policy import ACTIONS, encode, forward_numpy, load_weights


TICK_SECONDS = 0.1
TANK_SPEED = 2.5
SHELL_SPEED = 12.0
TANK_RADIUS = 0.38
USE_POLICY = False


def clamp(value, low, high):
    return max(low, min(high, value))


def angle_delta(target, current):
    return (target - current + 180.0) % 360.0 - 180.0


def distance(ax, ay, bx, by):
    return math.hypot(bx - ax, by - ay)


class MyBot(Bot):
    def on_match_start(self, info):
        self.width = info["map"]["width"]
        self.height = info["map"]["height"]
        self.flip = info.get("side") == "blue"
        rows = info["map"]["grid"]
        self.grid = [list(reversed(row)) for row in rows] if self.flip else rows
        self.last_enemy = None
        self.enemy_velocity = (0.0, 0.0)
        self.rng = random.Random(f"{info['map'].get('seed')}:{info.get('side')}")
        self.evade_sign = self.rng.choice((-1.0, 1.0))
        self.previous_reload = 0.0
        self.last_position = None
        self.stuck_frames = 0
        # 网络只在本地对新手人机训练过，对 Boss 的躲弹反而有害；先关闭，证明有增益后再启用
        policy_path = Path(__file__).resolve().parent / "models" / "policy.npz"
        self.policy_weights = load_weights(policy_path) if USE_POLICY else None
        self.model_last_enemy = None
        self.model_enemy_velocity = (0.0, 0.0)

    def is_wall(self, x, y):
        return (
            x < 0
            or y < 0
            or x >= self.width
            or y >= self.height
            or self.grid[y][x] == 1
        )

    def cell(self, x, y):
        return math.floor(x), math.floor(y)

    def line_clear(self, ax, ay, bx, by):
        length = distance(ax, ay, bx, by)
        steps = max(1, math.ceil(length / 0.15))
        for step in range(1, steps):
            ratio = step / steps
            x = ax + (bx - ax) * ratio
            y = ay + (by - ay) * ratio
            if self.is_wall(math.floor(x), math.floor(y)):
                return False
        return True

    def safe_goal_cell(self, x, y):
        gx = int(clamp(math.floor(x), 1, self.width - 2))
        gy = int(clamp(math.floor(y), 1, self.height - 2))
        if not self.is_wall(gx, gy):
            return gx, gy
        for radius in range(1, 8):
            for oy in range(-radius, radius + 1):
                for ox in range(-radius, radius + 1):
                    cx, cy = gx + ox, gy + oy
                    if not self.is_wall(cx, cy):
                        return cx, cy
        return gx, gy

    def next_step(self, start, goal):
        if start == goal:
            return start
        queue = deque([start])
        previous = {start: None}
        while queue:
            cell = queue.popleft()
            if cell == goal:
                break
            x, y = cell
            for nxt in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                if nxt not in previous and not self.is_wall(*nxt):
                    previous[nxt] = cell
                    queue.append(nxt)
        if goal not in previous:
            return start
        step = goal
        while previous[step] != start:
            step = previous[step]
            if step is None:
                return start
        return step

    def aim_point(self, me, enemy):
        dx = enemy["x"] - me["x"]
        dy = enemy["y"] - me["y"]
        vx, vy = self.enemy_velocity
        a = vx * vx + vy * vy - SHELL_SPEED * SHELL_SPEED
        b = 2.0 * (dx * vx + dy * vy)
        c = dx * dx + dy * dy
        flight = 0.0
        if abs(a) < 1e-9:
            if abs(b) > 1e-9:
                flight = -c / b
        else:
            discriminant = b * b - 4.0 * a * c
            if discriminant >= 0.0:
                root = math.sqrt(discriminant)
                options = [t for t in ((-b - root) / (2.0 * a), (-b + root) / (2.0 * a)) if t > 0.0]
                if options:
                    flight = min(options)
        flight = clamp(flight, 0.0, 1.1)
        return enemy["x"] + vx * flight, enemy["y"] + vy * flight

    def shot_gap(self, me, enemy, heading):
        """按引擎规则模拟一发炮弹：返回它与敌方（按当前速度外推）的最近距离；先撞墙则返回撞墙前的最近距离。"""
        angle = math.radians(heading)
        ux, uy = math.cos(angle), math.sin(angle)
        sx = me["x"] + ux * 0.5
        sy = me["y"] + uy * 0.5
        vx, vy = self.enemy_velocity
        ds = SHELL_SPEED * TICK_SECONDS / 6
        best = math.inf
        for sub in range(1, 6 * 25):
            sx += ux * ds
            sy += uy * ds
            if self.is_wall(math.floor(sx), math.floor(sy)):
                return best
            t = sub / 6 * TICK_SECONDS
            gap = distance(sx, sy, enemy["x"] + vx * t, enemy["y"] + vy * t)
            if gap < best:
                best = gap
            elif gap > best + 1.0:
                return best
        return best

    def incoming_pressure(self, me, shells):
        pressure = 0.0
        dodge_x = 0.0
        dodge_y = 0.0
        for shell in shells:
            if shell["mine"]:
                continue
            rx = me["x"] - shell["x"]
            ry = me["y"] - shell["y"]
            along = rx * shell["dx"] + ry * shell["dy"]
            if along <= 0.0 or along > SHELL_SPEED * 1.2:
                continue
            lateral = abs(rx * shell["dy"] - ry * shell["dx"])
            if lateral > TANK_RADIUS + 0.45:
                continue
            eta = along / SHELL_SPEED
            urgency = 1.0 / (0.15 + eta)
            pressure += urgency
            side = 1.0 if rx * shell["dy"] - ry * shell["dx"] >= 0.0 else -1.0
            dodge_x += -shell["dy"] * side * urgency
            dodge_y += shell["dx"] * side * urgency
        return pressure, dodge_x, dodge_y

    def evade_action(self, obs, aim_x, aim_y):
        me = obs["self"]
        shells = [shell for shell in obs["shells"] if not shell["mine"]]
        zone = obs["zone"]
        best_score = math.inf
        best_action = {"forward": 0.0, "turn": 0.0, "fire": False}

        for forward in (-1.0, -0.5, 0.0, 0.5, 1.0):
            for turn in (-1.0, -0.5, 0.0, 0.5, 1.0):
                x, y = me["x"], me["y"]
                heading = me["heading"]
                score = 0.0
                blocked = False
                for tick in range(1, 11):
                    heading = (heading + turn * 18.0) % 360.0
                    angle = math.radians(heading)
                    next_x = x + math.cos(angle) * forward * 0.25
                    next_y = y + math.sin(angle) * forward * 0.25
                    if self.is_wall(math.floor(next_x), math.floor(next_y)):
                        score += 120.0
                        blocked = True
                        break
                    x, y = next_x, next_y

                    for shell in shells:
                        shell_x = shell["x"] + shell["dx"] * SHELL_SPEED * TICK_SECONDS * tick
                        shell_y = shell["y"] + shell["dy"] * SHELL_SPEED * TICK_SECONDS * tick
                        gap = distance(x, y, shell_x, shell_y)
                        if gap < 0.9:
                            score += (0.9 - gap) * (12 - tick * 0.4)

                    zone_distance = distance(x, y, zone["x"], zone["y"])
                    if zone_distance > zone["radius"] - 0.5:
                        score += (zone_distance - zone["radius"] + 0.5) * 8.0

                    target_angle = math.degrees(math.atan2(aim_y - y, aim_x - x))
                    score += abs(angle_delta(target_angle, heading)) * 0.08

                if not blocked:
                    score += abs(turn) * 0.2
                if score < best_score:
                    best_score = score
                    first_heading = (me["heading"] + turn * 18.0) % 360.0
                    first_aim = math.degrees(math.atan2(aim_y - me["y"], aim_x - me["x"]))
                    best_action = {
                        "forward": forward,
                        "turn": turn,
                        "fire": False,
                    }
        if me["reload"] <= TICK_SECONDS and obs["enemy"]["alive"]:
            # 引擎先转向、再移动、最后开火：按动作执行后的位置和朝向模拟炮弹
            heading = (me["heading"] + best_action["turn"] * 18.0) % 360.0
            rad = math.radians(heading)
            step = best_action["forward"] * 0.25
            moved = me | {"x": me["x"] + math.cos(rad) * step, "y": me["y"] + math.sin(rad) * step}
            best_action["fire"] = self.shot_gap(moved, obs["enemy"], heading) < 0.3
        return best_action

    def strafe_action(self, me, enemy):
        """垂直于视线平移。Boss 瞄准当前位置且不打提前量，持续横移能让它的炮弹落空。"""
        dx, dy = enemy["x"] - me["x"], enemy["y"] - me["y"]
        length = max(1e-6, math.hypot(dx, dy))
        px, py = -dy / length * self.evade_sign, dx / length * self.evade_sign
        desired = math.degrees(math.atan2(py, px))
        diff = angle_delta(desired, me["heading"])
        forward = 1.0
        if abs(diff) > 90.0:
            diff = angle_delta(desired + 180.0, me["heading"])
            forward = -1.0
        rad = math.radians(me["heading"])
        ahead_x = me["x"] + math.cos(rad) * forward * 0.8
        ahead_y = me["y"] + math.sin(rad) * forward * 0.8
        if self.is_wall(math.floor(ahead_x), math.floor(ahead_y)) or self.stuck_frames >= 3:
            # 前方是墙或卡住：换到另一侧横移
            self.evade_sign *= -1.0
            self.stuck_frames = 0
            forward = -forward
        speed = 1.0 if abs(diff) < 60.0 else 0.4
        return {"forward": forward * speed, "turn": clamp(diff / 18.0, -1.0, 1.0), "fire": False}

    def navigation_action(self, me, tx, ty, pressure, dodge_x, dodge_y):
        if pressure > 0.0:
            tx += clamp(dodge_x, -1.0, 1.0) * 2.0
            ty += clamp(dodge_y, -1.0, 1.0) * 2.0
        start = self.cell(me["x"], me["y"])
        goal = self.safe_goal_cell(tx, ty)
        step = self.next_step(start, goal)
        target_x, target_y = step[0] + 0.5, step[1] + 0.5
        if step == start:
            target_x, target_y = tx, ty
        desired = math.degrees(math.atan2(target_y - me["y"], target_x - me["x"]))
        diff = angle_delta(desired, me["heading"])
        forward = 1.0 if abs(diff) < 45.0 else (-0.35 if abs(diff) > 125.0 else 0.0)
        return {
            "forward": forward,
            "turn": clamp(diff / 18.0, -1.0, 1.0),
            "fire": False,
        }

    def decide(self, obs):
        if self.policy_weights is not None:
            enemy = obs["enemy"]
            if self.model_last_enemy is not None:
                last_x, last_y, last_frame, last_vx, last_vy = self.model_last_enemy
                frame_delta = max(1, obs["frame"] - last_frame)
                dx = (enemy["x"] - last_x) / (0.1 * frame_delta)
                dy = (enemy["y"] - last_y) / (0.1 * frame_delta)
                speed = math.hypot(dx, dy)
                if speed > TANK_SPEED * 1.5:
                    dx = dy = 0.0
                self.model_enemy_velocity = (last_vx * 0.15 + dx * 0.85,
                                             last_vy * 0.15 + dy * 0.85)
                if dx * last_vx + dy * last_vy < 0.0 and speed > 0.5:
                    self.model_enemy_velocity = (dx, dy)
            self.model_last_enemy = (enemy["x"], enemy["y"], obs["frame"],
                                     *self.model_enemy_velocity)
            if self.flip:
                model_obs = obs | {
                    "self": obs["self"] | {
                        "x": self.width - obs["self"]["x"],
                        "heading": (180.0 - obs["self"]["heading"]) % 360.0,
                    },
                    "enemy": obs["enemy"] | {
                        "x": self.width - obs["enemy"]["x"],
                        "heading": (180.0 - obs["enemy"]["heading"]) % 360.0,
                    },
                    "shells": [shell | {"x": self.width - shell["x"], "dx": -shell["dx"]}
                               for shell in obs["shells"]],
                    "zone": obs["zone"] | {"x": self.width - obs["zone"]["x"]},
                }
            else:
                model_obs = obs
            vx, vy = self.model_enemy_velocity
            model_obs = model_obs | {"enemy_velocity": (-vx if self.flip else vx, vy)}
            probabilities, _ = forward_numpy(encode(model_obs, self.grid), self.policy_weights)
            forward, turn, fire = ACTIONS[int(probabilities.argmax())]
            pressure, _, _ = self.incoming_pressure(obs["self"], obs["shells"])
            if pressure > 0.65:
                self.last_enemy = (model_obs["enemy"]["x"], model_obs["enemy"]["y"])
                self.enemy_velocity = model_obs["enemy_velocity"]
                self.last_position = (model_obs["self"]["x"], model_obs["self"]["y"])
                self.stuck_frames = 0
                return {"forward": forward, "turn": -turn if self.flip else turn, "fire": fire}

        if not self.flip:
            return self._decide(obs)

        def mirror_tank(tank):
            return tank | {
                "x": self.width - tank["x"],
                "heading": (180.0 - tank["heading"]) % 360.0,
            }

        mirrored = obs | {
            "self": mirror_tank(obs["self"]),
            "enemy": mirror_tank(obs["enemy"]),
            "shells": [
                shell | {"x": self.width - shell["x"], "dx": -shell["dx"]}
                for shell in obs["shells"]
            ],
            "zone": obs["zone"] | {"x": self.width - obs["zone"]["x"]},
        }
        action = self._decide(mirrored)
        action["turn"] = -action["turn"]
        return action

    def _decide(self, obs):
        me = obs["self"]
        enemy = obs["enemy"]
        if not enemy["alive"]:
            return {"forward": 0.0, "turn": 0.0, "fire": False}

        if self.last_enemy is not None:
            dx = (enemy["x"] - self.last_enemy[0]) / TICK_SECONDS
            dy = (enemy["y"] - self.last_enemy[1]) / TICK_SECONDS
            speed = math.hypot(dx, dy)
            if speed > TANK_SPEED * 1.5:
                dx = dy = 0.0
            previous_speed = math.hypot(*self.enemy_velocity)
            reversed_course = dx * self.enemy_velocity[0] + dy * self.enemy_velocity[1] < 0.0
            if speed > 0.5 and previous_speed > 0.5 and reversed_course:
                self.enemy_velocity = (dx, dy)
            else:
                self.enemy_velocity = (
                    self.enemy_velocity[0] * 0.15 + dx * 0.85,
                    self.enemy_velocity[1] * 0.15 + dy * 0.85,
                )
        self.last_enemy = (enemy["x"], enemy["y"])

        if self.last_position is not None and distance(me["x"], me["y"], *self.last_position) < 0.015:
            self.stuck_frames += 1
        else:
            self.stuck_frames = 0
        self.last_position = (me["x"], me["y"])

        pressure, dodge_x, dodge_y = self.incoming_pressure(me, obs["shells"])
        if self.previous_reload <= TICK_SECONDS and me["reload"] > 1.3:
            self.evade_sign *= -1.0
        self.previous_reload = me["reload"]
        zone = obs["zone"]
        center_distance = distance(me["x"], me["y"], zone["x"], zone["y"])
        if center_distance > zone["radius"] - 1.8:
            return self.navigation_action(me, zone["x"], zone["y"], pressure, dodge_x, dodge_y)

        aim_x, aim_y = self.aim_point(me, enemy)
        if pressure > 0.65:
            return self.evade_action(obs, aim_x, aim_y)

        shot_clear = self.line_clear(me["x"], me["y"], enemy["x"], enemy["y"])
        aim_bearing = math.degrees(math.atan2(aim_y - me["y"], aim_x - me["x"]))
        aim_diff = angle_delta(aim_bearing, me["heading"])

        if shot_clear:
            if me["reload"] > TICK_SECONDS:
                # 装填期间垂直于视线横移，让只瞄当前位置的 Boss 打空
                return self.strafe_action(me, enemy)
            turn = clamp(aim_diff / 18.0, -1.0, 1.0)
            # 引擎先转向再开火：按转完后的朝向模拟炮弹，预测脱靶距离足够小才开火
            after_turn = (me["heading"] + turn * 18.0) % 360.0
            fire = me["reload"] <= TICK_SECONDS and self.shot_gap(me, enemy, after_turn) < 0.3
            return {"forward": 0.0, "turn": turn, "fire": fire}

        dx, dy = enemy["x"] - me["x"], enemy["y"] - me["y"]
        length = max(1e-6, math.hypot(dx, dy))
        orbit = 0.8
        goal_x = enemy["x"] - dx / length * orbit
        goal_y = enemy["y"] - dy / length * orbit
        return self.navigation_action(me, goal_x, goal_y, pressure, dodge_x, dodge_y)


if __name__ == "__main__":
    from seedcup import run

    run(MyBot)
