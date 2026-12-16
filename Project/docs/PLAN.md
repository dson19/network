# Kế hoạch triển khai: 17 chức năng (29 điểm)

Tài liệu này là kế hoạch chuyển bản mẫu 13 chức năng (commit `aa83f8a`) sang phạm vi mới trong `report/report.tex`. Luật chơi và giao thức lấy theo report. Mục 2 ghi các quyết định report chưa nói rõ.

Trạng thái: **chờ duyệt**. Chưa sửa code.

## 1. Phạm vi

| Nhóm | Chức năng | Điểm | So với bản mẫu |
|---|---|---:|---|
| Nền tảng | Xử lý truyền dòng | 1 | giữ |
| | Cơ chế vào/ra socket trên server | 2 | giữ |
| | Ghi log hoạt động | 1 | giữ |
| Tài khoản | Đăng ký và quản lý tài khoản | 2 | giữ |
| | Đăng nhập và quản lý phiên | 2 | giữ |
| Đội | Tạo đội chơi | 1 | giữ |
| | Xóa đội chơi | 1 | **thêm** |
| | Liệt kê danh sách đội chơi | 1 | giữ |
| | Yêu cầu tham gia một đội và phê duyệt | 2 | giữ |
| | Xóa thành viên khỏi đội | 1 | **thêm** |
| Trận | Gửi/chấp nhận lời thách đấu | 2 | giữ |
| | Bắt đầu cuộc chơi | 1 | giữ |
| | Mua giáp trang bị | 2 | **thêm** |
| | Mua vũ khí trang bị | 4 | **thêm** |
| | Sửa chữa tàu | 1 | **thêm** |
| | Tấn công | 4 | **viết lại** |
| | Xác định kết quả cuộc chơi | 1 | giữ |
| | **Tổng** | **29** | |

Bỏ: mời vào đội, rương kho báu, liệt kê thành viên, rời đội, kiểm soát quyền như chức năng riêng. Server vẫn kiểm tra quyền ở từng lệnh.

## 2. Quyết định luật chơi

### 2.1. Đã chốt trong report
- Tàu khởi đầu: 1000 HP, không giáp, pháo tự động ở chỗ 0 với băng 50 viên, kho trống, 0 tên lửa, **1000 coin**.
- Đầu mỗi lượt: người nhận lượt **+300 coin**. Hạ một tàu đối phương: người bắn **+1000 coin**.
- Pháo tự động bắn **5 viên/lần**, 10 damage/viên (50). Laze 100/phát, mỗi khẩu 1 phát/lần. Tên lửa 800/quả.
- Bảng giá như report: `AMMO_BOX` 100 (50 viên), `LASER` 1000 (tối đa 3, băng rỗng), `POWER_PACK` 100 (10 phát), `MISSILE` 2000 (tối đa 4), `ARMOR_BASIC` 1000 (500 Amor), `ARMOR_ADVANCED` 2000 (1500 Amor), sửa tàu 1 coin/HP.
- Mua theo kiểu tất cả hoặc không. Mua, sửa, tấn công chỉ trong lượt mình. Nạp đạn dùng được bất kỳ lúc nào khi tàu còn sống.

### 2.2. Report chưa nói rõ, đề xuất chốt như sau
| Tình huống | Quyết định |
|---|---|
| `qty` < 1, không phải số nguyên | `2000` |
| Giáp với `qty` ≠ 1 | `2000` |
| Tổng tiền `price × qty` | Tính bằng `int64_t` hoặc so `qty > coin / price` trước, tránh tràn số |
| Giáp: lớp thế nào là "đầy" | `amor` bằng mức tối đa của loại đó (500 hoặc 1500) |
| Mua giáp khi đã có 2 lớp, có lớp hư | Bỏ lớp còn ít Amor hơn (bằng nhau thì bỏ lớp trong), lớp mới nằm ngoài cùng |
| `REPAIR` với `hp` lớn hơn phần thiếu | Chỉ hồi tới 1000, trừ coin cho phần thực sự hồi. Không đủ coin cho phần đó: `7004`, không sửa một phần |
| `ATTACK`: `indexes`, `missiles` | Cả hai không bắt buộc (mặc định `[]` và `0`) nhưng phải có ít nhất một phần |
| Khẩu được chọn có băng rỗng | Nếu kho còn thì tự nạp rồi bắn. Kho cũng hết: `7007` |
| Sau khi bắn, băng về 0 | Tự nạp nếu kho còn |
| Thứ tự trừ sát thương | Gộp tổng damage một lần bắn, trừ lớp giáp ngoài trước, lớp về 0 thì gỡ, phần dư trừ HP |
| `damage_dealt` trong `MATCH_END` | Tổng damage gây ra, tính cả phần vào giáp |
| `TEAM_KICK` chính mình | `5008` |
| Ai nhận `TEAM_DELETED` | Các thành viên trừ đội trưởng (đội trưởng đã có response) |
| `RELOAD` chỗ chưa lắp pháo, ngoài 0–3 | `2000` (như report) |

Các số coin (300/lượt, 1000/lần hạ tàu, 1000 khởi đầu) đặt trong một chỗ trong `ship.h` để chỉnh sau khi chơi thử.

## 3. Cấu trúc file

| File | Trạng thái | Nội dung |
|---|---|---|
| `src/TCP_Server/team.c`, `team.h` | đổi tên từ `game.c`, `game.h` | Đội, xin vào và duyệt, xóa thành viên, xóa đội, thách đấu, `WHOAMI`, `TEAM_LIST` |
| `src/TCP_Server/match.c`, `match.h` | sửa, thêm `match.h` | Vòng đời trận: bắt đầu, lượt, coin mỗi lượt, timer, bỏ cuộc, kết thúc, dựng `state`, gửi event |
| `src/TCP_Server/ship.c`, `ship.h` | **mới** | Luật trên một tàu, chỉ có tính toán, không dùng socket hay cJSON |
| `src/TCP_Server/cache.h` | sửa | Bỏ `online_next` |
| `src/TCP_Server/dispatch.c` | sửa | Bảng lệnh mới |
| `src/common/protocol.c` | sửa | Câu thông báo cho mã mới |
| `Makefile` | sửa | Thêm `team.c`, `ship.c` |
| `src/TCP_Client/Lobby.qml` | sửa | Bỏ mời, thêm xóa đội và xóa thành viên |
| `src/TCP_Client/Battle.qml` | sửa | Bố cục trận, chọn vũ khí |
| `src/TCP_Client/ShipCard.qml` | **mới** | Thẻ một tàu, tách từ `Battle.qml` |
| `src/TCP_Client/Shop.qml` | **mới** | Cửa hàng, sửa tàu, nạp đạn |
| `src/TCP_Client/Main.qml` | sửa | Thông báo cho event mới, xử lý bị xóa khỏi đội |
| `src/TCP_Client/client.qrc` | sửa | Thêm 2 file QML mới |
| `docs/PROTOTYPE.md`, `docs/prototype/README.md` | sửa | Cập nhật quy ước và bảng chức năng |

## 4. Phần 1 – Đội (`team.c`)

### 4.1. Việc cần làm
1. Đổi tên `game.c` → `team.c`, `game.h` → `team.h`. Chuyển khai báo trận sang `match.h`.
2. Bỏ mời: `TEAM_INVITE`, `TEAM_INVITE_LIST`, `TEAM_INVITE_REPLY`, `PLAYER_LIST`, cờ `invite` trong `Pending`, event `INVITE`, `INVITE_RESULT`.
3. Bỏ danh sách `online` và `User.online_next`. `TEAM_JOIN_REPLY` tìm người trong danh sách đơn xin của đội.
4. Thêm `TEAM_KICK {user_id}`:
   - Kiểm tra theo thứ tự: `2000` (sai kiểu) → `4002` (không phải đội trưởng) → `5006` (đội trong trận) → `5008` (không thuộc đội hoặc là chính mình).
   - Thành công: response `1000`, `KICKED {team_id, by}` cho người bị xóa (nếu online), `TEAM_UPDATE` cho đội, hủy mọi thách đấu của đội.
   - Người bị xóa giữ slot trống; thứ tự slot của người còn lại không đổi.
5. Thêm `TEAM_DELETE`:
   - `4002` → `5006`.
   - Thành công: response `1000`, `TEAM_DELETED {team_id, by}` cho các thành viên khác, hủy thách đấu và đơn xin vào đội, gỡ `team` của mọi thành viên, giải phóng đội.
6. Gom phần gỡ thành viên (đăng xuất, bị xóa, xóa đội) vào một hàm để mọi đường đều hủy thách đấu, chọn đội trưởng mới và xóa đội rỗng giống nhau.

## 5. Phần 2 – Tàu (`ship.c`)

### 5.1. Giao diện dự kiến
```c
#define SHIP_START_COIN 1000
#define SHIP_TURN_COIN   300
#define SHIP_KILL_COIN  1000

typedef struct { int type, amor; } Armor;          /* type: 0 trống, 1 cơ bản, 2 tăng cường */
typedef struct {
    int hp, coin, missiles, ammo_boxes, power_packs;
    int gun[4], mag[4];                             /* gun[0] luôn là pháo tự động */
    Armor armor[2];                                 /* armor[layers-1] là lớp ngoài */
    int layers, damage_dealt;
} ShipStats;

void ship_init(ShipStats *s);
int  ship_buy(ShipStats *s, const char *item, int qty);            /* trả mã kết quả */
int  ship_repair(ShipStats *s, int hp, int *healed);
int  ship_reload(ShipStats *s, int index);
int  ship_fire(ShipStats *s, const int *idx, int n, int missiles, int *damage);
void ship_hit(ShipStats *s, int damage, int *armor_lost, int *hp_lost);
```
`ship_fire` kiểm tra hợp lệ, trừ đạn và tự nạp. `ship_hit` trừ giáp rồi HP. Lỗi trả về chưa thay đổi gì trên tàu.

## 6. Phần 3 – Trận (`match.c`)

### 6.1. Việc cần làm
1. `Match` giữ `ShipStats` cho từng chỗ. Bỏ `rounds`, `damage` cũ.
2. `next_turn()`: cộng `SHIP_TURN_COIN` cho người nhận lượt trước khi gửi `TURN_START`.
3. `match_command()` chia theo tên lệnh: `GAME_STATE`, `BUY`, `REPAIR`, `RELOAD`, `ATTACK`. Phần đọc và kiểm tra JSON ở `match.c`, phần luật gọi `ship.c`.
4. `snapshot()` theo report: `armor` (mảng `{type, amor}`), `missiles`, `guns` (`{"type":"AUTO"|"LASER"}` hoặc `null`). Đồng đội thấy thêm `coin`, `mag`, `ammo_boxes`, `power_packs`.
5. Event `MATCH_UPDATE`: `PURCHASE {player, item, qty}`, `REPAIR {player, hp}`, `RELOAD {player, index}`, `ATTACK {attacker, target, indexes, missiles, damage, armor_lost, hp_lost, destroyed}`.
6. Ghi log mua đồ, hạ tàu và kết quả trận.

## 7. Phần 4 – Giao thức (`dispatch.c`, `protocol.c`)
- Bảng lệnh: thêm `TEAM_KICK`, `TEAM_DELETE`, `BUY`, `REPAIR`, `RELOAD`; bỏ 4 lệnh mời và `PLAYER_LIST`.
- Câu thông báo: thêm `5008`, `7004`, `7005`, `7009`, `7010`; bỏ `5007`.

## 8. Phần 5 – Client (QML)

### 8.1. Việc cần làm
| File | Nội dung |
|---|---|
| `Lobby.qml` | Bỏ tab "Lời mời", "Mời bạn". Đội trưởng có tab Các đội, Đơn xin, Thách đấu. Nút **Xóa đội** và nút **Xóa** cạnh từng thành viên (hỏi lại trước khi xóa) |
| `Main.qml` | Nhận `KICKED`, `TEAM_DELETED` → `team = null`, quay về danh sách đội, báo lý do. Thông báo cho `PURCHASE`, `REPAIR`, `RELOAD`, damage có giáp |
| `ShipCard.qml` | HP, thanh giáp, số tên lửa, các khẩu đang lắp; tàu mình có thêm coin và đạn từng khẩu; nút **Tấn công** trên tàu đối thủ |
| `Battle.qml` | Hai đội và khung chọn vũ khí: pháo tự động hoặc tick laze, ô số tên lửa |
| `Shop.qml` | Nút mua từng món (qty 1, hiện giá, tắt khi thiếu coin hoặc đủ giới hạn); ô nhập HP và nút **Sửa**; nút **Nạp** cho từng khẩu |

### 8.2. Kiểm thử thủ công (1 server, 2–4 client)
- [ ] Lập đội chỉ bằng xin vào và duyệt; không còn giao diện mời.
- [ ] Đội trưởng xóa thành viên; người bị xóa thấy thông báo và quay về sảnh.
- [ ] Đội trưởng xóa đội; các thành viên quay về sảnh.
- [ ] Vào trận: coin 1300 ở lượt đầu, đối thủ không thấy coin.
- [ ] Mua laze, bộ nguồn, bắn laze; mua giáp, thanh giáp hiện đúng.
- [ ] Sửa tàu sau khi bị bắn; nút tắt khi HP đầy.
- [ ] Nạp đạn ngoài lượt.
- [ ] Bắn laze kèm tên lửa; thông báo damage, giáp mất, HP mất.
- [ ] Hạ tàu được +1000 coin; trận kết thúc, về sảnh và đánh lại.
- [ ] Tắt một client giữa trận rồi mở lại, trận tiếp tục đúng.

## 9. Phần 6 – Tài liệu
- `PROTOTYPE.md`: bỏ quy ước "100 damage mỗi lượt" và "chest luôn null"; ghi các quyết định ở mục 2.2.
- `prototype/README.md`: bảng 17 chức năng và cách kiểm tra; chụp lại ảnh sảnh, trận, kết quả (thử bằng Xvfb, không được thì chụp tay).
- `report.tex`: chỉ sửa nếu khi cài đặt phát hiện chỗ report sai.

## 10. Thứ tự làm và điều kiện qua mỗi bước
| Bước | Việc | Qua khi |
|---|---|---|
| 1 | Đổi tên file, cập nhật `Makefile` | Build server thành công |
| 2 | Phần 1 – Đội | Tạo đội và duyệt thành viên được |
| 3 | Phần 2 – Tàu | Mua trang bị và sửa tàu được |
| 4 | Phần 3 – Trận | Chơi được từ đầu đến hết trận |
| 5 | Phần 4 – Giao thức | Lệnh và mã trả về khớp report |
| 6 | Phần 5 – Client | `make client` không lỗi, checklist 8.2 đạt |
| 7 | Phần 6 – Tài liệu | README khớp hành vi thật |
| 8 | Kiểm tra cuối | build trên Ubuntu 20.04, GCC 9.4, `-std=c11` (Docker `hw-ubuntu20`) không warning |

Mỗi bước là một commit riêng trên nhánh `feat/report-prototype`.
