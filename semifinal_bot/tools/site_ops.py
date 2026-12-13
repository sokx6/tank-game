"""Operate semifinal submissions, practice rooms and daily ranked challenges."""

from __future__ import annotations

import argparse
import json
import re
from pathlib import Path

import requests


ROOT = Path(__file__).resolve().parents[2]
BASE = "https://tank.dian.org.cn"
SUBMISSIONS = "/api/team/semifinal/submissions"
PRACTICE = "/api/team/semifinal/pvp-practice"
STANDINGS = "/api/team/semifinal/elo?estimates=true"


def connect() -> requests.Session:
    credentials = (ROOT / "docs/private/比赛账号.md").read_text(encoding="utf-8")
    username = re.search(r"账号\s*[：:]\s*`?([^`\s]+)", credentials)
    password = re.search(r"密码\s*[：:]\s*`?([^`\s]+)", credentials)
    if username is None or password is None:
        raise ValueError("无法从本地私有配置读取登录信息")
    session = requests.Session()
    response = session.post(
        BASE + "/api/login",
        json={"username": username.group(1), "password": password.group(1)},
        timeout=20,
    )
    response.raise_for_status()
    session.headers["Authorization"] = "Bearer " + response.json()["token"]
    return session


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
    ranked = commands.add_parser("challenge", help="用指定日常出战提交向排名更高的队伍发起一场积分挑战")
    ranked.add_argument("submission", type=int)
    ranked.add_argument("opponent", type=int)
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
        rows = request(session, "GET", SUBMISSIONS).json()["rows"]
        active = next((row for row in rows if row.get("practice_activated_at")), None)
        if not active or active["id"] != args.submission:
            raise SystemExit("指定版本与官网当前日常出战提交不一致")
        board = request(session, "GET", STANDINGS).json()
        team_id = request(session, "GET", "/api/me").json()["user"]["id"]
        own = next((row for row in board["rows"] if row["team_id"] == team_id), None)
        opponent = next((row for row in board["rows"] if row["team_id"] == args.opponent), None)
        if not own or not opponent or opponent["rank"] >= own["rank"]:
            raise SystemExit("对手须在当前日常积分榜排在本队前方")
        state = board["challenge"]
        if state["current"] or any(team in state["locked"] for team in (own["team_id"], args.opponent)):
            raise SystemExit("当前已有对局或队伍已锁定")
        quota = state["quota"]
        opponent_key = str(args.opponent)
        if not state["enabled"] or args.opponent not in state["ready"]:
            raise SystemExit("积分挑战暂不可用或对手未准备")
        if quota["used"] >= quota["limit"] or quota["pairs"].get(opponent_key, 0) >= quota["pair_limit"]:
            raise SystemExit("已用完今日挑战额度或同一对手额度")
        if quota["cooldown"] > 0 or quota["opponents"].get(opponent_key, 0) > 0:
            raise SystemExit("挑战仍在冷却中")
        response = request(session, "POST", "/api/team/rehearsal/challenges", json={"defender": args.opponent})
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
