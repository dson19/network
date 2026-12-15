# Phi đội không gian – các điểm cần làm rõ

Bản mẫu thực hiện 17 chức năng (29 điểm) của `report/report.tex`. Luật chơi và giao thức lấy theo report. Bảng dưới ghi các chỗ report chưa nói rõ và quy ước đã chọn khi cài đặt. Các hằng số coin nằm trong `src/TCP_Server/ship.h`.

| Điểm chưa rõ hoặc mâu thuẫn | Quy ước cho bản mẫu |
| --- | --- |
| Kiểm soát quyền không phải một đầu điểm riêng. | Server vẫn kiểm tra phiên, đội trưởng, đội rảnh, lượt, mục tiêu và trạng thái sống ở từng lệnh. |
| Không có lệnh rời đội. | Đăng xuất hoặc mất kết nối ngoài trận để rời đội. Đăng nhập thay phiên giữ nguyên đội. Mất kết nối trong trận thì vẫn ở trong đội tới hết trận. |
| Thứ tự kiểm tra của `TEAM_KICK`. | `2000`, `4002`, `5006`, rồi `5008`. Xóa chính mình hoặc người ngoài đội là `5008`. Người bị xóa nhận `KICKED`, đội nhận `TEAM_UPDATE`, các thách đấu của đội bị hủy. Slot của người còn lại giữ nguyên. |
| Ai nhận `TEAM_DELETED`. | Các thành viên trừ đội trưởng, vì đội trưởng đã có response. Thách đấu và đơn xin vào đội bị hủy. |
| Vòng đời đơn xin vào. | Hủy đơn của người đã vào đội, của đội đầy hoặc vào trận, của người đăng xuất và của đội bị xóa. Khi đổi đội trưởng, người mới xem danh sách còn chờ. Tên đội phân biệt hoa thường, dài 1–30 ký tự Unicode. |
| `qty` của `BUY` không hợp lệ. | `qty` nhỏ hơn 1 hoặc không phải số nguyên là `2000`. Giáp với `qty` khác 1 cũng là `2000`. Tổng tiền tính bằng 64 bit nên `qty` rất lớn chỉ cho `7004`. |
| Thứ tự `7005` và `7004`. | Kiểm tra giới hạn (`7005`) trước, rồi mới kiểm tra coin (`7004`). Mua theo kiểu tất cả hoặc không. |
| Giáp "đầy" và thay giáp. | Lớp đầy khi `amor` bằng mức tối đa của loại đó (500 hoặc 1500). Khi đã có 2 lớp mà một lớp bị hư, bỏ lớp còn ít Amor hơn (bằng nhau thì bỏ lớp trong), lớp mới nằm ngoài cùng. `armor` trong `state` liệt kê lớp ngoài trước, mỗi lớp là `{"type":"BASIC"\|"ADVANCED","amor":n}`. |
| `REPAIR` xin nhiều hơn phần thiếu. | Chỉ hồi tới 1000 HP và trừ coin cho phần thực sự hồi. Không đủ coin cho phần đó thì `7004`, không sửa một phần. `hp` nhỏ hơn 1 là `2000`. Trường `hp` của event là số HP đã hồi. |
| `RELOAD`. | Chỗ chưa lắp pháo hoặc ngoài 0–3 là `2000`. Mỗi lần nạp lấy 1 thùng (50 viên) hoặc 1 bộ nguồn (10 phát), băng cũ bị bỏ dù chưa hết. |
| `ATTACK` thiếu `indexes` hoặc `missiles`. | Cả hai không bắt buộc (mặc định `[]` và `0`) nhưng phải chọn ít nhất một phần, nếu không là `7007`. Sai kiểu là `2000`. Thứ tự: `2000`, `7002`, `7007`. |
| Khẩu được chọn hết đạn. | Nếu kho còn thì tự nạp rồi bắn. Kho cũng hết là `7007`. Sau khi bắn mà băng về 0 thì tự nạp nếu kho còn. |
| Thứ tự trừ sát thương và `damage_dealt`. | Gộp tổng sát thương một lần bắn, trừ lớp giáp ngoài trước, lớp về 0 thì gỡ, phần dư trừ HP. `damage_dealt` trong `MATCH_END` là phần sát thương thực sự gây ra (`armor_lost` cộng `hp_lost`). Trường `damage` của event là sát thương danh nghĩa của lần bắn. |
| Tàu sống mất kết nối. | Tính 120 giây riêng cho từng tàu; hết hạn thì tàu bị loại (`SHIP_DESTROYED`, reason `DISCONNECTED`), không ai được coin. Tàu cuối cùng của đội bị loại như vậy thì `MATCH_END FORFEIT`. Trước đó tàu offline vẫn là mục tiêu. |
| Ví dụ `state` không đầy đủ. | `turn.player` là người đang bắn, `deadline_ms` là thời điểm Unix theo mili giây. `turn` bằng `null` khi chưa có lượt. `guns` có 4 phần tử: `{"type":"AUTO"\|"LASER"}` hoặc `null`. Chỉ đồng đội thấy `coin`, `mag`, `ammo_boxes`, `power_packs`. `turns` đếm các lượt đã bắt đầu, kể cả lượt bị bỏ qua. |
| Danh sách không có phân trang dù giới hạn 8192 byte. | Giữ giới hạn và trả `9001` nếu toàn bộ phản hồi quá lớn. Bản mẫu dành cho nhóm nhỏ. |

## Phạm vi hàm

Dùng cấu trúc, mảng, danh sách liên kết của bài 1, TCP và luồng của bài 4–5, poll với timeout và I/O không chặn của bài 6–7. Không thêm thư viện hay cơ chế mạng mới. Dùng đồng hồ hệ thống để tính hạn vì poll chỉ trả số mô tả sẵn sàng. Giữ cJSON cho giao thức, Qt Quick cho giao diện và hàm băm hiện có cho mật khẩu. Đây là các phần báo cáo yêu cầu mà ví dụ socket trong bài giảng không cung cấp. Các hàm chuỗi chuẩn C phục vụ so sánh và sao chép trường dữ liệu. Python chỉ dùng cho kiểm thử như bộ test có sẵn.
