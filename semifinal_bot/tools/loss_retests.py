"""Record settled BO11 retests without issuing or repeating challenges."""

import argparse
import json
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
TARGETS = ROOT / "semifinal_bot/loss_retest_targets.json"
PROGRESS = ROOT / ".local/semifinal/loss-retests/progress.json"
RECEIPTS = ROOT / ".local/semifinal/daily-submission"
# Used only to classify pre-metadata V350 records. New records carry `defense`
# explicitly because the selected daily submission can change.
DEFENSE_SUBMISSION = 1606


def targets():
    return {row["team_id"]: row for row in json.loads(TARGETS.read_bytes())["targets"]}


def recorded_series():
    return json.loads(PROGRESS.read_bytes())["series"] if PROGRESS.exists() else []


def settled_result(detail, team, submission):
    match = detail["match"]
    side = "a" if match["team_a"] == team else "b" if match["team_b"] == team else None
    if side is None or not match.get("finished_at"):
        raise ValueError("需要本队已结算的系列")
    other = "b" if side == "a" else "a"
    opponent = match["team_" + other]
    if opponent not in targets():
        raise ValueError("对手不在用户授权败局复测列表中")
    wins, losses = match["score_" + side], match["score_" + other]
    winner = match.get("winner")
    games = match.get("games")
    if games is not None and (not 6 <= games <= 11 or games < wins + losses or
                              (games < 11 and max(wins, losses) != 6) or
                              max(wins, losses) > 6 or min(wins, losses) < 0):
        raise ValueError("小局数与完整 BO11 赛果不符")
    if winner not in (0, 1, None) or (winner is None and (wins != losses or not detail.get("rounds"))):
        raise ValueError("需要有效赛果，作废或未完成的系列不能作为复测")
    return dict(match=match["id"], room=match["room"], opponent=opponent,
                submission=submission, finished_at=match["finished_at"],
                wins=wins, losses=losses,
                passed=(winner == (0 if side == "a" else 1) and wins == 6 and losses <= 3))


def qualified_opponents(series, *, defense=False):
    """Count each opponent once, using the recorded role for daily defense results."""
    return {row["opponent"] for row in series if row["passed"]
            and row.get("defense", row["submission"] == DEFENSE_SUBMISSION) == defense}


def check_receipt(result):
    """Fail closed on conflicting evidence, including a post-challenge V350 mix-up."""
    room = result["room"]
    if not isinstance(room, str) or not room.isalnum() or len(room) != 6:
        raise ValueError("官网房间码无效")
    receipt = RECEIPTS / (room + ".json")
    if not receipt.is_file():
        return True  # Older or incoming games have no saved active challenge receipt.
    state = json.loads(receipt.read_bytes())
    if (state.get("phase") != "queued" or state.get("reply", {}).get("code") != room
            or state.get("candidate") != result["submission"]
            or state.get("defender") != result["opponent"]):
        raise ValueError("房间回执与复测提交或对手不一致，须核对实际锁定版本")
    return False


def record_result(detail, team, submission):
    result = settled_result(detail, team, submission)
    result["defense"] = check_receipt(result)
    progress = json.loads(PROGRESS.read_bytes()) if PROGRESS.exists() else {"series": []}
    prior = next((r for r in progress["series"] if r["match"] == result["match"]), None)
    if prior and prior != result:
        raise ValueError("同一系列已有不同提交或结果记录，须先核对实际锁定提交")
    if prior is None:
        progress["series"].append(result)
        PROGRESS.parent.mkdir(parents=True, exist_ok=True)
        temp = PROGRESS.with_suffix(".tmp")
        temp.write_text(json.dumps(progress, ensure_ascii=False, indent=2), encoding="utf-8")
        temp.replace(PROGRESS)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("match", nargs="?", help="已结算比赛编号，省略则仅列目标和已记录结果")
    parser.add_argument("--submission", type=int, help="经入队回执核对的实际出战提交")
    args = parser.parse_args()
    if args.match:
        if args.submission is None:
            parser.error("记录赛果需要 --submission")
        from site_ops import connect, get_json
        with connect() as session:
            team = get_json(session, "/api/me")["user"]["id"]
            detail = get_json(session, "/api/team/semifinal/matches/" + args.match)
        print(json.dumps(record_result(detail, team, args.submission), ensure_ascii=False))
    else:
        history = recorded_series()
        registered = targets()
        candidates = qualified_opponents(history) & registered.keys()
        defenses = qualified_opponents(history, defense=True) & registered.keys()
        formal = {ident for ident, row in registered.items()
                  if any(key.startswith("e4-") for key in row["evidence"])}
        print(f"主动候选 {len(candidates)}/{len(registered)} 队达标，"
              f"第4轮 {len(candidates & formal)}/{len(formal)}，"
              f"补充对手 {len(candidates - formal)}/{len(registered)-len(formal)}。"
              f"日常防守另有 {len(defenses)} 队达标。")
        for ident, row in registered.items():
            series = [r for r in history if r["opponent"] == ident]
            print(ident, row["name"], "候选达标" if ident in candidates else
                  "仅防守达标" if ident in defenses else "待验证",
                  [(r["wins"], r["losses"], r["submission"]) for r in series])


if __name__ == "__main__":
    main()
