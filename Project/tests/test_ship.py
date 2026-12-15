#!/usr/bin/env python3
"""Integration test: shop, repair, reload, attack, damage, coin and ship destruction.

Chạy:  python3 tests/test_ship.py ./server
"""
import sys

from pilot import Pilot, advance, build_team, check, duel, grow, pass_turn, run, section, start_match

HIDDEN = ("coin", "ammo_boxes", "power_packs")
count = [0]


def pilots(port, n):
    out = []
    for _ in range(n):
        count[0] += 1
        out.append(Pilot(port, "sh%d" % count[0]))
    return out


def aim_1v1(a, b):
    return [a, b], {a: b, b: a}


def total_armor(ship):
    return sum(l["amor"] for l in ship["armor"])


def start_group(port):
    a, b, red, blue = duel(port, "g%d" % (count[0] + 1))
    count[0] += 1
    return a, b


def group_start(port):
    section("start of match")
    a, b = start_group(port)
    sa, sb = a.ship(), a.ship(b)
    check("own coin is 1300 on the first turn (1000 + 300)", sa["coin"] == 1300, sa)
    check("hp 1000, armor empty, no missiles", sa["hp"] == 1000 and sa["armor"] == [] and sa["missiles"] == 0, sa)
    check("auto gun in slot 0 with mag 50, slots 1-3 empty",
          sa["guns"][0] == {"type": "AUTO", "mag": 50} and sa["guns"][1:] == [None, None, None], sa)
    check("reserves start empty", sa["ammo_boxes"] == 0 and sa["power_packs"] == 0)
    check("opponent does not see coin, mag, ammo_boxes, power_packs",
          not any(k in sb for k in HIDDEN) and "mag" not in sb["guns"][0], sb)
    check("opponent sees hp, armor, missiles, gun types",
          sb["hp"] == 1000 and sb["armor"] == [] and sb["missiles"] == 0 and sb["guns"][0] == {"type": "AUTO"}, sb)
    check("coin is added only for the player whose turn starts", b.ship()["coin"] == 1000)
    pass_turn(a, b)
    check("coin 1300 when b's turn starts", b.ship()["coin"] == 1300)


def group_buy_general(port):
    section("buy: general rules")
    a, b = start_group(port)
    loner = pilots(port, 1)[0]
    check("BUY outside a match -> 7001", loner.code("BUY", item="LASER", qty=1) == 7001)
    check("BUY out of turn -> 7002", b.code("BUY", item="AMMO_BOX", qty=1) == 7002)
    check("unknown item -> 2000", a.code("BUY", item="FOO", qty=1) == 2000)
    check("item not a string -> 2000", a.code("BUY", item=3, qty=1) == 2000)
    check("missing qty -> 2000", a.code("BUY", item="AMMO_BOX") == 2000)
    for q in (0, -1, 1.5, "1"):
        check("qty %r -> 2000" % (q,), a.code("BUY", item="AMMO_BOX", qty=q) == 2000)
    check("armor with qty 2 -> 2000", a.code("BUY", item="ARMOR_BASIC", qty=2) == 2000)
    check("not enough coin -> 7004", a.code("BUY", item="MISSILE", qty=1) == 7004)
    check("not enough coin for the whole qty -> 7004", a.code("BUY", item="LASER", qty=2) == 7004)
    check("huge qty does not overflow -> 7004", a.code("BUY", item="AMMO_BOX", qty=2147483647) == 7004)
    check("failed purchases leave coin unchanged", a.ship()["coin"] == 1300)
    a.flush()
    check("AMMO_BOX qty 2 ok", a.code("BUY", item="AMMO_BOX", qty=2) == 1000)
    s = a.ship()
    check("coin charged and reserve added", s["coin"] == 1100 and s["ammo_boxes"] == 2, s)
    check("buying does not end the turn", a.state()["turn"]["player"]["user_id"] == a.id)
    ev, evb = a.try_event("MATCH_UPDATE", "PURCHASE"), b.try_event("MATCH_UPDATE", "PURCHASE")
    check("PURCHASE update reaches both teams",
          ev and evb and ev["item"] == "AMMO_BOX" and ev["qty"] == 2 and ev["player"]["user_id"] == a.id, (ev, evb))
    check("PURCHASE state hides coin from the opponent",
          evb and "coin" not in evb["state"]["teams"][0]["ships"][0]
          and evb["state"]["teams"][1]["ships"][0]["coin"] == 1000, evb)
    check("POWER_PACK qty 3 ok", a.code("BUY", item="POWER_PACK", qty=3) == 1000
          and a.ship()["power_packs"] == 3 and a.ship()["coin"] == 800)


def group_weapons(port):
    section("buy: lasers and missiles")
    a, b = start_group(port)
    order, aim = aim_1v1(a, b)
    check("LASER qty 4 -> 7005", a.code("BUY", item="LASER", qty=4) == 7005)
    check("MISSILE qty 5 -> 7005", a.code("BUY", item="MISSILE", qty=5) == 7005)
    a.flush()
    check("LASER qty 1 ok", a.code("BUY", item="LASER", qty=1) == 1000)
    s = a.ship()
    check("laser goes to slot 1 with an empty mag, 1000 coin charged",
          s["guns"][1] == {"type": "LASER", "mag": 0} and s["guns"][2] is None and s["coin"] == 300, s)
    check("opponent sees the laser without its mag", b.ship(a)["guns"][1] == {"type": "LASER"})
    check("POWER_PACK qty 2 ok", a.code("BUY", item="POWER_PACK", qty=2) == 1000 and a.ship()["power_packs"] == 2)
    pass_turn(a, b)
    advance(order, aim, a)
    check("grow to 1000", grow(order, aim, a, 1000))
    a.call("BUY", item="LASER", qty=1)
    s = a.ship()
    check("second laser in slot 2", s["guns"][2] == {"type": "LASER", "mag": 0} and s["guns"][3] is None, s)
    check("LASER qty 2 with 2 owned -> 7005", a.code("BUY", item="LASER", qty=2) == 7005)
    check("grow to 1000 again", grow(order, aim, a, 1000))
    a.call("BUY", item="LASER", qty=1)
    s = a.ship()
    check("third laser in slot 3", s["guns"][3] == {"type": "LASER", "mag": 0}, s)
    check("4th laser -> 7005 even with enough coin",
          grow(order, aim, a, 1000) and a.code("BUY", item="LASER", qty=1) == 7005)
    check("grow to 2000", grow(order, aim, a, 2000))
    c0 = a.ship()["coin"]
    check("MISSILE ok", a.code("BUY", item="MISSILE", qty=1) == 1000)
    s = a.ship()
    check("missile counted, no gun slot used", s["missiles"] == 1 and s["coin"] == c0 - 2000
          and s["guns"][1]["type"] == "LASER", s)
    check("grow to 6000", grow(order, aim, a, 6000, limit=120))
    check("MISSILE qty 3 ok -> 4 in total", a.code("BUY", item="MISSILE", qty=3) == 1000
          and a.ship()["missiles"] == 4)
    check("5th missile -> 7005", a.code("BUY", item="MISSILE", qty=1) == 7005)


def group_armor(port):
    section("buy: armor (2v2)")
    a0, a1, b0, b1 = pilots(port, 4)
    count[0] += 1
    red = build_team(a0, [a1], "ar-red%d" % count[0])
    blue = build_team(b0, [b1], "ar-blue%d" % count[0])
    start_match(a0, b0, red, blue)
    order = [a0, b0, a1, b1]
    aim = {a0: b1, b0: a1, a1: b1, b1: a1}
    a0.event("TURN_START")
    check("ARMOR_BASIC ok", a0.code("BUY", item="ARMOR_BASIC", qty=1) == 1000)
    s = a0.ship()
    check("one layer of 500, 1000 coin charged", s["armor"] == [{"type": "BASIC", "amor": 500}] and s["coin"] == 300, s)
    check("armor visible to the opponent", b0.ship(a0)["armor"] == [{"type": "BASIC", "amor": 500}])
    check("qty 2 -> 2000", a0.code("BUY", item="ARMOR_BASIC", qty=2) == 2000)
    check("teammate target -> 7007", a0.code("ATTACK", target=a1.id, indexes=[0], missiles=0) == 7007)
    pass_turn(a0, b1)
    advance(order, aim, a0)
    check("grow to 2000", grow(order, aim, a0, 2000))
    check("ARMOR_ADVANCED ok", a0.code("BUY", item="ARMOR_ADVANCED", qty=1) == 1000)
    s = a0.ship()
    check("second layer is outermost", s["armor"] == [{"type": "ADVANCED", "amor": 1500},
                                                      {"type": "BASIC", "amor": 500}], s)
    check("two full layers -> 7005", a0.code("BUY", item="ARMOR_BASIC", qty=1) == 7005
          and a0.code("BUY", item="ARMOR_ADVANCED", qty=1) == 7005)
    aim[b0] = a0                       # now the enemy shoots a0: the outer layer takes the damage
    pass_turn(a0, b1)
    pass_turn(b0, a0)
    advance(order, aim, a0)
    s = a0.ship()
    check("outer layer is hit first, inner untouched",
          s["armor"][0]["amor"] == 1450 and s["armor"][1]["amor"] == 500 and s["hp"] == 1000, s)
    aim[b0] = a1
    check("grow to 1000", grow(order, aim, a0, 1000))
    c0 = a0.ship()["coin"]
    check("damaged outer layer: buy replaces the weaker layer", a0.code("BUY", item="ARMOR_BASIC", qty=1) == 1000)
    s = a0.ship()
    check("new layer outermost, weaker (inner) layer dropped, coin charged",
          s["armor"] == [{"type": "BASIC", "amor": 500}, {"type": "ADVANCED", "amor": 1450}]
          and s["coin"] == c0 - 1000, s)


def group_repair(port):
    section("repair")
    a, b = start_group(port)
    check("REPAIR at full hp -> 7010", a.code("REPAIR", hp=10) == 7010)
    a.call("BUY", item="LASER", qty=1)
    a.call("BUY", item="POWER_PACK", qty=3)
    a.call("RELOAD", index=1)
    a.attack(b, indexes=[1])
    check("b hit by the laser", b.ship()["hp"] == 900)
    check("REPAIR out of turn is checked after the turn: a -> 7002", a.code("REPAIR", hp=10) == 7002)
    for bad in (0, -5, 1.5, "10"):
        check("hp %r -> 2000" % (bad,), b.code("REPAIR", hp=bad) == 2000)
    check("missing hp -> 2000", b.code("REPAIR") == 2000)
    b.call("BUY", item="AMMO_BOX", qty=13)
    check("b has no coin left", b.ship()["coin"] == 0)
    check("not enough coin -> 7004 and no partial repair", b.code("REPAIR", hp=100) == 7004
          and b.ship()["hp"] == 900)
    b.attack(a)
    check("a is hit once (hp 950)", a.ship()["hp"] == 950)
    a.flush()
    b.flush()
    check("REPAIR asking for more than missing ok", a.code("REPAIR", hp=500) == 1000)
    s = a.ship()
    check("heals only the missing 50 and charges 50", s["hp"] == 1000 and s["coin"] == 250, s)
    ev, evb = a.try_event("MATCH_UPDATE", "REPAIR"), b.try_event("MATCH_UPDATE", "REPAIR")
    check("REPAIR update carries the healed hp to both teams",
          ev and evb and ev["hp"] == 50 and ev["player"]["user_id"] == a.id, (ev, evb))
    check("REPAIR outside a match -> 7001", pilots(port, 1)[0].code("REPAIR", hp=1) == 7001)


def group_reload(port):
    section("reload")
    a, b = start_group(port)
    check("RELOAD with no boxes -> 7009", a.code("RELOAD", index=0) == 7009)
    check("RELOAD an empty slot -> 2000", a.code("RELOAD", index=1) == 2000)
    for bad in (4, -1, "0", 1.5):
        check("RELOAD index %r -> 2000" % (bad,), a.code("RELOAD", index=bad) == 2000)
    check("RELOAD without index -> 2000", a.code("RELOAD") == 2000)
    a.call("BUY", item="AMMO_BOX", qty=2)
    a.call("BUY", item="LASER", qty=1)
    a.call("BUY", item="POWER_PACK", qty=1)
    a.flush()
    check("RELOAD laser ok", a.code("RELOAD", index=1) == 1000)
    s = a.ship()
    check("laser mag 10, pack used", s["guns"][1]["mag"] == 10 and s["power_packs"] == 0, s)
    ev = a.try_event("MATCH_UPDATE", "RELOAD")
    check("RELOAD update has index", ev and ev["index"] == 1 and ev["player"]["user_id"] == a.id, ev)
    check("RELOAD laser with no packs -> 7009", a.code("RELOAD", index=1) == 7009)
    a.attack(b)
    check("auto mag after one attack is 45", a.ship()["guns"][0]["mag"] == 45)
    check("RELOAD works out of turn (b's turn)", a.code("RELOAD", index=0) == 1000)
    s = a.ship()
    check("old rounds discarded: mag 50, one box used", s["guns"][0]["mag"] == 50 and s["ammo_boxes"] == 1, s)
    check("second out-of-turn reload", a.code("RELOAD", index=0) == 1000 and a.ship()["ammo_boxes"] == 0)
    check("no boxes left -> 7009", a.code("RELOAD", index=0) == 7009)
    check("RELOAD outside a match -> 7001", pilots(port, 1)[0].code("RELOAD", index=0) == 7001)


def group_attack(port):
    section("attack: valid")
    a, b = start_group(port)
    order, aim = aim_1v1(a, b)
    a.call("BUY", item="AMMO_BOX", qty=1)
    a.flush()
    b.flush()
    a.attack(b)
    ev, evb = a.try_event("MATCH_UPDATE", "ATTACK"), b.try_event("MATCH_UPDATE", "ATTACK")
    check("auto gun: 50 damage event",
          ev and ev["damage"] == 50 and ev["hp_lost"] == 50 and ev["armor_lost"] == 0
          and ev["destroyed"] is False and ev["indexes"] == [0] and ev["missiles"] == 0
          and ev["attacker"]["user_id"] == a.id and ev["target"]["user_id"] == b.id, ev)
    check("event reaches the target's team too", evb is not None)
    check("target lost 50 hp, a's mag 45", a.ship(b)["hp"] == 950 and a.ship()["guns"][0]["mag"] == 45)
    ts = b.try_event("TURN_START")
    check("turn passed to b", ts and ts["player"]["user_id"] == b.id, ts)
    pass_turn(b, a)
    mags = []
    for i in range(9):
        mags.append(a.ship()["guns"][0]["mag"])
        a.attack(b)
        advance(order, aim, a)
    s = a.ship()
    check("mag counts down 40..5 over the next attacks", mags == [45, 40, 35, 30, 25, 20, 15, 10, 5], mags)
    check("emptied magazine refilled automatically from the box", s["guns"][0]["mag"] == 50 and s["ammo_boxes"] == 0, s)

    a.call("BUY", item="LASER", qty=1)
    a.call("BUY", item="POWER_PACK", qty=3)
    check("laser with an empty mag fires after auto-reload",
          a.code("ATTACK", target=b.id, indexes=[1], missiles=0) == 1000)
    s = a.ship()
    check("laser mag 9, 1 pack used", s["guns"][1]["mag"] == 9 and s["power_packs"] == 2, s)
    advance(order, aim, a)
    check("grow for 2nd laser", grow(order, aim, a, 1100))
    a.call("BUY", item="LASER", qty=1)
    a.call("RELOAD", index=2)
    hp0 = a.ship(b)["hp"]
    a.attack(b, indexes=[1, 2])
    check("two lasers: 200 damage", hp0 - a.ship(b)["hp"] == 200)
    s = a.ship()
    check("both laser mags dropped by one", s["guns"][1]["mag"] == 8 and s["guns"][2]["mag"] == 9, s)
    advance(order, aim, a)
    check("grow for a missile", grow(order, aim, a, 2000))
    a.call("BUY", item="MISSILE", qty=1)
    hp0 = a.ship(b)["hp"]
    a.flush()
    a.attack(b, indexes=[], missiles=1)
    ev = a.try_event("MATCH_UPDATE", "ATTACK")
    check("missile only (indexes []): 800 damage, one missile used",
          ev and ev["damage"] == 800 and ev["missiles"] == 1 and a.ship()["missiles"] == 0
          and hp0 - a.ship(b)["hp"] == 800, ev)
    advance(order, aim, a)
    check("grow for a second missile", grow(order, aim, a, 2000))
    a.call("BUY", item="MISSILE", qty=1)
    hp0 = a.ship(b)["hp"]
    a.flush()
    a.call("ATTACK", target=b.id, indexes=[1], missiles=1)
    ev = a.try_event("MATCH_UPDATE", "ATTACK")
    check("laser + missile in one attack: 900 damage",
          ev and ev["damage"] == 900 and ev["indexes"] == [1] and hp0 - a.ship(b)["hp"] == 900
          and ev["destroyed"] is False, ev)


def group_attack_errors(port):
    section("attack: errors")
    a, b = start_group(port)
    loner = pilots(port, 1)[0]
    check("not in a match -> 7001", loner.code("ATTACK", target=a.id, indexes=[0], missiles=0) == 7001)
    check("out of turn -> 7002", b.code("ATTACK", target=a.id, indexes=[0], missiles=0) == 7002)
    check("missing target -> 2000", a.code("ATTACK", indexes=[0], missiles=0) == 2000)
    check("target of wrong type -> 2000", a.code("ATTACK", target="x", indexes=[0], missiles=0) == 2000)
    check("indexes not an array -> 2000", a.code("ATTACK", target=b.id, indexes=0, missiles=0) == 2000)
    check("index not a number -> 2000", a.code("ATTACK", target=b.id, indexes=["0"], missiles=0) == 2000)
    check("missiles of wrong type -> 2000", a.code("ATTACK", target=b.id, indexes=[0], missiles="1") == 2000)
    check("target is yourself -> 7007", a.code("ATTACK", target=a.id, indexes=[0], missiles=0) == 7007)
    check("unknown target -> 7007", a.code("ATTACK", target=99999, indexes=[0], missiles=0) == 7007)
    check("nothing selected -> 7007", a.code("ATTACK", target=b.id, indexes=[], missiles=0) == 7007
          and a.code("ATTACK", target=b.id) == 7007)
    check("more missiles than owned -> 7007", a.code("ATTACK", target=b.id, indexes=[0], missiles=1) == 7007)
    check("negative missiles -> 7007", a.code("ATTACK", target=b.id, indexes=[0], missiles=-1) == 7007)
    check("empty slot 1 -> 7007", a.code("ATTACK", target=b.id, indexes=[1], missiles=0) == 7007)
    check("slot 4 and -1 -> 7007", a.code("ATTACK", target=b.id, indexes=[4], missiles=0) == 7007
          and a.code("ATTACK", target=b.id, indexes=[-1], missiles=0) == 7007)
    check("duplicate slot -> 7007", a.code("ATTACK", target=b.id, indexes=[0, 0], missiles=0) == 7007)
    a.call("BUY", item="LASER", qty=1)
    check("mag empty and no reserve -> 7007", a.code("ATTACK", target=b.id, indexes=[1], missiles=0) == 7007)
    a.call("BUY", item="POWER_PACK", qty=1)
    check("auto + laser mixed -> 7007", a.code("ATTACK", target=b.id, indexes=[0, 1], missiles=0) == 7007)
    s = a.ship()
    check("failed attacks changed nothing",
          s["coin"] == 200 and s["guns"][0]["mag"] == 50 and s["power_packs"] == 1
          and a.state()["turn"]["player"]["user_id"] == a.id and a.ship(b)["hp"] == 1000, s)


def group_damage(port):
    section("damage to armor and hp")
    a, b = start_group(port)
    order, aim = aim_1v1(a, b)
    a.call("BUY", item="ARMOR_BASIC", qty=1)
    a.attack(b)
    b.flush()
    a.flush()
    b.attack(a)
    ev = b.try_event("MATCH_UPDATE", "ATTACK")
    check("armor absorbs a smaller hit entirely",
          ev and ev["armor_lost"] == 50 and ev["hp_lost"] == 0 and ev["damage"] == 50, ev)
    s = a.ship()
    check("armor 450, hp untouched", s["armor"] == [{"type": "BASIC", "amor": 450}] and s["hp"] == 1000, s)
    pass_turn(a, b)
    check("grow b to 2000", grow(order, aim, b, 2000))
    armor0 = total_armor(b.ship(a))
    check("armor still there", 0 < armor0 < 500, armor0)
    b.call("BUY", item="MISSILE", qty=1)
    b.flush()
    b.attack(a, indexes=[], missiles=1)
    ev = b.try_event("MATCH_UPDATE", "ATTACK")
    check("hit larger than armor spills over to hp",
          ev and ev["armor_lost"] == armor0 and ev["hp_lost"] == 800 - armor0 and ev["destroyed"] is False, (ev, armor0))
    check("armor_lost + hp_lost == damage", ev and ev["armor_lost"] + ev["hp_lost"] == ev["damage"])
    s = a.ship()
    check("layer at 0 removed, hp reduced", s["armor"] == [] and s["hp"] == 1000 - ev["hp_lost"], s)


def group_kill(port):
    section("destroying ships (2v2)")
    a0, a1, b0, b1 = pilots(port, 4)
    count[0] += 1
    red = build_team(a0, [a1], "k-red%d" % count[0])
    blue = build_team(b0, [b1], "k-blue%d" % count[0])
    start_match(a0, b0, red, blue)
    a0.event("TURN_START")
    order = [a0, b0, a1, b1]
    # a0 and a1 both shoot b0; b0 and b1 shoot a1 (who heals each turn) and never heal themselves
    for rnd in range(9):
        for p, t in ((a0, b0), (b0, a1), (a1, b0), (b1, a1)):
            pass_turn(p, t, repair=p in (a0, a1))
    pass_turn(a0, b0)
    pass_turn(b0, a1, repair=False)
    check("b0 is at 50 hp before the killing shot", a1.ship(b0)["hp"] == 50, a1.ship(b0))
    coin0 = a1.ship()["coin"]
    a1.flush()
    b0.flush()
    a1.attack(b0)
    ev = a1.try_event("MATCH_UPDATE", "ATTACK")
    check("killing shot: destroyed=true", ev and ev["destroyed"] is True and ev["hp_lost"] == 50, ev)
    sd = a1.try_event("MATCH_UPDATE", "SHIP_DESTROYED")
    check("SHIP_DESTROYED event names b0 with reason ATTACK",
          sd and sd["player"]["user_id"] == b0.id and sd["reason"] == "ATTACK", sd)
    check("killer gets +1000 coin", a1.ship()["coin"] == coin0 + 1000, (coin0, a1.ship()["coin"]))
    check("destroyed ship is dead in the state", not a1.ship(b0)["alive"] and a1.ship(b0)["hp"] == 0)
    check("dead ship cannot reload -> 7002", b0.code("RELOAD", index=0) == 7002)
    check("dead ship cannot buy -> 7002", b0.code("BUY", item="AMMO_BOX", qty=1) == 7002)
    check("dead ship cannot attack -> 7002", b0.code("ATTACK", target=a1.id, indexes=[0], missiles=0) == 7002)
    turns = []
    for _ in range(4):
        ts = a1.try_event("TURN_START")
        turns.append(ts["player"]["user_id"] if ts else None)
        if len(turns) == 1:
            pass_turn(b1, a1, repair=False)
        elif turns[-1] == a0.id:
            check("attacking the dead ship -> 7007", a0.code("ATTACK", target=b0.id, indexes=[0], missiles=0) == 7007)
            pass_turn(a0, b1)
        elif turns[-1] == a1.id:
            pass_turn(a1, b1)
    check("dead ship skipped in the turn order", turns[:3] == [b1.id, a0.id, a1.id], turns)


def group_messages(port):
    section("response messages")
    a, b = start_group(port)
    cases = [({"cmd": "BUY", "item": "MISSILE", "qty": 1}, 7004, "Not enough coin"),
             ({"cmd": "BUY", "item": "MISSILE", "qty": 5}, 7005, "Capacity full"),
             ({"cmd": "RELOAD", "index": 0}, 7009, "No reserve"),
             ({"cmd": "REPAIR", "hp": 1}, 7010, "HP full"),
             ({"cmd": "ATTACK", "target": a.id}, 7007, "Invalid attack")]
    for req, code, msg in cases:
        a.send(req)
        res = a.recv()
        check("%s -> %d %s" % (req["cmd"], code, msg), res["code"] == code and res["msg"] == msg, res)


def main(port):
    group_start(port)
    group_buy_general(port)
    group_weapons(port)
    group_armor(port)
    group_repair(port)
    group_reload(port)
    group_attack(port)
    group_attack_errors(port)
    group_damage(port)
    group_kill(port)
    group_messages(port)


if __name__ == "__main__":
    sys.exit(run(main))
