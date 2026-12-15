#!/usr/bin/env python3
"""Integration test: teams, join requests, kick, delete and challenges.

Chạy:  python3 tests/test_team.py ./server
"""
import sys

from pilot import Pilot, build_team, check, run, section

count = [0]


def pilots(port, n):
    out = []
    for _ in range(n):
        count[0] += 1
        out.append(Pilot(port, "tm%d" % count[0]))
    return out


def ids(members):
    return [m["user_id"] for m in members]


def main(port):
    a, b, c, d, e, f = pilots(port, 6)

    section("create team")
    res = a.req("TEAM_CREATE", name="Rong Bay")
    red = res[1]["team_id"] if res[1] else None
    check("TEAM_CREATE ok returns team_id", res[0] == 1000 and isinstance(red, int), res)
    check("duplicate name -> 5002", b.code("TEAM_CREATE", name="Rong Bay") == 5002)
    check("name of 31 chars -> 2000", b.code("TEAM_CREATE", name="x" * 31) == 2000)
    check("empty name -> 2000", b.code("TEAM_CREATE", name="") == 2000)
    check("missing name -> 2000", b.code("TEAM_CREATE") == 2000)
    check("name not a string -> 2000", b.code("TEAM_CREATE", name=5) == 2000)
    check("already in a team -> 5004", a.code("TEAM_CREATE", name="Other") == 5004)
    blue = b.call("TEAM_CREATE", name="Xanh")["team_id"]

    section("team list")
    teams = {t["team_id"]: t for t in c.call("TEAM_LIST")["teams"]}
    check("TEAM_LIST has both teams", set(teams) >= {red, blue})
    check("TEAM_LIST name, captain, size, state",
          teams[red]["name"] == "Rong Bay" and teams[red]["captain"]["user_id"] == a.id
          and teams[red]["captain"]["username"] == a.name
          and teams[red]["size"] == 1 and teams[red]["state"] == "IDLE")

    section("join request")
    check("TEAM_JOIN_REQUEST ok", c.code("TEAM_JOIN_REQUEST", team_id=red) == 1000)
    ev = a.try_event("JOIN_REQUEST")
    check("captain gets JOIN_REQUEST", ev is not None and ev["user_id"] == c.id and ev["username"] == c.name, ev)
    check("duplicate request -> 5010", c.code("TEAM_JOIN_REQUEST", team_id=red) == 5010)
    check("unknown team -> 5001", c.code("TEAM_JOIN_REQUEST", team_id=99999) == 5001)
    check("missing team_id -> 2000", c.code("TEAM_JOIN_REQUEST") == 2000)
    check("already in a team -> 5004", a.code("TEAM_JOIN_REQUEST", team_id=blue) == 5004)
    check("TEAM_JOIN_LIST shows the applicant",
          ids(a.call("TEAM_JOIN_LIST")["requests"]) == [c.id])
    check("TEAM_JOIN_LIST by non-captain -> 4002", c.code("TEAM_JOIN_LIST") == 4002)

    section("approve")
    check("reply by another captain -> 5009", b.code("TEAM_JOIN_REPLY", user_id=c.id, accept=True) == 5009)
    check("reply by non-member -> 4002", c.code("TEAM_JOIN_REPLY", user_id=c.id, accept=True) == 4002)
    check("reply without request -> 5009", a.code("TEAM_JOIN_REPLY", user_id=e.id, accept=True) == 5009)
    check("reply missing accept -> 2000", a.code("TEAM_JOIN_REPLY", user_id=c.id) == 2000)
    check("reject ok", a.code("TEAM_JOIN_REPLY", user_id=c.id, accept=False) == 1000)
    ev = c.try_event("JOIN_RESULT")
    check("JOIN_RESULT accepted=false", ev is not None and ev["accepted"] is False and ev["team_id"] == red, ev)
    check("rejected request is gone -> 5009", a.code("TEAM_JOIN_REPLY", user_id=c.id, accept=True) == 5009)
    c.call("TEAM_JOIN_REQUEST", team_id=red)
    d.call("TEAM_JOIN_REQUEST", team_id=red)         # will be cancelled when the team fills up
    e.call("TEAM_JOIN_REQUEST", team_id=red)
    e.call("TEAM_JOIN_REQUEST", team_id=blue)
    a.clear()
    check("accept ok", a.code("TEAM_JOIN_REPLY", user_id=c.id, accept=True) == 1000)
    ev = c.try_event("JOIN_RESULT")
    check("JOIN_RESULT accepted=true", ev is not None and ev["accepted"] is True, ev)
    ua, uc = a.try_event("TEAM_UPDATE"), c.try_event("TEAM_UPDATE")
    check("TEAM_UPDATE reaches the whole team",
          ua and uc and ids(ua["members"]) == [a.id, c.id] and ids(uc["members"]) == [a.id, c.id]
          and [m["slot"] for m in ua["members"]] == [0, 1] and ua["members"][0]["is_captain"], (ua, uc))
    check("WHOAMI shows team", c.call("WHOAMI")["team_id"] == red)

    section("request lifecycle")
    check("accepted into red: request to blue cancelled (and red fills up)",
          a.code("TEAM_JOIN_REPLY", user_id=e.id, accept=True) == 1000
          and b.call("TEAM_JOIN_LIST")["requests"] == []
          and b.code("TEAM_JOIN_REPLY", user_id=e.id, accept=True) == 5009)
    check("full team (3) cancels the remaining requests",
          a.call("TEAM_JOIN_LIST")["requests"] == []
          and a.code("TEAM_JOIN_REPLY", user_id=d.id, accept=True) == 5009)
    check("request to a full team -> 5006", d.code("TEAM_JOIN_REQUEST", team_id=red) == 5006)
    d.call("TEAM_JOIN_REQUEST", team_id=blue)
    d.call("LOGOUT")
    check("applicant logging out cancels the request",
          b.call("TEAM_JOIN_LIST")["requests"] == []
          and b.code("TEAM_JOIN_REPLY", user_id=d.id, accept=True) == 5009)
    d.call("LOGIN", username=d.name, password="Pilot123")

    section("kick")
    g, h, i = pilots(port, 3)
    green = build_team(g, [h, i], "Green")
    a.call("CHALLENGE_SEND", team_id=green)
    g.clear()
    check("kick by non-captain -> 4002", c.code("TEAM_KICK", user_id=e.id) == 4002)
    check("kick by non-member -> 4002", d.code("TEAM_KICK", user_id=e.id) == 4002)
    check("kick missing user_id -> 2000", a.code("TEAM_KICK") == 2000)
    check("kick user_id of wrong type -> 2000", a.code("TEAM_KICK", user_id="x") == 2000)
    check("kick someone outside the team -> 5008", a.code("TEAM_KICK", user_id=h.id) == 5008)
    check("kick unknown user -> 5008", a.code("TEAM_KICK", user_id=99999) == 5008)
    check("kick self -> 5008", a.code("TEAM_KICK", user_id=a.id) == 5008)
    a.clear()
    c.clear()
    check("kick ok", a.code("TEAM_KICK", user_id=c.id) == 1000)
    ev = c.try_event("KICKED")
    check("KICKED reaches the removed member",
          ev is not None and ev["team_id"] == red and ev["by"]["user_id"] == a.id, ev)
    ua = a.try_event("TEAM_UPDATE")
    check("TEAM_UPDATE keeps the other slots",
          ua and [m["slot"] for m in ua["members"]] == [0, 2] and ids(ua["members"]) == [a.id, e.id], ua)
    check("kicked member's team is cleared", c.call("WHOAMI")["team_id"] is None)
    check("kick cancels the team's challenges",
          g.try_event("CHALLENGE_CANCELLED") is not None
          and g.call("CHALLENGE_LIST")["incoming"] == [])
    check("kicked member can create a new team", c.code("TEAM_CREATE", name="Solo") == 1000)
    solo = c.call("TEAM_LIST")["teams"]
    check("team size updated in list", [t["size"] for t in solo if t["team_id"] == red] == [2])
    c.call("TEAM_DELETE")

    section("delete team")
    j, k, m = pilots(port, 3)
    dele = build_team(j, [k], "Del")
    m.call("TEAM_JOIN_REQUEST", team_id=dele)
    j.call("CHALLENGE_SEND", team_id=red)
    a.clear()
    k.clear()
    j.clear()
    check("delete by non-captain -> 4002", k.code("TEAM_DELETE") == 4002)
    check("delete without a team -> 4002", m.code("TEAM_DELETE") == 4002)
    check("delete ok", j.code("TEAM_DELETE") == 1000)
    ev = k.try_event("TEAM_DELETED")
    check("TEAM_DELETED reaches other members",
          ev is not None and ev["team_id"] == dele and ev["by"]["user_id"] == j.id, ev)
    j.drain()
    check("captain gets no TEAM_DELETED", j.seen("TEAM_DELETED") == [])
    check("team gone from TEAM_LIST", dele not in [t["team_id"] for t in m.call("TEAM_LIST")["teams"]])
    check("member's team is cleared", k.call("WHOAMI")["team_id"] is None and j.call("WHOAMI")["team_id"] is None)
    check("deleting cancels challenges", a.try_event("CHALLENGE_CANCELLED") is not None)
    j.call("TEAM_CREATE", name="Del2")
    check("pending request of the deleted team is gone",
          j.call("TEAM_JOIN_LIST")["requests"] == []
          and j.code("TEAM_JOIN_REPLY", user_id=m.id, accept=True) == 5009
          and m.code("TEAM_JOIN_REQUEST", team_id=dele) == 5001)

    section("captain leaves")
    p, q, r, s = pilots(port, 4)
    cap = build_team(p, [q, r], "Cap")
    q.clear()
    p.call("LOGOUT")
    ev = q.try_event("TEAM_UPDATE")
    check("smallest slot becomes captain",
          ev is not None and [m["is_captain"] for m in ev["members"]] == [True, False]
          and ids(ev["members"]) == [q.id, r.id], ev)
    check("new captain WHOAMI", q.call("WHOAMI")["is_captain"])
    q.call("LOGOUT")
    check("next captain", r.call("WHOAMI")["is_captain"])
    r.call("LOGOUT")
    check("last member leaving deletes the team",
          cap not in [t["team_id"] for t in s.call("TEAM_LIST")["teams"]])

    section("challenge")
    t1, t2, t3, t4, u1, u2, w1 = pilots(port, 7)
    T1 = build_team(t1, [t2], "T1")
    T2 = build_team(t3, [t4], "T2")
    T5 = build_team(u1, [u2], "T5")
    T3 = w1.call("TEAM_CREATE", name="T3")["team_id"]
    check("different sizes -> 5006", t1.code("CHALLENGE_SEND", team_id=T3) == 5006)
    check("own team -> 6003", t1.code("CHALLENGE_SEND", team_id=T1) == 6003)
    check("unknown team -> 5001", t1.code("CHALLENGE_SEND", team_id=99999) == 5001)
    check("non-captain -> 4002", t2.code("CHALLENGE_SEND", team_id=T2) == 4002)
    check("send ok", t1.code("CHALLENGE_SEND", team_id=T2) == 1000)
    ev = t3.try_event("CHALLENGE")
    check("target captain gets CHALLENGE", ev is not None and ev["team_id"] == T1 and ev["team_name"] == "T1", ev)
    check("duplicate send -> 5010", t1.code("CHALLENGE_SEND", team_id=T2) == 5010)
    check("reverse send -> 5010", t3.code("CHALLENGE_SEND", team_id=T1) == 5010)
    check("sender replying to own challenge -> 6002", t1.code("CHALLENGE_REPLY", team_id=T2, accept=True) == 6002)
    check("reply with no challenge -> 6002", t3.code("CHALLENGE_REPLY", team_id=T5, accept=True) == 6002)
    check("reply missing accept -> 2000", t3.code("CHALLENGE_REPLY", team_id=T1) == 2000)
    check("reject ok", t3.code("CHALLENGE_REPLY", team_id=T1, accept=False) == 1000)
    ev = t1.try_event("CHALLENGE_RESULT")
    check("CHALLENGE_RESULT accepted=false", ev is not None and ev["accepted"] is False and ev["team_id"] == T2, ev)
    check("rejected challenge removed",
          t1.call("CHALLENGE_LIST")["outgoing"] == [] and t3.call("CHALLENGE_LIST")["incoming"] == [])
    check("reply after rejection -> 6002", t3.code("CHALLENGE_REPLY", team_id=T1, accept=True) == 6002)
    t1.call("CHALLENGE_SEND", team_id=T2)
    t1.call("CHALLENGE_SEND", 5010, team_id=T2)
    check("start before acceptance -> 6002", t1.code("CHALLENGE_START", team_id=T2) == 6002)
    check("accept ok", t3.code("CHALLENGE_REPLY", team_id=T1, accept=True) == 1000)
    ev = t1.try_event("CHALLENGE_RESULT")
    check("CHALLENGE_RESULT accepted=true", ev is not None and ev["accepted"] is True, ev)
    check("second reply -> 6002", t3.code("CHALLENGE_REPLY", team_id=T1, accept=False) == 6002)
    check("CHALLENGE_LIST flags accepted",
          t1.call("CHALLENGE_LIST")["outgoing"][0]["accepted"] is True
          and t3.call("CHALLENGE_LIST")["incoming"][0]["accepted"] is True)
    check("receiving captain cannot start -> 6002", t3.code("CHALLENGE_START", team_id=T1) == 6002)
    check("cancel after acceptance ok", t1.code("CHALLENGE_CANCEL", team_id=T2) == 1000)
    check("target gets CHALLENGE_CANCELLED", (t3.try_event("CHALLENGE_CANCELLED") or {}).get("team_id") == T1)
    check("start after cancel -> 6002", t1.code("CHALLENGE_START", team_id=T2) == 6002)
    check("cancel without challenge -> 6002", t1.code("CHALLENGE_CANCEL", team_id=T2) == 6002)
    t1.call("CHALLENGE_SEND", team_id=T2)
    t3.call("CHALLENGE_REPLY", team_id=T1, accept=True)
    t3.clear()
    t1.call("TEAM_KICK", user_id=t2.id)
    check("changing members cancels the challenge",
          t3.try_event("CHALLENGE_CANCELLED") is not None and t1.call("CHALLENGE_LIST")["outgoing"] == [])
    t2.call("TEAM_JOIN_REQUEST", team_id=T1)
    t1.call("TEAM_JOIN_REPLY", user_id=t2.id, accept=True)

    section("start match")
    t1.call("CHALLENGE_SEND", team_id=T2)
    t1.call("CHALLENGE_SEND", team_id=T5)
    t3.call("CHALLENGE_REPLY", team_id=T1, accept=True)
    for pl in (t1, t2, t3, t4, u1, u2):
        pl.clear()
    check("start ok", t1.code("CHALLENGE_START", team_id=T2) == 1000)
    check("MATCH_START reaches both teams",
          all(pl.try_event("MATCH_START") is not None for pl in (t1, t2, t3, t4)))
    check("other challenges of the teams are cancelled",
          u1.try_event("CHALLENGE_CANCELLED") is not None
          and t1.call("CHALLENGE_LIST")["outgoing"] == [])
    states = {t["team_id"]: t["state"] for t in w1.call("TEAM_LIST")["teams"]}
    check("TEAM_LIST shows IN_MATCH", states[T1] == states[T2] == "IN_MATCH" and states[T5] == "IDLE")
    check("WHOAMI shows IN_MATCH", t2.call("WHOAMI")["state"] == "IN_MATCH")
    check("kick in match -> 5006", t1.code("TEAM_KICK", user_id=t2.id) == 5006)
    check("delete in match -> 5006", t1.code("TEAM_DELETE") == 5006)
    check("join request to a team in match -> 5006", f.code("TEAM_JOIN_REQUEST", team_id=T1) == 5006)
    check("challenge from a team in match -> 5006", t1.code("CHALLENGE_SEND", team_id=T5) == 5006)
    check("challenge to a team in match -> 5006", u1.code("CHALLENGE_SEND", team_id=T2) == 5006)
    check("approve in match -> 5006", t1.code("TEAM_JOIN_REPLY", user_id=f.id, accept=True) == 5006)
    check("start again in match -> 5006", t1.code("CHALLENGE_START", team_id=T2) == 5006)

    section("removed commands")
    for cmd in ("TEAM_INVITE", "TEAM_INVITE_LIST", "TEAM_INVITE_REPLY", "PLAYER_LIST", "CHEST_ANSWER"):
        check("%s -> 2000" % cmd, w1.code(cmd) == 2000)
    w1.send({"cmd": "TEAM_KICK", "user_id": 99999})
    res = w1.recv()
    check("5008 msg text", res["code"] == 5008 and res["msg"] == "Not a member", res)


if __name__ == "__main__":
    sys.exit(run(main))
