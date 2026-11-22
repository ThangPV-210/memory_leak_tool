Câu 1: OptionParser và Formatter viết dạng hàm tự do hay dạng class?
Bối cảnh: plan tổng ghi tên OptionParser và Formatter theo kiểu tên class (PascalCase). Nhưng hai phần này không có trạng thái. Chúng không cần nhớ gì giữa các lần gọi: nhận đầu vào thì trả đầu ra luôn.

OptionParser nhận chuỗi "stack_depth=32:quiet=1" và điền vào struct Options.
Formatter nhận số 1234567 và ghi ra "1,234,567" vào buffer.
Lựa chọn A: hàm tự do (bản nháp đang làm theo cách này)


parse_options("stack_depth=32", options);
format_bytes(buf, sizeof(buf), 2516582);   // "2.4 MB"
Ưu: gọn. Sprint 7 cài API mlt_set_option(key, value) chỉ cần gọi thẳng set_option(...).
Nhược: lệch tên so với plan tổng.
Lựa chọn B: class chỉ chứa hàm static


OptionParser::parse("stack_depth=32", options);
Ưu: khớp đúng tên trong plan tổng và ví dụ trong CODING_RULES.md.
Nhược: class không có dữ liệu thì thực chất chỉ đóng vai một namespace. Trong C++ dùng namespace (mlt::core) cho việc này là cách thông dụng hơn.
Tóm lại: hai cách có hành vi giống hệt nhau, chỉ khác cách viết. Câu này thuần là chuyện khớp tên với plan tổng hay theo thói quen C++. Bạn đã chọn "phân tích cho tôi", nên câu này vẫn đang chờ bạn chốt.

Câu 2: Có thêm sẵn các trường dữ liệu mà sprint sau mới dùng không?
Bối cảnh:

AllocRecord là bản ghi của mỗi khối nhớ trong PtrTable.
LeakGroup là một nhóm leak có cùng call stack.
Những trường được đề xuất thêm ngay:

Trường	Dùng để làm gì	Sprint dùng tới
AllocRecord::seq	Số thứ tự cấp phát (lần thứ 1, 2, 3...)	3 (chọn mẫu hex dump), 7 (mlt_checkpoint, break_on_alloc)
LeakGroup::min_size, max_size	Nếu min bằng max thì in "(32 B each)"	3 (báo cáo)
LeakGroup::sample, sample_seq	Địa chỉ khối cũ nhất trong nhóm, dùng cho dòng data: 70 61 72...	3 (báo cáo)
Thêm ngay: sau này không phải sửa lại struct và test. Thêm seq cũng không làm slot to ra (vẫn 32 byte nhờ padding).
Hoãn lại: đúng tinh thần "chỉ làm việc của sprint này", nhưng Sprint 3 và 7 sẽ phải quay lại sửa.
Bạn đã chọn: Thêm ngay.

Câu 3: Test "stack trùng hash" làm thế nào?
Bối cảnh: StackDepot lưu mỗi call stack đúng một lần. Nó tìm stack bằng hash 64-bit, sau đó so sánh từng frame (memcmp) để chắc chắn. Plan tổng yêu cầu test trường hợp hai stack khác nhau nhưng cùng hash: depot vẫn phải cấp hai id khác nhau, không được nhập chúng làm một.

Khó khăn ở đây là hash 64-bit gần như không bao giờ trùng một cách tự nhiên. Muốn test thì phải ép cho trùng.

A. Inject hàm hash: StackDepot nhận hàm hash qua constructor. Test truyền vào một hàm luôn trả 7, nên mọi stack đều trùng hash.
Ưu: test đơn giản, rõ ràng.
Nhược: API có thêm một tham số chỉ để phục vụ test.
B. Tự dựng cặp va chạm: dựa vào công thức mix64, tính ngược ra hai stack có cùng hash.
Ưu: API giữ gọn.
Nhược: test phụ thuộc chi tiết của hàm hash, đổi hàm hash là test hỏng.
C. Bỏ test này: chỉ còn test 5.000 stack, trong đó va chạm bucket (cùng ô trong bảng) tự xảy ra.
Nhược: va chạm bucket khác với va chạm hash 64-bit. Nhánh memcmp khi hash trùng hẳn sẽ không được kiểm chứng.
Bạn đã chọn: Bỏ test này. Hệ quả là:

Tham số StackHashFn trong constructor có thể bỏ khỏi API cho gọn.
Test HashCollisionKeepsStacksApart bị loại, tổng còn 48 test mới.
Plan tổng có ghi biên "stack trùng hash", nên plan Sprint 1 cần ghi rõ là đã chủ động bỏ mục này.
Câu 4: Aggregator tra nhóm theo stack id bằng gì?
Bối cảnh: lúc báo cáo, Aggregator duyệt mọi khối còn sống và gom chúng theo stack id. Với mỗi khối, nó phải trả lời câu hỏi "stack id này đã có nhóm chưa, nếu có thì là nhóm nào?".

A. Mảng đánh chỉ số theo stack id: stack id do depot cấp liên tục 1, 2, 3, ..., N. Vì vậy chỉ cần một mảng N+1 ô, group_of_stack[id] cho ra ngay vị trí nhóm.
Ưu: tra O(1), không cần băm, cấp phát một lần duy nhất, code ngắn.
Nhược: tốn bộ nhớ theo tổng số stack, không theo số nhóm leak thật. 100.000 stack thì tốn khoảng 6 MB lúc báo cáo, kể cả khi chỉ có 3 nhóm leak.
B. Hash map: chỉ tốn bộ nhớ theo số nhóm leak thật.
Nhược: thêm khoảng 40 dòng code probe/grow, gần như viết lại một PtrTable thu nhỏ.
Bạn đã chọn: Mảng theo stack id.

Còn lại: câu 1 vẫn cần bạn chọn giữa hàm tự do và class static. Ba câu kia đã chốt, và câu 3 kéo theo việc bỏ StackHashFn khỏi API.