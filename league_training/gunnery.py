"""Apply the tactical bot's shell predictor to a policy manoeuvre."""

import math

from rl_policy import FORWARD_VALUES
from league_training.policy import CLOSE_RANGE, observed_enemy_release
from seedcup.game.engine import ray_wall
from seedcup.game.rules import HP, RELOAD_TICKS, TICK_HZ
from tactical_bot import HIT_RADIUS, MUZZLE, TURN_STEP, TacticalBot, angle_delta, clamp


class ClassicLeagueGunnery(TacticalBot):
    LEAD_WEIGHT = 0.55
    SHOT_THRESHOLD = 0.46

    def on_match_start(self, info):
        # The policy returns a world-space action. Keep physics in that space.
        super().on_match_start(info | {"side": "red"})

    def opening_manoeuvre(self, obs, manoeuvre):
        return manoeuvre

    def keep_planned_aim(self, x, y, heading, paths, gap):
        return False

    def release_shot(self, confidence, gap, engage):
        return confidence >= self.SHOT_THRESHOLD

    def crosses_shell(self, me, target, action, projectiles):
        x, y, heading = me["x"], me["y"], me["heading"]
        for points in projectiles:
            heading += action["turn"] * TURN_STEP
            x, y = self.advance(x, y, heading, action["forward"], target)
            if any((x - sx) ** 2 + (y - sy) ** 2 <= (HIT_RADIUS + 0.04) ** 2 for sx, sy in points):
                return True
        return False

    def safe_shot(self, obs, forwards, *, engage=True):
        me, enemy, zone = obs["self"], obs["enemy"], obs["zone"]
        x, y, heading = me["x"], me["y"], me["heading"]
        target = (enemy["x"], enemy["y"])
        gap = math.dist((x, y), target)
        if not enemy["alive"] or me["reload"] > 0.1 or gap > 13 or not self.line_clear(x, y, *target):
            return None
        bearing = math.degrees(math.atan2(target[1] - y, target[0] - x))
        if abs(angle_delta(bearing, heading)) > TURN_STEP + 16 + math.degrees(math.atan2(HIT_RADIUS, gap)):
            return None
        paths = self.target_paths(me, enemy, max(6, math.ceil(gap / 1.2) + 4))
        incoming = self.projectile_paths(self.previous_shells, me) if self.previous_shells else ()
        for forward in forwards:
            px, py = self.advance(x, y, heading, forward, target)
            turn, _ = self.aim(px, py, heading, paths, gap)
            aimed = heading + turn * TURN_STEP
            px, py = self.advance(x, y, aimed, forward, target)
            if math.dist((px, py), (zone["x"], zone["y"])) > zone["radius"]:
                continue
            action = {"forward": forward, "turn": turn, "fire": True}
            if incoming and self.crosses_shell(me, target, action, incoming):
                continue
            _, confidence = self.aim(px, py, aimed, paths, gap, fixed_heading=True)
            if self.release_shot(confidence, gap, engage):
                return action
        return None

    def opening_shot_available(self, obs):
        return self.safe_shot(obs, FORWARD_VALUES) is not None

    def resolve(self, obs, manoeuvre):
        me, enemy = obs["self"], obs["enemy"]
        incoming = self.track(obs)
        manoeuvre = self.opening_manoeuvre(obs, manoeuvre)
        action = manoeuvre | {"fire": False}
        target = (enemy["x"], enemy["y"])
        projectiles = self.projectile_paths(incoming, me) if incoming else ()
        dodging = any(projectiles) and self.crosses_shell(me, target, action, projectiles)
        if dodging:
            action["forward"], action["turn"] = self.combat_move(obs, action["turn"], action, projectiles)
        engage = manoeuvre["fire"]
        if not enemy["alive"] or me["reload"] > (0.3 if engage else 0.1):
            return action

        x, y, heading = me["x"], me["y"], me["heading"]
        gap = math.hypot(target[0] - x, target[1] - y)
        bearing = math.degrees(math.atan2(target[1] - y, target[0] - x))
        planned_heading = heading + action["turn"] * TURN_STEP
        if gap > 13 or abs(angle_delta(bearing, planned_heading)) > (40 if engage else 22):
            return action
        if gap >= 5 and not self.line_clear(x, y, *target):
            return action

        paths = self.target_paths(me, enemy, max(6, math.ceil(gap / 1.2) + 4))
        speed = action["forward"]
        planned_x, planned_y = self.advance(x, y, planned_heading, speed, target)
        aim_turn, _ = self.aim(planned_x, planned_y, heading, paths, gap)
        if dodging or (not engage and abs(aim_turn - action["turn"]) > 0.10):
            aim_turn = action["turn"]
        elif aim_turn != action["turn"] and self.keep_planned_aim(planned_x, planned_y, planned_heading, paths, gap):
            aim_turn = action["turn"]

        aimed_heading = heading + aim_turn * TURN_STEP
        aimed_x, aimed_y = self.advance(x, y, aimed_heading, speed, target)
        if aim_turn != action["turn"]:
            zone = obs["zone"]
            planned_radius = math.hypot(planned_x - zone["x"], planned_y - zone["y"])
            aimed_radius = math.hypot(aimed_x - zone["x"], aimed_y - zone["y"])
            unsafe_zone = aimed_radius > max(planned_radius + 0.01, zone["radius"] - 0.45)
            incoming_now = projectiles[0] if projectiles else ()
            unsafe_shell = any((aimed_x - sx) ** 2 + (aimed_y - sy) ** 2 < (HIT_RADIUS + 0.04) ** 2
                               for sx, sy in incoming_now)
            if not unsafe_zone and not unsafe_shell:
                action["turn"] = aim_turn
            else:
                aimed_x, aimed_y, aimed_heading = planned_x, planned_y, planned_heading

        if me["reload"] <= 0.1:
            _, confidence = self.aim(aimed_x, aimed_y, aimed_heading, paths, gap, fixed_heading=True)
            action["fire"] = self.release_shot(confidence, gap, engage)
        return action


class LeagueGunnery(ClassicLeagueGunnery):
    """Look farther ahead during the first exchange and use cover while reloading."""

    OPENING_HORIZON = 8

    def on_match_start(self, info):
        super().on_match_start(info)
        self.enemy_damaged = False

    def opening_manoeuvre(self, obs, manoeuvre):
        me, enemy, zone = obs["self"], obs["enemy"], obs["zone"]
        self.enemy_damaged |= enemy["hp"] < HP
        opening = not self.enemy_damaged and obs["frame"] < zone["shrink_start"] * TICK_HZ
        self.HORIZON = self.OPENING_HORIZON if opening and me["reload"] > 0.3 else super().HORIZON
        if not opening or me["reload"] <= 0.5 or obs["frame"] - self.enemy_fire_frame < RELOAD_TICKS - 3:
            return manoeuvre

        x, y, heading = me["x"], me["y"], me["heading"]
        ex, ey = target = (enemy["x"], enemy["y"])
        dx, dy = ex - x, ey - y
        if dx * dx + dy * dy > 11.0 ** 2:
            return manoeuvre
        bearing = math.degrees(math.atan2(dy, dx))
        if abs(angle_delta(bearing + 180.0, enemy["heading"])) > 28:
            return manoeuvre

        def exposure(forward, turn):
            px, py, h = x, y, heading
            visible = 0
            for _ in range(3):
                h += turn * TURN_STEP
                px, py = self.advance(px, py, h, forward, target)
                visible += self.line_clear(ex, ey, px, py)
            return visible

        planned_exposure = exposure(manoeuvre["forward"], manoeuvre["turn"])
        if planned_exposure < 2 or (me["hp"] >= enemy["hp"] and self.line_clear(ex, ey, x, y)):
            return manoeuvre
        alternatives = [
            (forward, turn)
            for forward in (-1.0, 1.0)
            for turn in (manoeuvre["turn"], -1.0, 0.0, 1.0)
        ]
        alternatives.append((0.0, manoeuvre["turn"]))
        risk, _, forward, turn = min(
            (exposure(forward, turn), abs(forward - manoeuvre["forward"]) + abs(turn - manoeuvre["turn"]),
             forward, turn)
            for forward, turn in alternatives
        )
        if risk <= planned_exposure - 2:
            return manoeuvre | {"forward": forward, "turn": turn}
        return manoeuvre


class DuelGunnery(LeagueGunnery):
    def on_match_start(self, info):
        super().on_match_start(info)
        self.last_pose = None
        self.drive_velocity = (0.0, 0.0)

    def track(self, obs):
        me = obs["self"]
        previous_hp = self.last_pose[2] if self.last_pose else None
        release = observed_enemy_release(obs, previous_hp, self.previous_shells, self.enemy_fire_frame)
        if self.last_pose and obs["frame"] == self.last_frame + 1:
            self.drive_velocity = (me["x"] - self.last_pose[0], me["y"] - self.last_pose[1])
        else:
            self.drive_velocity = (0.0, 0.0)
        self.last_pose = (me["x"], me["y"], me["hp"])
        incoming = super().track(obs)
        self.enemy_fire_frame = release
        return incoming

    def opening_manoeuvre(self, obs, manoeuvre):
        manoeuvre = super().opening_manoeuvre(obs, manoeuvre)
        me, enemy = obs["self"], obs["enemy"]
        delay = max(0, RELOAD_TICKS - 1 - (obs["frame"] - self.enemy_fire_frame))
        if not enemy["alive"] or me["reload"] <= 0.1 or delay > 3:
            return manoeuvre
        x, y = me["x"], me["y"]
        target = enemy["x"], enemy["y"]
        gap = math.dist((x, y), target)
        if gap > CLOSE_RANGE or not self.line_clear(*target, x, y):
            return manoeuvre

        # A new shell can hit before it ever appears in the observations.
        # Project the first possible release and the two aim points the enemy
        # can infer from our current position and last observed displacement.
        ex, ey = self.target_paths(me, enemy, delay + 1)[0][-1]
        reach = (delay + 1) * TURN_STEP
        flight_frames = math.ceil((gap + HIT_RADIUS) / 1.2)
        projectiles = [[] for _ in range(delay + flight_frames)]
        travel_ticks = delay + 1 + max(0, (gap - MUZZLE) / 1.2)
        vx, vy = self.drive_velocity
        bearings = set()
        for lead in (0.0, travel_ticks):
            angle = math.degrees(math.atan2(y + lead * vy - ey, x + lead * vx - ex))
            steering = clamp(angle_delta(angle, enemy["heading"]), -reach, reach)
            bearings.add(round(enemy["heading"] + steering, 3))
        for bearing in sorted(bearings):
            rad = math.radians(bearing)
            dx, dy = math.cos(rad), math.sin(rad)
            wall = ray_wall(self, ex, ey, dx, dy, MUZZLE + 1.2 * self.HORIZON + 1)
            if wall <= MUZZLE:
                continue
            shell = {"x": ex + MUZZLE * dx, "y": ey + MUZZLE * dy, "dx": dx, "dy": dy,
                     "range_left": wall - MUZZLE}
            for points, predicted in zip(projectiles[delay:], self.projectile_paths([shell], me)):
                points.extend(predicted)
        if not self.crosses_shell(me, target, manoeuvre, projectiles):
            return manoeuvre
        forward, turn = self.combat_move(obs, manoeuvre["turn"], manoeuvre, projectiles, prepare_shot=True)
        return manoeuvre | {"forward": forward, "turn": turn}

    def resolve(self, obs, manoeuvre):
        action = super().resolve(obs, manoeuvre)
        if not action["fire"] and obs["self"]["reload"] <= 0.1:
            drives = sorted(FORWARD_VALUES, key=lambda speed: abs(speed - action["forward"]))
            if action["forward"] not in drives:
                drives.insert(0, action["forward"])
            option = self.safe_shot(obs, drives, engage=manoeuvre["fire"])
            if option is not None:
                action = option
        return action

    def keep_planned_aim(self, x, y, heading, paths, gap):
        if gap > CLOSE_RANGE:
            return False
        _, confidence = self.aim(x, y, heading, paths, gap, fixed_heading=True)
        return confidence >= self.SHOT_THRESHOLD

    def release_shot(self, confidence, gap, engage):
        if gap <= CLOSE_RANGE and not engage:
            # Let the policy withhold a speculative shot. If every predicted
            # trajectory intersects the shell, take the guaranteed opportunity.
            return confidence >= 1.0 - 1e-6
        return super().release_shot(confidence, gap, engage)
