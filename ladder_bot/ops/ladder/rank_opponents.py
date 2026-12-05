"""Rank available ladder opponents using official head-to-head results and Elo."""

import argparse
import json
import math
import sys
import time
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))
from ladder_bot.fetch_replay import read_token
from online_eval import Api


def series_chance(wins, losses):
    """Probability of at least six wins in eleven maps with an uncertain win rate."""
    a, b = wins + 1, losses + 1
    norm = math.lgamma(a + b) - math.lgamma(a) - math.lgamma(b) - math.lgamma(a + b + 11)
    return sum(math.comb(11, k) * math.exp(norm + math.lgamma(a + k) + math.lgamma(b + 11 - k))
               for k in range(6, 12))


def ranked_board_rows(state, board):
    by_rank = {row["rank"]: row for row in state["rankings"]}
    eligible = {}
    for row in sorted((r for r in board["rows"] if r["state"] == "ranked"), key=lambda r: r["ladder_rank"]):
        entry = by_rank.get(row["ladder_rank"])
        if not entry or entry["name"] != row["name"] or row["effective_ladder_rank"] != len(eligible) + 1:
            raise ValueError("The two standings snapshots disagree. Refresh them before challenging.")
        eligible[entry["team_id"]] = row
    return eligible


def load_standings(api, project):
    # The two pages are separate requests. Another series can settle between them.
    for attempt in range(3):
        state = api.request("/api/rank-challenge")
        if not project:
            return state, None
        board = api.request("/api/public/competition/qualification")
        try:
            ranked_board_rows(state, board)
        except ValueError:
            if attempt == 2:
                raise
            time.sleep(1)
            continue
        return state, board


def loss_projection(state, board, team, opponent, candidate_score):
    """Worst overall rank consistent with the displayed, rounded pre-match Elo."""
    ladder = sorted(state["rankings"], key=lambda row: row["rank"])
    rated = {row["team_id"]: row["rating"] for row in ladder}
    eligible = ranked_board_rows(state, board)
    if not board["elo"] or team not in eligible or team == opponent or opponent not in rated:
        raise ValueError("Cannot project this Elo series from the current standings.")
    fixed = [key for key in eligible if key not in (team, opponent)]
    expectancy = 1 / (1 + 10 ** ((rated[opponent] - rated[team]) / 400))
    cost = 16 * expectancy
    # The website displays ratings rounded to integers. Moving either true
    # starting value by half a point shifts either final rating by at most 0.5.
    def slots(final_rating):
        first = sum(rated[key] > final_rating + 1 for key in fixed)
        last = sum(rated[key] >= final_rating - 1 for key in fixed)
        return range(first, last + 1)

    zero = board["ladder_zero_rank"]
    def ladder_points(place):
        return board["ladder_weight"] * max(0, zero - place) / (zero - 1)

    human = {key: row["total"] - ladder_points(row["effective_ladder_rank"]) for key, row in eligible.items()}
    high = max(board["historical_high"], candidate_score)
    if high > board["historical_high"]:
        human = {key: board["human_weight"] * (row["human_raw"] - 4333) / (high - 4333)
                 for key, row in eligible.items()}
    human[team] = board["human_weight"] * (candidate_score - 4333) / (high - 4333)
    us = rated[team] - cost
    them = rated[opponent] + cost
    worst_rank = 0
    for our_slot in slots(us):
        for their_slot in slots(them) if opponent in eligible else (None,):
            order = fixed.copy()
            if their_slot is not None:
                order.insert(their_slot, opponent)
            positions = [our_slot + int(their_slot is not None and their_slot < our_slot)]
            if their_slot == our_slot:
                positions = [our_slot + int(them > us)] if abs(them - us) > 1 else [our_slot, our_slot + 1]
            for pos in positions:
                ranked = order.copy()
                ranked.insert(pos, team)
                totals = sorted((-(human[key] + ladder_points(i)), i, key) for i, key in enumerate(ranked, 1))
                rank = next(i for i, (_, _, key) in enumerate(totals, 1) if key == team)
                if rank > worst_rank:
                    worst_rank = rank
                    score = human[team] + ladder_points(pos + 1)
    ranks = {r["team_id"]: r["rank"] for r in ladder}
    return {"own_rank": ranks[team], "opponent_rank": ranks[opponent], "loss_total_rank": worst_rank,
            "loss_total_score": round(score, 3), "loss_elo": round(-cost, 2)}


def with_archived_series(live_series, directory, team):
    matches = {match["id"]: match for match in live_series}
    for receipt in directory.glob("series_*.json"):
        try:
            data = json.loads(receipt.read_text(encoding="utf-8-sig"))
        except (OSError, ValueError):
            continue
        match = data.get("series") or {}
        series_id = match.get("id")
        if (series_id and series_id not in matches and match.get("status") == "finished" and
                match.get("elo_delta") is not None and team in (match.get("challenger"), match.get("defender"))):
            matches[series_id] = match
    return list(matches.values())


def rank_opponents(state, team, round_robin, low, high, include_last_opponent=False):
    own = next(row for row in state["rankings"] if row["team_id"] == team)
    quota = state["challenge_quota"]
    active = set(state["locked_teams"])
    ready = set(state["ready_teams"])
    history = defaultdict(list)
    settled = sorted((match for match in state["series"] if match["status"] == "finished"),
                     key=lambda record: record["id"], reverse=True)
    for match in settled:
        if team not in (match["challenger"], match["defender"]):
            continue
        attacks = match["challenger"] == team
        opponent = match["defender"] if attacks else match["challenger"]
        ours, theirs = match["challenger_wins"], match["defender_wins"]
        history[opponent].append((ours, theirs) if attacks else (theirs, ours))
    last_opponent = next((match["defender"] for match in settled if match["challenger"] == team), None)
    candidates = []
    for row in state["rankings"]:
        opponent = row["team_id"]
        used = quota["pairs"].get(str(opponent), 0)
        if (not low <= row["rank"] <= high or row["rank"] >= own["rank"] or opponent not in ready or
            used >= quota["pair_limit"] or (opponent == last_opponent and not include_last_opponent)):
            continue
        expected = 1 / (1 + 10 ** ((row["rating"] - own["rating"]) / 400))
        robin = round_robin.get(opponent)
        wins = losses = 0.0
        if robin and not robin["forfeit"]:
            places_gained = max(0, (robin.get("opponent_rank") or row["rank"]) - row["rank"])
            weight = 0.5 / (1 + places_gained / 10)
            wins = weight * (robin["wins"] + 0.5 * robin["draws"])
            losses = weight * (robin["losses"] + 0.5 * robin["draws"])
        for weight, (ours, theirs) in zip((1.0, 0.7, 0.45), history[opponent]):
            wins += weight * ours
            losses += weight * theirs
        support = wins + losses
        # A single older series gives a noisy estimate when either team has changed its bot.
        chance = (support * series_chance(wins, losses) + 6.0 * expected) / (support + 6.0)
        candidates.append(dict(rank=row["rank"], team_id=opponent, name=row["name"], elo=row["rating"],
            busy=opponent in active, today=used,
            cooldown_seconds=(state.get("opponent_cooldowns") or {}).get(str(opponent), 0),
            round_robin=(f"{robin['wins']}-{robin['losses']}"
            if robin and not robin["forfeit"] else None), recent=history[opponent][:3],
            estimated_delta=round(16 * (chance - expected), 2), estimated_win_rate=round(chance, 3)))
    return sorted(candidates, key=lambda item: (item["busy"], -item["estimated_delta"], item["today"]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--min-rank", type=int, default=9)
    parser.add_argument("--max-rank", type=int, default=15)
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--include-last-opponent", action="store_true")
    parser.add_argument("--candidate-score", type=float, help="Project the overall rank using this submission's official score.")
    parser.add_argument("--project-submission", type=int, help="Load the official score of an evaluated submission.")
    parser.add_argument("--check-team", type=int, help="Project one loss against this team and exit.")
    parser.add_argument("--api-log", type=Path, default=ROOT / ".local/api.txt")
    args = parser.parse_args()
    token = read_token(args.api_log)
    api = Api(token, "seedcup_session=" + token)
    team = int(api.request("/api/me")["user"]["id"])
    if args.project_submission:
        archive = api.request("/api/team/submissions")["submissions"]
        submission = next((row for row in archive if row["id"] == args.project_submission), None)
        evaluation = (submission or {}).get("evaluation") or {}
        if evaluation.get("status") != "completed" or evaluation.get("score") is None:
            parser.error("the submission must have a completed official evaluation")
        args.candidate_score = evaluation["score"]
    if args.check_team and args.candidate_score is None:
        parser.error("--check-team requires --candidate-score")
    state, board = load_standings(api, args.candidate_score is not None)
    if args.check_team:
        print(json.dumps(loss_projection(state, board, team, args.check_team, args.candidate_score)))
        return
    file = ROOT / "ladder_bot/results" / f"round_robin_{team}.json"
    rows = json.loads(file.read_text(encoding="utf-8-sig"))["rows"] if file.exists() else []
    if state.get("elo"):
        state["series"] = with_archived_series(state["series"], file.parent, team)
    candidates = rank_opponents(state, team, {r["opponent"]: r for r in rows}, args.min_rank, args.max_rank,
                                include_last_opponent=args.include_last_opponent)
    if args.candidate_score is not None:
        for item in candidates:
            item.update(loss_projection(state, board, team, item["team_id"], args.candidate_score))
    if args.json:
        print(json.dumps(candidates, ensure_ascii=False))
        return
    for item in candidates:
        availability = "忙" if item["busy"] else "空闲"
        downside = f"  负场总榜第{item['loss_total_rank']}" if args.candidate_score is not None else ""
        print(f"第{item['rank']:2}名  {item['name']}  ID={item['team_id']}  {availability}  "
              f"当日已打{item['today']}次  循环赛{item['round_robin']}  预计 Elo {item['estimated_delta']:+.2f}{downside}")


if __name__ == "__main__":
    main()
