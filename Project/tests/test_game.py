"""End-to-end games against an isolated server. Pass --timers for the two-minute test."""
import shutil
import sys
from test_session import Client, TMP, start_server, stop_server


class Pilot(Client):
    def __init__(self, port, name, new=True, password="Pilot123"):
        super().__init__(port)
        self.events = []
        if new:
            self.call("REGISTER", username=name, password=password)
        self.id = self.call("LOGIN", username=name, password=password)["user_id"]

    def call(self, cmd, expected=1000, **fields):
        self.send(dict(cmd=cmd, **fields))
        while True:
            msg = self.recv()
            if msg["type"] == "res":
                assert msg["code"] == expected, (cmd, msg)
                return msg.get("data")
            self.events.append(msg)

    def event(self, name, action=None):
        while True:
            msg = self.events.pop(0) if self.events else self.recv()
            assert msg["type"] == "evt", msg
            if msg["evt"] == name and (not action or msg["data"].get("action") == action):
                return msg["data"]

    def fire(self, other, expected=1000):
        self.call("ATTACK", expected, target=other.id, indexes=[0], missiles=0)


def start(a, b, red, blue):
    a.call("CHALLENGE_SEND", team_id=blue)
    b.call("CHALLENGE_SEND", 5010, team_id=red)
    a.call("CHALLENGE_START", 6002, team_id=blue)
    b.call("CHALLENGE_REPLY", team_id=red, accept=True)
    assert a.call("CHALLENGE_LIST")["outgoing"][0]["accepted"]
    a.call("CHALLENGE_START", team_id=blue)
    state = a.event("MATCH_START")["state"]
    assert state["teams"][0]["ships"][0]["guns"][0]["mag"] == 50
    assert "mag" not in state["teams"][1]["ships"][0]["guns"][0]
    assert a.event("TURN_START")["player"]["user_id"] == a.id


def play(port):
    a, b, c, d, e, f = [Pilot(port, "pilot" + str(i)) for i in range(6)]
    a.call("CHANGE_PASSWORD", 3003, old_password="wrong123", new_password="Other123")
    a.call("CHANGE_PASSWORD", old_password="Pilot123", new_password="Other123")
    assert a.call("WHOAMI")["user_id"] == a.id
    a.call("LOGOUT")
    a.call("LOGIN", 3003, username="pilot0", password="Pilot123")
    a.call("LOGIN", username="pilot0", password="Other123")
    a.call("TEAM_CREATE", 2000, name="Đ"*31)
    red = a.call("TEAM_CREATE", name="Đỏ")["team_id"]
    b.call("TEAM_CREATE", 5002, name="Đỏ")
    blue = b.call("TEAM_CREATE", name="Xanh")["team_id"]
    assert len(c.call("TEAM_LIST")["teams"]) == 2
    assert len(a.call("PLAYER_LIST")["players"]) == 4
    a.call("CHALLENGE_SEND", team_id=blue)
    a.call("CHALLENGE_CANCEL", team_id=blue)
    assert not b.call("CHALLENGE_LIST")["incoming"]
    a.call("CHALLENGE_SEND", team_id=blue)
    c.call("TEAM_JOIN_REQUEST", team_id=red)
    c.call("TEAM_JOIN_REQUEST", 5010, team_id=red)
    assert a.call("TEAM_JOIN_LIST")["requests"][0]["user_id"] == c.id
    a.call("TEAM_JOIN_REPLY", user_id=c.id, accept=False)
    assert not c.event("JOIN_RESULT")["accepted"]
    c.call("TEAM_JOIN_REQUEST", team_id=red)
    a.call("TEAM_JOIN_REPLY", user_id=c.id, accept=True)
    assert not b.call("CHALLENGE_LIST")["incoming"]
    c.call("TEAM_INVITE", 4002, user_id=d.id)
    a.call("CHALLENGE_SEND", 5006, team_id=blue)
    b.call("TEAM_INVITE", user_id=d.id)
    assert d.call("TEAM_INVITE_LIST")["invites"][0]["team_id"] == blue
    d.call("TEAM_INVITE_REPLY", team_id=blue, accept=True)
    start(a, b, red, blue)
    a.call("TEAM_INVITE", 5006, user_id=e.id)
    green = e.call("TEAM_CREATE", name="Green")["team_id"]
    gold = f.call("TEAM_CREATE", name="Gold")["team_id"]
    start(e, f, green, gold)
    b.fire(a, 7002)
    a.fire(c, 7007)
    a.call("ATTACK", 7007, target=b.id, indexes=[1], missiles=0)
    a.fire(b)
    b.call("LOGOUT")
    assert c.event("MATCH_UPDATE", "TURN_SKIPPED")["player"]["user_id"] == b.id
    b.call("LOGIN", username="pilot1", password="Pilot123")
    assert b.event("MATCH_RESUME")["state"]["turn"]["player"]["user_id"] == c.id
    old = c
    c = Pilot(port, "pilot2", False)
    assert old.event("FORCE_LOGOUT")["reason"] == "REPLACED"
    assert c.event("MATCH_RESUME")["state"]["turn"]["player"]["user_id"] == c.id
    c.fire(d)
    d.fire(a)
    for i in range(10):
        e.fire(f)
        if i < 9:
            f.fire(e)
    result = e.event("MATCH_END")
    assert result["winner_team_id"] == green and result["turns"] == 19
    assert result["stats"][0]["damage_dealt"] == 1000
    e.call("GAME_STATE", 7001)
    assert a.call("GAME_STATE")["state"]["teams"][0]["ships"][0]["hp"] == 900
    start(e, f, green, gold)
    assert e.call("GAME_STATE")["state"]["teams"][0]["ships"][0]["hp"] == 1000
    for i in range(9):
        a.fire(b)
        if i < 8:
            b.fire(c)
        c.fire(d)
        if i < 8:
            d.fire(a)
    assert c.event("MATCH_END")["winner_team_id"] == red
    g, h = Pilot(port, "pilot6"), Pilot(port, "pilot7")
    for leader, extra, team in [(a, g, red), (b, h, blue)]:
        leader.call("TEAM_INVITE", user_id=extra.id)
        extra.call("TEAM_INVITE_REPLY", team_id=team, accept=True)
    start(a, b, red, blue)
    for pilot, target in [(a, b), (b, a), (c, d), (d, c), (g, h), (h, g)]:
        pilot.fire(target)
    assert a.call("GAME_STATE")["state"]["turn"]["player"]["user_id"] == a.id
    for i in range(9):
        a.fire(b)
        if i < 8:
            b.fire(c)
        c.fire(d)
        if i < 8:
            d.fire(g)
        g.fire(h)
        if i < 8:
            h.fire(a)
    assert len(g.event("MATCH_END")["stats"]) == 6
    a.call("LOGOUT")
    assert c.call("WHOAMI")["is_captain"]
    print("Accounts, teams, concurrent games, reconnect, elimination and rematch passed")


def timers(port):
    a, b = Pilot(port, "timeA"), Pilot(port, "timeB")
    start(a, b, a.call("TEAM_CREATE", name="A")["team_id"],
          b.call("TEAM_CREATE", name="B")["team_id"])
    b.close()
    a.s.settimeout(40)
    assert a.event("MATCH_UPDATE", "TURN_SKIPPED")["reason"] == "TIMEOUT"
    assert a.event("MATCH_END")["reason"] == "FORFEIT"
    print("Turn timeout and team forfeit passed")


if __name__ == "__main__":
    proc, port = start_server()
    try:
        (timers if "--timers" in sys.argv else play)(port)
    finally:
        status = stop_server(proc)
        shutil.rmtree(TMP)
        assert status == 0, proc.stderr.read()
