#include "ship.h"

#include <stdint.h>
#include <string.h>

#define MAG_AUTO        50
#define MAG_LASER       10
#define SHOT_AUTO        5
#define DMG_AUTO        10      /* mỗi viên */
#define DMG_LASER      100
#define DMG_MISSILE    800
#define MAX_LASERS       3
#define MAX_MISSILES     4
#define MAX_LAYERS       2

static int armor_max(int type)
{
    return type == ARMOR_ADVANCED ? 1500 : 500;
}

void ship_init(ShipStats *s)
{
    memset(s, 0, sizeof *s);
    s->hp = SHIP_MAX_HP;
    s->coin = SHIP_START_COIN;
    s->gun[0] = GUN_AUTO;
    s->mag[0] = MAG_AUTO;
}

static int laser_count(const ShipStats *s)
{
    int n = 0;
    for (int i = 1; i < SHIP_GUNS; i++)
        if (s->gun[i] == GUN_LASER) n++;
    return n;
}

static void add_armor(ShipStats *s, int type)
{
    if (s->layers == MAX_LAYERS) {
        /* Bỏ lớp còn ít Amor hơn; bằng nhau thì bỏ lớp trong. */
        s->armor[0] = s->armor[0].amor > s->armor[1].amor ? s->armor[0] : s->armor[1];
        s->layers = 1;
    }
    s->armor[s->layers++] = (Armor){type, armor_max(type)};
}

int ship_buy(ShipStats *s, const char *item, int qty)
{
    static const struct { const char *name; int price; } PRICES[] = {
        {"AMMO_BOX", 100}, {"LASER", 1000}, {"POWER_PACK", 100}, {"MISSILE", 2000},
        {"ARMOR_BASIC", 1000}, {"ARMOR_ADVANCED", 2000},
    };
    int64_t price = 0;
    size_t kind = 0;
    for (; kind < sizeof PRICES / sizeof *PRICES; kind++)
        if (!strcmp(PRICES[kind].name, item)) {
            price = PRICES[kind].price;
            break;
        }
    if (!price || qty < 1) return 2000;
    int armor = kind >= 4;
    if (armor && qty != 1) return 2000;

    if (kind == 1 && laser_count(s) + (int64_t)qty > MAX_LASERS) return 7005;
    if (kind == 3 && s->missiles + (int64_t)qty > MAX_MISSILES) return 7005;
    if (armor && s->layers == MAX_LAYERS &&
        s->armor[0].amor == armor_max(s->armor[0].type) &&
        s->armor[1].amor == armor_max(s->armor[1].type)) return 7005;
    if (price * qty > s->coin) return 7004;

    s->coin -= (int)(price * qty);
    switch (kind) {
    case 0: s->ammo_boxes += qty; break;
    case 1:
        for (int i = 1; i < SHIP_GUNS && qty; i++)
            if (!s->gun[i]) {
                s->gun[i] = GUN_LASER;
                s->mag[i] = 0;
                qty--;
            }
        break;
    case 2: s->power_packs += qty; break;
    case 3: s->missiles += qty; break;
    default: add_armor(s, kind == 4 ? ARMOR_BASIC : ARMOR_ADVANCED);
    }
    return 0;
}

int ship_repair(ShipStats *s, int hp, int *healed)
{
    if (s->hp >= SHIP_MAX_HP) return 7010;
    int heal = SHIP_MAX_HP - s->hp < hp ? SHIP_MAX_HP - s->hp : hp;
    if (heal > s->coin) return 7004;
    s->coin -= heal;
    s->hp += heal;
    *healed = heal;
    return 0;
}

int ship_reload(ShipStats *s, int index)
{
    if (index < 0 || index >= SHIP_GUNS || !s->gun[index]) return 2000;
    if (index == 0) {
        if (!s->ammo_boxes) return 7009;
        s->ammo_boxes--;
        s->mag[0] = MAG_AUTO;
    } else {
        if (!s->power_packs) return 7009;
        s->power_packs--;
        s->mag[index] = MAG_LASER;
    }
    return 0;
}

int ship_fire(ShipStats *s, const int *idx, int n, int missiles, int *damage)
{
    if (n < 0 || n > SHIP_GUNS || missiles < 0 || missiles > s->missiles ||
        (n == 0 && missiles == 0)) return 7007;
    ShipStats t = *s;
    int used = 0, total = 0;
    for (int k = 0; k < n; k++) {
        int i = idx[k];
        if (i < 0 || i >= SHIP_GUNS || !t.gun[i] || (used & 1 << i) ||
            t.gun[i] != t.gun[idx[0]]) return 7007;
        used |= 1 << i;
    }
    for (int k = 0; k < n; k++) {
        int i = idx[k], need = t.gun[i] == GUN_AUTO ? SHOT_AUTO : 1;
        if (t.mag[i] < need && ship_reload(&t, i)) return 7007;
        t.mag[i] -= need;
        total += t.gun[i] == GUN_AUTO ? SHOT_AUTO * DMG_AUTO : DMG_LASER;
    }
    for (int k = 0; k < n; k++)
        if (!t.mag[idx[k]]) ship_reload(&t, idx[k]);    /* kho hết thì để băng rỗng */
    t.missiles -= missiles;
    total += missiles * DMG_MISSILE;
    *s = t;
    *damage = total;
    return 0;
}

void ship_hit(ShipStats *s, int damage, int *armor_lost, int *hp_lost)
{
    int left = damage;
    *armor_lost = 0;
    for (int i = s->layers - 1; i >= 0 && left; i--) {
        int take = s->armor[i].amor < left ? s->armor[i].amor : left;
        s->armor[i].amor -= take;
        *armor_lost += take;
        left -= take;
    }
    int kept = 0;
    for (int i = 0; i < s->layers; i++)
        if (s->armor[i].amor) s->armor[kept++] = s->armor[i];
    for (int i = kept; i < s->layers; i++) s->armor[i] = (Armor){0, 0};
    s->layers = kept;
    *hp_lost = s->hp < left ? s->hp : left;
    s->hp -= *hp_lost;
}
