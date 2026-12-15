"""Operate semifinal submissions, practice rooms and daily ranked challenges."""

from __future__ import annotations

import argparse
import json
import re
import time
from pathlib import Path

import requests


ROOT = Path(__file__).resolve().parents[2]
BASE = "https://tank.dian.org.cn"
SUBMISSIONS = "/api/team/semifinal/submissions"
PRACTICE = "/api/team/semifinal/pvp-practice"
STANDINGS = "/api/team/semifinal/elo?estimates=true"
RANKED_TARGET = 5


class ChallengeBlocked(ValueError):
    """No request was sent because the latest daily ladder state disallows it."""


def top_five_target(own, opponent, *, goal_rank=RANKED_TARGET):
    return bool(own and opponent and type(own.get("rank")) is int
                and type(opponent.get("rank")) is int
                and type(goal_rank) is int and 1 <= goal_rank <= RANKED_TARGET
                and own["rank"] > goal_rank
                and 1 <= opponent["rank"] <= RANKED_TARGET and opponent["rank"] < own["rank"]
                and own["team_id"] != opponent["team_id"])


def check_challenge(board, team, defender, *, goal_rank=RANKED_TARGET):
    own = next((r for r in board["rows"] if r["team_id"] == team), None)
    rival = next((r for r in board["rows"] if r["team_id"] == defender), None)
    if not top_five_target(own, rival, goal_rank=goal_rank):
        raise ChallengeBlocked(f"只挑战排名高于本队的前五队伍，到达第 {goal_rank} 名后停止")
    state = board["challenge"]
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
    return own, rival


def start_ranked(session, submission, defender, *, goal_rank=RANKED_TARGET):
    """Always fetch fresh standings last. A previously selected opponent may now be sixth."""
    team = get_json(session, "/api/me")["user"]["id"]
    rows = get_json(session, SUBMISSIONS)["rows"]
    active = [r["id"] for r in rows if r.get("practice_activated_at")]
    if active != [submission]:
        raise ChallengeBlocked("指定版本与官网当前日常出战提交不一致")
    own, rival = check_challenge(get_json(session, STANDINGS), team, defender, goal_rank=goal_rank)
    response = session.post(BASE + "/api/team/rehearsal/challenges", json={"defender": defender}, timeout=30)
    return response, own, rival


def connect() -> requests.Session:
    credentials = (ROOT / "docs/private/比赛账号.md").read_text(encoding="utf-8")
    username = re.search(r"账号\s*[：:]\s*`?([^`\s]+)", credentials)
    password = re.search(r"密码\s*[：:]\s*`?([^`\s]+)", credentials)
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
            response = session.post(
                BASE + "/api/login",
                json={"username": username.group(1), "password": password.group(1)},
                timeout=20,
            )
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


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    commands.add_parser("status", help="查询提交、练习房和邀请状态")
    commands.add_parser("rankings", help="查询日常积分榜、锁定队伍、挑战冷却和剩余额度")
    pve = commands.add_parser("pve", help="创建单局官方人机房，进房后由房主开始")
    pve.add_argument("submission", type=int)
    pve.add_argument("map", type=int, choices=range(10))
    ranked = commands.add_parser("challenge", help="用指定日常出战提交向当前前五发起一场积分挑战")
    ranked.add_argument("submission", type=int)
    ranked.add_argument("opponent", type=int)
    ranked.add_argument("--goal-rank", type=int, default=RANKED_TARGET, choices=range(1, RANKED_TARGET + 1))
    commands.add_parser("opponents", help="列出可邀请的队伍")
    room = commands.add_parser("room", help="查询指定复赛练习房的当前比分和记录")
    room.add_argument("code")

    upload = commands.add_parser("upload", help="上传策略 ZIP")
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
    if args.action == "room":
        data = request(session, "GET", PRACTICE).json()
        found = next((room for room in data.get("rooms", []) if room["code"] == args.code), None)
        if found is None:
            raise SystemExit(f"未找到本队练习房 {args.code}")
        print(json.dumps(found, ensure_ascii=False))
        return
    if args.action == "upload":
        with args.file.open("rb") as archive:
            response = request(
                session, "POST", SUBMISSIONS,
                data={"version": args.version, "note": "C++ 三车协同测试"},
                files={"file": (args.file.name, archive, "application/zip")},
            )
    elif args.action in ("practice", "official"):
        path = "/practice-active" if args.action == "practice" else "/active"
        response = request(session, "PUT", SUBMISSIONS + path, json={"submission_id": args.id})
    elif args.action == "pve":
        response = request(session, "POST", "/api/team/rehearsal/rooms", json={
            "mode": "zone", "map_index": args.map, "practice": True, "games": 1,
            "control": "strategy", "submission_id": args.submission,
        })
    elif args.action == "challenge":
        try:
            response, _, _ = start_ranked(session, args.submission, args.opponent, goal_rank=args.goal_rank)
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
