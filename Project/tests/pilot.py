"""Shared helpers for the integration tests: Pilot client, team/match builders, check()."""
import os
import shutil
import socket
import sys

# The tests may run isolated (python3 -I): make sure test_session is importable.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_session import Client, TMP, start_server, stop_server  # noqa: E402

passed = 0
failed = 0


def check(name, cond, detail=""):
    global passed, failed
    if cond:
        passed += 1
        print("  ok   %s" % name)
    else:
        failed += 1
        print("  FAIL %s %s" % (name, detail))


def section(name):
    print(name)


def summary():
    print("\n%d passed, %d failed" % (passed, failed))
    return 1 if failed else 0


class Pilot(Client):
    """A logged-in client. Events that arrive while waiting for a response are queued."""

    def __init__(self, port, name, new=True, password="Pilot123"):
        super().__init__(port)
        self.events = []
        self.name = name
        if new:
            self.call("REGISTER", username=name, password=password)
        self.id = self.call("LOGIN", username=name, password=password)["user_id"]

    def req(self, cmd, **fields):
        """Send a request, return (code, data); events are queued."""
        self.send(dict(cmd=cmd, **fields))
        while True:
            msg = self.recv()
            if msg["type"] == "res":
                return msg["code"], msg.get("data")
            self.events.append(msg)

    def call(self, cmd, expected=1000, **fields):
        """Like req but asserts the code (for test setup); returns data."""
        code, data = self.req(cmd, **fields)
        assert code == expected, (self.name, cmd, fields, code, expected)
        return data

    def code(self, cmd, **fields):
        return self.req(cmd, **fields)[0]

    def event(self, name, action=None, timeout=5):
        """Return the data of the next event matching name/action (earlier ones are dropped)."""
        self.s.settimeout(timeout)
        try:
            while True:
                msg = self.events.pop(0) if self.events else self.recv()
                assert msg["type"] == "evt", msg
                if msg["evt"] == name and (not action or msg["data"].get("action") == action):
                    return msg["data"]
        finally:
            self.s.settimeout(5)

    def try_event(self, name, action=None, timeout=1):
        """Like event() but returns None when it does not arrive in time."""
        try:
            return self.event(name, action, timeout)
        except socket.timeout:
            return None

    def drain(self, wait=0.3):
        """Read everything the server has sent so far into the queue."""
        self.s.settimeout(wait)
        try:
            while True:
                self.events.append(self.recv())
        except (socket.timeout, ConnectionError):
            pass
        finally:
            self.s.settimeout(5)

    def seen(self, name, action=None):
        """Events of that name already queued (call drain() first)."""
        return [m["data"] for m in self.events
                if m.get("evt") == name and (not action or m["data"].get("action") == action)]

    def clear(self, wait=0.3):
        self.drain(wait)
        self.events = []

    def flush(self):
        """Forget everything received so far (shorter wait than clear)."""
        self.clear(0.05)

    def state(self):
        return self.call("GAME_STATE")["state"]

    def ship(self, who=None):
        """My ship (or `who`'s ship) from a fresh GAME_STATE."""
        who = who or self
        for team in self.state()["teams"]:
            for ship in team["ships"]:
                if ship["user_id"] == who.id:
                    return ship
        return None

    def attack(self, target, indexes=(0,), missiles=0, expected=1000):
        self.call("ATTACK", expected, target=target.id, indexes=list(indexes), missiles=missiles)

    def fire(self, other, expected=1000):
        self.call("ATTACK", expected, target=other.id, indexes=[0], missiles=0)


def build_team(captain, members, name):
    """Create a team and let `members` join it by request and approval."""
    team_id = captain.call("TEAM_CREATE", name=name)["team_id"]
    for m in members:
        m.call("TEAM_JOIN_REQUEST", team_id=team_id)
        captain.call("TEAM_JOIN_REPLY", user_id=m.id, accept=True)
    return team_id


def start_match(a, b, red, blue):
    """Challenge, accept and start. a/b are the captains of teams red/blue."""
    a.call("CHALLENGE_SEND", team_id=blue)
    b.call("CHALLENGE_REPLY", team_id=red, accept=True)
    a.call("CHALLENGE_START", team_id=blue)
    return a.event("MATCH_START")["state"]


def duel(port, prefix):
    """A fresh 1v1 match: returns (a, b, red, blue); a has the first turn (TURN_START consumed)."""
    a, b = Pilot(port, prefix + "A"), Pilot(port, prefix + "B")
    red = a.call("TEAM_CREATE", name=prefix + "-red")["team_id"]
    blue = b.call("TEAM_CREATE", name=prefix + "-blue")["team_id"]
    start_match(a, b, red, blue)
    a.event("TURN_START")
    return a, b, red, blue


def pass_turn(p, target, repair=True):
    """End p's turn by attacking `target` with the auto gun (heals and buys a box if needed)."""
    me = p.ship()
    if repair and me["hp"] < 1000:
        p.call("REPAIR", hp=1000 - me["hp"])
    if me["guns"][0]["mag"] < 5 and me["ammo_boxes"] == 0:
        p.call("BUY", item="AMMO_BOX", qty=1)
    p.attack(target)


def advance(pilots, aim, subject):
    """Pass other players' turns (aim[p] is whom p shoots) until it is `subject`'s turn."""
    byid = {p.id: p for p in pilots}
    while True:
        cur = subject.state()["turn"]["player"]["user_id"]
        if cur == subject.id:
            return
        pass_turn(byid[cur], aim[byid[cur]])


def grow(pilots, aim, subject, coin, limit=80):
    """Play turns (subject passes too) until subject starts a turn holding at least `coin`."""
    for _ in range(limit):
        if subject.ship()["coin"] >= coin:
            return True
        pass_turn(subject, aim[subject])
        advance(pilots, aim, subject)
    return False


def run(main):
    """Start a server, run main(port), always stop the server; exit code reflects failures."""
    proc, port = start_server()
    status = 1
    try:
        main(port)
        status = summary()
    finally:
        stop_status = stop_server(proc)
        shutil.rmtree(TMP, ignore_errors=True)
        if stop_status != 0:
            print("  FAIL server exit status %s" % stop_status)
            status = 1
    return status
