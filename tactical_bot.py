"""Combat search over public SeedCup observations."""

import math

from seedcup.game.engine import ray_circle, ray_wall
from seedcup.game.maps import cell_x

from my_bot import MyBot, SHELL_SPEED, TANK_RADIUS, TANK_SPEED, angle_delta, clamp, distance


MOVE_STEP = TANK_SPEED / 10
SHELL_STEP = SHELL_SPEED / 60
TURN_STEP = 18.0
MUZZLE = 0.5
HIT_RADIUS = 0.42


class TacticalBot(MyBot):
    IDEAL_DISTANCE = 4.5
    LEAD_WEIGHT = 0.0
    DODGE_WEIGHT = 1.0
    SHOT_THRESHOLD = 0.32
    HORIZON = 5

    def on_match_start(self, info):
        super().on_match_start(info)
        self.policy_weights = None
        self.last_frame = None
        self.enemy_turn = 0.0
        self.enemy_heading = None
        self.previous_shells = []
        self.enemy_fire_frame = -100

    def free(self, x, y, enemy):
        if (x - enemy[0]) ** 2 + (y - enemy[1]) ** 2 < (2 * TANK_RADIUS) ** 2:
            return False
        for cy in range(math.floor(y - TANK_RADIUS), math.floor(y + TANK_RADIUS) + 1):
            for cx in range(math.floor(x - TANK_RADIUS), math.floor(x + TANK_RADIUS) + 1):
                if self.is_wall(cx, cy):
                    dx = x - clamp(x, cx, cx + 1)
                    dy = y - clamp(y, cy, cy + 1)
                    if dx * dx + dy * dy < TANK_RADIUS ** 2:
                        return False
        return True

    def advance(self, x, y, heading, forward, enemy):
        rad = math.radians(heading)
        nx = x + math.cos(rad) * forward * MOVE_STEP
        ny = y + math.sin(rad) * forward * MOVE_STEP
        if self.free(nx, ny, enemy):
            return nx, ny
        if self.free(nx, y, enemy):
            return nx, y
        if self.free(x, ny, enemy):
            return x, ny
        return x, y

    def track(self, obs):
        enemy = obs["enemy"]
        frame = obs["frame"]
        ex, ey, eh = enemy["x"], enemy["y"], enemy["heading"]
        if self.last_frame is not None:
            span = max(1, frame - self.last_frame)
            vx = (ex - self.last_enemy[0]) * 10 / span
            vy = (ey - self.last_enemy[1]) * 10 / span
            self.enemy_velocity = (vx, vy)
            self.enemy_turn = clamp(angle_delta(eh, self.enemy_heading) / span, -18, 18)
        incoming = [s for s in obs["shells"] if not s["mine"]]
        if self.last_frame is not None:
            travel = (frame - self.last_frame) * SHELL_SPEED / 10
            for shell in incoming:
                sx, sy = shell["x"], shell["y"]
                if distance(sx, sy, ex, ey) <= MUZZLE + travel + 0.3 and not any(
                    distance(sx, sy, old["x"] + old["dx"] * travel,
                             old["y"] + old["dy"] * travel) < 0.08
                    for old in self.previous_shells
                ):
                    self.enemy_fire_frame = frame
        self.previous_shells = incoming
        self.last_frame = frame
        self.last_enemy = (ex, ey)
        self.enemy_heading = eh
        return incoming

    def target_paths(self, me, enemy, ticks):
        vx, vy = self.enemy_velocity
        eh = enemy["heading"]
        rad = math.radians(eh)
        forward = clamp((vx * math.cos(rad) + vy * math.sin(rad)) / TANK_SPEED, -1, 1)
        me_xy = (me["x"], me["y"])
        paths = []
        for mode in ("coast", "turn", "brake", "reverse"):
            x, y, heading = enemy["x"], enemy["y"], eh
            positions = []
            for tick in range(ticks):
                speed = forward
                if mode == "turn" and tick < 3:
                    heading += self.enemy_turn
                elif mode == "brake" and tick >= 2:
                    speed = 0.0
                elif mode == "reverse" and tick >= 3:
                    speed = -forward
                if speed:
                    x, y = self.advance(x, y, heading, speed, me_xy)
                positions.append((x, y))
            paths.append(positions)
        return paths

    def aim(self, x, y, heading, paths, gap, *, fixed_heading=False):
        fractions = (self.LEAD_WEIGHT * 0.55, self.LEAD_WEIGHT * 0.45,
                     (1 - self.LEAD_WEIGHT) * 0.65, (1 - self.LEAD_WEIGHT) * 0.35)
        intercept = min(len(paths[0]) - 1, max(0, int((gap - MUZZLE) / (6 * SHELL_STEP))))
        angles = [math.degrees(math.atan2(path[intercept][1] - y, path[intercept][0] - x))
                  for path in paths]
        first = angles[0]
        mean = first + sum(w * angle_delta(a, first) for w, a in zip(fractions, angles))
        bearings = (heading,) if fixed_heading else {round(a, 3): a for a in (mean, *angles)}.values()
        best = (-math.inf, 0.0, 0.0)
        for angle in bearings:
            turn = clamp(angle_delta(angle, heading) / TURN_STEP, -1, 1)
            h = math.radians(heading + turn * TURN_STEP)
            dx, dy = math.cos(h), math.sin(h)
            step = 6 * SHELL_STEP
            horizon = len(paths[0])
            wall = ray_wall(self, x, y, dx, dy, MUZZLE + horizon * step + 1.0)
            confidence = 0.0
            for weight, path in zip(fractions, paths):
                for tick, (tx, ty) in enumerate(path):
                    start = MUZZLE + tick * step
                    if start >= wall - 1e-9:
                        break
                    sx, sy = x + start * dx, y + start * dy
                    if (tx - sx) ** 2 + (ty - sy) ** 2 <= HIT_RADIUS ** 2:
                        contact = 0.0
                    else:
                        contact = ray_circle(sx, sy, dx, dy, tx, ty, HIT_RADIUS)
                    if contact <= step + 1e-9 and start + contact < wall - 1e-9:
                        confidence += weight
                        break
            value = confidence - 0.004 * abs(angle_delta(mean, heading + turn * TURN_STEP))
            if value > best[0]:
                best = (value, turn, confidence)
        return best[1], best[2]

    def projectile_paths(self, shells, me):
        paths = [[] for _ in range(self.HORIZON)]
        for shell in shells:
            sx, sy = shell["x"], shell["y"]
            dx, dy = shell["dx"], shell["dy"]
            rx, ry = me["x"] - sx, me["y"] - sy
            along = rx * dx + ry * dy
            if not -1.5 <= along <= (SHELL_SPEED / 10) * self.HORIZON + 1.5:
                continue
            if abs(rx * dy - ry * dx) > 2.1:
                continue
            remaining = shell.get("range_left", math.inf)
            for step in range(self.HORIZON * 6):
                sx += dx * SHELL_STEP
                sy += dy * SHELL_STEP
                if self.is_wall(cell_x(sx), math.floor(sy)):
                    break
                paths[step // 6].append((sx, sy))
                remaining -= SHELL_STEP
                if remaining <= 0:
                    break
        return paths

    def combat_move(self, obs, aim_turn, maneuver, projectiles, *, prepare_shot=False):
        me, enemy, zone = obs["self"], obs["enemy"], obs["zone"]
        ex, ey = enemy["x"], enemy["y"]
        start_bearing = math.degrees(math.atan2(ey - me["y"], ex - me["x"]))
        actions = {(maneuver["forward"], maneuver["turn"]), (0.0, aim_turn),
                   (1.0, aim_turn), (-1.0, aim_turn)}
        if projectiles[0] or any(projectiles[1:]):
            actions.update((speed, turn) for speed in (-1.0, 1.0) for turn in (-1.0, 0.0, 1.0))
        desired = me["heading"] + aim_turn * TURN_STEP
        best = (math.inf, 0.0, aim_turn)
        for speed, turn in sorted(actions):
            x, y, h = me["x"], me["y"], me["heading"]
            score = 0.0
            for tick, points in enumerate(projectiles):
                h += turn * TURN_STEP
                nx, ny = self.advance(x, y, h, speed, (ex, ey))
                if speed and (nx - x) ** 2 + (ny - y) ** 2 < 0.01:
                    score += 0.8
                x, y = nx, ny
                if points:
                    nearest = min((x - px) ** 2 + (y - py) ** 2 for px, py in points)
                    if nearest < 0.75 ** 2:
                        weight = 15.0 if nearest < HIT_RADIUS ** 2 else 3.0
                        score += self.DODGE_WEIGHT * weight * (1.0 - tick * 0.12)
                outside = distance(x, y, zone["x"], zone["y"]) - zone["radius"] + 0.25
                if outside > 0:
                    score += outside * 2.0
                if tick == 0:
                    score += abs(angle_delta(desired, h)) * (0.12 if me["reload"] <= 0.2 else 0.01)
                if prepare_shot and tick == min(len(projectiles) - 1, round(me["reload"] * 10) - 2):
                    bearing = math.degrees(math.atan2(ey - y, ex - x))
                    turns_left = max(1, round(me["reload"] * 10) - tick - 1)
                    score += max(0.0, abs(angle_delta(bearing, h)) - turns_left * TURN_STEP) / TURN_STEP
            gap = distance(x, y, ex, ey)
            score += abs(gap - self.IDEAL_DISTANCE) * 0.8
            if me["reload"] > 0.2:
                rad = math.radians(start_bearing)
                lateral = (x - me["x"]) * -math.sin(rad) + (y - me["y"]) * math.cos(rad)
                score -= abs(lateral) * 1.6
                score -= lateral * self.evade_sign * 0.2
            elif me["reload"] <= 0.1:
                score += abs(angle_delta(start_bearing, h)) * 0.01
            best = min(best, (score, speed, turn))
        return best[1], best[2]

    def _decide(self, obs):
        me, enemy, zone = obs["self"], obs["enemy"], obs["zone"]
        if not enemy["alive"]:
            return {"forward": 0.0, "turn": 0.0, "fire": False}
        incoming = self.track(obs)
        if self.previous_reload <= 0.1 and me["reload"] > 1.3:
            self.evade_sign *= -1
        self.previous_reload = me["reload"]
        self.stuck_frames = self.stuck_frames + 1 if obs.get("collision") else 0
        x, y, heading = me["x"], me["y"], me["heading"]
        ex, ey = enemy["x"], enemy["y"]
        gap = distance(x, y, ex, ey)
        bearing = math.degrees(math.atan2(ey - y, ex - x))
        aim_turn = clamp(angle_delta(bearing, heading) / TURN_STEP, -1, 1)
        outside = distance(x, y, zone["x"], zone["y"]) > zone["radius"] - 1.0
        clear = self.line_clear(x, y, ex, ey)
        if outside:
            action = self.navigation_action(me, zone["x"], zone["y"], 0, 0, 0)
        elif not clear:
            action = self.navigation_action(me, ex, ey, 0, 0, 0)
        else:
            action = self.strafe_action(me, enemy)
        paths = None
        if me["reload"] <= 0.2 and gap <= 18.0 and (clear or gap < 5.0):
            paths = self.target_paths(me, enemy, max(6, math.ceil(gap / 1.2) + 5))
            aim_turn, _ = self.aim(x, y, heading, paths, gap)
        projectiles = self.projectile_paths(incoming, me)
        if any(projectiles) or (clear and not outside):
            action["forward"], action["turn"] = self.combat_move(obs, aim_turn, action, projectiles)
        if paths is not None and me["reload"] <= 0.1:
            h = heading + action["turn"] * TURN_STEP
            nx, ny = self.advance(x, y, h, action["forward"], (ex, ey))
            if abs(action["turn"] - aim_turn) < 0.2:
                turn, confidence = self.aim(nx, ny, heading, paths, gap)
                if abs(turn - action["turn"]) <= 0.12:
                    action["turn"] = turn
                    action["fire"] = confidence >= self.SHOT_THRESHOLD
        return action
