"""Independent opponent styles for local robustness evaluation."""

import math
import random

from seedcup import Bot


TICK_SECONDS = 0.1
MOVE_STEP = 0.25
SHELL_SPEED = 12.0


def angle_delta(target, current):
    return (target - current + 180.0) % 360.0 - 180.0


def clamp(value, low, high):
    return max(low, min(high, value))


def distance(ax, ay, bx, by):
    return math.hypot(bx - ax, by - ay)


class StyleBot(Bot):
    def on_match_start(self, info):
        self.width = info["map"]["width"]
        self.height = info["map"]["height"]
        self.grid = info["map"]["grid"]
        self.seed = info["map"].get("seed", 0)
        self.rng = random.Random(f"{type(self).__name__}:{self.seed}:{info.get('side')}")
        self.last_enemy = None
        self.enemy_velocity = (0.0, 0.0)
        self.turn_sign = self.rng.choice((-1.0, 1.0))
        self.turn_left = 0

    def is_wall(self, x, y):
        cx, cy = math.floor(x), math.floor(y)
        return cx < 0 or cy < 0 or cx >= self.width or cy >= self.height or self.grid[cy][cx] == 1

    def line_clear(self, ax, ay, bx, by):
        length = distance(ax, ay, bx, by)
        steps = max(1, math.ceil(length / 0.12))
        return all(
            not self.is_wall(ax + (bx - ax) * step / steps, ay + (by - ay) * step / steps)
            for step in range(1, steps)
        )

    def update_velocity(self, enemy):
        pos = (enemy["x"], enemy["y"])
        if self.last_enemy is not None:
            velocity = ((pos[0] - self.last_enemy[0]) / TICK_SECONDS,
                        (pos[1] - self.last_enemy[1]) / TICK_SECONDS)
            if math.hypot(*velocity) < 3.5:
                self.enemy_velocity = tuple(0.3 * old + 0.7 * new
                                            for old, new in zip(self.enemy_velocity, velocity))
        self.last_enemy = pos

    def shooting_action(self, me, enemy, tolerance=3.0, lead=False):
        dx, dy = enemy["x"] - me["x"], enemy["y"] - me["y"]
        flight = math.hypot(dx, dy) / SHELL_SPEED if lead else 0.0
        tx = enemy["x"] + self.enemy_velocity[0] * flight
        ty = enemy["y"] + self.enemy_velocity[1] * flight
        bearing = math.degrees(math.atan2(ty - me["y"], tx - me["x"]))
        turn = clamp(angle_delta(bearing, me["heading"]) / 18.0, -1.0, 1.0)
        ready = me["reload"] <= TICK_SECONDS
        fire = (ready and abs(angle_delta(bearing, me["heading"] + turn * 18.0)) <= tolerance
                and self.line_clear(me["x"], me["y"], enemy["x"], enemy["y"]))
        return turn, fire

    def open_zone(self, me, zone):
        return distance(me["x"], me["y"], zone["x"], zone["y"]) > zone["radius"] - 1.3

    def move_toward(self, me, enemy, gap):
        bearing = math.degrees(math.atan2(enemy["y"] - me["y"], enemy["x"] - me["x"]))
        turn = clamp(angle_delta(bearing, me["heading"]) / 18.0, -1.0, 1.0)
        forward = 1.0 if gap > 3.5 else (-0.5 if gap < 1.5 else 0.0)
        rad = math.radians(me["heading"] + turn * 18.0)
        if self.is_wall(me["x"] + math.cos(rad) * forward * MOVE_STEP,
                        me["y"] + math.sin(rad) * forward * MOVE_STEP):
            return 0.0, self.turn_sign
        return forward, turn


class ChargerBot(StyleBot):
    """Moves into close range and fires whenever aligned."""

    def decide(self, obs):
        me, enemy, zone = obs["self"], obs["enemy"], obs["zone"]
        if not enemy["alive"]:
            return {"forward": 0.0, "turn": 0.0, "fire": False}
        self.update_velocity(enemy)
        gap = distance(me["x"], me["y"], enemy["x"], enemy["y"])
        if self.open_zone(me, zone):
            target = {"x": zone["x"], "y": zone["y"]}
            forward, turn = self.move_toward(me, target, 0.0)
        else:
            forward, turn = self.move_toward(me, enemy, gap)
            if obs.get("collision"):
                self.turn_sign *= -1
        aim_turn, fire = self.shooting_action(me, enemy, tolerance=4.0)
        if gap < 5.0:
            turn = aim_turn if me["reload"] <= TICK_SECONDS else turn
        return {"forward": forward, "turn": turn, "fire": fire}


class KiterBot(StyleBot):
    """Maintains a medium range while orbiting and leading shots."""

    def decide(self, obs):
        me, enemy, zone = obs["self"], obs["enemy"], obs["zone"]
        if not enemy["alive"]:
            return {"forward": 0.0, "turn": 0.0, "fire": False}
        self.update_velocity(enemy)
        gap = distance(me["x"], me["y"], enemy["x"], enemy["y"])
        if self.turn_left <= 0 or obs.get("collision"):
            self.turn_sign *= -1 if obs.get("collision") else 1
            self.turn_left = self.rng.randint(18, 36)
        self.turn_left -= 1
        if self.open_zone(me, zone):
            forward, turn = self.move_toward(me, {"x": zone["x"], "y": zone["y"]}, 0.0)
        else:
            dx, dy = enemy["x"] - me["x"], enemy["y"] - me["y"]
            length = max(1e-6, math.hypot(dx, dy))
            desired = math.degrees(math.atan2(dy, dx)) + self.turn_sign * 90.0
            if gap > 9.5:
                desired = math.degrees(math.atan2(dy, dx))
            elif gap < 6.0:
                desired += 180.0
            diff = angle_delta(desired, me["heading"])
            forward = 1.0
            if abs(diff) > 90:
                diff = angle_delta(desired + 180.0, me["heading"])
                forward = -1.0
            turn = clamp(diff / 18.0, -1.0, 1.0)
            rad = math.radians(me["heading"] + turn * 18.0)
            if self.is_wall(me["x"] + math.cos(rad) * forward * MOVE_STEP,
                            me["y"] + math.sin(rad) * forward * MOVE_STEP):
                self.turn_sign *= -1
                turn = self.turn_sign
                forward = 0.0
        aim_turn, fire = self.shooting_action(me, enemy, tolerance=2.0, lead=True)
        return {"forward": forward, "turn": aim_turn if me["reload"] <= TICK_SECONDS else turn,
                "fire": fire}


class StaticShooterBot(StyleBot):
    """Holds position and fires with a short constant-velocity lead."""

    def decide(self, obs):
        me, enemy, zone = obs["self"], obs["enemy"], obs["zone"]
        if not enemy["alive"]:
            return {"forward": 0.0, "turn": 0.0, "fire": False}
        self.update_velocity(enemy)
        aim_turn, fire = self.shooting_action(me, enemy, tolerance=1.0, lead=True)
        if self.open_zone(me, zone):
            forward, turn = self.move_toward(me, {"x": zone["x"], "y": zone["y"]}, 0.0)
            return {"forward": forward, "turn": turn, "fire": fire}
        return {"forward": 0.0, "turn": aim_turn, "fire": fire}
