#ifndef SHIP_H
#define SHIP_H

/*
 * Luật trên một tàu: chỉ tính toán, không dùng socket hay cJSON.
 * Các hàm trả 0 khi thành công, hoặc mã lỗi của report (2000, 7004, 7005, 7007, 7009, 7010);
 * khi lỗi thì tàu không bị thay đổi.
 */

/* Số coin: chỉnh ở đây sau khi chơi thử. */
#define SHIP_START_COIN 1000    /* coin khi vào trận */
#define SHIP_TURN_COIN   300    /* cộng cho người nhận lượt, trước TURN_START */
#define SHIP_KILL_COIN  1000    /* cộng cho người hạ một tàu đối phương */

#define SHIP_MAX_HP     1000
#define SHIP_GUNS          4    /* chỗ 0 là pháo tự động, chỗ 1-3 là laze */

enum { GUN_NONE = 0, GUN_AUTO, GUN_LASER };
enum { ARMOR_NONE = 0, ARMOR_BASIC, ARMOR_ADVANCED };

typedef struct {
    int type, amor;
} Armor;

typedef struct {
    int hp, coin, missiles, ammo_boxes, power_packs;
    int gun[SHIP_GUNS], mag[SHIP_GUNS];
    Armor armor[2];                 /* armor[layers - 1] là lớp ngoài, bị trừ trước */
    int layers, damage_dealt;
} ShipStats;

void ship_init(ShipStats *s);

/* item: AMMO_BOX, LASER, POWER_PACK, MISSILE, ARMOR_BASIC, ARMOR_ADVANCED. */
int ship_buy(ShipStats *s, const char *item, int qty);

/* Hồi tối đa hp điểm, chỉ phần thiếu so với SHIP_MAX_HP; *healed là phần thực sự hồi. */
int ship_repair(ShipStats *s, int hp, int *healed);

int ship_reload(ShipStats *s, int index);

/*
 * Bắn bằng các khẩu idx[0..n-1] và `missiles` tên lửa; *damage là tổng sát thương.
 * Trừ đạn, tự nạp khi băng cạn mà kho còn.
 */
int ship_fire(ShipStats *s, const int *idx, int n, int missiles, int *damage);

/* Trừ sát thương: giáp ngoài trước, lớp về 0 thì gỡ, phần dư trừ HP. */
void ship_hit(ShipStats *s, int damage, int *armor_lost, int *hp_lost);

#endif
