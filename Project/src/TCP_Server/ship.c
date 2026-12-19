#include "ship.h"
#include "protocol.h"

#include <stdint.h>
#include <string.h>

#define MAG_AUTO        50
#define MAG_LASER       10
#define SHOT_AUTO        5
#define DMG_AUTO        10      /* mỗi viên */
#define DMG_LASER      100
#define DMG_MISSILE    800
#define MAX_LASERS (SHIP_GUNS - 1)
#define MAX_MISSILES     4

static int armor_max(int type)
{
    return type == ARMOR_ADVANCED ? 1500 : 500;
}

void ship_init(ShipStats *ship)
{
    memset(ship, 0, sizeof *ship);
    ship->hp = SHIP_MAX_HP;
    ship->coin = SHIP_START_COIN;
    ship->gun[0] = GUN_AUTO;
    ship->mag[0] = MAG_AUTO;
}

static int laser_count(const ShipStats *ship)
{
    int count = 0;
    for (int i = 1; i < SHIP_GUNS; i++)
        if (ship->gun[i] == GUN_LASER) count++;
    return count;
}

static void add_armor(ShipStats *ship, int type)
{
    if (ship->layers == MAX_LAYERS) {
        /* Bỏ lớp còn ít Amor hơn; bằng nhau thì bỏ lớp trong. */
        ship->armor[0] = ship->armor[0].amor > ship->armor[1].amor ? ship->armor[0] : ship->armor[1];
        ship->layers = 1;
    }
    ship->armor[ship->layers++] = (Armor){type, armor_max(type)};
}

int ship_buy(ShipStats *ship, const char *item, int qty)
{
    enum { ITEM_AMMO, ITEM_LASER, ITEM_POWER, ITEM_MISSILE, ITEM_BASIC, ITEM_ADVANCED };
    static const struct { const char *name; int price; } PRICES[] = {
        [ITEM_AMMO]     = {"AMMO_BOX", 100},
        [ITEM_LASER]    = {"LASER", 1000},
        [ITEM_POWER]    = {"POWER_PACK", 100},
        [ITEM_MISSILE]  = {"MISSILE", 2000},
        [ITEM_BASIC]    = {"ARMOR_BASIC", 1000},
        [ITEM_ADVANCED] = {"ARMOR_ADVANCED", 2000},
    };
    int64_t price = 0;
    size_t kind = 0;
    for (; kind < sizeof PRICES / sizeof *PRICES; kind++)
        if (!strcmp(PRICES[kind].name, item)) {
            price = PRICES[kind].price;
            break;
        }
    if (!price || qty < 1) return RC_SYNTAX_ERROR;
    int armor = kind == ITEM_BASIC || kind == ITEM_ADVANCED;
    if (armor && qty != 1) return RC_SYNTAX_ERROR;

    if (kind == ITEM_LASER && laser_count(ship) + (int64_t)qty > MAX_LASERS) return RC_CAPACITY_FULL;
    if (kind == ITEM_MISSILE && ship->missiles + (int64_t)qty > MAX_MISSILES) return RC_CAPACITY_FULL;
    if (armor && ship->layers == MAX_LAYERS &&
        ship->armor[0].amor == armor_max(ship->armor[0].type) &&
        ship->armor[1].amor == armor_max(ship->armor[1].type)) return RC_CAPACITY_FULL;
    if (price * qty > ship->coin) return RC_NOT_ENOUGH_COIN;

    ship->coin -= (int)(price * qty);
    switch (kind) {
    case ITEM_AMMO: ship->ammo_boxes += qty; break;
    case ITEM_LASER:
        for (int i = 1; i < SHIP_GUNS && qty; i++)
            if (!ship->gun[i]) {
                ship->gun[i] = GUN_LASER;
                ship->mag[i] = 0;
                qty--;
            }
        break;
    case ITEM_POWER: ship->power_packs += qty; break;
    case ITEM_MISSILE: ship->missiles += qty; break;
    case ITEM_BASIC: add_armor(ship, ARMOR_BASIC); break;
    case ITEM_ADVANCED: add_armor(ship, ARMOR_ADVANCED); break;
    }
    return 0;
}

int ship_repair(ShipStats *ship, int hp, int *healed)
{
    if (ship->hp >= SHIP_MAX_HP) return RC_HP_FULL;
    int heal = SHIP_MAX_HP - ship->hp < hp ? SHIP_MAX_HP - ship->hp : hp;
    if (heal > ship->coin) return RC_NOT_ENOUGH_COIN;
    ship->coin -= heal;
    ship->hp += heal;
    *healed = heal;
    return 0;
}

int ship_reload(ShipStats *ship, int index)
{
    if (index < 0 || index >= SHIP_GUNS || !ship->gun[index]) return RC_SYNTAX_ERROR;
    if (index == 0) {
        if (!ship->ammo_boxes) return RC_NO_RESERVE;
        ship->ammo_boxes--;
        ship->mag[0] = MAG_AUTO;
    } else {
        if (!ship->power_packs) return RC_NO_RESERVE;
        ship->power_packs--;
        ship->mag[index] = MAG_LASER;
    }
    return 0;
}

int ship_fire(ShipStats *ship, const int *indexes, int count, int missiles, int *damage)
{
    if (count < 0 || count > SHIP_GUNS || missiles < 0 || missiles > ship->missiles ||
        (count == 0 && missiles == 0)) return RC_INVALID_ATTACK;
    ShipStats updated = *ship;
    int used = 0, total = 0;
    for (int k = 0; k < count; k++) {
        int i = indexes[k];
        if (i < 0 || i >= SHIP_GUNS || !updated.gun[i] || (used & 1 << i) ||
            updated.gun[i] != updated.gun[indexes[0]]) return RC_INVALID_ATTACK;
        used |= 1 << i;
    }
    for (int k = 0; k < count; k++) {
        int i = indexes[k], need = updated.gun[i] == GUN_AUTO ? SHOT_AUTO : 1;
        if (updated.mag[i] < need && ship_reload(&updated, i)) return RC_INVALID_ATTACK;
        updated.mag[i] -= need;
        total += updated.gun[i] == GUN_AUTO ? SHOT_AUTO * DMG_AUTO : DMG_LASER;
    }
    for (int k = 0; k < count; k++)
        if (!updated.mag[indexes[k]]) ship_reload(&updated, indexes[k]);    /* kho hết thì để băng rỗng */
    updated.missiles -= missiles;
    total += missiles * DMG_MISSILE;
    *ship = updated;
    *damage = total;
    return 0;
}

void ship_hit(ShipStats *ship, int damage, int *armor_lost, int *hp_lost)
{
    int left = damage;
    *armor_lost = 0;
    for (int i = ship->layers - 1; i >= 0 && left; i--) {
        int take = ship->armor[i].amor < left ? ship->armor[i].amor : left;
        ship->armor[i].amor -= take;
        *armor_lost += take;
        left -= take;
    }
    int kept = 0;
    for (int i = 0; i < ship->layers; i++)
        if (ship->armor[i].amor) ship->armor[kept++] = ship->armor[i];
    for (int i = kept; i < ship->layers; i++) ship->armor[i] = (Armor){0, 0};
    ship->layers = kept;
    *hp_lost = ship->hp < left ? ship->hp : left;
    ship->hp -= *hp_lost;
}
