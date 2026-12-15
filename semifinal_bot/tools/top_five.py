"""Review settled BO11s and adapt three-vehicle routes for the daily top five."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import time
from pathlib import Path

import requests

from build import BUILD, ROOT as BOT, build
from learn_openings import book, export, observed_outcomes, revise
from review_ranked import CACHE, review
from series_report import OUTPUT, show
from site_ops import (BASE, RANKED_TARGET, STANDINGS, SUBMISSIONS, ChallengeBlocked, check_challenge,
                      connect, get_json, start_ranked, top_five_target)
from versioning import copy_version


MATCHES = "/api/team/semifinal/matches"
CONTROL = OUTPUT / "top-five"


def save(path, data):
    scratch = path.with_suffix(".part")
    scratch.write_text(json.dumps(data, ensure_ascii=False, indent=2), encoding="utf8")
    scratch.replace(path)


def log(event, **fields):
    record = dict(at=time.strftime("%Y-%m-%d %H:%M:%S"), event=event, **fields)
    line = json.dumps(record, ensure_ascii=False)
    print(line, flush=True)
    with (CONTROL / "events.jsonl").open("a", encoding="utf8") as f:
        f.write(line + "\n")


def series_history(matches, team, folders):
    """The website returns only the last page. Add prior reviewed BO11s once."""
    history = list(matches)
    ids = {row.get("id") for row in matches}
    for folder in folders:
        for path in folder.glob("?" * 32 + ".json"):
            if path.stem in ids or not re.fullmatch(r"[0-9a-f]{32}", path.stem):
                continue
            try:
                m = json.loads(path.read_bytes())["match"]
                if (m["id"] != path.stem or m["kind"] != "ranked" or not m["finished_at"]
                        or team not in (m["team_a"], m["team_b"])):
                    continue
                us, them = ("a", "b") if m["team_a"] == team else ("b", "a")
                a, b = m["score_" + us], m["score_" + them]
                if not (0 <= min(a, b) <= max(a, b) <= 6 and
                        a + b <= m["games"] <= 11 and (max(a, b) == 6 or m["games"] == 11)):
                    continue
                # A tied BO11 can still have an official winner on vehicle damage.
                winner = m.get("winner")
                if a == b:
                    if winner in (0, 1):
                        result = "win" if winner == int(us == "b") else "loss"
                    elif m.get("reason") == "damage":
                        continue
                    else:
                        result = "draw"
                else:
                    result = "win" if a > b else "loss"
                history.append(dict(id=path.stem, kind="ranked", finished_at=m["finished_at"],
                                    opponent=m["name_" + them], opponent_id=m["team_" + them],
                                    score=[a, b], result=result))
                ids.add(path.stem)
            except (OSError, ValueError, KeyError, TypeError):
                continue
    return history


def rematch_after_progress(recent, matches, head_to_head=()):
    """Use an intervening run of official wins to reconsider an older loss.

    Require either a close last series or a winning head-to-head record.
    Each new loss starts the evidence window over. Old wins before that
    match do not count toward subsequent form. A one-round loss to a
    previously beaten rival can be retested after two distinct wins.
    """
    last = recent[0]
    cutoff = last.get("finished_at")
    if not cutoff or last["result"] != "loss":
        return False
    close = last["score"][0] >= 4 and last["score"][1] - last["score"][0] <= 2
    previous = sum(m["result"] == "win" for m in recent)
    later = sorted((m for m in matches if m.get("kind") == "ranked"
                    and (m.get("finished_at") or 0) > cutoff
                    and m.get("result") in ("win", "loss", "draw")),
                   key=lambda m: m["finished_at"], reverse=True)
    # A long winning record can justify one retest after a major rebuild.
    # Only results since the most recent loss count as evidence of progress.
    if len(head_to_head) == 10 and sum(m["result"] == "win" for m in head_to_head) >= 6:
        decisive = [m for m in later[:8] if m["result"] == "win" and m.get("opponent")
                    and m.get("score") and m["score"][0] - m["score"][1] >= 2]
        if (len(decisive) >= 5 and len({m["opponent"] for m in decisive}) >= 2
                and later[0]["result"] == "win"):
            return True
    if not close and (previous < 3 or previous * 2 <= len(recent)):
        return False
    # A 5-6 with an earlier head-to-head win is different from repeatedly
    # losing by a wide margin. Require consecutive official series wins
    # against different teams and positive round balance since that loss.
    if (previous and tuple(last["score"]) == (5, 6) and len(later) >= 2
            and all(m["result"] == "win" and m.get("opponent") and m.get("score")
                    for m in later[:2])
            and later[0]["opponent"] != later[1]["opponent"]
            and all(m.get("score") for m in later[:5])
            and sum(m["score"][0] - m["score"][1] for m in later[:5]) > 0):
        return True
    wins = {m["opponent"] for m in later[:5] if m["result"] == "win" and m.get("opponent")}
    return len(wins) >= 3 and sum(m["result"] == "win" for m in later[:5]) >= 4


def options(board, matches, own, *, goal_rank=RANKED_TARGET):
    """Use only recent competitive series. Prefer series wins and close finishes."""
    pool = []
    proven = set()
    state = board["challenge"]
    quota = state["quota"]
    for row in board["rows"]:
        if not top_five_target(own, row, goal_rank=goal_rank):
            continue
        if (row["team_id"] not in state["ready"] or
                quota["pairs"].get(str(row["team_id"]), 0) >= quota["pair_limit"]):
            continue
        head_to_head = sorted((m for m in matches if m.get("kind") == "ranked" and m.get("opponent") == row["name"]
                         and m.get("opponent_id", row["team_id"]) == row["team_id"]
                         and m.get("result") in ("win", "draw", "loss") and m.get("score")),
                        key=lambda m: m.get("finished_at") or 0, reverse=True)[:10]
        recent = head_to_head[:6]
        if not recent:
            continue
        margins = [m["score"][0] - m["score"][1] for m in recent]
        poor_run = ((len(recent) >= 5 and all(m["result"] == "loss" for m in recent[:5]))
                    or (max(margins[:3]) < -2 and all(m["result"] != "win" for m in recent))
                    or (len(margins) >= 2 and max(margins[:2]) <= -4))
        if poor_run and not (goal_rank == 1 and rematch_after_progress(recent, matches, head_to_head)):
            continue
        # A busy rival or a short cooldown should not push us into a run
        # of rematches against teams we have only lost to. Recheck ranks
        # and the per-team allowance on the next poll.
        if not poor_run and any(m["result"] == "win" for m in recent[:3]):
            proven.add(row["team_id"])
        try:
            check_challenge(board, own["team_id"], row["team_id"], goal_rank=goal_rank)
        except ChallengeBlocked:
            continue
        weights = [.7 ** n for n in range(len(recent))]
        score = sum(w * gap for gap, w in zip(margins, weights)) / sum(weights)
        won = sum(m["result"] == "win" for m in recent)
        pool.append((score + won / len(recent), row))
    return [row for _, row in sorted(pool, key=lambda p: p[0], reverse=True)
            if not proven or row["team_id"] in proven]


def next_candidate(version, games, team, draft=None):
    current = {(v["map"], v["side"]): v for v in json.loads((OUTPUT / f"{version}-lanes.json").read_bytes())}
    used = {((v["map"], v["side"]), v["source"]) for path in OUTPUT.glob("v*-lanes.json")
            for v in json.loads(path.read_bytes())}
    result, changes = revise(book(CACHE), current, games, used, observed_outcomes(OUTPUT, team),
                             limit=2)
    if not changes:
        raise RuntimeError("No new approach found for this series. Review C++ behavior before continuing.")
    out = CONTROL / "new_team_lanes.hpp"
    export(result, out)
    header = Path("data/team_lanes.hpp")
    if out.read_bytes() == (BOT / version / header).read_bytes():
        raise ValueError("No change to compiled routes")
    if draft:
        name = draft
        if (not re.fullmatch(r"v\d+", name) or int(name[1:]) <= int(version[1:]) or
                not (BOT / name / header).is_file() or
                (BOT / name / header).read_bytes() != (BOT / version / header).read_bytes()):
            raise ValueError("Expected a newer, unmodified copy of the current route table")
    else:
        n = max(int(p.name[1:]) for p in BOT.iterdir() if p.is_dir() and re.fullmatch(r"v\d+", p.name)) + 1
        name = f"v{n}"
        copy_version(BOT / version, BOT / name)
    (BOT / name / header).write_bytes(out.read_bytes())
    save(OUTPUT / f"{name}-lanes.json", list(result.values()))
    save(OUTPUT / f"{name}-changes.json", changes)
    build(name)
    log("compiled", version=name, adjusted=[(c["key"], c["role"], c["margin"]) for c in changes])
    return name


def replay_candidate(version, report):
    """Compare different ways out of the actual lost phase before uploading."""
    from entry_pressure import screen as early_pressure
    from formation_trials import recover_formation
    from mirrored_openings import apply_mirrors
    from probe_phase_routes import screen
    from recover_opening import relieve
    from trace_recovery import recover

    folder = BOT / version
    phase_table = Path("data/phase_routes.hpp")
    openings = Path("data/team_lanes.hpp")
    if not (folder / phase_table).is_file():
        raise ValueError("Expected phase recovery support in the source version")
    n = max(int(p.name[1:]) for p in BOT.iterdir() if p.is_dir() and re.fullmatch(r"v\d+", p.name)) + 1
    name = f"v{n}"
    copy_version(folder, BOT / name)
    changes = recover(report, version, name)
    procedure = "replay"
    if not changes:
        changes = early_pressure(report, version, name)
        procedure = "pressure"
    if not changes:
        changes = apply_mirrors(report, version, name)
        procedure = "mirrors"
    if not changes:
        changes = screen(report, version, name)
        procedure = "volley"
        if not changes:
            changes = relieve(report, version, name)
            procedure = "entry"
    if not changes:
        changes = recover_formation(report, version, name)
        procedure = "formation"
    if changes and procedure != "volley":
        shutil.copyfile(OUTPUT / f"{version}-phases.json", OUTPUT / f"{name}-phases.json")
    if not changes:
        # Keep the source unchanged if the local trials are inconclusive.
        # The caller can inspect the maps and provide a hand-edited draft.
        log("needs_review", room=report["match"]["room"], version=version, draft=name)
        return None
    if all((folder / table).read_bytes() == (BOT / name / table).read_bytes()
           for table in (phase_table, openings)):
        raise RuntimeError("Selected changes produced an identical C++ strategy")
    build(name)
    log("compiled", version=name, mode=procedure, changes=changes)
    return name


def activated(session, frozen):
    rows = get_json(session, SUBMISSIONS)["rows"]
    if [r["id"] for r in rows if r["activated_at"]] != frozen:
        raise RuntimeError("Official submission was changed externally")
    daily, = [r for r in rows if r["practice_activated_at"]]
    return daily, rows


def publish(session, st, *, playing=None):
    name = st["candidate"]
    archive = BUILD / f"semifinal-{name}.zip"
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    active, rows = activated(session, st["official"])
    entry = next((row for row in rows if row["sha256"] == digest), None)
    if active["id"] != st["submission"] and active != entry:
        raise RuntimeError("Daily version changed externally")
    if entry is None:
        with archive.open("rb") as file:
            result = session.post(BASE + SUBMISSIONS, timeout=60,
                                  data={"version": f"zcy-semifinal-{name}-team-lanes",
                                        "note": "根据日常 BO11 回放调整三车进场协作"},
                                  files={"file": (archive.name, file, "application/zip")})
        result.raise_for_status()
        active, rows = activated(session, st["official"])
        entry = next(r for r in rows if r["id"] == result.json()["id"])
    if entry["sha256"] != digest or entry["entrypoint"] != name + "/main.cpp":
        raise RuntimeError("Submission digest or entrypoint mismatch")
    if active["id"] != entry["id"]:
        if active["id"] != st["submission"]:
            raise RuntimeError("Daily version changed externally")
        current = get_json(session, STANDINGS)["challenge"]["current"]
        if (CONTROL / "stop").exists():
            return False
        if playing is None:
            if current:
                return False
        elif (not current or current.get("code") != playing or current.get("status") != "playing"
              or playing != st.get("incoming") or playing not in st.get("locked_versions", {})):
            return False
        result = session.put(BASE + SUBMISSIONS + "/practice-active",
                             json={"submission_id": entry["id"]}, timeout=30)
        result.raise_for_status()
    actual, _ = activated(session, st["official"])
    if actual["id"] != entry["id"] or actual["sha256"] != digest:
        raise RuntimeError("Daily activation not confirmed")
    st.update(version=name, submission=entry["id"], candidate=None)
    log("activated", version=name, submission=entry["id"], sha256=digest, official=st["official"])
    return True


def pending_review(finished, st):
    """An incoming challenge must not hide an earlier unreviewed result."""
    if st["room"]:
        return next((m for m in finished if m["room"] == st["room"]), None)
    return min((m for m in finished if m["finished_at"] > st["reviewed"]),
               key=lambda m: m["finished_at"], default=None)


def step(session, st):
    goal = st.get("goal_rank", RANKED_TARGET)
    matches = get_json(session, MATCHES)["rows"]
    board = get_json(session, STANDINGS)
    own = next(row for row in board["rows"] if row["team_id"] == st["team"])
    state = board["challenge"]
    q = state["quota"]
    st.update(rank=own["rank"], rating=own["rating"], used=q["used"], checked=time.time())
    finished = [m for m in matches if m.get("kind") == "ranked" and m.get("finished_at") and not m.get("live")]
    row = pending_review(finished, st)
    if row and st.get("candidate") and own["rank"] > goal and not st.get("room"):
        # When several incoming matches settled while offline, check each
        # candidate on the site before starting work on the next replay.
        # Those matches were already played with the previous daily build.
        locked = st.setdefault("locked_versions", {})
        for m in finished:
            if m["finished_at"] > st["reviewed"]:
                locked.setdefault(m["room"], dict(version=st["version"], submission=st["submission"]))
        current = state["current"]
        if current:
            if current.get("status") != "playing":
                return 15
            st["incoming"] = code = current["code"]
            locked.setdefault(code, dict(version=st["version"], submission=st["submission"]))
            save(CONTROL / "state.json", st)
            return 0 if publish(session, st, playing=code) else 15
        save(CONTROL / "state.json", st)
        return 0 if publish(session, st) else 15
    if row is None and state["current"]:
        current = state["current"]
        code = current["code"]
        if not st["room"]:
            # A settled series may still be absent from the match list.
            # Leave the cursor on the last review until we know the order.
            if st.get("incoming") != code:
                st["incoming"] = code
                log("incoming", room=code)
            # The server freezes a started BO11. If a previous review is
            # ready, set the next daily version now so repeated challenges
            # cannot keep the old build for the entire evening.
            if own["rank"] > goal and st.get("candidate") and current.get("status") == "playing":
                versions = st.setdefault("locked_versions", {})
                versions.setdefault(code, dict(version=st["version"], submission=st["submission"]))
                save(CONTROL / "state.json", st)
                publish(session, st, playing=code)
        return 30
    if row is None and (st["room"] or st.get("incoming")):
        return 20
    if row:
        if row.get("result") not in ("win", "loss", "draw"):
            raise RuntimeError("Abnormal series settlement. Check organizer response before retrying.")
        report = review(session, row["id"])
        if not report["rounds"] or any("red" not in g or "blue" not in g for g in report["rounds"]):
            log("replay_pending", room=row["room"])
            return 30
        games = show(report, st["team"])
        save(OUTPUT / (row["id"] + ".json"), dict(team=st["team"], summary=games, **report))
        if row["room"] == st.get("incoming"):
            st.pop("incoming")
        locked = st.get("locked_versions", {}).get(row["room"], st)
        log("reviewed", version=locked["version"], submission=locked["submission"],
            room=row["room"], score=row["score"],
            opponent=row["opponent"], rank=own["rank"], rating=own["rating"], used=q["used"])
        if own["rank"] <= goal:
            st.update(reviewed=row["finished_at"], room=None)
            return None
        base = st.get("candidate") or st["version"]
        if st.get("phase_review") and not st.get("draft"):
            candidate = replay_candidate(base, dict(summary=games, **report))
            if candidate is None:
                # Do not advance the reviewed timestamp until a replacement exists.
                return None
        else:
            candidate = next_candidate(base, games, st["team"], st.pop("draft", None))
            phase_choices = OUTPUT / f"{base}-phases.json"
            if phase_choices.is_file():
                shutil.copyfile(phase_choices, OUTPUT / f"{candidate}-phases.json")
        st.get("locked_versions", {}).pop(row["room"], None)
        st.update(reviewed=row["finished_at"], room=None, candidate=candidate)
        return 0
    if own["rank"] <= goal:
        return None
    if st.get("candidate"):
        return 0 if publish(session, st) else 15
    if st.get("across_reset") and q["resets_at"] > st["reset"] and st["count"] < st["max_new"]:
        daily, _ = activated(session, st["official"])
        if daily["id"] != st["submission"]:
            raise RuntimeError("Daily version was changed externally")
        st["reset"] = q["resets_at"]
        log("new_quota", used=q["used"], rank=own["rank"], submission=st["submission"])
        return 0
    if st["count"] >= st["max_new"] or q["used"] >= q["limit"] or q["resets_at"] != st["reset"]:
        log("limit", used=q["used"], rank=own["rank"])
        return None
    history = series_history(finished, st["team"], (OUTPUT, OUTPUT.parent/"ranked-iterations"))
    eligible = options(board, history, own, goal_rank=goal)
    if not eligible:
        return 45
    daily, _ = activated(session, st["official"])
    if daily["id"] != st["submission"]:
        raise RuntimeError("Daily version was changed externally")
    if (CONTROL / "stop").exists():
        return None
    try:
        reply, own, other = start_ranked(session, st["submission"], eligible[0]["team_id"], goal_rank=goal)
    except ChallengeBlocked:
        return 20
    if reply.status_code in (409, 429):
        return 30
    reply.raise_for_status()
    st.update(room=reply.json()["code"], count=st["count"]+1)
    log("queued", room=st["room"], rank=own["rank"], version=st["version"], submission=st["submission"],
        opponent=other["name"], opponent_rank=other["rank"], rating=own["rating"])
    return 25


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--after")
    parser.add_argument("--submission", type=int)
    parser.add_argument("--max-new", type=int, help="New BO11s to initiate after the first review")
    parser.add_argument("--goal-rank", type=int, choices=range(1, RANKED_TARGET + 1),
                        help="Stop at this rank (default 5, preserved on resume). Opponents must rank higher and in the top five.")
    parser.add_argument("--draft", help="Use this unpublished C++ draft for the next reviewed series")
    parser.add_argument("--resume", action="store_true")
    parser.add_argument("--across-reset", action="store_true",
                        help="Keep the same start limit across an official daily quota reset")
    parser.add_argument("--phase-review", action="store_true",
                        help="Use full replay phases and test replacements before changing the daily version")
    args = parser.parse_args()
    if args.max_new is not None and args.max_new < 0:
        parser.error("--max-new must be non-negative")
    CONTROL.mkdir(parents=True, exist_ok=True)
    path = CONTROL / "state.json"
    with (CONTROL / "lock").open("a+b") as lock, connect() as session:
        lock.seek(0)
        if os.name == "nt":
            import msvcrt
            msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        if args.resume:
            st = json.loads(path.read_bytes())
            if args.max_new is not None:
                st["max_new"] = st["count"] + args.max_new
        else:
            if not args.after or not args.submission:
                parser.error("Provide --after and --submission, or --resume")
            team = get_json(session, "/api/me")["user"]["id"]
            rows = get_json(session, SUBMISSIONS)["rows"]
            daily, = [r for r in rows if r["practice_activated_at"]]
            if daily["id"] != args.submission:
                raise ValueError("Daily submission mismatch")
            version = daily["entrypoint"].split("/")[0]
            if not re.fullmatch(r"v\d+", version) or not (OUTPUT / f"{version}-lanes.json").is_file():
                raise ValueError("No saved opening choices for this version")
            local = BUILD / f"semifinal-{version}.zip"
            if hashlib.sha256(local.read_bytes()).hexdigest() != daily["sha256"]:
                raise ValueError("Local package differs from daily submission")
            board = get_json(session, STANDINGS)
            current = board["challenge"]["current"]
            last = next(m for m in get_json(session, MATCHES)["rows"] if m.get("kind") == "ranked")
            if args.after != (current["code"] if current else last["room"]):
                raise ValueError("Start only at the latest ranked series")
            st = dict(room=args.after, team=team, version=version, submission=daily["id"], reviewed=0,
                      official=[r["id"] for r in rows if r["activated_at"]], max_new=args.max_new or 0,
                      count=0, reset=board["challenge"]["quota"]["resets_at"])
        if args.goal_rank is not None:
            st["goal_rank"] = args.goal_rank
        if args.draft:
            if not st.get("room") or st.get("candidate") or not re.fullmatch(r"v\d+", args.draft):
                parser.error("A draft requires a pending review and no unfinished candidate")
            st["draft"] = args.draft
        if args.phase_review:
            if not (OUTPUT / f"{st['version']}-phases.json").is_file():
                parser.error("No saved phase choices for the daily version")
            st["phase_review"] = True
        st["across_reset"] = args.across_reset
        st["pid"] = os.getpid()
        save(path, st)
        while not (CONTROL / "stop").exists():
            try:
                delay = step(session, st)
            except requests.RequestException as exc:
                status = exc.response.status_code if exc.response is not None else 0
                if status and status not in (401, 429) and status < 500:
                    raise
                log("check_again", status=status)
                if status == 401:
                    session.close()
                    session = connect()
                delay = 30
            save(path, st)
            if delay is None:
                break
            time.sleep(delay)
        log("stopped", rank=st.get("rank"), submission=st["submission"])


if __name__ == "__main__":
    main()
