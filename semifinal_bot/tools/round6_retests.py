"""第六轮正式败局复测。默认离线列出进度，只有 challenge 会发起一组对战。"""

import argparse
from datetime import datetime
import json
import re
import time

import loss_retests as history
import site_ops as site
from versioning import BOT_ROOT, changed_sources


# 第六轮战绩表中的 25 场系列负局恰为第 1 至 25 名，按当轮名次固化队伍 ID。
# 来源为 .local/semifinal/evaluation-reviews/round-6-results.md，队名沿用历史名单。
OPPONENTS = (64, 34, 30, 128, 102, 92, 51, 115, 114, 48, 118, 78, 65,
             107, 83, 68, 85, 37, 120, 97, 129, 106, 76, 44, 73)
START = datetime.fromisoformat("2026-12-18T23:59:00+08:00").timestamp()
TEAM = 80
MATCHES = "/api/team/semifinal/matches/"


def receipt(room):
    if not re.fullmatch(r"[A-Z0-9]{6}", room):
        raise ValueError("房间码无效")
    path = site.DAILY_CONTROL / f"{room}.json"
    if not path.exists():
        return None
    state = json.loads(path.read_bytes())
    if (state["phase"] != "queued" or state["reply"]["code"] != room
            or state["started_at"] < START or state["defender"] not in OPPONENTS):
        return None
    return state


def progress():
    """Include narrow wins. An equal number of games won requires the official tiebreak."""
    wins, passed = set(), set()
    for row in history.recorded_series():
        if row.get("defense") or row["finished_at"] < START:
            continue
        proof = receipt(row["room"])
        if not proof:
            continue
        team = row["opponent"]
        if (proof["candidate"], proof["defender"]) != (row["submission"], team):
            raise ValueError(f"{row['room']} 入队回执与赛果不符")
        won = row["wins"] > row["losses"]
        if row["wins"] == row["losses"]:
            path = site.DAILY_CONTROL.parent / f"detail-{row['match']}.json"
            if not path.exists():
                raise ValueError(f"请用 record {row['match']} 核对平分系列的官方判定")
            match = json.loads(path.read_bytes())["match"]
            if (match["room"], match["team_a"], match["team_b"]) != (row["room"], TEAM, team):
                raise ValueError("平分系列详情与回执不符")
            won = match["winner"] == 0
        if won:
            wins.add(team)
            if row["passed"]:
                passed.add(team)
    return wins, passed


def order(board=None):
    names = history.targets()
    wins, passed = progress()
    live = {row["team_id"]: row for row in board["rows"]} if board else {}
    if board is not None and TEAM not in live:
        raise site.ChallengeBlocked("未找到本队的日常排名")
    for rank, team in enumerate(OPPONENTS, 1):
        name = names[team]["name"]
        status = None
        if team in wins:
            status = "已赢，6∶3 达标" if team in passed else "已赢"
        elif board is not None:
            row = live.get(team)
            if not row or not isinstance(row.get("rank"), int) or row["rank"] < 1:
                status = "暂无日常排名"
            elif row["name"].replace("\u200b", "").strip() != name:
                raise site.ChallengeBlocked(f"队伍 {team} 的名称已变，请核对正式榜单")
            else:
                try:
                    site.check_availability(board["challenge"], TEAM, team)
                except site.ChallengeBlocked as exc:
                    status = str(exc)
        yield rank, team, name, status


def check_order(session, opponent, named_opponent=None):
    board = site.get_json(session, site.STANDINGS)
    if named_opponent is not None:
        if opponent not in OPPONENTS or history.targets()[opponent]["name"] != named_opponent:
            raise site.ChallengeBlocked("指定队名与第六轮败局记录不符")
        own, rival = site.check_challenge(board, TEAM, opponent, retest_loss=True)
        if rival["name"].replace("\u200b", "").strip() != named_opponent or rival["rank"] >= own["rank"]:
            raise site.ChallengeBlocked("指定对手名称已变化或未排在本队之前")
        return
    pending = order(board)
    first = next((team for _, team, _, reason in pending if not reason), None)
    if first is None:
        raise site.ChallengeBlocked("暂无可复测的对手")
    if opponent != first:
        raise site.ChallengeBlocked(f"应先挑战第六轮排名更靠前且可用的队伍 {first}")


def selections(session, candidate):
    rows = site.get_json(session, site.SUBMISSIONS)["rows"]
    if site.daily_submission(rows) != candidate:
        raise site.ChallengeBlocked("请先核对已上传候选及日常出战版本")
    row = next(r for r in rows if r["id"] == candidate)
    return row, sorted(r["id"] for r in rows if r.get("activated_at"))


def challenge(session, candidate, opponent, *, named_opponent=None):
    """Use the selected daily submission, without any activation PUT or POST retry."""
    with site.daily_operation():
        last = site.DAILY_CONTROL / "last.json"
        if last.exists():
            previous = json.loads(last.read_bytes())
            if not previous.get("restored") or previous["phase"] in ("sending", "unconfirmed"):
                raise site.ChallengeBlocked("上次操作未核实，请先检查官网房间及日常出战")
            if previous["phase"] == "queued" and previous.get("evaluation_round") == 6:
                room = previous["reply"]["code"]
                if not any(r["room"] == room for r in history.recorded_series()):
                    raise site.ChallengeBlocked(f"请先核对并登记房间 {room} 的赛果")
                if previous["candidate"] == candidate:
                    raise site.ChallengeBlocked("请先复盘上一组，上传并启用下一版候选")
        if site.get_json(session, "/api/me")["user"]["id"] != TEAM:
            raise site.ChallengeBlocked("不是本队账号")
        check_order(session, opponent, named_opponent)
        row, official = selections(session, candidate)
        entry = re.fullmatch(r"v([1-9]\d*)/main\.cpp", row.get("entrypoint", ""))
        if not entry or int(entry[1]) <= 440 or row.get("runtime_passed") == 0:
            raise site.ChallengeBlocked("候选入口或运行检查异常")
        site.verify_ranked_candidate(row)
        if changed_sources(BOT_ROOT / f"v{entry[1]}", BOT_ROOT / "latest"):
            raise site.ChallengeBlocked("提交源码与 latest 不符")
        current, frozen = selections(session, candidate)
        if (frozen != official or current["sha256"] != row["sha256"]
                or current["entrypoint"] != row["entrypoint"] or current.get("runtime_passed") == 0):
            raise site.ChallengeBlocked("检查期间提交发生变化")
        check_order(session, opponent, named_opponent)
        state = dict(candidate=candidate, defense=candidate, defender=opponent,
                     started_at=time.time(), phase="sending", restored=False,
                     retest_loss=True, evaluation_round=6, official=official)
        if named_opponent is not None:
            state["named_opponent"] = named_opponent
        site.save_daily_operation(state)
        try:
            response = session.post(site.BASE + "/api/team/rehearsal/challenges",
                                    json={"defender": opponent}, timeout=30, allow_redirects=False)
            state["http_status"] = response.status_code
            if 400 <= response.status_code < 500:
                state["phase"] = "rejected"
            response.raise_for_status()
            if not 200 <= response.status_code < 300:
                raise ValueError("挑战状态未确认，请核对官网记录")
            reply = response.json()
            if not re.fullmatch(r"[A-Z0-9]{6}", reply.get("code", "")):
                raise ValueError("入队回执缺少有效房间码")
            state.update(phase="queued", reply=reply)
            return reply
        finally:
            if state["phase"] == "sending":
                state["phase"] = "unconfirmed"
            site.save_daily_operation(state)
            _, frozen = selections(session, candidate)
            state.update(restored=True, restored_at=time.time())
            site.save_daily_operation(state)
            if frozen != official:
                raise site.ChallengeBlocked("官网正式选择发生变化，请核对已保存的入队回执")


def record(session, ident):
    if not re.fullmatch(r"[a-f0-9]{32}", ident):
        raise ValueError("需要 32 位比赛编号")
    detail = site.get_json(session, MATCHES + ident)
    match = detail["match"]
    proof = receipt(match["room"])
    if (not proof or match["kind"] != "ranked" or match["id"] != ident
            or (match["team_a"], match["team_b"]) != (TEAM, proof["defender"])
            or not match.get("finished_at") or match["finished_at"] < proof["started_at"]
            or not match.get("games") or match["games"] != len(detail["rounds"])):
        raise ValueError("需要本轮主动入队回执及完整的官网积分赛赛果")
    with site.daily_operation():
        result = history.record_result(detail, TEAM, proof["candidate"])
        path = site.DAILY_CONTROL.parent / f"detail-{ident}.json"
        path.write_text(json.dumps(detail, ensure_ascii=False), encoding="utf-8")
    return dict(result, won=match["winner"] == 0)


def show(board=None):
    if board is not None:
        quota = board["challenge"]["quota"]
        print(f"今日主动 {quota['used']}/{quota['limit']}，同队上限 {quota['pair_limit']}")
    rows = list(order(board))
    for rank, team, name, reason in rows:
        print(f"{rank:2}  {team:3}  {name}  {reason or ('可挑战' if board else '待复测')}")
    if board is not None:
        print("下一队", next((team for _, team, _, reason in rows if not reason), "暂无"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action")
    commands.add_parser("order", help="查官网可挑战状态，按第六轮名次排序")
    one = commands.add_parser("challenge", help="按当前日常提交主动挑战一组")
    one.add_argument("submission", type=int)
    one.add_argument("opponent", type=int)
    one.add_argument("--named-opponent", help="用户点名复测时填完整队名，仍核验第六轮败局、实时名次及可用状态")
    commands.add_parser("record", help="登记本次主动复测结果").add_argument("match")
    args = parser.parse_args()
    if not args.action:
        return show()
    with site.connect() as session:
        if args.action == "order":
            return show(site.get_json(session, site.STANDINGS))
        if args.action == "challenge":
            result = challenge(session, args.submission, args.opponent, named_opponent=args.named_opponent)
        else:
            result = record(session, args.match)
        print(json.dumps(result, ensure_ascii=False))


if __name__ == "__main__":
    main()
