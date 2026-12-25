# Changelog

Mọi thay đổi đáng chú ý của VietFlow được ghi ở đây.
Định dạng dựa trên [Keep a Changelog](https://keepachangelog.com/vi/1.1.0/),
phiên bản theo [Semantic Versioning](https://semver.org/lang/vi/).

## [0.1.10] - 2026-12-25

### Fixed

- **Sửa lỗi viết hoa toàn bộ tiếng Việt bị tự chuyển sang tiếng Anh (`MÌNH` -> `MINHF`, `CHÀO` -> `CHAOF`, `CÓ` -> `COS`, `CẢM ƠN` -> `CẢM OWN`)**:
  - Hỗ trợ hạ chữ thường Unicode đầy đủ trong `to_telex_normalized_key_inline` thay vì chỉ hạ ASCII để nhận diện đúng các chữ tiếng Việt in hoa có dấu (`Ì`, `À`, `Á`, `Đ`, `Ơ`, `Ư`...).
  - Tinh chỉnh bộ lọc từ viết tắt (ALL-CAPS / camelCase): giữ nguyên từ tiếng Việt viết hoa hợp lệ có trong từ điển (và cho các từ trùng từ điển Anh như `COS`/`NOS`/`OWN`/`CAR` đi qua chấm điểm unigram + bigram chuẩn), đồng thời vẫn bảo vệ từ viết tắt thực thụ (`USA`, `EST`, `HTML`, `OS`, `getUserId`).
- **Sửa lỗi khôi phục thừa phím hủy dấu khi gõ mã/từ viết hoa (`ECSD` -> `ECSSD`, `HOST` -> `HOSST`, `TEST` -> `TESST`)**: Khi người dùng đã chủ động hủy dấu (`temp_disabled == true`), không ghi đè ngược chuỗi đã sạch bằng `raw_word` chứa phím lặp trừ khi `raw_word` là từ tiếng Anh hợp lệ có trong từ điển (như `passenger`).

## [0.1.9] - 2026-12-08

### Added

- **Tối ưu Fcitx5 addon & port giao diện cài đặt Dear ImGui sang Linux**: Hỗ trợ ứng dụng cài đặt VietFlow gốc trên Linux (`.desktop` entry, font nhúng qua CMake, đồng bộ cấu hình Fcitx5).

### Changed

- **Đồng bộ vị trí nút Mở rộng / Thu gọn ở góc phải**: Chuyển nút `<< Thu gọn` sang sát mép phải và neo mép phải cửa sổ khi chuyển chế độ để nút luôn nằm ngay dưới con trỏ chuột.
- **Ẩn thanh cuộn thừa ở các tab đã hiển thị đủ nội dung**: Chỉ hiện thanh cuộn dọc khi nội dung trang tràn rõ rệt (trên 48px theo DPI), vẫn giữ cuộn chuột cho phần tràn nhỏ.

### Fixed

- **Sửa lỗi gõ từ tiếng Anh có phím dấu lặp giữa từ (`passenger`, `passengers`...)**: Không kích hoạt chuyển ngôn ngữ giữa từ khi hoàn tác thanh bằng phím lặp trong chế độ Hook, giữ trọn bộ từ cho đến khi ngắt từ mới khôi phục đầy đủ.
- **Cải thiện AutoSwitch tiếng Anh cho câu dài & bigram (`did you remember that i told you yesterday`, `hello world`)**:
  - Tự chuyển sang English với 0 backspace khi gõ từ 2 từ tiếng Anh rõ ràng liên tiếp (kể cả khi không bị bỏ dấu nhầm hoặc ở chế độ VNI), vẫn giữ nguyên chế độ tiếng Việt cho 1 từ tiếng Anh lẻ trong câu tiếng Việt (`anh open cửa`).
  - Chặn lookback xóa ngược các từ trước đã ở dạng nguyên gốc và bổ sung nhận diện bigram tiếng Anh để `đi you ` tự khôi phục thành `did you `.
  - Xử lý chuyển ngôn ngữ AutoSwitch khi kết thúc từ bằng phím `Enter` hoặc `Tab` trong Windows Hook.
- **Sửa lỗi hoàn tác phím dấu giữa từ bị cắt mất chữ cuối (`hosst` -> `hoss`, `tesst` -> `tess`, `disst` -> `diss`)**: Xóa cờ `pending_doubled_fix` ngay khi gõ tiếp ký tự sau bước hoàn tác dấu (và chỉ cho phép cắt ký tự cuối khi hai ký tự cuối của `raw_chars` thực sự trùng nhau như `mixx` -> `mix`).
- **Tự động chuyển sang English khi chủ động hoàn tác dấu biến đổi ở cuối từ tiếng Anh (`raww`, `noww`, `howw`, `seee`, `tooo`)**: Bật `pending_doubled_fix` trong các nhánh hoàn tác dấu mũ/móc/trăng/đ (`try_apply_modify`, `apply_hook_all`) để khi nhấn Space nhận diện đúng từ tiếng Anh gốc (`raw`, `now`, `how`, `see`, `too`) và chuyển sang chế độ English với 0 backspace.
- **Sửa lỗi tự ý đổi từ tiếng Việt sang tiếng Anh trong danh sách mặc định (`ENGLISH_KEYWORDS`)**: Gỡ các từ trùng chuỗi Telex tiếng Việt thông dụng (`host` -> `hót`, `cast` -> `cát`, `last` -> `lát`, `mist` -> `mít`, `rust` -> `rút`, `mix` -> `mĩ`, `axis` -> `ái`) khỏi danh sách ép tiếng Anh mặc định.
- **Chuẩn hóa vần không tồn tại `ăi` / `âi` sang `ai`**: Khi gõ `i` sau `ă` hoặc `â` (Telex & VNI), tự đưa về `a` để gõ dấu thành `Đài`, `Lài` thay vì bị lệch dấu thành `Đăì`, `Lâì`.
- **Hỗ trợ kéo dài nguyên âm khi chat cảm xúc (`Hùuuuuuu`, `Chàoooooo`, `kìaaaaaa`)**: Giữ nguyên vị trí thanh điệu trên âm tiết gốc, không biến đổi nguyên âm lặp thành vần sai (`aô`, `iâ`) và không bị khôi phục về chuỗi thô khi nhấn Space.
- **Sửa lỗi lặp chữ (`dđơn`) trên thanh địa chỉ trình duyệt Comet**: Bổ sung `comet.exe` (cùng `coccoc.exe`, `dia.exe`, `helium.exe`, `librewolf.exe`, `yandex.exe`) vào bộ nhận diện Omnibox autocomplete trong [omnibox.rs](platforms/windows/src/omnibox.rs).

## [0.1.8] - 2026-12-04

### Added

- **Hỗ trợ song ngữ Tiếng Việt / Tiếng Anh cho giao diện & menu khay hệ thống**: Bổ sung dropdown chọn ngôn ngữ `Tiếng Việt` / `English` ngay ở chế độ Thu gọn, trong tab `Tổng quan` -> `Hệ thống`, và trong menu chuột phải ở khay hệ thống (`Ngôn ngữ / Language`).
- **Tự động tắt & cảnh báo cho kiểu gõ VNI**: Khi chuyển sang kiểu gõ VNI, tự động tắt `Tự chuyển E/V khi gõ` và `Tự chuyển E khi chơi game` (do VNI dùng phím số `1-9` nên không xung đột phím chữ hay `WASD`). Nếu người dùng bật lại, hiển thị hộp thoại cảnh báo giải thích và cho phép chọn `Giữ tắt (Khuyến nghị)` hoặc `Vẫn bật`.

### Changed

- **Loại bỏ thanh cuộn thừa ở chế độ Mở rộng**: Tăng nhẹ chiều cao cửa sổ Mở rộng lên `705px` và thu gọn gợi ý phím tắt ở tab `Tổng quan` để toàn bộ nội dung vừa khít khung nhìn không cần thanh cuộn.

### Fixed

- **Khôi phục tức thì từ khóa tiếng Anh không phải âm tiết tiếng Việt (`server`, `sever`, `select`, `script`...)**: Kiểm tra `matches_raw_english_keyword()` ngay trong lúc gõ (không chờ tới Space) và tách khỏi điều kiện `spell_check`; đồng thời xử lý chốt/khôi phục từ khi nhấn `Enter` hoặc `Tab` trong Windows Hook thay vì reset bỏ qua.
- **Sửa triệt để lỗi tự mọc lại `VIE - Vietnamese` sau khi khởi động lại máy**: Xóa thêm khóa `HKCU\Software\Microsoft\CTF\SortOrder\AssemblyItem\0x0000042a` và `CTF\Assemblies\0x0000042a` khi hủy đăng ký TSF để `ctfmon.exe` không tự nạp lại `0000042a` vào `Preload` sau reboot, kèm cơ chế tự dọn tàn tích mồ côi khi khởi động daemon.
- **Sửa lỗi mất dấu khi xóa ký tự đặc biệt sau từ (`A@` + Backspace + `1` -> `Á`)**: Mở rộng `is_restorable_break_char()` cho mọi ký tự không phải điều khiển (`!c.is_control()`), giúp xóa `[ ] \ / < > { } = @ ...` mở lại được từ trước đó để bỏ dấu tiếp.
- **Sửa các lỗi gõ VNI và hoàn tác dấu**:
  - **Chuyển đổi giữa mũ (`6`), móc (`7`), trăng (`8`)**: Gỡ dấu móc/trăng trên các nguyên âm khác trong cùng vần khi áp dụng `6` (`Vượt` + `6` -> `Vuột` thay vì `vưột`), và tương tự khi chuyển sang `7` hoặc `8` (`mua78` -> `muă`, `mua87` -> `mưa`).
  - **Vần `ươu` (`rượu`, `hươu`, `bướu`, `khướu`)**: Dừng tìm kiếm ngay khi gặp cặp `uo` liền kề để chữ `u` cuối không làm mất cặp `uo`, tránh ra `ruoư` khi bấm `7`.
  - **Đổi thanh nhiều lần trước khi hoàn tác (`A1233` -> `A3`, `a161` -> `a61`)**: Thay thế chữ số thanh VNI cũ tại `last_tone_raw_idx` thay vì nối dồn toàn bộ số đã gõ trước đó.
  - **Bấm lặp phím trăng `8` (`A888888888` -> `A88888888`)**: Bật `temp_disabled` khi hoàn tác `ă`, tránh lặp trạng thái `Ă` <-> `A8`.
  - **Phím `0` khi chưa có thanh (`a0`, `v0`, `a100`)**: Chỉ xóa thanh khi âm tiết đang mang dấu; nếu không có thanh thì xuất thẳng ký tự `0`.

## [0.1.7] - 2026-11-30 (0.1.6 Hotfix 1)

### Changed

- **Tinh gọn giao diện Compact UI**: Thu gọn cụm Bảng mã, Kiểu gõ, Phím chuyển sang bên trái; bổ sung nút chuyển nhanh `V` / `E` cỡ lớn ở bên phải; chuyển nút đổi giao diện (Sáng / Tối / Tự động) thành biểu tượng Mặt trời / Mặt trăng nhỏ ở góc dưới bên phải khung Tính năng thông minh & Hệ thống và thu gọn chiều cao cửa sổ.

### Fixed

- **Sửa lỗi trôi giao diện sang phải ở chế độ Compact**: Reset `ImGuiStyle()` trước khi `ScaleAllSizes(dpi_scale)` trong `ApplyTheme` và dùng `GetWindowWidth()` thay `GetWindowContentRegionMax().x` kèm cờ `NoScrollbar` cho `##CompactBody`.
- **Sửa lỗi kẹt layout `VIE - US` khi đăng ký / hủy đăng ký TSF**: Đồng bộ `WinUserLanguageList` (`Set-WinUserLanguageList -Force`) khi đăng ký và hủy đăng ký TSF, chạy bước dọn `Preload`, `Substitutes` và `User Profile\vi` sau `regsvr32 /u` để không để lại layout thừa trong `Win + Space`.
- **Sửa lỗi gõ `luu7` / `luuw` ra `luư` thay vì `lưu` (VNI & Telex)**: Trong `apply_hook_all()`, khi gặp cặp `uu` liền kề trong cụm nguyên âm, gắn móc vào chữ `u` đầu tiên để tạo `ưu` (`lưu`, `Lưu`, `lứu`, `cửu`, `hữu`), và hoàn tác về `uu7` / `uuw` khi bấm lặp phím móc.
- **Sửa lỗi xóa số cuối từ không bỏ dấu tiếp được (VNI & Telex)**: Bổ sung `'0'..='9'` vào `is_restorable_break_char()` để xóa số sau từ (`A2` -> Backspace -> `1`/`s`, hoặc `A 2` -> Backspace x2 -> `1`/`s`) mở lại được từ trước đó để bỏ dấu bình thường.

## [0.1.6] - 2026-11-29

### Added

- **Giao diện Thu gọn mặc định (Compact UI)**: Mở cửa sổ nhỏ gọn tương tự UniKey / EVKey với các điều khiển thiết yếu (Bật/Tắt Tiếng Việt, Bảng mã, Kiểu gõ, Phím chuyển, Khởi động cùng Windows, Kiểm tra chính tả) và nút chuyển nhanh sang giao diện 6 tab đầy đủ.
- **Hệ giao diện Sáng / Tối / Theo hệ thống**: Bổ sung bảng màu Sáng rõ nét (nền giấy xám sáng, chữ mực đậm) và tự động đồng bộ theo thiết lập Sáng/Tối của Windows.
- **Biểu tượng VietFlow TSF trên thanh ngôn ngữ và khay hệ thống**: Nhúng `VietFlow-TSF.ico` trực tiếp vào `vietflow_tsf.dll`, đăng ký dưới cấu hình Tiếng Việt `VIE (0x042A)` với bàn phím vật lý US QWERTY (`0x00000409`) và bổ sung `ITfLangBarItemButton` hiển thị biểu tượng ngay trên System Tray.
- **Tùy chọn không nhắc lại cảnh báo xung đột bộ gõ**: Chuyển hộp thoại cảnh báo khi phát hiện bộ gõ khác chạy song song sang lựa chọn Yes/No lưu vào `vietflow_config.json`, kèm công tắc bật/tắt trong mục Hệ thống.

### Changed

- **Nâng cấp font chữ và độ tương phản Dark Mode**: Chuyển font giao diện chính sang `Segoe UI Semibold` cỡ lớn rõ nét ghép cùng bộ icon NerdFont trong bộ nhớ; tinh chỉnh bảng màu Tối sang tông xám than dịu mắt (`#21252E` / `#E5E9F0`) thay vì nền đen chữ trắng gắt.

### Fixed

- **Khôi phục sửa dấu sau khi xóa khoảng trắng (VNI & Telex, cả TSF và Hook)**: Lưu lịch sử âm tiết theo dòng gõ (`word_history`), cho phép bấm Backspace xóa dấu cách sau từ vừa gõ (ví dụ `"Màu "` -> Backspace -> bấm `1`) để sửa ngay thành `"Máu"`.
- **Khắc phục lỗi kẹt dấu và nhảy con trỏ khi xóa ký tự gõ sai trên VNI**: Giữ phím số VNI chưa áp dụng được trong buffer âm tiết hiện tại thay vì ngắt từ, đồng bộ `raw_chars` khi xóa lùi, tự phục hồi âm tiết khi xóa ký tự gây sai luật âm vị và chuyển tiếp phím `VK_BACK` vật lý trực tiếp để triệt tiêu hiện tượng giật/nhảy con trỏ.
- **Khắc phục lỗi dính chữ quanh icon/emoji trên diễn đàn VOZ**: Gắn `ITfTextEditSink` để tự động chốt composition khi con trỏ/vùng chọn thay đổi do click chèn icon, chuyển tiếp `VK_SPACE` tự nhiên sau khi chốt từ đồng bộ để trình soạn thảo Froala/Chromium giữ nguyên `&nbsp;` cạnh thẻ `<img>`, và sửa điều kiện giữ cờ reset chuột trong `low_level_mouse_proc`.
- **Tối ưu độ nhạy tự chuyển Tiếng Anh khi chơi game (WASD)**: Bỏ điều kiện chặn `engine.is_empty()` khiến phím `W/A/S/D` đầu tiên làm liệt bộ đếm, giảm ngưỡng giữ phím tổ hợp từ `500ms` xuống `250ms` (hỗ trợ cả `Ctrl` cúi/ngồi), bổ sung nhận diện giữ đơn 1 phím (`>= 350ms` auto-repeat) và chuỗi né đạn `A-D-A-D` / `W-S-W-S` / `WASD` mà vẫn bảo vệ các từ Telex như `"đây"`, `"đá"`, `"đắt"`.
- **Khắc phục lỗi `dđ`, `eê` trên thanh tìm kiếm / địa chỉ trình duyệt (Chrome, Edge, Brave, Cốc Cốc, Firefox)**: Theo dõi tiêu điểm UIA của thanh địa chỉ (`OmniboxViewViews` / `urlbar-input`) trên luồng nền và tự động chèn cặp `VK_SPACE + VK_BACK` nguyên tử trước chuỗi xóa để hủy phần gợi ý tự điền đang bôi đen, tránh việc `Backspace` đầu tiên chỉ xóa gợi ý và làm dính ký tự gốc.

## [0.1.5] - 2026-11-25

### Added

- Chuẩn hóa toàn diện giao diện các tab theo phong cách UniKey kinh điển:
  - **Tab Tổng quan**: Phân tách trực quan cụm "Điều khiển" (Bảng mã, Kiểu gõ, Phím chuyển `Ctrl + Shift` / `Alt + Z`), "Tùy chọn gõ" và "Hệ thống".
  - **Tab Gõ tiếng Việt**: Quy hoạch bảng 2 cột cân đối cho các tùy chọn gõ (Gõ tự do, Dấu mới, Kiểm tra chính tả, Khôi phục tiếng Anh, Sửa lỗi dính Shift...), bảng điều khiển phương thức gửi phím, timeout chốt từ và quản lý từ điển.
  - **Tab Ứng dụng**: Tái cấu trúc danh sách ứng dụng loại trừ thành khung bảng cuộn trực quan, thanh công cụ thêm nhanh ứng dụng (.exe/đang chạy/gợi ý game & terminal) và bảng cấu hình nâng cao.
- Bổ sung API IME thống nhất (`process_ime_key`, `ImeAction` và C ABI `vf_engine_process_ime_key_owned`, `VfImeAction`, `can_rewrite_previous_word`) cùng các hàm cấu hình C ABI mở rộng, giúp TSF và các frontend tương lai như Fcitx5 dùng chung một luồng xử lý phím không cấp phát dư thừa.

### Changed

- **Tối ưu hiệu năng gõ phím và giảm độ trễ hook**:
  - Loại bỏ cấp phát `String`/`Vec<char>` trên hot path bằng `KeyText` inline stack buffer trong `check_english_word_at_break`, `finish_composition_on_break_key_text`, `autoswitch`, và `macro_table`.
  - Chuyển thao tác đồng bộ cấu hình ra đĩa và làm mới clipboard sang luồng nền `vf-daemon-bg-io`, không chặn luồng `WH_KEYBOARD_LL`.
  - Gỡ `WH_MOUSE_LL` khi ở chế độ TSF hoặc trong ứng dụng loại trừ, kết hợp cờ nguyên tử `MOUSE_RESET_NEEDED`.
  - Thêm fast-path cho bàn phím US QWERTY (`0x0409_0409`) và cache `foreground_tid` để giảm gọi Win32 API mỗi phím.
- **Tối ưu cấu trúc workspace & giao diện**:
  - Cấu hình `default-members = ["core"]` trong `Cargo.toml` để `cargo build`/`cargo test` mặc định chạy sạch trên Linux/Fcitx5.
  - Đưa tab **Ứng dụng** lên trước tab **Gõ tắt** và mở rộng chiều cao hai bảng trong tab **Gõ tiếng Việt** lấp đầy vùng trống khả dụng.

### Removed

- Loại bỏ kiểu gõ tự định nghĩa (`UserCustom` / `CustomKeymap`, mã `6`) khỏi Core, C ABI, Windows host, TSF và giao diện; cấu hình cũ có `method = 6` (hoặc `> 5`) được tự động chuyển về `Telex` (`0`).

### Fixed

- Khắc phục lỗi phím chuyển chế độ Ctrl+Shift / Alt+Shift kích hoạt ngay khi nhấn phím (KeyDown) làm gián đoạn tổ hợp 3 phím trong Photoshop và phần mềm đồ họa (ví dụ: Ctrl+Shift+X, Ctrl+Shift+S, Ctrl+Shift+Z, Ctrl+Shift+P): chuyển sang cơ chế kích hoạt trên KeyUp khi nhả phím và hủy kích hoạt nếu có phím thứ ba chen ngang.
- Khắc phục lỗi gõ từ tiếng Anh chứa ký tự trùng phím Telex bị biến thành dấu tiếng Việt (ví dụ: `texture` + Space thành `textuẻ`): Bổ sung ba lớp bảo vệ trong engine:
  1. **Stop Coda Guard**: Khi âm cuối đóng (`c`, `ch`, `p`, `t`) ghép với thanh điệu không tương thích (Huyền, Hỏi, Ngã), engine khôi phục ngay chuỗi phím gốc thay vì giữ ký tự sai.
  2. **UE Diphthong Guard**: Khi nguyên âm `e` theo sau `u` mà không có phụ âm đầu `qu-`, engine khôi phục phím gốc ngay tại thời điểm gõ `e` nếu phát hiện dấu tiếng Việt.
  3. **Kiểm tra `is_valid_vietnamese_word()`**: Từ chối chuỗi nguyên âm `[U, E]` không có phụ âm đầu `qu-` tại word break, đảm bảo khôi phục toàn bộ từ tiếng Anh.
- Mở rộng danh sách từ khóa tiếng Anh (`ENGLISH_KEYWORDS`) thêm 33 từ phổ biến: `capture`, `color`, `culture`, `cure`, `cursor`, `editor`, `feature`, `figure`, `folder`, `format`, `furniture`, `future`, `gesture`, `layer`, `lecture`, `member`, `mixture`, `nature`, `number`, `order`, `picture`, `player`, `posture`, `procedure`, `pure`, `render`, `structure`, `sure`, `terminal`, `texture`, `vector`, `venture`, `worker`.
- Sửa lỗi tràn stack `struct Tm` trên Linux/POSIX trong `macro_table.rs` (bổ sung `tm_gmtoff`, `tm_zone`, `_reserved` và buffer `time_t` 16 byte).
- Đồng bộ đầy đủ TSF `OnKeyDown` qua `vf_engine_process_ime_key_owned`, hỗ trợ phím `{`, `}`, `*`, mở rộng `@clipboard` ngay trong tiến trình TSF và đồng bộ cấu hình theo từng ứng dụng.
- Khắc phục lỗi `ShowConverterGui` không bật chế độ chuyển đổi (`convert_mode = true`) và lỗi `TelexVni` AutoSwitch xử lý chữ số khi đang ở chế độ `[E]`.

## [0.1.4] - 2026-11-03

### Added

- Biên dịch và phát hành bản TSF DLL 32-bit (`vietflow_tsf_x86.dll`): Xây dựng thư viện động TSF IME bản địa cho cả 32-bit (x86) và 64-bit (x64), đảm bảo dịch vụ nhập liệu TSF tương thích hoàn hảo và không bị lỗi sai kiến trúc khi chạy trên Windows x86 hoặc các ứng dụng 32-bit.
- Đóng gói bản Portable tự động (`VietFlow-win-x64-Portable.zip`, `VietFlow-win-x86-Portable.zip`): Tích hợp trực tiếp vào kịch bản `build.ps1`, tự động gom đầy đủ file thực thi `VietFlow.exe`, thư viện `vietflow_tsf.dll` tương ứng, âm thanh thông báo và tài nguyên biểu tượng.
- Công cụ tự động phát hành bản nâng cấp (`scripts/publish_github_release.ps1`): Tự động trích xuất ghi chú phát hành từ `CHANGELOG.md`, kết nối API GitHub Releases và tải lên toàn bộ các tệp cài đặt MSI, Portable ZIP, file nhị phân và siêu dữ liệu cập nhật (`latest.json`).

### Changed

- Tối ưu gói cài đặt WiX Toolset v5: Nhúng trực tiếp thư viện `vietflow_tsf.dll` vào `MainFeature` thay vì tạo tính năng phụ riêng biệt; loại bỏ script hậu xử lý bảng nhị phân MSI cũ (`inject_msi_bitmaps.ps1`) để tối ưu hóa thời gian và độ tin cậy khi đóng gói MSI.
- Chuẩn hóa cơ chế xử lý file thư viện TSF khi cập nhật: Bổ sung cơ chế đổi tên tạm an toàn (`.old`) khi sao chép `vietflow_tsf.dll` đang bị tiến trình Windows CTF / TextInput khóa bộ nhớ, tự động dọn dẹp file cũ sau khi hoàn tất.

### Fixed

- Khắc phục triệt để lỗi AutoSwitch nhận diện nhầm từ viết tắt và teencode tiếng Việt thành tiếng Anh: Các từ viết tắt, từ lóng chat phổ biến (`ok`, `oke`, `oki`, `ht`, `nn`, `dc`, `vs`, `mk`, `ae`, `ko`, `bt`, `stt`...) cùng toàn bộ các từ viết tắt chỉ gồm phụ âm (không chứa nguyên âm) được bảo vệ tuyệt đối trong chế độ tiếng Việt [V], chấm dứt hoàn toàn hiện tượng tự động hoán đổi sang tiếng Anh [E] gây giật khựng ("xượng") khi đang trò chuyện.
- [P0][F01] Khắc phục cơ chế TSF-to-Hook fallback theo ngữ cảnh ứng dụng tiền cảnh: Daemon VietFlow giữ nguyên trạng thái chạy nền kèm khay hệ thống và phím tắt thay vì thoát sớm; hook bàn phím kiểm tra PID ứng dụng đang được TSF xử lý qua bộ nhớ chia sẻ, tự động chuyển tiếp gõ cho TSF khi tương thích và cung cấp cơ chế gõ dự phòng (fallback) hoàn hảo cho các ứng dụng không hỗ trợ TSF (Command Prompt, PowerShell, terminal, game, ứng dụng cũ).
- [P0][F02] Khắc phục lỗi nuốt phím Enter khi chốt từ trong TSF: Khi nhấn Enter trong trạng thái đang soạn thảo (composition), TSF commit từ tiếng Việt hoàn chỉnh và chuyển tiếp sự kiện Enter (`*pfEaten = FALSE`) tới ứng dụng chủ, chấm dứt tình trạng phải bấm Enter 2 lần mới gửi tin nhắn hoặc xuống dòng.
- [P1][F03] Mã hóa ký tự Unicode bổ trợ (Supplementary Unicode / Emoji) thành cặp đại diện UTF-16 (surrogate pairs) trong `SendInput`: Ngăn ngừa triệt để lỗi cắt cụt ký tự ngoài BMP (U+10000+) khi gõ tắt các biểu tượng cảm xúc và ký hiệu đặc biệt.
- [P1][F04] Xác định hợp đồng bộ đệm C-ABI và ngăn ngừa cắt cụt chuỗi UTF-8 dở dang: Đảm bảo các hàm FFI (`vf_engine_process_key`, `vf_engine_get_preedit`, `vf_engine_finish_on_break`, `vf_engine_process_backspace`) không bao giờ cắt ngang một chuỗi byte ký tự đa byte, bổ sung kiểm thử biên cho từng độ dài bộ đệm.
- [P0][F05] Loại bỏ quyền truy cập quá mức `Users:GenericAll` trên thư mục `Program Files`: Khắc phục lỗ hổng bảo mật leo thang đặc quyền trong cấu hình WiX Installer, phân định dữ liệu người dùng sang thư mục dữ liệu chuẩn với đặc quyền tối thiểu.
- [P0][F06] Xác thực nguồn cập nhật MSI và kiểm soát tải tệp: Kiểm tra nguồn miền HTTPS GitHub chính thức, xử lý nghiêm ngặt lỗi mạng `InternetReadFile` (fail-closed), xác thực kích thước tối thiểu và định dạng Compound File Binary (OLE2 magic header `D0 CF 11 E0 A1 B1 1A E1`) trước khi khởi chạy bộ cài đặt qua cơ chế dàn dựng nguyên tử (atomic staging).
- [P1][F07] Kiểm tra tương thích kiến trúc nhị phân và mã PE khi đóng gói phát hành: Bắt buộc phiên bản TSF DLL tương thích chính xác kiến trúc mục tiêu (x64, x86, arm64) kèm cơ chế kiểm tra Machine Type trong PE header, ngăn ngừa tuyệt đối việc đóng gói nhầm DLL x64 vào gói cài đặt x86/ARM64.
- [P1][F09] Bảo toàn cấu hình và phím tắt của người dùng khi gỡ cài đặt: Loại bỏ hoàn toàn các quy tắc xóa tệp dạng wildcard (`*.*`) và lưu giữ nguyên vẹn tệp cấu hình, phím tắt trong thư mục dữ liệu người dùng khi gỡ hoặc nâng cấp ứng dụng.
- Khắc phục lỗi MSI Error 2709 (`OptionsDlg` / `TsfFeature` chaining) trong gói cài đặt WiX Toolset v5.
- Sửa lỗi hiển thị sai tên file thư viện TSF (`vietflow_tip.dll` -> `vietflow_tsf.dll`) trong giao diện cài đặt bộ gõ.
- Khắc phục triệt để các cảnh báo mã nguồn (`cargo clippy`): Bổ sung đầy đủ tài liệu an toàn (`# Safety`) cho tất cả hàm ngoại vi C-ABI của engine, tối ưu hóa vòng lặp duyệt nguyên âm, loại bỏ các biến `mut` thừa và thu gọn các câu lệnh rẽ nhánh điều kiện.
- Đồng bộ hóa bài kiểm tra manifest cập nhật (`updater.rs`): Khử triệt để việc hardcode chuỗi phiên bản trong test `parses_real_release_manifest_file` và `live_release_manifest`, tránh lỗi gãy test khi nâng cấp phiên bản ứng dụng.
- Khắc phục lỗi treo khi chạy MSI mới trên máy đã cài sẵn VietFlow: cho phép nâng cấp thay thế cùng phiên bản (`AllowSameVersionUpgrades="yes"`) thay vì để hai bản giẫm nhau, và gửi thông điệp đóng ứng dụng từ tiến trình elevated tới user session (`ElevatedCloseMessage="yes"`) để mở khóa file trước khi thay thế.
- Khắc phục lỗi nhân đôi phím `w` đơn (`neww` thành `new`), lỗi dính chữ khi undo sau dấu cách, và cắt chuỗi an toàn biên ký tự đa byte trong engine.
- Chuyển menu chuột phải khay hệ thống sang `TrackPopupMenuEx` với vùng trừ taskbar theo từng màn hình, menu không còn bị taskbar đè mất.
- Giữ nguyên chế độ [V] cho chữ Anh gõ lướt (passthrough), chỉ chuyển V/E tại dấu cách hoặc dấu câu; thử nghiệm chuyển live giữa từ đã được gỡ bỏ để gõ tiếng Anh mượt.
- [P1][F08] Củng cố lưu cấu hình: từ chối JSON sai kiểu trước khi khóa ghi, cách ly bản hỏng, khôi phục nguyên tử sau khi tiến trình bị kết thúc đột ngột, kiểm tra ACL Low Integrity cho mapping TSF.
- [P1][F11/F13/F14] Ghép phím scan-code mở rộng sau `SendInput` từng phần, giới hạn bảng trạng thái phím giữ, dùng HKL thực và Unicode fallback cho AltGr/dead-key.
- [P1][F12] Ghi TSF shared-memory bằng CAS nguyên tử, stress đa tiến trình, kiểm tra ACL Low Integrity.
- [P0][F06] Sắp xếp prerelease theo SemVer số (`rc.10` sau `rc.2`), ghim URL cập nhật/MSI vào release chính thức, bắt buộc Authenticode trước khi tự chạy MSI (bản chưa ký sẽ mở trang release để tải tay).
- Khắc phục lỗi gõ `oops` + dấu cách bị trả về tiếng Anh thay vì `ốp`: điểm hòa Anh–Việt (chênh đúng bằng ngưỡng) nay giữ lại chữ Việt đã gõ dấu rõ ràng, đối xứng với chiều E→V vốn đã ưu tiên Việt khi hòa. Các từ Anh chênh lệch rõ (ví dụ `loop`) vẫn tự trả về tiếng Anh.

## [0.1.3] - 2026-11-03

### Added

- Tái cấu trúc toàn diện hệ thống điều hướng giao diện thành 6 tab chuyên biệt: Tổng quan, Gõ tiếng Việt, Gõ tắt, Ứng dụng, Biểu tượng và Thông tin. Phân bổ công thái học trên chiều rộng 760px, chấm dứt hoàn toàn tình trạng dồn nén chức năng của trang Tiện ích trước đây.
- Tách riêng các trang quản lý độc lập trong giao diện: Gõ tắt (`PageMacros`), Quản lý Ứng dụng & Loại trừ (`PageApps`), Tùy biến Biểu tượng khay (`PageTrayIcon`) kèm bảng tra cứu và bộ công cụ cấu hình trực quan.
- Thuật toán chuyển đổi E/V tự động hai chiều thông minh: Nhận diện tức thì từ tiếng Anh và từ tiếng Việt khi gõ để tự động hoán đổi ngôn ngữ; tích hợp bộ lọc bảo vệ mã định danh (`snake_case`, `kebab-case`, `camelCase`) và từ viết tắt trong lập trình.
- Tối ưu hóa trình cập nhật và phân định rõ ràng giữa bản Portable và bản Cài đặt (MSI): Loại bỏ hoàn toàn phụ thuộc Velopack và các gói delta cồng kềnh. Bản Portable chỉ mở liên kết trang phát hành GitHub để người dùng chủ động tải về; bản Cài đặt (MSI) tự động tải tệp `.msi` mới nhất về thư mục tạm và khởi chạy trình cài đặt để nâng cấp/cài đặt lại sạch sẽ.
- Chuyển đổi hoàn toàn sang dự án WiX Toolset v5 MSI độc lập: Đóng gói gói cài đặt chuẩn Windows Installer (`.msi`) nguyên bản, cài đặt chuẩn vào `Program Files\VietFlow`, không phụ thuộc vào gói bọc Velopack.
- Bổ sung đầy đủ siêu dữ liệu gỡ cài đặt (Add/Remove Programs): Điền chính xác đường dẫn hỗ trợ (`ARPHELPLINK`), trang chủ (`ARPURLINFOABOUT`), cập nhật (`ARPURLUPDATEINFO`), mô tả chi tiết (`ARPCOMMENTS`), biểu tượng chất lượng cao (`ARPPRODUCTICON`) trên bảng ứng dụng Windows.
- Cơ chế dọn dẹp triệt để khi gỡ cài đặt: Bổ sung hành động gỡ bỏ nguyên tử cho các phím tắt Start Menu và Desktop, loại bỏ hoàn toàn tình trạng để lại biểu tượng hỏng hoặc lỗi đường dẫn sau khi gỡ cài đặt; tự động kích hoạt `SHChangeNotify` để Windows Explorer làm mới bộ nhớ đệm biểu tượng ngay lập tức.
- Tính năng ghi nhớ chế độ E/V cho từng ứng dụng: Tự động ghi nhớ và chuyển đổi trạng thái [V] hoặc [E] riêng cho mỗi cửa sổ ứng dụng, đồng bộ trạng thái linh hoạt khi chuyển đổi qua lại giữa các cửa sổ làm việc.
- Tính năng Loại trừ ứng dụng tự động (`auto_exclude_apps`): Tự động chuyển sang chế độ Tiếng Anh [E] cho các ứng dụng dòng lệnh và terminal (`cmd.exe`, `powershell.exe`, `pwsh.exe`, `wt.exe`, `wsl.exe`...).
- Chuẩn hóa toàn diện cơ chế hoàn tác (Undo) và chốt từ: Hoàn tác dấu thanh (`r`, `s`, `f`, `x`, `j`), hoàn tác mũ/móc (`aa`, `ee`, `oo`, `w`, `dd`) và hoàn tác gõ tự do (free marking undo) đồng bộ chính xác với lịch sử phím gõ, loại bỏ hoàn toàn tình trạng thừa ký tự (`curr`, `cass`, `theme`).
- Tự động bù trừ ô gợi ý Autocomplete (Chromium Omnibox, Windows Explorer, Run dialog): Chèn ký tự đệm Narrow No-Break Space (`\u{202F}`) kèm phím Backspace bù để hủy bỏ vùng bôi đen autocomplete trước khi hoàn tác ký tự, ngăn ngừa triệt để lỗi nuốt backspace gây lặp ký tự thừa.
- Tự phục hồi biểu tượng khay hệ thống: Lắng nghe thông điệp hệ thống `TaskbarCreated` (`RegisterWindowMessageW`) để tự động gắn lại biểu tượng khay khi Explorer bị reload hoặc khởi động lại.

### Changed

- Tối ưu hóa luồng gửi phím tiếng Anh trong Hook: Loại bỏ hoàn toàn việc phát Backspace thừa khi từ hiển thị trùng khớp với từ thô, giải quyết triệt để hiện tượng giật rung con trỏ văn bản khi gõ tiếng Anh trong chế độ Hook truyền thống.
- Tinh giản trang Tổng quan: Loại bỏ checkbox trùng lặp `remember_per_app_mode` ("Dùng E/V cho từng app"), căn chỉnh nút chuyển quyền Administrator nằm thẳng hàng cạnh nút trạng thái [V]/[E].
- Tối ưu khoảng cách nhãn điều hướng: Bổ sung khoảng cách đệm cho biểu tượng tab Ứng dụng (`NF_GAMEPAD`) và nút chọn app đang chạy để icon không bị dính sát vào ký tự 'Ứ'.
- Nâng cấp toàn diện tính năng Từ tiếng Anh giữ nguyên (English Keywords Whitelist):
  - Tối ưu hóa hiệu năng động cơ: Chuẩn hóa tự động và chuyển đổi thuật toán tra cứu từ duyệt tuyến tính O(N) sang tìm kiếm nhị phân O(log N) cho cả danh sách từ tự thêm (`custom_english_keywords`) và danh sách từ đã tắt (`removed_english_keywords`).
  - Tích hợp sâu vào cơ chế AutoSwitch hai chiều: Tự động khôi phục và chuyển sang chế độ Tiếng Anh [E] khi gõ từ trong danh sách ở chế độ [V], đồng thời ngăn chặn tuyệt đối việc chuyển nhầm sang [V] khi đang gõ các từ này ở chế độ [E].
  - Cải tiến giao diện quản lý từ tiếng Anh: Bổ sung bộ lọc phân loại trực quan (Tất cả, Tự thêm, Mặc định kèm số lượng), gắn nhãn màu phân biệt nguồn gốc từ (`[Tự thêm]`, `[Mặc định]`, `[Đã tắt]`), hỗ trợ tắt/bật lại từng từ mặc định riêng lẻ.
  - Hỗ trợ nhập hàng loạt và cảnh báo xung đột: Cho phép thêm nhiều từ cùng lúc (phân tách bởi khoảng trắng, dấu phẩy, chấm phẩy), chuẩn hóa định dạng ký tự và tự động hiển thị cảnh báo nếu từ thêm vào trùng với các âm tiết tiếng Việt thông dụng (như `to`, `no`, `me`, `ca`, `ma`...).

### Fixed

- Nâng cấp độ nhạy và tính chuẩn xác của cơ chế tự động chuyển đổi ngôn ngữ E sang V:
  - Khắc phục hạn chế trong bộ thẩm định `should_switch_to_vietnamese`: Khi phím thô không phải là từ tiếng Anh (`en_score.is_none()`), hệ thống không còn bắt buộc âm tiết phải nằm trong danh mục unigram tần số giới hạn, cho phép tự động chuyển đổi mượt mà cho mọi âm tiết tiếng Việt hợp lệ về mặt ngữ âm học (`scratch.is_valid_vietnamese_word()`, ví dụ: `ddej` -> `đẹ`, `ddeej` -> `đệ` sau các từ ngoại lai như `alex`).
  - Khắc phục triệt để lỗi "bung từ" thành phím thô khi nhấn Backspace sau khoảng trắng (ví dụ: gõ `alex đệ ` rồi nhấn Backspace để xóa dấu cách thêm dấu phẩy `,` thì từ `đệ` bị bung thành phím Telex thô `ddeej` hoặc `nddeej`): Loại bỏ hoàn toàn cơ chế đánh chặn Backspace sau khi chốt từ. Khi từ đã chốt và bộ đệm rỗng, phím Backspace được chuyển tiếp nguyên bản (Native Passthrough) tới Windows để xóa đúng ký tự khoảng trắng đứng trước mà không làm phân rã từ hay hoán đổi ngôn ngữ.
- Khắc phục lỗi tự động chuyển E sang V bị bỏ sót khi gõ tiếng Việt: Xử lý yêu cầu chuyển đổi tự động vô điều kiện trên mọi sự kiện phím thay vì phụ thuộc vào trạng thái rỗng của bộ đệm.
- Sửa lỗi nuốt phím khi gõ lặp dấu thanh tiếng Anh (ví dụ gõ `mixx` bị nuốt thành `mix` thay vì giữ nguyên `mixx`).
- Hoàn thiện thuật toán đặt dấu tự do (Free Marking): Xử lý chính xác các chuỗi nguyên âm ghép phức tạp (ví dụ gõ `lieuej` cho ra kết quả `liệu`), đồng thời hỗ trợ đầy đủ phím 'd' biến đổi âm đầu cho các từ không có phụ âm cuối (ví dụ gõ `did` thành `đi`, `dad` thành `đa`, `dieeud` thành `điêu`).
- Khắc phục lỗi từ bắt đầu bằng 'g' kết hợp nguyên âm 'i' ('gì', 'gìn', 'gí', 'gỉ', 'gĩ', 'gịt') bị nhận diện sai chính tả khiến bộ gõ tự động hoàn tác thành 'gif', 'ginf' khi nhấn phím cách.
- Khắc phục triệt để lỗi thừa ký tự khi hoàn tác dấu thanh Telex ('củ' + 'r' thành 'cur', không bị lặp ký tự thừa thành 'curr').
- Điều chỉnh thời gian chờ chốt từ mặc định: chuyển sang 0 ms (Tắt / không giới hạn) theo chuẩn UniKey và EVKey, ngăn ngừa tình trạng tự động chốt từ khi người dùng dừng suy nghĩ trong lúc gõ.
- Khắc phục triệt để lỗi treo bộ cài MSI (Windows Installer Setup hang): Tiếp nhận và xử lý đầy đủ các thông điệp `WM_CLOSE`, `WM_QUERYENDSESSION`, `WM_ENDSESSION` trong luồng thông điệp daemon (`wnd_proc`), cho phép Windows Restart Manager và bộ cài đặt nâng cấp/thay thế tiến trình đang chạy tức thì mà không bị chặn tiến trình.
- Bổ sung bảng `ActionText` tiêu chuẩn cho bộ cài MSI trong kịch bản đóng gói `build.ps1`, chấm dứt tình trạng dòng trạng thái `Status:` bị bỏ trống trên cửa sổ cài đặt `VietFlow Setup`.
- Loại bỏ các lệnh đồng bộ chặn luồng giao diện khi chuyển đổi chế độ TSF TIP, giải quyết dứt điểm hiện tượng giật lag khi chuyển chế độ gõ.
- Sửa lỗi lặp ký tự và sinh chữ thừa ở kiểu gõ Telex khi gõ các từ tiếng Anh (ví dụ `explore` thành `exxxplore` hoặc `taskbar` thành `tassskbar`).

## [0.1.2] - 2026-11-01

### Added

- Phản hồi 0ms không độ trễ (Native Passthrough): Các phím gõ đơn không biến đổi âm tiết (`is_plain_passthrough`) được chuyển tiếp trực tiếp bằng `CallNextHookEx`, không nuốt phím và không phát SendInput ảo.
- Hỗ trợ di chuyển mượt mà trong game (Hardware Key Auto-Repeat): Quản lý `held_vk` cho phép giữ phím (WASD) di chuyển liên tục trong game (Roblox, CS2, Valorant) theo đúng tần số lặp phần cứng của bàn phím.
- Nhận diện game/ứng dụng trong container UWP / Windows Store / Xbox GDK: Tự động phân giải tiến trình vỏ `ApplicationFrameHost.exe` thông qua duyệt cây cửa sổ con (`EnumChildWindows`) để trích xuất chính xác PID và file thực thi gốc (ví dụ: `RobloxPlayerBeta.exe`).
- Khớp tiền tố thông minh cho danh sách loại trừ (`app_name_matches`): Người dùng chỉ cần thêm `roblox` thì mọi biến thể tiến trình (`RobloxPlayerBeta.exe`, `RobloxStudioBeta.exe`, `roblox.exe`) đều được tự động nhận diện và loại trừ.
- Bổ sung nút bấm nhanh preset Roblox vào giao diện Cài đặt (trang Loại trừ).
- Thiết kế lại phần hiển thị và giải thích chế độ TSF trong giao diện Cài đặt: Diễn giải rõ ràng lợi ích gõ trực tiếp không dùng Backspace (trị dứt điểm giật con trỏ trong Excel/Word/trình duyệt), nút đăng ký/hủy đăng ký trực quan kèm nhãn trạng thái thời gian thực.
- Bổ sung bảng so sánh tính năng toàn diện giữa VietFlow, EVKey, OpenKey và UniKey 4.3 trong tài liệu `README.md`.
- Biểu tượng thế hệ mới: vector full-bleed đa độ phân giải (16 đến 256 px) cho chế độ thường (`VietFlow.ico`) và biểu tượng bàn phím TSF (`VietFlow-TSF.ico`) cho chế độ TSF IME, hiển thị sắc nét chuẩn DPI theo `SM_CXSMICON`.
- Chế độ TSF vẫn giữ low-level hook nhẹ để phím tắt, danh sách loại trừ và override tạm thời tiếp tục hoạt động; phần gõ phím được nhường cho TSF nên không xử lý trùng.
- Nút "Cài lại TSF TIP" trong cài đặt chế độ TSF IME để tự động unregister và re-register TIP COM server sạch sẽ vào hệ thống.
- Xử lý bộ gõ TSF theo kiến trúc Linux IME (IBus/Fcitx): tách biệt trạng thái preedit qua `current_preedit_text()`, tự động mở rộng macro và khôi phục tiếng Anh (`finish_composition_on_break`) ngay tại ranh giới từ (Space, Enter, Tab, ký tự ngắt từ) thông qua action `ReplaceAndEndComposition` trước khi kết thúc composition.
- Đồng bộ `enable_macro` qua IPC bộ nhớ dùng chung `TsfSharedConfig`.
- Phím tắt riêng cho mở bảng điều khiển và mở công cụ chuyển mã (mặc định `Ctrl + Shift + F5` / `Ctrl + Shift + F9`).
- Icon khay tùy chỉnh cho từng trạng thái V/E: chọn file `.ico` hoặc `.png` trong tab Giao diện; icon riêng thay cho chữ V/E mặc định.
- Macro `@clipboard` lấy nội dung clipboard qua cache an toàn của daemon; TSF cũng hỗ trợ khi macro được dùng trong app TSF.
- TSF đọc thêm macro, custom keymap, phụ âm ngoại lai, danh sách từ tiếng Anh, timeout và profile theo app từ file cấu hình.
- Hướng dẫn ngắn ở trang Gõ tắt và Chuyển mã.
- Không tự loại trừ cửa sổ VietFlow, để người dùng soạn macro/nguồn chuyển mã ngay trong app.
- Cấu hình riêng theo từng ứng dụng: kiểu gõ, bảng mã, cách gửi phím và gõ tắt.
- Chế độ gửi phím Unicode, scan-code và an toàn cho app/game khó nhận ký tự.
- Gõ tắt chỉ chạy ở chế độ macro khi tiếng Việt đang tắt hoặc app bị loại trừ.
- Nhập/xuất danh sách gõ tắt từ file TSV/TXT/CSV.
- Tùy chỉnh ký tự kết thúc câu dùng để tự viết hoa.
- Nút chạy lại với quyền quản trị từ menu khay.
- Build ARM64 native và GitHub Actions cho x64/x86/ARM64.

### Fixed

- Sửa lỗi tràn nhãn và đè giao diện: Nới rộng khoảng cách cột nhãn icon riêng (`Tiếng Anh [E]:`, `Tiếng Việt [V]:`) trong tab Giao diện, tránh việc text box bị đè lên nhãn.
- Undo bằng cách bấm đúp `[`, `]`, `{`, `}` (trước đây thành `ơơ`, `ưư`, `ƠƠ`, `ƯƯ`).
- Tone undo khôi phục đúng chuỗi gốc (`owss` → `ows`, `[ss` → `[s`), không còn `ơs`/`ưs`.
- Chỉ đối chiếu chuỗi phím gốc khi nhận diện từ tiếng Anh, tránh nhầm `mẹ` (`mej`) thành `me`.
- Danh sách tiếng Anh mặc định chỉ còn từ kỹ thuật rõ ràng; các từ ngắn dễ trùng (`test`, `reset`, `me`, `the`) không bị ép tiếng Anh, vẫn gõ được tiếng Việt. Có thể thêm/xóa trong popup.
- Khóa toàn bộ phím tắt toàn cục khi app đang focus nằm trong danh sách loại trừ; icon khay/menu vẫn đổi V/E thủ công (override tạm thời).
- Nút "Phát âm thanh" phát thử khi bật và dùng PlaySoundW/MessageBeep ổn định hơn; mặc định tắt.
- "Khởi động cùng Windows" được áp dụng ngay cả khi daemon khởi động sau khi UI đã lưu.
- Bố cục cửa sổ hẹp: tab không bị rút ngắn/ellipsis, nút phím tắt tự xuống dòng, bỏ thanh cuộn ngang ngoài, gợi ý dài xuống dòng.
- Chuyển mã thật qua core C ABI, gồm chuyển byte thô TCVN3/VNI qua clipboard.
- Chế độ gửi phím "Tự động" fallback sang gửi chậm nếu Windows chặn `SendInput`, không tự chuyển Clipboard.
- Có thể tắt khóa phím tắt trong app loại trừ bằng checkbox.
- Tray override trong app loại trừ bật/tắt đúng ngay lần bấm đầu.
- Hộp thoại kiểm tra cập nhật luôn hiện trên cửa sổ cài đặt thay vì nằm phía sau.
- Sửa rò GDI icon khay khi lưu cấu hình nhiều lần; sau 20 lần reload, GDI objects giữ nguyên 12 thay vì tăng lên 132.
- Chỉ tạo lại icon khay khi cấu hình icon thay đổi.
- Icon khay V/E dùng font riêng `VietFlow Tray` (~2,2 KB): V lấy từ **Roboto SemiBold**, E lấy từ **JetBrains Mono SemiBold**, cân cùng chiều cao thị giác; bỏ GDI+ để giảm khởi tạo và rò tài nguyên, đồng thời giữ nét sắc ở mọi DPI.
- Ổn định âm thanh thông báo V/E: nhúng sẵn chime IMA ADPCM ngắn (~0,16 giây, ~2,1 KB), âm lượng thấp, tần số mềm; phát bằng một worker tuần tự, gộp các lần bấm nhanh, có fallback `%SystemRoot%\Media`/alias/beep và bỏ việc UI + daemon cùng phát một tiếng.
- UI giải phóng D3D11 device/swap chain khi minimize và tạo lại khi mở, giảm khoảng 10 MB working set / 6,5 MB private bytes.
- Bỏ chế độ gửi phím Clipboard; cấu hình cũ dùng Clipboard tự chuyển về Tự động, tránh lỗi và nhận diện nhầm.
- Tự tắt tiếng Việt trong cửa sổ ANSI-only như VBA IDE; có checkbox để tắt tính năng này nếu app vẫn nhận tiếng Việt.
- Sửa banner cảnh báo IME bị cắt chân chữ và hiện scrollbar; căn lại header "Kiểu gõ tự định nghĩa".
- Gõ tắt mặc định tắt; UI chỉ bật checkbox phụ khi người dùng chủ động bật gõ tắt.
- Cảnh báo bộ gõ tiếng Việt khác chuyển từ banner trong UI sang hộp thoại khi khởi động daemon.
- Giữ trạng thái tạm bật tiếng Việt khi bấm icon khay từ app loại trừ; trở về app khác sẽ tự tắt lại.
- Chuyển mã Unicode tổ hợp (NFD) đúng cả chiều đọc/ghi, gồm circumflex/breve/horn + dấu thanh; bỏ dấu hoạt động với văn bản NFD.
- UI: sửa ID trùng giữa các dòng profile app, màu icon khay bị cũ sau reset, ghi quá 1 byte khi đổi đường dẫn/tên app, lower-case UTF-8 và chỉ số combo cấu hình lỗi.
- UI: kiểm tra lỗi tạo render target D3D11 thay vì tiếp tục vẽ vào null.
- Icon ứng dụng bị đen: tạo lại `VietFlow-Normal.ico` và `VietFlow-TSF.ico` trực tiếp từ SVG gốc, đủ frame 16–256 px; app x64/x86 và `dist` đã dùng icon đã sửa.
- UI: rút gọn nhãn và thêm tooltip giải thích cho phím tắt trong app loại trừ, cách gửi phím, TSF và các tùy chọn dễ nhầm; nội dung chọn trong bảng profile ngắn gọn hơn.
- UI: tự reload cấu hình khi daemon đổi V/E/tray, tránh ghi đè thay đổi; nút khôi phục mặc định giữ đúng danh sách app và macro gốc.
- Menu tray hiển thị đúng phím tắt cài đặt/chuyển mã; phím tắt chuyển mã mở đúng cửa sổ chuyển mã ngay cả khi bảng điều khiển đang mở.
- Tối ưu hot path: tra macro không cấp phát `String` cho trigger ASCII thường; UI kiểm tra config mỗi 250 ms và trạng thái TSF mỗi 1 giây thay vì mỗi frame; TSF cache cấu hình/profile và chỉ đọc clipboard khi macro có `@clipboard`.

## [0.1.1] - 2026-10-30

### Added

- Pipeline phát hành song song **x64 và x86**, cả hai dùng static CRT.
- `latest.json` có `downloads.x64` / `downloads.x86`; updater tự chọn đúng bản tải.
- `third_party` chuyển sang Git submodule: `imgui` (2fb554b) và `nlohmann_json` (v3.11.3).

### Changed

- README viết lại bằng tiếng Anh, gọn hơn.
- Build mặc định dùng static MSVC CRT, không cần VC++ Redistributable.
- Build script hỗ trợ `-Arch x64|x86|All` và `-DynamicCrt`.

### Fixed

- Updater đọc `latest.json` của release trước, tránh giới hạn GitHub API.
- Build x86 link đúng thư viện UI x86 (`ui_imgui/build-x86`).

## [0.1.0] - 2026-10-30

### Added

- Bộ gõ tiếng Việt Telex, VNI, VIQR, Simple Telex, Telex + VNI.
- Bảng mã Unicode, Unicode tổ hợp, TCVN3, VNI Windows.
- Gõ tắt (macro), kiểm tra chính tả, tự động khôi phục từ tiếng Anh.
- Danh sách ứng dụng loại trừ và tự chuyển [V]/[E] theo cửa sổ foreground.
- Tùy biến icon khay hệ thống, phím tắt chuyển chế độ, khởi động cùng Windows.
- Công cụ chuyển mã văn bản và clipboard.
- Kiểm tra cập nhật qua GitHub Releases, hiển thị changelog trước khi mở trang tải.

### Changed

- Giao diện chuyển sang Dear ImGui + DirectX 11, chạy ở tiến trình riêng.
- Font và icon được subset và nhúng trực tiếp vào exe.
- Bỏ Velopack runtime: exe còn ~1.2 MB, cập nhật theo cơ chế manifest.
- Toàn bộ kích thước UI scale theo DPI; hỗ trợ màn hình DPI khác nhau.

### Fixed

- UI và daemon dùng chung `%APPDATA%\VietFlow\vietflow_config.json`.
- "Khởi động cùng Windows" áp dụng ngay khi lưu, không cần khởi động lại.
- Bỏ ghi `imgui.ini` cạnh exe và sửa lệch cột ở trang chuyển mã.
