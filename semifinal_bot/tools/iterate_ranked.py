"""Review each BO11, rebuild its learned C++ tactics, and challenge one higher team."""

import argparse
import hashlib
import json
import os
import re
import subprocess
import time
from contextlib import contextmanager
from pathlib import Path

import requests

from build import BUILD, ROOT as BOT, build
from export_assault_routes import export as export_routes
from export_volley_stations import export as export_stations
from review_ranked import CACHE, review
from site_ops import ChallengeBlocked, start_ranked, top_five_target
from site_ops import BASE, STANDINGS, SUBMISSIONS, connect, get_json
from versioning import changed_sources, copy_version, strategy_data_file


LOCAL = BUILD.parent / "ranked-iterations"
MATCHES = "/api/team/semifinal/matches"


def save(path, data):
    scratch = path.with_suffix(".tmp")
    scratch.write_text(json.dumps(data, ensure_ascii=False, indent=2), encoding="utf-8")
    os.replace(scratch, path)


def event(kind, **fields):
    row = {"time": time.strftime("%Y-%m-%dT%H:%M:%S%z"), "event": kind, **fields}
    line = json.dumps(row, ensure_ascii=False)
    print(line, flush=True)
    with (LOCAL / "events.jsonl").open("a", encoding="utf-8") as log:
        log.write(line + "\n")


@contextmanager
def single_worker():
    with (LOCAL / "worker.lock").open("a+b") as lock:
        lock.seek(0)
        if os.name == "nt":
            import msvcrt
            msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield


def active(rows):
    return next(row for row in rows if row.get("practice_activated_at"))


def candidates(board, matches, own):
    state = board["challenge"]
    quota = state["quota"]
    if not state["enabled"] or state["current"] or quota["cooldown"] or quota["used"] >= quota["limit"]:
        return []
    pool = []
    for row in board["rows"]:
        key = str(row["team_id"])
        if not top_five_target(own, row) or row["team_id"] in state["locked"] or row["team_id"] not in state["ready"]:
            continue
        if quota["pairs"].get(key, 0) >= quota["pair_limit"] or quota["opponents"].get(key, 0):
            continue
        history = [r for r in matches if r.get("kind") == "ranked" and r.get("opponent") == row["name"]
                   and r.get("result") in ("win", "loss", "draw")][:5]
        if not history:
            continue
        wins = sum(r["result"] == "win" for r in history)
        margins = [r["score"][0] - r["score"][1] for r in history]
        if not wins:
            continue
        weight = [1 / (i + 1) for i in range(len(history))]
        expected = sum(w * (1.0 if r["result"] == "win" else 0.0 if r["result"] == "loss"
                            else 0.5) for w, r in zip(weight, history)) / sum(weight)
        if expected < 0.53:
            continue
        estimate = row["elo_estimate"]
        gain = expected * sum(estimate["win"]) / 2 + (1 - expected) * sum(estimate["loss"]) / 2
        higher_neighbors = [r for r in board["rows"] if r["rank"] < row["rank"] and
                            r["rank"] >= max(5, row["rank"] - 5)]
        if higher_neighbors:
            gain += sum(r["elo_estimate"]["loss"][0] * 0.15 for r in higher_neighbors) / len(higher_neighbors)
        # Prefer recent clean wins while retaining valid opponents whose past loss was close.
        if margins[0] >= 3:
            gain += 1.0
        if len(margins) > 1 and margins[0] >= 3 and margins[1] >= 3:
            gain += 1.0
        pool.append((gain, expected, row))
    return [row for _, _, row in sorted(pool, key=lambda entry: entry[:2], reverse=True)]


def archive_winner(state, match, history):
    if match["result"] != "win" or state.get("room") != match["room"]:
        return
    score = match["score"]
    prior = next((r for r in history if r["opponent"] == match["opponent"]
                  and r["finished_at"] < match["finished_at"]), None)
    if score[0] - score[1] < 3 and (not prior or prior.get("result") != "loss"):
        return
    repo = BOT.parent
    path = (BOT / state["version"]).relative_to(repo).as_posix()
    def git(*args):
        return subprocess.run(["git", *args], cwd=repo, capture_output=True, text=True, check=True).stdout.strip()
    if git("branch", "--show-current") != "main":
        return
    subject = f"Record {state['version']} after ranked win in {match['room']}"
    if not git("ls-tree", "--name-only", "HEAD", "--", path):
        git("add", "--", path)
        git("commit", "--only", "-m", subject, "--", path)
    if git("log", "-1", "--format=%s", "--", path) != subject:
        return
    revision = git("log", "-1", "--format=%H", "--", path)
    git("push", "origin", revision + ":refs/heads/main")
    event("pushed", version=state["version"], commit=revision[:10], room=match["room"])


def prepare(state, match, session):
    report_path = LOCAL / (match["id"] + ".json")
    if report_path.exists():
        report = json.loads(report_path.read_bytes())
    else:
        report = review(session, match["id"])
        if not all("red" in game and "blue" in game for game in report["rounds"]):
            event("replay_pending", room=match["room"],
                  missing=[game["game"] for game in report["rounds"] if "red" not in game])
            return False
        save(report_path, report)
    current = BOT / state["version"]
    base = BOT / state.get("strategy_base", state["version"])
    draft = LOCAL / match["id"]
    draft.mkdir(exist_ok=True)
    exports = {"assault_routes.hpp": export_routes, "volley_stations.hpp": export_stations}
    changes = {}

    def choices(path):
        return {line.strip() for line in path.read_text(encoding="utf-8").splitlines()
                if line.lstrip().startswith("{u8")}

    for name, export in exports.items():
        export(CACHE, draft / name)
        old, new = choices(strategy_data_file(current, name)), choices(draft / name)
        changes[name] = len(new - old) + len(old - new)
    bot_source = base / "bot.hpp"
    if int(base.name[1:]) < 53:
        bot_source = BOT / "v53" / "bot.hpp"
    source_changes = changed_sources(current, base, exclude=set(exports))
    if int(base.name[1:]) < 53 and bot_source.read_bytes() != (current / "bot.hpp").read_bytes():
        source_changes.append("bot.hpp (v53 fallback)")
    if source_changes:
        changes["cpp_files"] = source_changes
    if not any(changes.values()):
        raise ValueError(f"{match['room']} 复盘完成，两个策略表的实际动作均未改变，需要修改 C++ 决策")
    if "candidate" not in state:
        versions = [int(p.name[1:]) for p in BOT.iterdir() if p.is_dir() and re.fullmatch(r"v\d+", p.name)]
        state["candidate"] = "v" + str(max(versions) + 1)
        save(LOCAL / "state.json", state)
    version = state["candidate"]
    dest = BOT / version
    # This version number is reserved in state before the first copy. Repeating an
    # interrupted build must reproduce the same inputs and the same submission.
    copy_version(base, dest, exist_ok=True)
    if bot_source != base / "bot.hpp":
        (dest / "bot.hpp").write_bytes(bot_source.read_bytes())
    for name in exports:
        strategy_data_file(dest, name).write_bytes((draft / name).read_bytes())
    build(version)
    state.update(phase="publish", source_match=match["id"], changes=changes,
                 reviewed_until=match["finished_at"])
    save(LOCAL / "state.json", state)
    event("reviewed", room=match["room"], opponent=match["opponent"], score=match["score"],
          old=state["version"], base=base.name, candidate=version, policy_changes=changes, report=report_path.name)
    return True


def publish(state, session):
    version = state["candidate"]
    archive = BUILD / f"semifinal-{version}.zip"
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    rows = get_json(session, SUBMISSIONS)["rows"]
    row = next((r for r in rows if r["sha256"] == digest), None)
    if active(rows)["id"] not in {state["submission"], row["id"] if row else None}:
        raise ValueError("官网日常出战版已由其他操作者切换")
    if row is None:
        with archive.open("rb") as f:
            response = session.post(BASE + SUBMISSIONS, data={"version": "zcy-semifinal-" + version + "-ranked-volley",
                                    "note": "根据 BO11 更新 C++ 策略和拆塔站位"},
                                    files={"file": (archive.name, f, "application/zip")}, timeout=60)
        response.raise_for_status()
        ident = response.json()["id"]
        row = next(r for r in get_json(session, SUBMISSIONS)["rows"] if r["id"] == ident)
    if row["sha256"] != digest or row["entrypoint"] != version + "/main.cpp":
        raise ValueError("官网归档和本地提交包不匹配")
    response = session.put(BASE + SUBMISSIONS + "/practice-active", json={"submission_id": row["id"]}, timeout=30)
    response.raise_for_status()
    if active(get_json(session, SUBMISSIONS)["rows"])["id"] != row["id"]:
        raise ValueError("日常版本激活未得到确认")
    state.update(phase="ready", version=version, submission=row["id"], room=None,
                 reviewed_until=state.get("reviewed_until", 0))
    del state["candidate"]
    state.pop("strategy_base", None)
    save(LOCAL / "state.json", state)
    event("activated", version=version, submission=row["id"], sha256=digest)


def step(session, state):
    if state["phase"] == "publish":
        publish(state, session)
        return 0
    if active(get_json(session, SUBMISSIONS)["rows"])["id"] != state["submission"]:
        raise ValueError("日常出战已经切换，停止本轮自动发起")
    board = get_json(session, STANDINGS)
    own = next(row for row in board["rows"] if row["team_id"] == state["team"])
    matches = get_json(session, MATCHES)["rows"]
    finished = [r for r in matches if r.get("kind") == "ranked" and not r.get("live") and r.get("finished_at")]
    if state.get("room"):
        previous = next((r for r in finished if r["room"] == state["room"]), None)
    else:
        previous = min((r for r in finished if r["finished_at"] > state["reviewed_until"]),
                       key=lambda r: r["finished_at"], default=None)
    if previous:
        if previous.get("result") not in ("win", "draw", "loss"):
            raise ValueError(f"{previous['room']} 异常结算，需要查看官网原因")
        if previous["finished_at"] > state["reviewed_until"]:
            archive_winner(state, previous, finished)
            return 0 if prepare(state, previous, session) else 25
    if own["rank"] <= 5 and not state.get("room"):
        event("top_five", rank=own["rank"], rating=own["rating"], submission=state["submission"])
        return None
    live = board["challenge"]["current"]
    if live:
        if not state.get("room"):
            state["room"] = live["code"]
            save(LOCAL / "state.json", state)
            event("incoming", room=live["code"], opponent=live["opponent"], submission=state["submission"])
        return 20
    if state.get("room"):
        return 15
    options = candidates(board, matches, own)
    if not options:
        return 30
    # A passive challenge can arrive while standings and history are being read.
    # The server atomically locks both teams; a busy response consumes no new series.
    rival = options[0]
    try:
        reply, own, rival = start_ranked(session, state["submission"], rival["team_id"])
    except ChallengeBlocked as exc:
        event("challenge_skipped", reason=str(exc))
        return 20
    if reply.status_code in (409, 429):
        return 20
    reply.raise_for_status()
    state["room"] = reply.json()["code"]
    save(LOCAL / "state.json", state)
    event("challenge", room=state["room"], version=state["version"], submission=state["submission"],
          rank=own["rank"], rating=own["rating"], opponent=rival["name"], opponent_rank=rival["rank"])
    return 15


def wait_or_stop(delay):
    deadline = time.monotonic() + delay
    while not (LOCAL / "stop").exists():
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            return
        time.sleep(min(1, remaining))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--after", help="Start with the specified queued or played room")
    parser.add_argument("--submission", type=int, help="Expected current daily submission on first start")
    parser.add_argument("--base-version", help="Use this local C++ version for the next candidate")
    args = parser.parse_args()
    if args.base_version and (not re.fullmatch(r"v\d+", args.base_version) or
                              not (BOT / args.base_version / "bot.hpp").is_file()):
        parser.error("找不到指定的本地 C++ 基础版本")
    LOCAL.mkdir(parents=True, exist_ok=True)
    with single_worker():
        path = LOCAL / "state.json"
        state = json.loads(path.read_bytes()) if path.exists() else None
        if state and args.after and (args.after != state.get("room") or args.submission != state["submission"]):
            raise ValueError("已有其他可恢复的迭代，先检查 state.json")
        if state is None and (not args.after or not args.submission):
            parser.error("首次启动须指定现有房间和官网当前日常出战提交")
        session = None
        started = False
        retry_delay = 20
        while not (LOCAL / "stop").exists():
            try:
                if session is None:
                    session = connect()
                if not started:
                    if state is None:
                        row = active(get_json(session, SUBMISSIONS)["rows"])
                        if args.submission != row["id"]:
                            parser.error("指定的提交与官网当前日常出战提交不符")
                        state = {"phase": "ready", "team": get_json(session, "/api/me")["user"]["id"],
                                 "version": row["entrypoint"].split("/")[0], "submission": row["id"],
                                 "room": args.after, "reviewed_until": 0}
                    if args.base_version:
                        base = state.get("strategy_base", state["version"])
                        if "candidate" in state and args.base_version != base:
                            raise ValueError("该候选已开始构建，请先完成本组迭代")
                        state["strategy_base"] = args.base_version
                    save(path, state)
                    event("worker_started", version=state["version"], submission=state["submission"],
                          room=state.get("room"), base=state.get("strategy_base"))
                    started = True
                delay = step(session, state)
            except requests.RequestException as exc:
                response = exc.response if isinstance(exc, requests.HTTPError) else None
                status = response.status_code if response is not None else None
                if status is not None and status < 500 and status not in (401, 429):
                    raise
                if status is None and not isinstance(exc, (requests.ConnectionError, requests.Timeout)):
                    raise
                if session is not None and status == 401:
                    session.close()
                    session = None
                event("connection_retry", error=type(exc).__name__, status=status, delay=retry_delay)
                wait_or_stop(retry_delay)
                retry_delay = min(300, retry_delay * 2)
                continue
            retry_delay = 20
            if delay is None:
                return
            wait_or_stop(delay)


if __name__ == "__main__":
    main()
