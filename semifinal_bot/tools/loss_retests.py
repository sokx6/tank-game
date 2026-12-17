"""Record settled BO11 retests without issuing or repeating challenges."""

import argparse
import json
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
TARGETS = ROOT / "semifinal_bot/loss_retest_targets.json"
PROGRESS = ROOT / ".local/semifinal/loss-retests/progress.json"


def targets():
    return {row["team_id"]: row for row in json.loads(TARGETS.read_bytes())["targets"]}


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
    if winner not in (0, 1, None) or (winner is None and (wins != losses or not detail.get("rounds"))):
        raise ValueError("需要有效赛果，作废或未完成的系列不能作为复测")
    return dict(match=match["id"], room=match["room"], opponent=opponent,
                submission=submission, finished_at=match["finished_at"],
                wins=wins, losses=losses,
                passed=(winner == (0 if side == "a" else 1) and wins == 6 and losses <= 3))


def record_result(detail, team, submission):
    result = settled_result(detail, team, submission)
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
        progress = json.loads(PROGRESS.read_bytes()) if PROGRESS.exists() else {"series": []}
        for ident, row in targets().items():
            series = [r for r in progress["series"] if r["opponent"] == ident]
            print(ident, row["name"], "达标" if any(r["passed"] for r in series) else "待验证",
                  [(r["wins"], r["losses"], r["submission"]) for r in series])


if __name__ == "__main__":
    main()
