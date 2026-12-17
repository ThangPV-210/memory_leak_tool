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
Tóm lại: hai cách có hành vi giống hệt nhau, chỉ khác cách viết. Câu này thuần là chuyện khớp tên với plan tổng hay theo thói quen C++.

Phân tích thêm: Formatter nên là class có trạng thái
Khi xét tới Sprint 3, Formatter không còn "không trạng thái" nữa. Một dòng báo cáo được ghép từ nhiều mảnh:


D:\Prj\demo\parser.cpp(42): warning MLT001: 32,000 bytes in 1,000 blocks (32 B each)
Với hàm tự do, mỗi mảnh cần một buffer tạm rồi lại phải snprintf để nối (snprintf có %f phụ thuộc locale, đúng thứ đang muốn tránh). Bản nháp đã có sẵn lớp nội bộ BufferWriter giữ (out, capacity, length). Nâng nó thành class Formatter có trạng thái thì thành bộ ghép dòng không cấp phát:


char line[512];
Formatter out(line, sizeof(line));
out.put(file); out.put('('); out.put_decimal(line_no); out.put("): warning MLT001: ");
out.put_thousands(group.bytes); out.put(" bytes in "); out.put_thousands(group.blocks); out.put(" blocks");
Ưu: khớp tên Formatter trong plan tổng, và class có lý do tồn tại thật (giữ trạng thái buffer). Sprint 3 không cần snprintf. Chỉ có một chỗ ghi buffer (DRY).
Nhược: phải viết lại test formatter. Muốn lấy kết quả của một lệnh đơn lẻ (ví dụ chỉ "1.5 KB") thì phải tạo Formatter trước.

Phân tích thêm: có nên gộp vào một class chung?
Cách hiểu A: một class chứa cả parse option lẫn format (kiểu CoreUtils).
Ưu: ít file, mọi tiện ích nằm một chỗ.
Nhược: hai việc không liên quan. Parse option là đầu vào cấu hình, chạy lúc init; format là đầu ra báo cáo, chạy lúc thoát. Gộp lại thành "túi tiện ích", trái nguyên tắc mỗi lớp một trách nhiệm. Formatter cần trạng thái buffer còn parser thì không, nên class chung hoặc phải nhận buffer cả khi chỉ parse, hoặc toàn hàm static (và mất lợi ích ghép dòng). Lệch cấu trúc file option_parser.* / formatter.* của plan tổng. Kết luận: không nên.
Cách hiểu B: set_option và parse_options vào chung class OptionParser (toàn static).
Ưu: khớp đúng tên plan tổng.
Nhược: class toàn static thì tương đương namespace. Thiệt hại nhỏ, chủ yếu là chuyện phong cách. Kết luận: chấp nhận được.

Bạn đã chọn: parser là hàm tự do (set_option, parse_options), Formatter là class có trạng thái (put, put_decimal, put_thousands, put_bytes, put_hex_dump, length).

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

Câu 5: Allocator callback viết dạng nào?
Bối cảnh: plan tổng yêu cầu PtrTable "nhận allocator callback để sau này nối với heap riêng". Ở Sprint 2, code chạy bên trong hook malloc nên không được gọi malloc/new (sẽ đệ quy). PtrTable, StackDepot, Aggregator phải lấy bộ nhớ từ heap riêng của mlt (HeapCreate). Sprint 1 cần chốt cách truyền nguồn cấp phát đó vào.

A. Struct con trỏ hàm (khuyến nghị):


struct RawAllocator {
    void* (*allocate)(std::size_t bytes, void* context);
    void (*deallocate)(void* ptr, void* context);
    void* context;
};
PtrTable table(malloc_allocator());   // mặc định
Ưu: không cần template, code nằm trong .cpp, ABI đơn giản. Test dễ giả lỗi cấp phát (allocator đếm block, trả nullptr theo yêu cầu).
Nhược: gọi gián tiếp qua con trỏ hàm. Chỉ xảy ra lúc grow nên không đáng kể.
B. Template tham số Allocator: PtrTable<Allocator>.
Ưu: inline được, không gọi gián tiếp.
Nhược: toàn bộ code phải nằm trong header, mỗi allocator sinh thêm một bản code, test khó đổi allocator lúc chạy.
C. std::pmr::memory_resource (chuẩn C++17).
Ưu: chuẩn, ai cũng biết.
Nhược: virtual call, kéo theo <memory_resource>. Phải cẩn thận để default resource không gọi operator new bên trong hook.
Bạn đã chọn: Struct con trỏ hàm.

Câu 6: Khoảng giá trị của option
Bối cảnh: OptionParser đọc MLT_OPTIONS=k=v:k=v. Mỗi option cần quy định giá trị nào hợp lệ. Giá trị sai thì báo invalid_value và giữ nguyên giá trị cũ.

A. Giữ chặt (khuyến nghị):

Option	Giá trị hợp lệ
enabled, debugger_output, hook_system_modules, quiet	0 hoặc 1
color	auto, 0, 1
report	text, msbuild
stack_depth	0..64 (64 là max_stack_depth, dùng chung với StackDepot)
exitcode	0..255
max_groups, min_bytes, break_on_alloc	số nguyên không âm
Ưu: chặt, dễ đoán, giống kiểu ASAN_OPTIONS. Ít nhánh parse, ít test.
Nhược: Windows cho phép exit code lớn hơn 255. Người dùng quen gõ true/false sẽ bị báo lỗi.
B. Nới lỏng: bool nhận thêm true/false/yes/no, exitcode nhận đủ dải int.
Ưu: thân thiện hơn khi gõ tay.
Nhược: thêm nhánh parse và test. Nhiều cách viết cho cùng một giá trị thì khó đoán hơn.
Bạn đã chọn: Nới lỏng. Bool nhận 0/1/true/false/yes/no (chữ thường), color nhận auto hoặc giá trị bool, exitcode đủ dải int. stack_depth vẫn 0..64.

Câu 7: Lỗi option được báo ra thế nào?
Bối cảnh: J.4 yêu cầu "gõ sai tên tùy chọn thì phải nói ra, không âm thầm bỏ qua". Câu hỏi là ai in thông báo lỗi.

A. Callback, core không in (khuyến nghị):


std::size_t parse_options(std::string_view text, Options& options,
                          OptionErrorFn on_error = nullptr, void* context = nullptr);
parse_options gọi on_error cho từng mục lỗi (key lạ, giá trị sai, thiếu dấu =) và trả về số mục lỗi. Ở Sprint 2, runtime tự in "[mlt] unknown option 'colour'" ra stderr và OutputDebugString.
Ưu: mlt_core thuần, không phụ thuộc stdio; unit test kiểm tra được từng lỗi.
Nhược: người gọi phải viết callback nếu muốn in.
B. Core in thẳng ra stderr, giống ví dụ J.4.3.
Ưu: gọn hơn.
Nhược: core phụ thuộc stdio, unit test khó kiểm tra lỗi, không đi qua OutputDebugString (chương trình GUI không thấy).
Bạn đã chọn: Callback, core không in.

Tổng kết

Câu	Nội dung	Trạng thái	Lựa chọn
1	OptionParser / Formatter	Đã chốt	Parser hàm tự do, Formatter class có trạng thái
2	Trường dữ liệu thêm sớm	Đã chốt	Thêm ngay
3	Test stack trùng hash	Đã chốt	Bỏ test
4	Aggregator tra nhóm	Đã chốt	Mảng theo stack id
5	Dạng allocator callback	Đã chốt	Struct con trỏ hàm
6	Khoảng giá trị option	Đã chốt	Nới lỏng
7	Báo lỗi option	Đã chốt	Callback
Việc cần sửa trong plans/sprint_1_core_data_structures.md sau khi chốt hết (đã làm 2026-11-28):

Bỏ tham số StackHashFn khỏi constructor StackDepot, hash_frames chuyển vào .cpp.
Bỏ test HashCollisionKeepsStacksApart, tổng còn 48 test mới.
Ghi rõ là đã chủ động bỏ biên "stack trùng hash" của plan tổng.
Đổi formatter.* từ hàm tự do sang class Formatter, viết lại test formatter.
Cập nhật bảng "Đề xuất thêm" theo lựa chọn của câu 5–7.