# Phi đội không gian – các điểm cần làm rõ

Căn cứ vào mục cuối của `report/report.tex` và lựa chọn của người yêu cầu, bản mẫu thực hiện 13 chức năng (22 điểm). Báo cáo vẫn ghi đề xuất đang chờ giảng viên duyệt. Các tài liệu thiết kế cũ có thêm chức năng ngoài phạm vi này.

| Điểm chưa rõ hoặc mâu thuẫn | Quy ước cho bản mẫu |
| --- | --- |
| Bỏ cửa hàng và rương khiến 50 viên × 10 chỉ gây 500 sát thương, không đủ hạ một tàu 1000 HP. | Mỗi lượt bắn một viên gây 100 sát thương. Mỗi tàu có 50 viên, tối đa cần 30 viên để hạ cả ba tàu địch. Giữ dạng ATTACK với target là user_id, indexes là [0], missiles bằng 0. |
| Bỏ kiểm soát quyền như một đầu điểm riêng. | Vẫn kiểm tra phiên, đội trưởng, đội rảnh, lượt, mục tiêu và trạng thái sống trên server. |
| Bỏ lệnh liệt kê thành viên, rời, xóa và đuổi. | TEAM_UPDATE vẫn báo đội hình cho chính đội đó. Đăng xuất ngoài trận để rời đội. Đăng nhập thay phiên giữ nguyên đội. |
| Không quy định vòng đời yêu cầu khi đủ người hoặc bắt đầu trận. | Hủy các yêu cầu và lời mời của người đã vào đội, của đội đầy hoặc vào trận. Khi đổi đội trưởng, người mới xem danh sách còn chờ. Tên đội phân biệt hoa thường, dài 1–30 ký tự Unicode. |
| Không nêu cách tính bỏ cuộc nếu chỉ tàu đã chết còn online. | Tính 120 giây từ khi hết tàu sống online của đội. Đội hết hạn trước thua, nếu trùng mốc thì đội gửi thua. Tàu offline vẫn là mục tiêu. Khi không ai có thể bắn, chờ kết nối lại hoặc bỏ cuộc. |
| Ví dụ state không đầy đủ. | turn.player là người đang bắn, deadline_ms là thời điểm Unix theo mili giây. turn bằng null khi chưa có lượt. chest luôn null. Chỉ đồng đội thấy mag. turns đếm các lượt đã bắt đầu, kể cả lượt bị bỏ qua. |
| Danh sách không có phân trang dù giới hạn 8192 byte. | Giữ giới hạn và trả 9001 nếu toàn bộ phản hồi quá lớn. Bản mẫu dành cho nhóm nhỏ. |

## Phạm vi hàm

Dùng cấu trúc, mảng, danh sách liên kết của bài 1, TCP và luồng của bài 4–5, poll với timeout và I/O không chặn của bài 6–7. Không thêm thư viện hay cơ chế mạng mới. Dùng đồng hồ hệ thống để tính hạn vì poll chỉ trả số mô tả sẵn sàng. Giữ cJSON cho giao thức, Qt Quick cho giao diện và hàm băm hiện có cho mật khẩu. Đây là các phần báo cáo yêu cầu mà ví dụ socket trong bài giảng không cung cấp. Các hàm chuỗi chuẩn C phục vụ so sánh và sao chép trường dữ liệu. Python chỉ dùng cho kiểm thử như bộ test có sẵn.
