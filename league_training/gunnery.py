"""Apply the tactical bot's shell predictor to a policy manoeuvre."""

import math

from seedcup.game.rules import HP, RELOAD_TICKS, TICK_HZ
from tactical_bot import HIT_RADIUS, TURN_STEP, TacticalBot, angle_delta


class ClassicLeagueGunnery(TacticalBot):
    LEAD_WEIGHT = 0.55
    SHOT_THRESHOLD = 0.46

    def on_match_start(self, info):
        # The policy returns a world-space action. Keep physics in that space.
        super().on_match_start(info | {"side": "red"})

    def opening_manoeuvre(self, obs, manoeuvre):
        return manoeuvre

    def crosses_shell(self, me, target, action, projectiles):
        x, y, heading = me["x"], me["y"], me["heading"]
        for points in projectiles:
            heading += action["turn"] * TURN_STEP
            x, y = self.advance(x, y, heading, action["forward"], target)
            if any((x - sx) ** 2 + (y - sy) ** 2 <= (HIT_RADIUS + 0.04) ** 2 for sx, sy in points):
                return True
        return False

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
            action["fire"] = confidence >= self.SHOT_THRESHOLD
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
