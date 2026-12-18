"""Operate semifinal submissions, practice rooms and daily ranked challenges."""

from __future__ import annotations

import argparse
import json
import os
import re
import time
from contextlib import contextmanager
from pathlib import Path

import requests
from loss_retests import (DEFENSE_SUBMISSION, qualified_opponents, recorded_series,
                          targets as loss_retest_targets)


ROOT = Path(__file__).resolve().parents[2]
BASE = "https://tank.dian.org.cn"
SUBMISSIONS = "/api/team/semifinal/submissions"
PRACTICE = "/api/team/semifinal/pvp-practice"
STANDINGS = "/api/team/semifinal/elo?estimates=true"
RANKED_TARGET = 5
DAILY_CONTROL = ROOT / ".local/semifinal/daily-submission"


class ChallengeBlocked(ValueError):
    """No request was sent because the latest daily ladder state disallows it."""


def top_five_target(own, opponent, *, goal_rank=RANKED_TARGET):
    return bool(own and opponent and type(own.get("rank")) is int
                and type(opponent.get("rank")) is int
                and type(goal_rank) is int and 1 <= goal_rank <= RANKED_TARGET
                and own["rank"] > goal_rank
                and 1 <= opponent["rank"] <= RANKED_TARGET and opponent["rank"] < own["rank"]
                and own["team_id"] != opponent["team_id"])


def check_challenge(board, team, defender, *, goal_rank=RANKED_TARGET, retest_loss=False):
    own = next((r for r in board["rows"] if r["team_id"] == team), None)
    rival = next((r for r in board["rows"] if r["team_id"] == defender), None)
    if retest_loss:
        if not (own and rival and team != defender and defender in loss_retest_targets()
                and type(own.get("rank")) is int and own["rank"] >= 1
                and type(rival.get("rank")) is int and rival["rank"] >= 1):
            raise ChallengeBlocked("仅可复测用户授权的正式或被挑战败局对手")
    elif not top_five_target(own, rival, goal_rank=goal_rank):
        raise ChallengeBlocked(f"只挑战排名高于本队的前五队伍，到达第 {goal_rank} 名后停止")
    check_availability(board["challenge"], team, defender)
    return own, rival


def check_availability(state, team, defender):
    if state["current"] or any(t in state["locked"] for t in (team, defender)):
        raise ChallengeBlocked("当前已有对局或队伍已锁定")
    quota = state["quota"]
    key = str(defender)
    if not state["enabled"] or defender not in state["ready"]:
        raise ChallengeBlocked("积分挑战暂不可用或对手未准备")
    if quota["used"] >= quota["limit"] or quota["pairs"].get(key, 0) >= quota["pair_limit"]:
        raise ChallengeBlocked("已用完今日挑战额度或同一对手额度")
    if quota["cooldown"] > 0 or quota["opponents"].get(key, 0) > 0:
        raise ChallengeBlocked("挑战仍在冷却中")


def ranked_retests(board, team, series, *, round_five_first=False):
    """Keep live Elo order inside each requested formal-loss priority group."""
    targets = loss_retest_targets()
    pending = targets.keys() - qualified_opponents(series) - {team}
    ranked = [row for row in board["rows"] if row["team_id"] in pending
              and type(row.get("rank")) is int and row["rank"] >= 1]
    def order(row):
        rank = targets[row["team_id"]].get("round5_loss_rank") if round_five_first else None
        group = 2 if rank is None else 0 if rank <= 5 else 1
        return group, row["rank"]

    for row in sorted(ranked, key=order):
        try:
            check_availability(board["challenge"], team, row["team_id"])
        except ChallengeBlocked as exc:
            yield row, str(exc)
        else:
            yield row, None


def check_selection(board, team, defender, *, goal_rank, retest_loss, round_five_first=False):
    if round_five_first and not retest_loss:
        raise ChallengeBlocked("第五轮优先仅适用于 --retest-loss")
    own, rival = check_challenge(board, team, defender, goal_rank=goal_rank,
                                 retest_loss=retest_loss)
    if retest_loss:
        order = ranked_retests(board, team, recorded_series(), round_five_first=round_five_first)
        first = next((row for row, reason in order if not reason), None)
        if first is None:
            raise ChallengeBlocked("暂无可挑战的未达标对手")
        if first["team_id"] != defender:
            raise ChallengeBlocked(f"复测应先挑战日常榜第 {first['rank']} 名，队伍 {first['team_id']}")
    return own, rival


def daily_submission(rows):
    active = [row["id"] for row in rows if row.get("practice_activated_at")]
    if len(active) != 1:
        raise ValueError("官网日常出战提交数量异常")
    return active[0]


def set_daily_submission(session, submission):
    """Retry only the idempotent selection PUT, verifying even a lost reply."""
    error = None
    for delay in (0, 1, 3):
        if delay:
            time.sleep(delay)
        try:
            response = session.put(BASE + SUBMISSIONS + "/practice-active",
                                   json={"submission_id": submission}, timeout=20)
            response.raise_for_status()
        except requests.RequestException as exc:
            error = exc
        try:
            if daily_submission(get_json(session, SUBMISSIONS)["rows"]) == submission:
                return
        except requests.RequestException as exc:
            error = exc
    raise RuntimeError(f"无法确认日常出战已恢复或切换为 {submission}") from error


@contextmanager
def daily_operation():
    """Serialize temporary activation across local challenge entry points."""
    DAILY_CONTROL.mkdir(parents=True, exist_ok=True)
    with (DAILY_CONTROL / "lock").open("a+b") as lock:
        lock.seek(0)
        if os.name == "nt":
            import msvcrt
            msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield


def save_daily_operation(state):
    path = DAILY_CONTROL / "last.json"
    temp = path.with_suffix(".tmp")
    temp.write_text(json.dumps(state, ensure_ascii=False, indent=2), encoding="utf-8")
    temp.replace(path)
    # Keep the candidate, rival and restoration receipt after the next
    # challenge replaces last.json. Only use a verified room code as a name.
    code = (state.get("reply") or {}).get("code")
    if state.get("phase") == "queued" and re.fullmatch(r"[A-Z0-9]{6}", str(code)):
        receipt = DAILY_CONTROL / f"{code}.json"
        temp.write_text(json.dumps(state, ensure_ascii=False, indent=2), encoding="utf-8")
        temp.replace(receipt)


def recover_daily_operation(session):
    """Finish an interrupted restore before overwriting its challenge receipt.

    The caller holds daily_operation(). Recovery never sends a challenge.
    """
    path = DAILY_CONTROL / "last.json"
    if not path.exists():
        return
    state = json.loads(path.read_bytes())
    if not state.get("restored"):
        rows = get_json(session, SUBMISSIONS)["rows"]
        target = state.get("defense")
        if target not in {row["id"] for row in rows}:
            target = daily_submission(rows)
        set_daily_submission(session, target)
        state.update(restored=True, restored_at=time.time(), recovered=True)
        save_daily_operation(state)
        print(f"上次临时切换已恢复日常出战提交 {target}，未重发挑战。", flush=True)


def restore_defense(session):
    """Recover a pending temporary switch and otherwise preserve daily selection."""
    with daily_operation():
        recover_daily_operation(session)
        rows = get_json(session, SUBMISSIONS)["rows"]
        selected = daily_submission(rows)
        path = DAILY_CONTROL / "last.json"
        if path.exists():
            state = json.loads(path.read_bytes())
            state.update(restored=True, restored_at=time.time(), defense=selected)
            save_daily_operation(state)
        print(f"日常出战已核验保留提交 {selected}。", flush=True)


def verify_ranked_candidate(row):
    """Check the server's actual archive before opening a temporary activation window."""
    entry = row.get("entrypoint", "")
    match = re.fullmatch(r"(v([0-9]+))/main\.cpp", entry)
    if not match or int(match[2]) <= 421:
        return  # Older submissions predate the historical tournament.
    from compare_previous import BUILD, digest, require_win
    package = BUILD / f"semifinal-{match[1]}.zip"
    if not package.exists() or digest(package) != row.get("sha256"):
        raise ChallengeBlocked("候选与本地已验证压缩包不符")
    try:
        require_win(package)
    except (OSError, ValueError) as error:
        raise ChallengeBlocked(str(error)) from error


def start_ranked(session, submission, defender, *, goal_rank=RANKED_TARGET, retest_loss=False,
                 round_five_first=False):
    """Temporarily select a candidate, enqueue ONCE, then restore prior daily selection.

    The platform freezes both submissions when it accepts the queue entry.
    A timeout may still have queued a BO11. Never retry the challenge POST.
    """
    with daily_operation():
        recover_daily_operation(session)
        team = get_json(session, "/api/me")["user"]["id"]
        rows = get_json(session, SUBMISSIONS)["rows"]
        defense = daily_submission(rows)
        ids = {row["id"] for row in rows}
        if submission not in ids or defense not in ids:
            raise ChallengeBlocked("候选或当前日常出战提交不在本队提交列表中")
        verify_ranked_candidate(next(row for row in rows if row["id"] == submission))
        state = dict(candidate=submission, defender=defender, defense=defense,
                     started_at=time.time(), phase="checking", restored=False,
                     retest_loss=retest_loss, round_five_first=round_five_first)
        save_daily_operation(state)
        try:
            # Reject busy/cooling targets before opening the temporary window.
            check_selection(get_json(session, STANDINGS), team, defender,
                            goal_rank=goal_rank, retest_loss=retest_loss, round_five_first=round_five_first)
            state["phase"] = "activating"
            save_daily_operation(state)
            set_daily_submission(session, submission)
            # Recheck immediately before POST. Eligibility may have changed.
            own, rival = check_selection(get_json(session, STANDINGS), team, defender,
                                        goal_rank=goal_rank, retest_loss=retest_loss, round_five_first=round_five_first)
            state["phase"] = "sending"
            save_daily_operation(state)
            response = session.post(BASE + "/api/team/rehearsal/challenges",
                                    json={"defender": defender}, timeout=30)
            state.update(phase="queued" if response.ok else "rejected", http_status=response.status_code)
            if response.ok:
                # Malformed JSON must not prevent the finally block restoring the prior daily selection.
                state["reply"] = response.json()
            save_daily_operation(state)
            return response, own, rival
        finally:
            # Runs on HTTP errors, timeouts, Ctrl+C, and successful queueing.
            # A hard kill cannot execute finally. last.json and restore-defense
            # retain a recovery path, without ever repeating a challenge POST.
            if state["phase"] == "sending":
                state["phase"] = "unconfirmed"
            try:
                set_daily_submission(session, defense)
            except BaseException:
                state["restored"] = False
                save_daily_operation(state)
                raise
            state.update(restored=True, restored_at=time.time())
            save_daily_operation(state)
            print(f"日常出战已核验恢复提交 {defense}，正式测评版本未改动。", flush=True)


def connect() -> requests.Session:
    credentials = (ROOT / "docs/private/比赛账号.md").read_text(encoding="utf-8")
    username = re.search(r"账号\s*[：:]\s*`?([^`\s]+)", credentials)
    password = re.search(r"(?<!备用)密码\s*[：:]\s*`?([^`\s]+)", credentials)
    backup = re.search(r"(?:夜间)?备用密码\s*[：:]\s*`?([^`\s]+)", credentials)
    if username is None or password is None:
        raise ValueError("无法从本地私有配置读取登录信息")
    # A gateway outage just after queueing must not lose a pending review.
    # Keep retries local to login so no challenge or upload can be resent.
    backoff = (0, 10, 30, 60)
    for attempt, delay in enumerate(backoff, 1):
        if delay:
            time.sleep(delay)
        session = requests.Session()
        try:
            login = {"username": username.group(1), "password": password.group(1)}
            if backup:
                # Use the same availability flag and login mode as the website.
                # Never try a regular password as a night password or vice versa.
                info = get_json(session, "/api/public/signup")
                if info.get("night_login_open") is True:
                    login.update(night_backup=True, password=backup.group(1))
            response = session.post(BASE + "/api/login", json=login, timeout=20)
            response.raise_for_status()
            session.headers["Authorization"] = "Bearer " + response.json()["token"]
            return session
        except requests.RequestException as exc:
            session.close()
            status = exc.response.status_code if exc.response is not None else None
            transient = status in (502, 503, 504) or isinstance(exc, (requests.Timeout, requests.ConnectionError))
            if attempt == len(backoff) or not transient or isinstance(exc, requests.exceptions.SSLError):
                raise
        except (ValueError, KeyError, TypeError):
            session.close()
            raise


def request(session: requests.Session, method: str, path: str, **kwargs) -> requests.Response:
    response = session.request(method, BASE + path, timeout=60, **kwargs)
    if not response.ok:
        raise SystemExit(f"HTTP {response.status_code}: {response.text}")
    return response


def get_json(session: requests.Session, path: str):
    response = session.get(BASE + path, timeout=25)
    response.raise_for_status()
    return response.json()


def publish_daily(session, version, archive, note, *, expected_daily=None, official=None):
    """Upload once, then match the server archive before changing daily play."""
    from compare_previous import digest, require_win
    from zipfile import ZipFile

    require_win(archive)
    fingerprint = digest(archive)
    with ZipFile(archive) as package:
        entry = json.loads(package.read("submission.json"))["entrypoint"]

    def selections():
        rows = get_json(session, SUBMISSIONS)["rows"]
        return rows, sorted(r["id"] for r in rows if r.get("activated_at"))

    with daily_operation():
        recover_daily_operation(session)
        rows, frozen = selections()
        if official is not None and frozen != sorted(official):
            raise RuntimeError("正式测评选择与预期不符")
        old = daily_submission(rows)
        matches = [r for r in rows if r["sha256"] == fingerprint]
        if expected_daily is not None and old != expected_daily and not any(r["id"] == old for r in matches):
            raise RuntimeError("日常出战已由其他操作者切换")
        if not matches:
            with archive.open("rb") as file:
                result = request(session, "POST", SUBMISSIONS,
                                 data={"version": version, "note": note},
                                 files={"file": (archive.name, file, "application/zip")})
            ident = result.json()["id"]
            rows, current = selections()
            if current != frozen:
                raise RuntimeError("上传期间正式测评选择发生变化")
            matches = [r for r in rows if r["id"] == ident]
        if len(matches) != 1:
            raise RuntimeError("无法唯一确定官网候选提交")
        row = matches[0]
        if (row["sha256"] != fingerprint or row["entrypoint"] != entry
                or row.get("runtime_passed") == 0):
            raise RuntimeError("官网候选包、入口或运行检查不符")
        ident = row["id"]
        if daily_submission(rows) not in (old, ident):
            raise RuntimeError("上传期间日常出战发生变化")
        if daily_submission(rows) != ident:
            set_daily_submission(session, ident)
        rows, current = selections()
        if daily_submission(rows) != ident or current != frozen:
            raise RuntimeError(f"请核查官网日常提交 {ident} 与正式测评选择")
        return next(r for r in rows if r["id"] == ident)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    commands.add_parser("status", help="查询提交、练习房和邀请状态")
    commands.add_parser("rankings", help="查询日常积分榜、锁定队伍、挑战冷却和剩余额度")
    order = commands.add_parser("retest-order", help="按日常 Elo 榜列出未达标的败局对手与可挑战状态，不发起挑战")
    pve = commands.add_parser("pve", help="创建单局官方人机房，进房后由房主开始")
    pve.add_argument("submission", type=int)
    pve.add_argument("map", type=int, choices=range(10))
    commands.add_parser("restore-defense", help="恢复未完成的临时切换，否则保留当前日常出战")
    ranked = commands.add_parser("challenge", help="临时切换候选挑战一组，随后恢复原日常出战")
    ranked.add_argument("submission", type=int)
    ranked.add_argument("opponent", type=int)
    ranked.add_argument("--goal-rank", type=int, default=RANKED_TARGET, choices=range(1, RANKED_TARGET + 1))
    ranked.add_argument("--retest-loss", action="store_true", help="只复测日常榜排名最高且可挑战的未达标败局对手")
    for command in (order, ranked):
        command.add_argument("--round-five-first", action="store_true",
                             help="优先第五轮前五中的败局对手，再选当轮其余败局队伍，组内按日常 Elo 排序")
    commands.add_parser("opponents", help="列出可邀请的队伍")
    room = commands.add_parser("room", help="查询指定复赛练习房的当前比分和记录")
    room.add_argument("code")

    upload = commands.add_parser("upload", help="上传策略 ZIP，核对包后自动设为日常出战")
    upload.add_argument("version")
    upload.add_argument("file", type=Path)

    for name in ("practice", "official", "match"):
        command = commands.add_parser(name)
        command.add_argument("id", type=int, help="本队提交编号")

    self_play = commands.add_parser("self-play")
    self_play.add_argument("id", type=int)
    self_play.add_argument("other_id", type=int)

    invite = commands.add_parser("invite")
    invite.add_argument("id", type=int)
    invite.add_argument("opponent", type=int)

    cancel = commands.add_parser("cancel")
    cancel.add_argument("request_id", type=int)

    for name in ("download-request", "download"):
        command = commands.add_parser(name)
        command.add_argument("code")

    args = parser.parse_args()
    session = connect()
    if args.action == "upload":
        row = publish_daily(session, args.version, args.file, "C++ 三车协同测试")
        print(json.dumps(row, ensure_ascii=False))
        return
    if args.action == "restore-defense":
        restore_defense(session)
        return
    if args.action == "status":
        for path in (SUBMISSIONS, PRACTICE, PRACTICE + "/notifications"):
            data = request(session, "GET", path).json()
            if path == PRACTICE:
                data["opponents"] = len(data.get("opponents", []))
            print(path, json.dumps(data, ensure_ascii=False))
        return
    if args.action == "opponents":
        data = request(session, "GET", PRACTICE).json()
        print(json.dumps(data.get("opponents", []), ensure_ascii=False, indent=2))
        return
    if args.action == "rankings":
        print(json.dumps(request(session, "GET", STANDINGS).json(), ensure_ascii=False))
        return
    if args.action == "retest-order":
        team = get_json(session, "/api/me")["user"]["id"]
        board = get_json(session, STANDINGS)
        quota = board["challenge"]["quota"]
        print(f"今日主动 {quota['used']}/{quota['limit']}，同队上限 {quota['pair_limit']}")
        selected = None
        targets = loss_retest_targets()
        for row, reason in ranked_retests(board, team, recorded_series(), round_five_first=args.round_five_first):
            if not reason and selected is None:
                selected = row["team_id"]
            rank = targets[row["team_id"]].get("round5_loss_rank") if args.round_five_first else None
            print(row["rank"], row["team_id"], row["name"], reason or "可挑战",
                  f"第五轮第 {rank}" if rank else "")
        print("下一队", selected if selected is not None else "暂无")
        return
    if args.action == "room":
        data = request(session, "GET", PRACTICE).json()
        found = next((room for room in data.get("rooms", []) if room["code"] == args.code), None)
        if found is None:
            raise SystemExit(f"未找到本队练习房 {args.code}")
        print(json.dumps(found, ensure_ascii=False))
        return
    if args.action in ("practice", "official"):
        path = "/practice-active" if args.action == "practice" else "/active"
        response = request(session, "PUT", SUBMISSIONS + path, json={"submission_id": args.id})
    elif args.action == "pve":
        response = request(session, "POST", "/api/team/rehearsal/rooms", json={
            "mode": "zone", "map_index": args.map, "practice": True, "games": 1,
            "control": "strategy", "submission_id": args.submission,
        })
    elif args.action == "challenge":
        try:
            response, _, _ = start_ranked(session, args.submission, args.opponent,
                                          goal_rank=args.goal_rank, retest_loss=args.retest_loss,
                                          round_five_first=args.round_five_first)
        except ChallengeBlocked as exc:
            raise SystemExit(str(exc)) from exc
        if not response.ok:
            raise SystemExit(f"HTTP {response.status_code}: {response.text}")
    elif args.action == "self-play":
        response = request(session, "POST", PRACTICE + "/self-play", json={
            "submission_id": args.id, "other_submission_id": args.other_id,
        })
    elif args.action == "match":
        response = request(session, "POST", PRACTICE + "/match", json={"submission_id": args.id})
    elif args.action == "invite":
        response = request(session, "POST", PRACTICE + "/invite", json={
            "submission_id": args.id, "opponent": args.opponent,
        })
    elif args.action == "cancel":
        response = request(session, "DELETE", PRACTICE + f"/request/{args.request_id}")
    elif args.action == "download-request":
        response = request(session, "POST", PRACTICE + f"/rooms/{args.code}/download-request")
    else:
        response = request(session, "GET", PRACTICE + f"/rooms/{args.code}/replays/download")
        destination = ROOT / ".local/semifinal" / f"practice-{args.code}.zip"
        destination.parent.mkdir(parents=True, exist_ok=True)
        destination.write_bytes(response.content)
        print(f"saved {destination} ({len(response.content)} bytes)")
        return
    print(json.dumps(response.json(), ensure_ascii=False))


if __name__ == "__main__":
    main()
