#!/usr/bin/env python3
"""Integration test: match lifecycle, turns, reconnect, results, rematch, timers and log.

Chạy:  python3 tests/test_match.py ./server           (nhanh)
       python3 tests/test_match.py ./server --timers  (khoảng 2 phút: hết giờ lượt, offline 120 s)
"""
import sys
import time

from pilot import Pilot, build_team, check, duel, pass_turn, run, section, start_match
from test_session import LOG

count = [0]


def pilots(port, n):
    out = []
    for _ in range(n):
        count[0] += 1
        out.append(Pilot(port, "mt%d" % count[0]))
    return out


def team_match(port, size):
    """Two teams of `size`; returns (A pilots, B pilots, red, blue); the first TURN_START is consumed."""
    ps = pilots(port, 2 * size)
    count[0] += 1
    A, B = ps[:size], ps[size:]
    red = build_team(A[0], A[1:], "mt-red%d" % count[0])
    blue = build_team(B[0], B[1:], "mt-blue%d" % count[0])
    start_match(A[0], B[0], red, blue)
    A[0].event("TURN_START")
    return A, B, red, blue


def turn_of(p):
    return p.state()["turn"]["player"]["user_id"]


def group_turns(port):
    section("turn order (3v3)")
    A, B, red, blue = team_match(port, 3)
    everyone = {p.id: p for p in A + B}
    check("first turn is A0", turn_of(A[0]) == A[0].id)
    check("a player who is not on turn -> 7002 (teammate and enemy)",
          A[1].code("ATTACK", target=B[0].id, indexes=[0], missiles=0) == 7002
          and B[0].code("ATTACK", target=A[0].id, indexes=[0], missiles=0) == 7002)
    order = []
    for _ in range(6):
        cur = turn_of(A[0])
        order.append(cur)
        pass_turn(everyone[cur], B[0] if cur in [p.id for p in A] else A[0])
    expect = [A[0].id, B[0].id, A[1].id, B[1].id, A[2].id, B[2].id]
    check("order is A0 B0 A1 B1 A2 B2", order == expect, order)
    check("then it wraps to A0", turn_of(A[0]) == A[0].id)
    check("an attack on the other team's member only works in the right match",
          A[0].code("ATTACK", target=A[1].id, indexes=[0], missiles=0) == 7007)


def group_parallel(port):
    section("two matches at once")
    a1, b1, r1, bl1 = duel(port, "pa")
    a2, b2, r2, bl2 = duel(port, "pb")
    a1.call("BUY", item="AMMO_BOX", qty=3)
    a1.attack(b1)
    check("match 2 is untouched by match 1",
          a2.ship()["coin"] == 1300 and a2.ship()["ammo_boxes"] == 0 and a2.ship(b2)["hp"] == 1000
          and turn_of(a2) == a2.id)
    check("match 1 progressed", turn_of(a1) == b1.id and a1.ship(b1)["hp"] == 950)
    check("cannot attack a player of another match -> 7007",
          b1.code("ATTACK", target=a2.id, indexes=[0], missiles=0) == 7007)
    check("states list only their own match",
          [t["team_id"] for t in a2.state()["teams"]] == [r2, bl2])


def group_reconnect(port):
    section("disconnect and reconnect (2v2)")
    A, B, red, blue = team_match(port, 2)
    a0, a1 = A
    b0, b1 = B
    pass_turn(a0, b0)
    b0.call("BUY", item="AMMO_BOX", qty=1)
    b0.close()
    ev = a1.try_event("MATCH_UPDATE", "DISCONNECTED")
    check("DISCONNECTED update names b0", ev and ev["player"]["user_id"] == b0.id and
          [s["online"] for s in ev["state"]["teams"][1]["ships"]] == [False, True], ev)
    ev = a1.try_event("MATCH_UPDATE", "TURN_SKIPPED")
    check("own turn lost on disconnect -> TURN_SKIPPED DISCONNECTED",
          ev and ev["reason"] == "DISCONNECTED" and ev["player"]["user_id"] == b0.id, ev)
    check("turn passed to a1", turn_of(a1) == a1.id)
    b0 = Pilot(port, b0.name, False)
    res = b0.try_event("MATCH_RESUME")
    ship = [s for s in res["state"]["teams"][1]["ships"] if s["user_id"] == b0.id][0] if res else None
    check("MATCH_RESUME carries coin and equipment",
          ship and ship["coin"] == 1200 and ship["ammo_boxes"] == 1 and ship["guns"][0]["mag"] == 50, ship)
    check("RECONNECTED update reaches the others", a1.try_event("MATCH_UPDATE", "RECONNECTED") is not None)
    check("WHOAMI still in the match", b0.call("WHOAMI")["state"] == "IN_MATCH")
    # session replaced in the middle of the match: a1 is on turn
    old = a1
    a1 = Pilot(port, old.name, False)
    ev = old.try_event("FORCE_LOGOUT")
    check("old connection gets FORCE_LOGOUT REPLACED", ev and ev["reason"] == "REPLACED", ev)
    res = a1.try_event("MATCH_RESUME")
    check("new connection gets MATCH_RESUME with its turn",
          res and res["state"]["turn"]["player"]["user_id"] == a1.id, res)
    check("new connection can act on the turn", a1.code("ATTACK", target=b1.id, indexes=[0], missiles=0) == 1000)


def group_result(port):
    section("result, aftermath and rematch (1v1)")
    a, b, red, blue = duel(port, "rs")
    a.call("BUY", item="LASER", qty=1)
    pass_turn(a, b)
    ev = b.try_event("TURN_START")
    b.call("BUY", item="AMMO_BOX", qty=1)
    b.close()
    a.try_event("MATCH_UPDATE", "TURN_SKIPPED")          # b's turn is lost but still counted
    b = Pilot(port, b.name, False)
    b.event("MATCH_RESUME")
    for _ in range(18):
        pass_turn(a, b)
        pass_turn(b, a, repair=False)
    check("a is about to kill b", a.ship(b)["hp"] == 50, a.ship(b))
    a.flush()
    a.attack(b)
    end = a.try_event("MATCH_END")
    check("MATCH_END ELIMINATED with winner and loser",
          end and end["reason"] == "ELIMINATED" and end["winner_team_id"] == red
          and end["loser_team_id"] == blue, end)
    check("turns counts the skipped turn too (20 + 19)", end and end["turns"] == 39, end)
    stats = {s["user_id"]: s for s in end["stats"]} if end else {}
    check("stats: survived and damage_dealt",
          stats[a.id]["survived"] is True and stats[a.id]["damage_dealt"] == 1000
          and stats[b.id]["survived"] is False and stats[b.id]["damage_dealt"] == 900
          and stats[a.id]["team_id"] == red, stats)
    a.drain()
    names = [e["evt"] for e in a.events]
    check("no TURN_START after the last shot", "TURN_START" not in names, names)
    check("GAME_STATE after the match -> 7001", a.code("GAME_STATE") == 7001 and b.code("GAME_STATE") == 7001)
    check("WHOAMI is IDLE and the team is kept",
          a.call("WHOAMI")["state"] == "IDLE" and a.call("WHOAMI")["team_id"] == red)
    teams = {t["team_id"]: t for t in a.call("TEAM_LIST")["teams"]}
    check("teams idle with their online members", teams[red]["state"] == "IDLE" and teams[red]["size"] == 1
          and teams[blue]["size"] == 1)
    start_match(a, b, red, blue)
    a.event("TURN_START")
    s = a.ship()
    check("rematch resets hp, coin, guns, reserves and armor",
          s["hp"] == 1000 and s["coin"] == 1300 and s["guns"][1] is None and s["ammo_boxes"] == 0
          and s["armor"] == [] and s["guns"][0]["mag"] == 50 and a.ship(b)["hp"] == 1000, s)


def timers(port):
    section("timers (about 2 minutes)")
    a, b, red, blue = duel(port, "tm")
    A, B, red2, blue2 = team_match(port, 2)
    b.close()
    B[1].close()
    ev = a.try_event("MATCH_UPDATE", "TURN_SKIPPED", timeout=40)
    check("30 s without acting -> TURN_SKIPPED TIMEOUT",
          ev and ev["reason"] == "TIMEOUT" and ev["player"]["user_id"] == a.id, ev)
    gone = a.try_event("MATCH_UPDATE", "SHIP_DESTROYED", timeout=130)
    check("offline for 120 s -> SHIP_DESTROYED DISCONNECTED",
          gone and gone["reason"] == "DISCONNECTED" and gone["player"]["user_id"] == b.id, gone)
    end = a.try_event("MATCH_END", timeout=5)
    check("last ship of a team lost that way -> MATCH_END FORFEIT, a wins",
          end and end["reason"] == "FORFEIT" and end["winner_team_id"] == red, end)

    gone = A[0].try_event("MATCH_UPDATE", "SHIP_DESTROYED", timeout=10)
    check("2v2: the offline ship is destroyed while its teammate is online",
          gone and gone["reason"] == "DISCONNECTED" and gone["player"]["user_id"] == B[1].id, gone)
    A[0].drain()
    check("2v2: the match goes on", not A[0].seen("MATCH_END") and A[0].ship(B[1])["alive"] is False)
    back = Pilot(port, B[1].name, new=False)
    resume = back.event("MATCH_RESUME")
    check("logging back in after that resumes the match with a dead ship",
          resume and [s for t in resume["state"]["teams"] for s in t["ships"]
                      if s["user_id"] == back.id][0]["alive"] is False, resume)
    check("a dead ship cannot act -> 7002", back.code("BUY", item="AMMO_BOX", qty=1) == 7002)


def check_log():
    section("log")
    time.sleep(0.5)
    with open(LOG, encoding="utf-8") as fh:
        text = fh.read()
    check("MATCH_END logged with winner and reason", "MATCH_END" in text and "reason=ELIMINATED" in text)
    check("purchases and destroyed ships logged", "PURCHASE match=" in text and "SHIP_DESTROYED match=" in text)
    check("no password in the log", "Pilot123" not in text)


def main(port):
    if "--timers" in sys.argv:
        timers(port)
        return
    group_turns(port)
    group_parallel(port)
    group_reconnect(port)
    group_result(port)
    check_log()


if __name__ == "__main__":
    sys.exit(run(main))
