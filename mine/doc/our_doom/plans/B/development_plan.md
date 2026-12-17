# B Server 基礎與共用介面開發規劃

## 2026-12-17 分批交付

1. B03 正式資料通道首批已驗收並由 [PR #32](https://github.com/AndyGodManofRed/doom_network/pull/32) 合併至遠端 `main-dev@a584e06`。最後一次整合回歸以 `main-dev@337df9d` 與程式版 `9dd3ba8` 為據，D03 第 7 段為基準既有問題，D 已在 [PR #34](https://github.com/AndyGodManofRed/doom_network/pull/34) 送審修正。[B03 證據與待補紀錄](tasks/B03.md#2026-12-17-最新-main-dev-隔離回歸) · [通道契約](design/B03_ipc_channel.md)
2. B 已核准 [B02 v1.1 首批](tasks/B02.md)的連線表、TCP 接收、`HELLO` 轉送與加入取消。本機和遠端 `b` 仍在 `c09402f`。待核准同步及草稿保留方式、公告任務與協調 Makefile，再補實際基準後開工。首批以測試對端驗收，後續依序做 B03 指定回覆、兩個 Worker 的假 Room 往返、B03 廣播及 B04c 真 Room 聯測。C 已提供 Room 初始化與 tick 排程提案，WAD 實際載入檔案和握手 SHA-256 的一致性由 B／C 在 B04b 確認。[C 的接線提案](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7805183468) · [WAD 驗收條件](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7807256047)
3. B05 先協調逐種訊息的逾時表，B06 先對齊 STOP 和 FATAL（兩份計畫仍為本機草稿，核准後再提交）。兩批程式各依下方相依條件開工。B04 真 Room 接線完成後再驗最終行為。

## 2026-12-18 接續狀態

1. **#30 跨組文件已合併**。B 於 2026-12-18 將 [#30](https://github.com/AndyGodManofRed/doom_network/pull/30) 合併至 `main-dev@b623cbf`，含 `91dc658`（WAD 決議、啟動失敗分工、T16 案例、D 的兩處修正）與 `24d49ab`（DOOM II 系列檔名列為已知限制）。A 核准 `91dc658`，D 核准 `24d49ab`。C 未在 #30 留下最新版核准，B 以 #35 已回覆 WAD 問題為由合併。
2. **WAD 決議（B，2026-12-17 決定；2026-12-18 補充）**。本階段 `--wad` 接受引擎認得的 7 個標準 IWAD 檔名，可放在其他目錄。Server 設定、握手 SHA-256 與 Room 實際載入須為同一檔。DOOM II 系列檔名會使引擎改載 `MAP01` 而不失敗，B 決定不另外限制，部署須用 DOOM 1 系列 IWAD，T16 以 `doom1.wad` 驗收。B 在 B04b b3 的 Server 端接線補上可讀性與標準檔名檢查，現行 `i_server.c` 只檢查可開啟。
3. **#35（C 的 B04b b1）審查**。B 在 `64ef1e1` 核准移除回呼時機、`-iwad` 與 tick 計時；WSL 跑 `tests/b04b_smoke.sh` 通過，未跑 `SAN=1` 與其他回歸。交給 b2／b3 追蹤：MATCH_START 同一輪依當下 `PLAYING` slot 呼叫 `G_RoomStartMatch`、只帶 `-iwad` 不帶 `-file`、`-iwad` 缺路徑時報錯、`I_Error` 前先送 `FATAL 03 03`（否則以控制 EOF 備援）、記錄跳過的 tick 數並驗證 IPC 忙時 tick 不停。[B 的 Review](https://github.com/AndyGodManofRed/doom_network/pull/35#pullrequestreview-6396914447)
4. **#36（D07）**。B 已於 2026-12-17 在 `9288d63` 改為 Approve，D 合併至 `main-dev@187e26f`。
5. **B02 首批**。`b` 先快轉到 `187e26f` 開工，#30 合併後由另一工作階段再快轉到 `b623cbf`。[Issue #38](https://github.com/AndyGodManofRed/doom_network/issues/38) 公告任務與 Makefile 占用，C 尚未回覆。本機實作與驗證已完成，`b623cbf` 上回歸通過，尚未 commit。細節見 [B02 任務紀錄](tasks/B02.md)。

### A07 建置盤點（待正式整合）

以 b@1268760 的 Makefile 和 main-dev@127ab4b 的 A04／D06 smoke 為據。現有 all 建置 linux/linuxxdoom，lib 產出 linux/lib/libdnet.a。server 使用 i_svmain、i_server、i_server_startup，正式 Worker 與 Room 尚待接入。

| 後續目標 | 已知來源與相依 | 驗收重點 |
| --- | --- | --- |
| loadgen | n_loadgen、n_lgstats、n_lgbot、n_lgproto_dnet，連結 libdnet.a、crypto、pthread、m；保留 LG_COMMIT | A 核對版本與統計，正式物件獨立於測試輸出 |
| launcher | tools/run_1plus99.c，連結 libdnet.a、crypto、pthread | A 核對外部 DNET_RUN_ID、client_ready 和清理範圍 |
| Server 的 headless 物件 | C01 smoke 用 OBJS 排除 i_video、i_sound，加入 i_headless 和 i_main。正式接線另需 d_room，預定使用 GNU89、DOOM_HEADLESS 和 linux/server/headless/ | i_main.c 和 i_svmain.c 都定義 main。B、C 接線前確認正式 Server 保留單一入口及 Room 初始化途徑，不能直接合併兩份來源表。驗無 DISPLAY 啟動與圖形 Client 乾淨重建 |

### B07 故障注入設計（待 B04、B05、B06）

| 注入與前置 | 核對結果 |
| --- | --- |
| T13 至少兩個 Worker 各有活躍玩家，終止其中一個；交換 SIGCHLD 和資料 EOF 次序、重複通知 | Master 回收一次，Room 移除對應 slot 與世界角色，保留其他 Worker 的 session、ACK 和遞增快照至少 30 秒 |
| T20 終止 Room，分別重現 STOP 先到、資料 EOF 先到、控制失敗與 TCP 慢讀 | 可正常送達時核對 ROOM_FAILED；其餘路徑記錄 EOF，從 Master 確認故障到全部回收不超過 5 秒 |
| STATS 首筆、遞增、下降、佇列忙和 Worker 退出 | 首筆建立基準，下降時記零差量並警告，忙時略過，離線後清除該基準 |

每次以同版 run ID 對照 PID、worker_id、session、事件順序、waitpid 和收尾時間。A、D 提供玩家端紀錄，C 核對世界角色。本節只記錄測試設計。

- 主責：B｜來源基準：`d32e8d5`｜規劃內容來源：`6b56141`
- 2026-12-11 由 B 確認移入角色規劃目錄。既有技術決策沿用[決策紀錄](../../08_decisions_tasks.md)，路線圖的整體核准與各任務的實作核准另行確認。
- 凍結前最小路線圖 v1 已由主責於 2026-12-11 確認。依序交付 [A01](tasks/A01.md)、A07 早期測試入口與 A02，A07 早期入口和 A02 個別核准。其他階段與完整路線圖另行審查。

本規劃供角色 B 安排 Server 基礎、公開協定、共用函式庫、Logging、IPC 傳輸與建置整合。現階段的主要結論是先凍結可由 A、C、D 消費的介面，再完成多程序 Server；不要讓其他成員等待完整 Server 才開始開發。

任務進度依[正式任務板](../../08_decisions_tasks.md)及對應的驗證證據。實作留在 `linuxdoom-1.10`，角色 B 使用固定分支 `b`，正常整合方向為 `b -> main-dev`。

## 責任邊界

B 主責 A01、A02、A03、A07、B01、B02、B03、B05、B06、B07。B 維護公開 wire 協定、`libdnet.a`、`n_log`、原 Makefile、Master、Worker、IPC 傳輸／格式／佇列與 Worker 路由。

B 不實作 Room 的碰撞、射擊、死亡或重生，也不修改圖形 Client 的引擎狀態。B04 由 C 在 `d_room.*` 實作 Room 端 IPC 分派與遊戲 DTO 轉換，B 審查其 IPC 契約、路由欄位與公開 frame 是否一致。

| 接收方 | B 必須先交付 | 接收方可因此開始的工作 |
| --- | --- | --- |
| A | protocol v1、黃金測資、codec、最小 `libdnet.a`、假 Server | 單 session、pthread loadgen、同步 HELLO、負載與統計 |
| C | 公開 DTO、`i_ipc.h` 契約、IPC codec／佇列 API、假 Room 測試方式、`n_log.h` | C03 房間狀態、B04 Room 接線、C08 快照與事件輸出 |
| D | protocol v1、黃金測資、codec、Socket／send queue API、假 Server、`n_log.h` | TCP 網路執行緒、握手、輸入封包與假快照顯示 |

## 介面先行的交付標準

只有函式名稱或空白 header 不算可用介面。每次凍結的介面至少要包含：

1. 固定寬度型別、欄位單位、合法範圍、byte order 與長度上限。
2. 完整 C 函式簽名、回傳值、錯誤分類、buffer 容量規則與記憶體擁有權。
3. 執行緒或程序限制，例如哪些 API 可由多執行緒呼叫、哪些只能由事件迴圈呼叫。
4. 成功與失敗測資；公開協定需有固定 bytes 與 CRC 黃金值。
5. 可連結的最小實作或明確標示的 mock，不能讓 A、C、D 各自複製 codec。
6. 介面版本與變更規則。欄位、opcode 或語意改動必須同步規格、測試與所有消費者 review。

公開 wire header 不 include DOOM 引擎全域標頭。IPC 也不傳 C struct padding、FD、指標或引擎物件；所有跨程序資料都使用明確序列化的 DTO。

## 優先順序與完成門檻

### 第一階段 公開協定與 codec

先完成 A01 的 wire／DTO 契約與黃金測資。A02 依已核定的 A01 交付物規劃實作，標準驗證使用 A07 早期切片的 protocol 測試入口。A07 的假 Server 與正式 targets 分批交付。A01 讓其他成員可以依 header 與測資製作 mock。A02 合併後，A、B、D 才能連結同一份正式 codec，B 也才能接上 Worker framing。

| 任務 | 預定檔案 | 交付內容 | 最低驗證 |
| --- | --- | --- | --- |
| A01 | `n_types.h`、`n_proto.h`、`tests` 內黃金測資 | Header、opcode、Body DTO、錯誤碼、上限與固定 bytes | Header／Body大小、100人快照大小、CRC標準值、成功與錯誤案例一致 |
| A07早期切片 | 原 `Makefile`、`tests` 骨架 | common／test物件目錄、header compile check及規劃中的protocol測試入口 | 不改舊圖形target語意；測試產物只進忽略的`linux`輸出目錄 |
| A02 | `n_proto.c`、`n_crc.c`及對應測試 | encoder、可吃任意TCP切片的stream decoder、CRC與負向驗證 | 逐byte、合包、最大frame、截斷、錯誤長度、version、CRC及Body被拒絕 |

A01 介面先由 A、C、D review。A／D確認 Client 可用性，C確認遊戲欄位語意；B 收斂後才把 wire 契約視為凍結。A02 必須由 Server、圖形 Client 與 loadgen 連結同一份實作。

#### A01 已確認的語意與實作約束

下列事項已作為第一版共同基線，實作不得自行改成另一種語意：

1. 固定地圖驗證採方案A，不增加ruleset／geometry digest wire欄位。正式展示使用同一已驗證commit、WAD SHA-256與WELCOME episode／map；C與D另在T16比較套用固定門及停用機關後的地圖摘要。摘要不同就停止採用該build，但Server不宣稱能在每次握手自動拒絕不同程式版本。
2. 如果同一game tick開始前收到多筆有效INPUT，只套用最新一筆的turn；較舊turn不累加、不延後補算，每個input_seq最多套用一次並記錄被取代數量。
3. 新common與test來源採`-std=gnu11`及獨立警告旗標；舊引擎物件維持原本編譯方式，避免為了新codec一次改壞全部legacy C。公開header只使用標準C固定寬度型別，不依賴GNU extension或DOOM私有型別。
4. A01的host-order DTO只是程式內資料模型，不是wire struct。任何平台都不得以`sizeof(DTO)`、packed struct或指標轉型進行傳輸。

方案A與turn語意已由使用者確認並記錄在決策表。A、C、D仍須review實際header、DTO及測資是否能正確消費；在review與驗證完成前，A01保持ACTIVE／REVIEW，不能只因決策已記錄就標DONE。

#### 公開 C API 草案

以下簽名是第一階段要交付review的契約基線；實際名稱或欄位若變更，須在A01 review時一次收斂。公開型別放在`n_types.h`與`n_proto.h`，不include `doomstat.h`、`doomdef.h`或其他引擎全域標頭。

```c
typedef enum
{
    DNET_OK = 0,
    DNET_NEED_MORE = 1,
    DNET_BUFFER_FULL = 2,
    DNET_WOULD_BLOCK = 3,
    DNET_ERR_ARGUMENT = -1,
    DNET_ERR_MAGIC = -2,
    DNET_ERR_VERSION = -3,
    DNET_ERR_LENGTH = -4,
    DNET_ERR_CRC = -5,
    DNET_ERR_OPCODE = -6,
    DNET_ERR_BODY_LENGTH = -7,
    DNET_ERR_BODY_VALUE = -8,
    DNET_ERR_POISONED = -9,
    DNET_ERR_OUTPUT_CAPACITY = -10,
    DNET_ERR_NOMEM = -11,
    DNET_ERR_STATE = -12,
    DNET_ERR_IO = -13,
    DNET_ERR_TIMEOUT = -14,
    DNET_ERR_SYSTEM = -15,
    DNET_ERR_CRYPTO = -16,
    DNET_ERR_QUEUE_FULL = -17
} dnet_result_t;

typedef struct dnet_decoder dnet_decoder_t;
typedef struct dnet_frame dnet_frame_t;
typedef struct dnet_message dnet_message_t;
typedef struct dnet_decode_error dnet_decode_error_t;

dnet_decoder_t *dnet_decoder_create(void);
void dnet_decoder_destroy(dnet_decoder_t *decoder);
void dnet_decoder_reset(dnet_decoder_t *decoder);

dnet_result_t dnet_decoder_feed(
    dnet_decoder_t *decoder,
    const uint8_t *data,
    size_t data_len,
    size_t *consumed);

dnet_result_t dnet_decoder_next(
    dnet_decoder_t *decoder,
    dnet_frame_t *out_frame,
    dnet_decode_error_t *out_error);

size_t dnet_decoder_buffered_bytes(const dnet_decoder_t *decoder);

dnet_result_t dnet_encode_body(
    uint16_t opcode,
    const dnet_message_t *message,
    uint8_t *out_body,
    size_t out_capacity,
    size_t *out_len);

dnet_result_t dnet_decode_body(
    uint16_t opcode,
    const uint8_t *body,
    size_t body_len,
    dnet_message_t *out_message);

dnet_result_t dnet_encode_frame(
    uint16_t opcode,
    uint32_t request_id,
    uint32_t session_id,
    const uint8_t *body,
    size_t body_len,
    uint8_t *out_frame,
    size_t out_capacity,
    size_t *out_len);

uint32_t dnet_crc32(const uint8_t *data, size_t data_len);
```

公開header自行include `<stdint.h>`與`<stddef.h>`。`dnet_header_t`保存host-order的version、opcode、frame_len、request_id、session_id與crc32。`dnet_frame_t`保存解析後header、body_len及最多`DNET_MAX_BODY_SIZE`的body bytes。`dnet_message_t`是由opcode選擇成員的host-order DTO union；HELLO名稱及ERROR文字在程式內保留額外一格NUL，但NUL不進wire。SNAPSHOT DTO最多保存100筆player record。

`dnet_decode_error_t`只保存已複製的診斷資料，包括library錯誤、Header是否完整可信、是否可安全回ERROR，以及可用時的opcode、request_id、session_id與宣告長度；不保存decoder內部指標。`out_error`可為NULL，不為NULL時只在`next`回負值時有效，讓Worker能依協定決定是否帶原request_id回ERROR並關閉。

`dnet_frame_t`最大約64 KiB，呼叫者應配置在session／event-loop擁有的heap或長生命週期context，不應反覆放在小型執行緒stack。Worker可每個事件迴圈重用一個frame scratch；每條連線仍各自擁有decoder。

#### Decoder 狀態與記憶體契約

- `create`配置一個最多可保存完整65,536-byte frame的decoder；失敗回傳NULL。每條TCP連線使用自己的decoder，不能讓多條連線或多個執行緒同時操作同一物件。
- `feed`在回傳前複製已接受的bytes，`consumed`永遠回報實際吃入量。若內部容量不足，回`DNET_BUFFER_FULL`並保留尚未吃入的輸入，呼叫者先取出frame再餵剩餘bytes；不得靜默丟棄。
- `next`只在完整Header與Body都存在時回`DNET_OK`，將完整frame複製到呼叫者的`out_frame`並恰好移除一個frame。資料不足回`DNET_NEED_MORE`，不消耗已收到bytes。
- `buffered_bytes`回報decoder內尚未由`next`取出的bytes，NULL回0。Worker每次read後先反覆`next`至`DNET_NEED_MORE`，此時由0變成非0表示新的半frame開始，可設定一次3秒frame deadline；後續零星bytes不延長同一deadline。
- magic、version、frame_len或CRC錯誤使decoder進入poisoned狀態。相同TCP連線不得搜尋下一個magic嘗試重新同步；呼叫者依協定回覆可安全辨識的ERROR後關閉。`reset`只用於物件重新綁定一條新連線，不用來略過壞frame。
- `next`成功只代表frame層正確。呼叫者仍須呼叫`dnet_decode_body`完成opcode與Body schema驗證，再進入session／房間狀態驗證。
- `encode_body`與`encode_frame`在輸出容量不足時回`DNET_ERR_OUTPUT_CAPACITY`，以`out_len`回報所需容量且不留下可被誤送的部分frame。成功時`out_len`才是可傳送長度。
- `data`／body可在對應長度為0時使用NULL；其他必要指標為NULL時回`DNET_ERR_ARGUMENT`。API不保留呼叫者傳入buffer的指標。
- frame、message及一般encode輸出只在`DNET_OK`時有效；負值錯誤時呼叫者不得使用部分填入內容。`out_error`是唯一例外，只在`next`回負值時依前述契約讀取。

#### 驗證責任分層

| 層次 | 共用庫檢查 | 呼叫者責任 | 典型結果 |
| --- | --- | --- | --- |
| Frame | magic、version、24至65,536的總長度、完整frame、CRC | 決定是否能安全回ERROR並關閉連線 | BAD_FRAME、UNSUPPORTED_VERSION、BAD_CRC |
| Body schema | opcode、固定／可變Body長度、reserved、靜態enum與bit mask、名稱ASCII、字串上限、player_count與重複ID等單一訊息內規則 | 將library錯誤映射為公開ERROR；未知opcode不執行 | UNKNOWN_OPCODE、INVALID_INPUT或BAD_FRAME |
| Session state | request_id遞增、session綁定、HELLO／READY／RUNNING時機、input_seq單調 | Worker與Room依各自擁有的狀態驗證 | BAD_STATE、SESSION_MISMATCH、INVALID_INPUT |
| Game business | WAD／map、容量、移動、射速、生命、出生與命中 | Room唯一修改權威世界 | WAD_MISMATCH、ROOM_FULL或遊戲結果 |

共用庫不自動send ERROR、不知道Socket FD，也不修改Room或DOOM狀態。Worker／Client依方向與狀態使用同一codec，但各自決定連線政策。

#### Byte order 與整數規則

- 所有wire讀寫由`n_proto.c`內部的明確`put/get u16/u32/u64` helper完成，不在公開header重新定義`hton*`／`ntoh*`，避免與舊`i_net.c`巨集衝突。
- `u64`由8個bytes明確位移處理，不依賴非標準`htonll`。負的`i16`／`i32`先按規定的二補數bit pattern序列化；解碼不能依賴超範圍unsigned轉signed的implementation-defined行為。
- `frame_len`使用`uint32_t`，因為合法最大值65,536無法放入`uint16_t`。所有長度在配置或加總前先做上限與overflow檢查。
- CRC只涵蓋Header bytes 0至19及Body，不包含wire上的crc32欄位。除了`123456789`標準測值，至少一筆完整protocol frame必須有獨立算出的固定CRC。
- DTO的C padding、host endian及`sizeof`不影響wire。測試需在x86_64 Linux驗證，但實作不能以該主機剛好little-endian作假設。

#### 黃金測資與負向矩陣

A01將固定bytes保存為`tests`內的唯讀C byte arrays及預期metadata；A02測試直接消費這些常數，不在測試執行時用production encoder產生自己的expected bytes。固定CRC至少以另一個可信實作或工具交叉計算一次並記錄來源。

| 測資 | 必須覆蓋 |
| --- | --- |
| READY | 空Body、最小24-byte frame、非0 request_id與已配置session |
| HELLO min／max | 1與24-byte名稱、WAD SHA-256、reserved=0、ASCII邊界 |
| INPUT signed | 負forward／strafe／turn、buttons、network byte order與固定16-byte Body |
| PING／PONG | `u64`高低位都非0，確認8-byte順序 |
| SNAPSHOT 1／100 | 40-byte record、signed座標、life_id、self欄位、4,040-byte百人frame；每種`pose_frame`合法端點與第一個非法值，對照03_protocol_v1待B／C／D審閱的表 |
| ERROR empty／max | 0與128-byte文字、UTF-8及長度一致 |
| 壞frame | magic、version、23／65,537長度、截斷、CRC、未知opcode、錯Body長度、非0 reserved |
| stream | Header逐byte、小frame每個切點、Body中段切分、兩至三包合讀、完整frame後接半包；`buffered_bytes`在drain後0／半包／取完的轉移正確 |
| 容量與狀態 | decoder buffer滿、未取出frame再feed、poison後再feed、reset後新連線 |

上限測試分兩層。以65,536-byte、CRC正確、opcode為READY但含多餘Body的合成frame，斷言stream decoder接受完整外層，Body decoder再拒絕；65,537在Header階段就拒絕。合法大型訊息另用4,040-byte百人SNAPSHOT驗證兩層皆成功。最大外層測Header所有切點、代表性Body切點與逐byte餵入，小frame可測所有切點。負向測試比對錯誤分類、消耗量和記憶體上限。

#### 第一階段建置與驗收

A07早期切片規劃增加`test-proto`入口，並讓最終`test`包含它；這些命令在Makefile實作前只是規劃介面，不是已通過結果。common／test物件放在忽略的`linux/common`與`linux/tests`，不得與client／server不同旗標的物件混用。

新common與test來源使用`-std=gnu11 -Wall -Wextra -Wpedantic`；是否加入`-Werror`只限CI／測試target，不套用到未清理的legacy引擎。測試需包含：

1. `n_types.h`與`n_proto.h`各自可單獨include。
2. 與圖形Client會使用的系統網路標頭共同include，不產生`hton*`名稱衝突。
3. 黃金bytes、Body codec、stream decoder與全部負向矩陣。
4. AddressSanitizer／UndefinedBehaviorSanitizer的common測試變體；驗收仍在Linux執行。
5. 一個Server風格、一個loadgen風格及一個圖形Client風格的小型consumer都只include公開header並連結同一組A02 common物件；A03再把它們封裝成`libdnet.a`。

A01進入REVIEW的門檻是wire決策已記錄、所有DTO與長度表完成、黃金bytes已固定、A／C／D收到review範圍。A02進入REVIEW的門檻是Linux上的protocol測試實際通過、三種consumer連結同一codec、sanitizer沒有發現錯誤，且B能導讀正常frame與一個CRC／長度錯誤流程。未取得非作者review及主責理解驗收前都不能標DONE。

### 第二階段 建置骨架與最小共用庫

第二階段沿用第一階段規劃的A07測試骨架。A03先交付A／D可連結的最小`libdnet.a`。Logging的介面、實作與故障驗收可獨立提交，完成後擴充同一archive。A07在A、C、D交付各自來源與連結需求後完成正式target。

| 順序 | 任務切片 | 預定檔案 | 交付與最低驗證 |
| --- | --- | --- | --- |
| 1 | A03介面分批確認 | `n_time.h`、`n_hash.h`、`n_socket.h`先行，`n_log.h`獨立審閱 | 使用方能配置資料型別並呼叫接口。簽名、ownership、thread規則及關閉語意各由受影響成員確認 |
| 2 | A03 time／hash／sendq | `n_time.c`、`n_hash.c`、`n_socket.c`及單元測試 | 時鐘、deadline overflow、WAD SHA-256、EINTR／EAGAIN／短寫／queue滿與快照替換 |
| 3 | A03最小庫 | 原`Makefile`的common／lib規則、三個smoke consumer | `libdnet.a`先含codec／CRC／time／hash／sendq，三種consumer可連結 |
| 4 | A07假Server | 原`Makefile`、`tests/dnet_mock_server.c`及TCP測試 | A、D各可用同版最小庫跑完握手、READY、START與固定快照 |
| 5 | A03 logger核心與故障 | `n_log.c`、測試sink及故障測試 | 支援多producer、輪替、滿queue、I/O降級、fork誤用與兩秒close，完整archive加入`n_log.o` |
| 6 | A07正式整合 | 原`Makefile`、`config`範例 | 完整client／server／loadgen／test target、分離物件與乾淨環境重建 |

#### A／D 使用的假 Server

規劃命令為 `make -C linuxdoom-1.10 test-mock-server` 建置 fixture 並跑TCP smoke test。互通時執行 `./linuxdoom-1.10/linux/tests/dnet-mock-server --port 55029 --expected-players 1 --wad ./doom1.wad`。只監聽`127.0.0.1`，`expected-players`支援1或2，listen成功後輸出`MOCK_READY`與port。Fixture沿用同版`libdnet.a`。正常腳本完成HELLO→WELCOME→READY_ACK→ROOM_STATUS，等全部連線READY才送MATCH_START與固定SNAPSHOT，並支援PING／PONG及固定INPUT_ACK。以不同WAD驗證WAD_MISMATCH，以`--scenario disconnect-after-start`在MATCH_START後關連線。A／D以各自實跑紀錄驗收協定互通。第三階段的假Room從私有IPC端測Worker，兩者使用相同黃金測資。

同一Task ID可以用多個小PR依序交付，但每個PR只含表中的一個可審查切片；上一個PR尚未合併時不加入下一切片。A03仍要完成全部切片及T19才能進入DONE，先凍結header不等於共用庫或Logging已完成。

#### 時間 API 契約

```c
dnet_result_t dnet_now_ns(
    uint64_t *out_monotonic_ns,
    int *out_errno);
dnet_result_t dnet_realtime_unix_ms(
    int64_t *out_unix_ms,
    int *out_errno);
dnet_result_t dnet_deadline_after_ms(
    uint64_t now_ns,
    uint32_t delay_ms,
    uint64_t *out_deadline_ns);
int dnet_deadline_expired(uint64_t now_ns, uint64_t deadline_ns);
```

- `dnet_now_ns`使用`CLOCK_MONOTONIC`，只用於RTT、timeout、tick與本機區間；不同主機的monotonic值不得相減。
- `dnet_realtime_unix_ms`使用`CLOCK_REALTIME`，只供UTC日誌格式化，不用來判斷timeout。
- `dnet_deadline_after_ms`檢查乘法與加法overflow；失敗時不修改輸出。deadline比較採不回繞的第一版執行期假設，測試覆蓋邊界。
- 所有時間輸出只在`DNET_OK`時有效；clock失敗回`DNET_ERR_SYSTEM`並透過可為NULL的`out_errno`複製系統錯誤。

#### WAD SHA-256 API 契約

```c
#define DNET_SHA256_SIZE 32u

typedef enum
{
    DNET_HASH_STAGE_OPEN = 0,
    DNET_HASH_STAGE_READ = 1,
    DNET_HASH_STAGE_EVP_INIT = 2,
    DNET_HASH_STAGE_EVP_UPDATE = 3,
    DNET_HASH_STAGE_EVP_FINAL = 4
} dnet_hash_stage_t;

typedef struct
{
    dnet_hash_stage_t stage;
    int sys_errno;
    unsigned long crypto_error;
} dnet_hash_error_t;

dnet_result_t dnet_sha256_file(
    const char *path,
    uint8_t out_digest[DNET_SHA256_SIZE],
    dnet_hash_error_t *out_error);
```

`dnet_hash_error_t`不保存指向OpenSSL暫存字串的指標；`out_error`可為NULL，只在函式回負值時有效。實作以binary方式開啟檔案、循環處理EINTR與部分read，使用OpenSSL EVP介面並在所有路徑釋放FD與EVP context。失敗時`out_digest`保持未定義且呼叫者不得使用；成功時固定輸出32 bytes，不輸出hex字串。測試包含空檔、已知內容、跨read chunk、檔案不存在、權限／read失敗與EVP注入失敗。

#### TCP send queue API 草案

```c
typedef enum
{
    DNET_SEND_RELIABLE = 0,
    DNET_SEND_REPLACEABLE_SNAPSHOT = 1
} dnet_send_class_t;

typedef struct dnet_sendq dnet_sendq_t;
typedef struct dnet_sendq_stats dnet_sendq_stats_t;

dnet_sendq_t *dnet_sendq_create(size_t max_queued_bytes);
void dnet_sendq_destroy(dnet_sendq_t *queue);

dnet_result_t dnet_sendq_push(
    dnet_sendq_t *queue,
    dnet_send_class_t send_class,
    const uint8_t *frame,
    size_t frame_len);

dnet_result_t dnet_sendq_flush(
    dnet_sendq_t *queue,
    int socket_fd,
    size_t byte_budget,
    size_t *out_written,
    int *out_errno);

int dnet_sendq_empty(const dnet_sendq_t *queue);
dnet_result_t dnet_sendq_get_stats(
    const dnet_sendq_t *queue,
    dnet_sendq_stats_t *out_stats);
```

- queue在`push`時複製`DNET_HEADER_SIZE`至`DNET_MAX_FRAME_SIZE` bytes的完整已編碼frame；呼叫者返回後可立即重用原buffer。queue item保存`frame_len`與`sent_offset`，只有全部送完才移除。
- queue是單一網路執行緒擁有的資料結構，本身不加鎖；跨執行緒producer先使用各模組自己的有界pthread queue把資料交給網路執行緒。
- `DNET_SEND_RELIABLE`不得被替換。WELCOME、READY_ACK、MATCH_START、INPUT_ACK、ERROR、COMBAT_EVENT及SERVER_SHUTDOWN都屬此類。
- 推入新SNAPSHOT時，移除所有尚未開始傳送的舊snapshot後將新snapshot放到queue尾端；`sent_offset > 0`的snapshot必須送完，不能丟掉剩餘bytes。
- `push`先完成參數、容量及新frame記憶體配置，再提交替換與入列；包含NOMEM在內的任何失敗都保持原queue不變。
- `max_queued_bytes`計算所有item尚未送出的bytes。完成合法替換後仍超限就回`DNET_ERR_QUEUE_FULL`，不改變既有queue；上層隔離慢Client，不能假裝已enqueue。
- `flush`要求`byte_budget > 0`，使用`send`與`MSG_NOSIGNAL`，處理EINTR後重試；EAGAIN／EWOULDBLOCK回`DNET_WOULD_BLOCK`並保留offset。其他錯誤回`DNET_ERR_IO`並透過可為NULL的`out_errno`複製errno。達預算可回`DNET_OK`但queue仍非空，呼叫者用`dnet_sendq_empty`判斷。
- `out_written`回報本次實際送出的bytes。destroy、push與flush不得同時操作同一queue；destroy不嘗試送出剩餘內容。
- `dnet_sendq_stats_t`至少包含目前／峰值bytes、frame數、已送bytes、替換snapshot數、queue-full次數及部分寫入次數。

每條Client TCP queue預設上限256 KiB。測試以`socketpair`或loopback配合小型send buffer重現短寫與EAGAIN，並驗證可靠frame順序、部分snapshot不可替換、未開始snapshot可替換、peer關閉不觸發SIGPIPE，以及queue滿時記憶體不再成長。

#### Logging API 與關閉契約

`n_log.h`的完整欄位定義以[Logging設計](../../11_logging.md)為準，第二階段固定下列handle式API：

```c
typedef struct n_log n_log_t;
typedef struct n_log_config n_log_config_t;
typedef struct n_log_event n_log_event_t;
typedef struct n_log_stats n_log_stats_t;

void n_log_config_defaults(n_log_config_t *config);

n_log_result_t n_log_init(
    const n_log_config_t *config,
    n_log_t **out_log);

n_log_result_t n_log_emit(
    n_log_t *log,
    const n_log_event_t *event);

n_log_result_t n_log_get_stats(
    const n_log_t *log,
    n_log_stats_t *out_stats);

n_log_result_t n_log_close(
    n_log_t **log,
    uint32_t timeout_ms,
    n_log_stats_t *out_final_stats);
```

每個程序只建立一個handle，Master／Worker／Room在fork完成並關閉無關FD後才各自init。`emit`在返回前複製事件、字串與counter，producer不把引擎物件、網路buffer或短生命週期指標交給writer。handle記錄owner PID；fork後的子程序若誤用繼承handle，在取得mutex前回`N_LOG_ERR_FORKED`，不得碰可能處於不一致狀態的鎖。

writer只在取出queue item與更新stats時短暫持logger mutex，實際JSON序列化、檔案／Console I/O與輪替時不持有該鎖。`close`先停止接受新事件，再要求writer排空，使用`CLOCK_MONOTONIC`的condition wait等待writer回報退出，只有確認退出後才join。成功時flush、釋放資源並將`*log`設為NULL；逾時時回`N_LOG_TIMEOUT`，handle留在STOPPING且不釋放writer仍可能使用的記憶體，之後只能再次close或讓程序依既有關閉政策退出。不得以`pthread_cancel`解決逾時。Server的logger預設timeout為2秒，必須包含在總5秒關閉預算內。

#### libdnet.a 組成與連結契約

最小`libdnet.a`包含`n_proto.o`、`n_crc.o`、`n_socket.o`、`n_time.o`與`n_hash.o`。完整版本加入`n_log.o`。A／D需要logger時升至完整版本，最小庫的smoke consumer僅呼叫當時已交付的API。兩個版本都不引用Room、DOOM全域變數、X11、Server main或loadgen main，也不包含`n_loadgen.o`。

static archive不會自動攜帶外部library；使用者必須以objects在前、archive其次、外部library最後的順序連結：

```text
<consumer objects> linux/lib/libdnet.a -lcrypto -pthread
```

`-pthread`同時出現在需要logger的編譯與連結旗標。D02a 的圖形 Client 網路執行緒也需要 `-pthread`，由 B 在 A07 的圖形 Client 編譯與連結設定中加入。圖形Client另加入X11等專用library。headless Server的連結依賴須核對無X11。以`nm`檢查archive不含`room_*`、DOOM引擎或main符號。Server／loadgen／圖形Client風格的最小consumer各自連結與呼叫time、hash、sendq及codec，完整版本再跑logger基本路徑。

#### A07 Makefile 結構

原Makefile保留為唯一主要建置入口，新增`CC`、`AR`、`RANLIB`、`CPPFLAGS`、分target CFLAGS、LDFLAGS及LDLIBS變數。物件與產物固定分開：

```text
linux/common
linux/client
linux/server
linux/loadgen
linux/tests
linux/lib/libdnet.a
linux/linuxxdoom
linux/doom-server
linux/doom-loadgen
```

- common只編譯一份並封裝成archive；同一legacy來源若需client／server不同define，分別輸出到`linux/client`與`linux/server`。
- 每個輸出目錄使用order-only prerequisite建立；規則不得假設目錄事先存在。
- 新來源使用`-MMD -MP`產生`.d`並由Makefile條件include，header改動後必須正確重編。
- `all`最終依賴`client server loadgen lib`；另提供`test-proto`、`test-common`、`test-logger`，並由`test`彙整。尚未存在的來源到齊前，對應target保持明確未完成，不用空殼binary冒充成功。
- `clean`只刪除明列的`linux/common`、`client`、`server`、`loadgen`、`tests`、`lib`及三個binary；不得以不受控路徑、個人絕對路徑或repo外目標作遞迴刪除。現有`rm -f linux/*`不能處理新增子目錄，必須替換。
- `ar rcs`建立archive，link line遵守前述順序。保留舊單機／圖形建置回歸，不把`i_svmain.o`或`n_loadgen.o`連入`linuxxdoom`。

A07維護config範例與build路徑，B01負責Server設定parser與值域驗證，兩者不重複實作。config第一版至少記錄listen address／port、worker數、expected players、WAD path、episode／map、log輸出根目錄／level，以及queue／rotation可調項；範例不含秘密、個人絕對路徑或機器專用設定。CLI override與config優先順序由B01定義後同步README。

#### 第二階段測試矩陣

| 模組 | 必測情境 |
| --- | --- |
| time | monotonic不倒退、realtime格式輸入、deadline正常／到期／overflow、clock失敗注入 |
| hash | 空檔、已知SHA-256、跨chunk、EINTR／短read、缺檔／權限、EVP失敗與資源清理 |
| sendq | 正常順序、短寫、EINTR、EAGAIN、peer關閉、SIGPIPE、byte budget、queue滿、snapshot替換與部分snapshot保留 |
| logger格式 | 合法單行JSON、UTF-8／控制字元、2048-byte邊界、optional欄位、省略無效ID、路徑白名單 |
| logger並行 | 100 pthread producer、單writer、不交錯、queue峰值、各級dropped／suppressed統計 |
| logger故障 | 建檔失敗、ENOSPC／權限模擬、輪替、滿queue、阻塞sink、close成功／逾時／再次close、fork誤用 |
| archive／build | 三種consumer、符號邊界、乾淨重建、incremental header rebuild、各target物件隔離、clean後可重建 |

故障測試使用暫存目錄與可注入sink／clock／write wrapper，不真的填滿磁碟或破壞既有run資料。common與logger測試在Linux執行ASan／UBSan；logger並行另執行ThreadSanitizer或等效race檢查。Windows可做編輯與靜態檢查，但不能當Linux驗收證據。

#### 第二階段進入 REVIEW 的門檻

1. A02已完成並提供穩定codec；四個A03公開header經A／C／D消費方式review。
2. time／hash／sendq／logger全部測試在Linux有實際命令與結果，sanitizer沒有未處理問題。
3. 三種最小consumer連結同一`libdnet.a`，archive符號不含Server business或DOOM引擎依賴。
4. logger在正常、降級、queue滿與close逾時後的狀態及stats符合11_logging，沒有無界等待或use-after-free。
5. A、C、D已提供最終target來源／library需求；缺少者只允許A03進入REVIEW，A07仍保持ACTIVE。
6. B能導讀sendq部分寫入、WAD hash錯誤、logger多producer及close timeout各一條正常／異常路徑。

未取得非作者review與主責理解驗收前，A03／A07都不能標DONE。

### 第三階段 Master Worker 與 IPC

B01可在A01審閱期間準備程序與FD設計。B03分成三批交付，先給C介面，再完成指定連線回覆，最後完成廣播。B02也分成連線表／event loop與假Room往返驗收兩批，讓B03的回覆路由只依賴前一批。

| 交付批次 | 前置 | 交付證據 |
| --- | --- | --- |
| B03 介面與傳輸 | A01固定frame契約。標頭與固定records可先交C，實際channel測試沿用B01的socketpair規則 | `i_ipc.h`、固定records、API使用範例與channel測試；C03可用固定DTO驗證房間狀態及session，B04可先寫adapter |
| B02 連線與事件迴圈 | B01 listener決策及程序骨架、A02、A03 sendq、B03 IPC傳輸 | Worker接收、儲存route並送出`CLIENT_FRAME`，連線表可供B03查詢 |
| B03 指定連線回覆 | B02連線表 | `TO_CLIENT`依route回送，驗證WELCOME綁定、generation與`CLIENT_GONE`；B02可完成假Room往返 |
| B03 廣播扇出 | 基本指定連線回覆通過 | 多Worker模板、各Client獨立session／self與CRC。真Room驗收另由B04與C08接上 |

| 任務 | 預定檔案 | 交付內容 | 最低驗證 |
| --- | --- | --- | --- |
| B01 | `i_svmain.c`、`i_server.*`、Server config測試 | 設定、listen、Master、4 Worker與1 Room的fork、控制通道、FD關閉、啟動回報與PID管理 | 可觀察6個服務程序；READY前不宣稱可用；啟動失敗可回收；各程序沒有保留不屬於自己的FD |
| B02 | `i_worker.*`及假Room測試 | accept、nonblocking level-triggered epoll、TCP framing、連線狀態、send queue、路由表與最小假Room | 多連線可往返且至少兩個Worker實際接線；分片／合包／EAGAIN不破壞frame；假Room可由C的真Room替換 |
| B03 | `i_ipc.*`、`i_worker.*`及IPC測試 | SOCK_SEQPACKET、IPC codec、有界佇列、generation路由、回覆與快照扇出 | 錯誤長度、截斷、EOF、舊generation被拒；每個Client取得正確session與self並重算CRC |

#### 第三階段實作前的決策門

| 決策 | 完成方式 | 未完成時可做／不可做 |
| --- | --- | --- |
| 多Worker的accept分配 | 先在共同Linux環境驗證符合現有FD模型的共享listen＋`EPOLLEXCLUSIVE`，記錄kernel、各Worker接受數與shutdown／重啟結果。若無法滿足至少兩個Worker實際接線與故障隔離，再比較`SO_REUSEPORT`或Master傳FD，B與A review後記錄ADR | config、FD矩陣草案及測試架構可先做；正式listener ownership與B02 accept策略依實測定案 |
| 啟動回報與控制通道 | B提出每個子程序獨立控制FD的READY／FATAL／STOP格式、方向、逾時及EOF語意，C確認Room可在主迴圈消費；通過後同步`02_architecture_interfaces.md` | 可先定fork順序；不可讓Master只靠sleep猜測Server已ready |
| IPC queue byte cap與最大record | 保留每方向256則上限，另以65,556-byte record及預期snapshot做Linux `SOCK_SEQPACKET` spike；量測`SO_SNDBUF`／`SO_RCVBUF`、`EAGAIN`／`EMSGSIZE`與RSS後決定每方向byte cap | 可寫純codec；不可完成transport queue或宣稱最大公開frame可經IPC傳送 |

上述spike只建立在測試程式或`tests`內，不先改正式架構。結果必須記錄「選哪個、淘汰什麼、證據與影響」，不能只留下口頭結論。若選擇會改變已接受的Master建立listener／Worker自行accept或IPC欄位，先更新ADR及架構文件並取得受影響owner review。

#### B01 Master、設定與FD生命週期

##### 設定契約

A07維護範例檔與Makefile入口，B01只實作Server parser。第一版設定檔為UTF-8、key只接受ASCII識別字、每行最多1,024 bytes；一行一個`key=value`、允許前後空白與`#`整行註解，value可含有效UTF-8但不能含NUL。空key、缺少`=`、重複key、未知key、無效UTF-8／數字或超長／截斷行皆拒絕並報行號，不能靜默採用部分設定。優先序固定為「CLI明確指定 > config > 程式安全預設」，最後產生一份不可變設定副本後才建立任何Socket或fork。

至少驗證listen address、port 1至65,535、workers、expected players 1至100、WAD path、episode／map、log root／level及queue／rotation值域。正式驗收固定4 Workers及expected=100；開發可用較小expected，Worker數若允許測試值必須由明確CLI／config開關啟用，不能讓正式範例意外少於4。錯誤訊息不得輸出整份config、環境變數或未來可能加入的秘密。

##### 建立順序

1. Master解析並驗證完整設定，建立listen socket、四組Worker↔Room `AF_UNIX/SOCK_SEQPACKET` socketpair、每個子程序的獨立控制通道，以及signal self-pipe或等價可由epoll等待的FD。
2. 所有新FD在建立時即設`CLOEXEC`；資料與控制socket在各程序進入event loop前設nonblocking。建立失敗尚未fork時，Master逆序關閉已建立FD並回傳非0。
3. Master依已review的固定順序fork Room與4 Workers。fork期間任何失敗都停止繼續建立子程序，通知已建立者退出、關閉FD並逐一回收；B01 smoke path必須有上限，完整5秒分階段終止屬B06。
4. 每個程序先關閉不屬於自己的FD，再初始化自己的logger／writer及event loop；禁止在fork前建立logger thread。
5. 子程序完成必要初始化後回報READY；失敗回報FATAL及有限錯誤碼後退出。Master只有在Room與4 Workers全部READY後才輸出Server ready。逾時、控制EOF或Room FATAL都視為啟動失敗，不可留下半套服務。

##### FD ownership矩陣

最終listener欄依accept ADR填寫，其他欄不可省略。實作前把實際FD編號無關的ownership表保存於測試fixture，並用`/proc/<pid>/fd`或等價Linux檢查逐程序核對。

| 程序 | 應保留 | 必須關閉 |
| --- | --- | --- |
| Master | 自己的signal/self-pipe、五個control master端、五個child PID；listener是否保留依accept ADR | 全部Worker↔Room資料端、所有control child端；不需要的listener副本 |
| Room | 四個Room端資料socket、自己的control child端、自己的logger/event-loop FD | listener、四個Worker端、全部control master端、其他control child端、Master self-pipe |
| Worker i | 自己的Worker端資料socket、自己的control child端、epoll及其Client FD；listener依accept ADR | 全部Room端、其他Worker資料端、全部control master端、其他control child端、Master self-pipe及不屬於自己的listener |

子程序正常／異常退出都只關閉自己擁有的資源。FD值不能當`connection_id`、player ID或session ID。B01保存`pid -> role/index/control fd/state`表，狀態至少有FORKED、READY、STOPPING、EXITED；重複EOF、重複`waitpid`或重複關閉不得造成另一FD被誤關。

##### B01錯誤與驗證

- 注入config錯誤、listen失敗、每一個socketpair／fork步驟失敗、子程序FATAL、READY逾時及子程序提早EOF。
- 驗證成功時恰有Master＋Room＋4 Workers六個服務程序；啟動失敗時沒有zombie、孤兒程序或Port殘留。
- 核對每個程序的FD白名單；特別驗證多留一個socketpair寫端會讓EOF測試失敗，測試必須能抓到這種錯誤。
- B01只完成啟動與基本失敗回收；SIGINT／SIGTERM、SERVER_SHUTDOWN、logger排空及總5秒期限仍由B06完成，不能提前把B06標DONE。

#### B02 Worker event loop與假Room

##### 依賴與連線資料

B02連線與事件迴圈可在B01的accept ADR／程序骨架、B03 IPC傳輸、A02 codec及A03 sendq到齊後開工。假Room的完整往返另需B03指定連線回覆。兩批都共用正式decoder、CRC、sendq與IPC。

每條連線由固定slot管理，至少保存`fd`、非0 `connection_id`、非0 `generation`、decoder、sendq、transport state、Room是否已綁定、session ID、player ID、最後request／input metadata、deadline欄位及`CLIENT_GONE`是否已送。epoll userdata使用slot index加generation或等價穩定token，不保存可能因array realloc失效的裸指標。slot重用先增加generation；用盡時永久停用該slot並回報，不回繞成舊身份。

Worker transport state至少分為ACCEPTED、WAIT_ROOM_JOIN、ACTIVE、CLOSING。Worker只驗證公開frame framing／CRC與可在傳輸層判定的版本／長度，Room負責session與遊戲業務；WELCOME只有Room成功配置後才可回Client。任何離線路徑都集中到一個idempotent close函式，保證epoll移除、FD關閉、queue／decoder釋放及最多一次`CLIENT_GONE`。

##### level-triggered epoll規則

1. listener ready時以`accept4(..., SOCK_NONBLOCK | SOCK_CLOEXEC)`循環到`EAGAIN`；`EINTR`重試，資源不足記錄並保留其他連線服務。
2. Client可讀時持續`recv`到`EAGAIN`、EOF、錯誤或本輪公平預算；每個slice交A02 decoder，完整合法frame逐筆經B03送Room，不能假設一次`recv`一frame。
3. Client可寫時只用A03 sendq flush；queue由空變非空才啟用`EPOLLOUT`，排空後立即停用，避免busy loop。`EINTR`重試、`EAGAIN`保留全部未送bytes，致命錯誤走統一close。
4. `EPOLLERR`、`EPOLLHUP`、`EPOLLRDHUP`先讀`SO_ERROR`並走統一close；同一事件同時可讀時仍不得造成double free或重複`CLIENT_GONE`。
5. listener、Client、Room IPC及control FD每輪都有有界工作量。正式實作前固定並測試每輪accept數、每連線read bytes／frame數、write bytes及IPC messages上限；初值屬可量測調整的工程參數，不得用無界while讓一條熱門連線餓死其他來源。

Worker不在Room回覆前合併帶request ID的INPUT。每個通過transport檢查的frame依序送Room；快照替換只發生在尚未開始送出的snapshot，可靠frame與已開始的TCP frame不可丟棄。完整timeout、rate limit與慢Client隔離在B05，但B02的queue從第一天就必須有界並把FULL結果顯式往上處理。

##### 最小假Room契約

假Room是測試fixture，使用真實B03 IPC及A01公開frame，不從`i_worker.c`走捷徑。它以固定seed／固定測資完成：接收HELLO後配置唯一測試session／player並回WELCOME；接收PING回PONG；接收INPUT回固定接受或拒絕ACK；依測試命令送固定SNAPSHOT模板；記錄且可斷言`CLIENT_GONE`。它不載入WAD、不改DOOM狀態、不判定移動／射擊、不宣稱35 Hz或100人遊戲成立。

同一測試必須能把假Room替換成C的Room adapter而不修改Worker API。測試至少建立跨兩個Worker的Client，驗證分片／合包、同FD值重用的舊generation、Client EOF、Room EOF、TCP queue EAGAIN、控制STOP喚醒，以及一條熱門連線不會讓另一條完全停止前進。

#### B03 IPC API、queue與Worker路由

##### 先交付給C的標頭

B03第一個可review批次是可獨立編譯的`i_ipc.h`、固定IPC bytes及fake channel測試，不等Worker完成。公開給C的是不含Client FD或引擎指標的message view／channel API。以下是實作時要提交review的完整函式契約；opaque struct的內部layout留在`i_ipc.c`，控制訊息type則在控制通道決策門通過後補入enum與固定測資：

```c
#include <stddef.h>
#include <stdint.h>

#define IPC_HEADER_SIZE        20u
#define IPC_MAX_PAYLOAD_SIZE  65536u
#define IPC_MAX_RECORD_SIZE   (IPC_HEADER_SIZE + IPC_MAX_PAYLOAD_SIZE)
#define IPC_FLAG_CLOSE_AFTER_SEND  0x0001u

typedef struct ipc_channel ipc_channel_t;

typedef enum ipc_result {
    IPC_OK = 0,
    IPC_AGAIN,
    IPC_EOF,
    IPC_INVALID,
    IPC_TRUNCATED,
    IPC_QUEUE_FULL,
    IPC_TOO_LARGE,
    IPC_SYSERR
} ipc_result_t;

typedef enum ipc_endpoint_role {
    IPC_ENDPOINT_WORKER = 1,
    IPC_ENDPOINT_ROOM = 2,
    IPC_ENDPOINT_CONTROL_MASTER = 3,
    IPC_ENDPOINT_CONTROL_CHILD = 4
} ipc_endpoint_role_t;

typedef enum ipc_queue_policy {
    IPC_QUEUE_RELIABLE = 0,
    IPC_QUEUE_REPLACE_PENDING_SNAPSHOT = 1
} ipc_queue_policy_t;

typedef struct ipc_header {
    uint16_t type;          /* decode後為host order */
    uint16_t flags;
    uint32_t payload_len;
    uint16_t worker_id;
    uint16_t reserved;
    uint32_t connection_id;
    uint32_t generation;
} ipc_header_t;

typedef struct ipc_message_view {
    ipc_header_t header;
    const uint8_t *payload;
    size_t payload_len;
} ipc_message_view_t;

typedef struct ipc_channel_config {
    ipc_endpoint_role_t role;
    uint16_t worker_id;
    uint32_t max_queued_messages;
    size_t max_queued_bytes;
} ipc_channel_config_t;

typedef struct ipc_channel_stats {
    uint64_t rx_records;
    uint64_t tx_records;
    uint64_t rx_bytes;
    uint64_t tx_bytes;
    uint64_t queue_full;
    uint64_t snapshots_replaced;
    uint32_t queued_messages;
    uint32_t peak_queued_messages;
    size_t queued_bytes;
    size_t peak_queued_bytes;
} ipc_channel_stats_t;

ipc_result_t ipc_encode(
    const ipc_message_view_t *message,
    uint8_t *dst,
    size_t dst_capacity,
    size_t *out_record_len);

ipc_result_t ipc_decode(
    ipc_endpoint_role_t receiver_role,
    const uint8_t *record,
    size_t record_len,
    ipc_message_view_t *out_message);

ipc_result_t ipc_channel_init(
    const ipc_channel_config_t *config,
    int owned_fd,
    ipc_channel_t **out_channel,
    int *out_errno);

ipc_result_t ipc_channel_recv(
    ipc_channel_t *channel,
    uint8_t *record_buffer,
    size_t record_capacity,
    ipc_message_view_t *out_message,
    int *out_errno);

ipc_result_t ipc_channel_enqueue(
    ipc_channel_t *channel,
    const ipc_message_view_t *message,
    ipc_queue_policy_t policy,
    int *out_errno);

ipc_result_t ipc_channel_flush(
    ipc_channel_t *channel,
    uint32_t message_budget,
    size_t byte_budget,
    int *out_errno);

ipc_result_t ipc_channel_get_stats(
    const ipc_channel_t *channel,
    ipc_channel_stats_t *out_stats);

int ipc_channel_fd(const ipc_channel_t *channel);
int ipc_channel_has_pending(const ipc_channel_t *channel);

void ipc_channel_close(ipc_channel_t **channel);
```

`ipc_channel_init`成功後接管`owned_fd`，失敗則呼叫端仍擁有FD；close接受NULL並把handle設回NULL。`ipc_decode`與`ipc_channel_recv`產生的view只在呼叫端提供的record buffer未被重用前有效；enqueue則在返回前編碼並複製完整record，不能保存呼叫端payload指標。`ipc_decode`依receiver role拒絕錯誤方向的type；`IPC_QUEUE_REPLACE_PENDING_SNAPSHOT`只接受內含公開SNAPSHOT的`ROOM_BROADCAST`，其他type使用此policy回`IPC_INVALID`。

`ipc_channel_fd`只借出Server內部IPC FD供Room／Worker加入poll或epoll，不轉移ownership，也不是Client TCP FD；無效handle回-1。`ipc_channel_has_pending`只回傳是否仍有待送record，讓呼叫端正確開關可寫事件。`SYSERR`透過可為NULL的`out_errno`複製errno；其他結果將其設0。`AGAIN`不是斷線；`EOF`只表示peer已關閉；`INVALID`／`TRUNCATED`／`TOO_LARGE`記錄有限metadata後關閉該IPC link，不能嘗試在seqpacket stream中繼續猜邊界。flush要求兩種budget皆大於0，達budget可回`IPC_OK`但queue仍非空，呼叫端以stats或後續可寫事件繼續。Room端與Worker端都使用同一實作與相同result語意。

##### seqpacket與queue規則

- 每個record明確編碼20-byte header與body；先驗證加總overflow、65,536-byte payload上限、flags／reserved及type方向，不cast成native struct。
- `reserved` 與未定義的 `flags` bit 必須為 0。只接受 `TO_CLIENT` 搭配完整公開 `ERROR` frame 設定 `IPC_FLAG_CLOSE_AFTER_SEND`。編碼及解碼皆驗證此限制。ERROR code 的選擇由 Room 負責。
- `sendmsg`成功必須是完整record；`EINTR`重試，`EAGAIN`保留整則queued record，短send或`EMSGSIZE`視為transport／設定錯誤，不把剩餘內容當TCP續送。
- `recvmsg`提供可容納65,556 bytes的buffer並檢查實際長度與`MSG_TRUNC`；header宣稱長度必須等於record實際長度。
- queue同時受「最多256則」與決策門選定的byte cap約束，任一先到即`IPC_QUEUE_FULL`。byte cap固定計算每則完整encoded record長度（header加payload），message cap另限制queue node數量；allocator額外成本不冒充精確值，改以Linux RSS與queue峰值測量記錄。
- 只有尚未交給`sendmsg`的舊`ROOM_BROADCAST` snapshot可被同Worker的新snapshot替換；`CLIENT_FRAME`、`CLIENT_GONE`、`TO_CLIENT`、STATS、STOP及可靠公開frame不可替換。seqpacket不存在半則queued record狀態。
- 初始化時設定並讀回socket buffer，但不得只因`getsockopt`數字看似足夠就宣稱最大record可用；必須實送最大record並測`EAGAIN`／`EMSGSIZE`。

##### 路由與session／self patch

Worker送`CLIENT_FRAME`與`CLIENT_GONE`時由本地slot填入worker／connection／generation。收到`TO_CLIENT`時先查三元組；找不到活slot或generation不符就丟棄並計數。B03指定連線回覆批次先驗證這條路徑，包含WELCOME、PING／PONG及INPUT／ACK。

Room 決定以 `ROOM_FULL`、`WAD_MISMATCH`、`SESSION_MISMATCH` 或 `MATCH_IN_PROGRESS` 結束連線時，以原 route 送出 `TO_CLIENT`，放入完整公開 `ERROR` 並設 `IPC_FLAG_CLOSE_AFTER_SEND`。新連線在 COUNTDOWN／RUNNING 送 `HELLO` 時，Room 回 `MATCH_IN_PROGRESS`，維持既有房間狀態且不配置 session 或玩家名額。

Worker 核對 route 後把 `ERROR` 排到 TCP sendq 尾端，進入 `CLOSING`。此後停止轉送該連線的新請求，也不再加入後續回覆或快照。既有待送 frame 保持原順序，短寫／`EAGAIN` 依原 offset 續送。從 `ERROR` 成功入列起使用 Worker 的固定、有界 monotonic 送出期限。可寫事件及部分送出都不延長期限。當 `ERROR` 的最後一個 byte 交給本機 TCP 後立即關閉，不等待 Client 的回覆。逾時、TCP sendq 滿或 socket 不可恢復的錯誤也走統一 close。Worker 依下方通知規則送 `CLIENT_GONE`，未配置 session 時填 0。B03 以可控制的時鐘及送出期限驗證此路徑，B05 將其納入 Worker 的期限管理。

B／C待審的加入取消規則見`02_architecture_interfaces.md`。Worker要追蹤HELLO是否已成功排入該IPC channel，即使尚未取得session，也要在Client斷線、join reply逾時或WELCOME送不出去時清理。若HELLO已排入，`CLIENT_GONE`依同一channel FIFO跟在HELLO之後，已知session時填非0，未知時填0。可靠通知無法入列時關閉該Worker資料channel，由Room的EOF路徑清理。

Worker只有在驗證Room回傳的WELCOME與路由一致後，才把session ID與player ID綁到該slot。`ROOM_BROADCAST`模板必須符合Header session=0；SNAPSHOT模板的self_id必須為65,535。Worker為每個ACTIVE Client複製模板，填公開Header session、該玩家self_id及`self_last_processed_seq`等個別欄位，再用A02 encoder依A01契約重算長度與CRC後交A03 TCP sendq；不能在共享buffer原地改一次後送所有人，也不能把私有模板直接送上TCP。

Worker遇Room資料EOF立即停止accept與新業務，再走B06的有界控制等待。Room遇Worker資料EOF時由B的API回`IPC_EOF`，C在B04清除該Worker session。B03驗證事件回報，B04驗證實際session清理。queue full、無效Room訊息和socket錯誤測試須核對隔離範圍與可靠訊息的失敗結果。

#### 第三階段測試矩陣

| 層次 | 必測案例 | 證據 |
| --- | --- | --- |
| B01 config／程序 | 合法最小／正式config、未知／重複／越界值、listen／socketpair／fork失敗、READY／FATAL／逾時、6 PID、FD白名單、Port重啟 | Linux命令、exit code、PID／FD清單；不得只貼預期輸出 |
| B02 TCP／epoll | 逐byte、合包、多frame、EINTR／EAGAIN、半關閉、accept burst、slot重用、double event、sendq滿、公平預算、至少兩Worker接線 | 自動測試結果與每Worker接受／收送計數；不宣稱真Room結果 |
| B03 codec／transport | 各type固定bytes、錯誤type／方向／flags／reserved／長度、最大record、`MSG_TRUNC`、EOF、`EMSGSIZE`、queue message／byte cap、snapshot替換、可靠訊息不丟 | golden bytes、Linux seqpacket spike、sanitizer與queue峰值 |
| B03路由／fanout | 舊generation、未知connection、WELCOME綁定、兩Worker同時廣播、各Client session／self／last sequence、CRC重算、模板不被污染 | Client端以A02重新解碼每個frame並比對固定預期 |
| B03 拒絕後關線 | 旗標的合法與非法固定 records。舊 generation 無法關閉新連線。短寫／EAGAIN 後仍依序送完 ERROR，sendq 滿、socket 錯誤或到期時關閉 | 正常路徑在 EOF 前解出完整 ERROR。各關線路徑至多送一次 CLIENT_GONE，加入前的 session 為 0。慢接收端的關閉不影響同 Worker 其他 Client |

測試需在Linux執行；Windows只可做文件與純資料檢查，不能作為epoll、fork或`SOCK_SEQPACKET`通過證據。可用ASan／UBSan驗證單元與短期多程序測試，但fork failure injection、`/proc` FD核對及真socket buffer行為仍須保存實際Linux結果。

#### 第三階段完成門檻

1. accept、control readiness及IPC byte cap三個決策門都有ADR／測試證據，架構文件與程式採同一答案。
2. B01、B02、B03各自有Task ID、限定檔案、依賴、正常與異常路徑、Linux命令及結果；沒有把B05／B06／B07或C的B04成果提前算入。
3. `i_ipc.h`及固定測資經C review；C可只用該API編譯Room adapter，且不存取Client TCP FD。
4. 至少兩個Worker實際接收Client，假Room往返成功；最大IPC record、截斷、EOF、queue滿及舊generation測試通過。
5. 每個Client取得自己的session／self資料且CRC可由A02重新驗證；共享模板未被前一個Client的patch污染。
6. B能從Master入口導讀fork／FD關閉，從epoll事件導讀TCP partial I/O，再從IPC route導讀正常回覆與舊generation拒絕；非作者review及主責理解驗收前維持REVIEW，不標DONE。

### 第四階段 真 Room 整合與可靠性

C完成B04之前，B使用假Room驗證Worker、timeout、queue與IPC，不把假資料當作真實遊戲結果。B04整合時由C主責修改`d_room.*`，B審查事件、路由與失敗契約，只修改自己擁有的IPC／Worker／Master模組。C不直接操作Client TCP FD，B也不在Worker複製Room遊戲規則。

| 任務 | 前置條件 | B 的完成重點 | 最低驗證 |
| --- | --- | --- | --- |
| B04（C主責、B審查） | B02、B03、C03、C08 | 確認C只用`i_ipc.h`分派事件；審查route、session／self模板、EOF、queue-full與STOP，不代寫遊戲DTO | 至少兩Worker的加入／PING／INPUT／snapshot／斷線經真Room；35 Hz不被IPC flood餓死；Room不碰Client FD |
| B05 | 早期slice：B02、B03、A03 time／sendq；最終：另需B04 | monotonic deadline、心跳、HELLO／frame timeout、per-connection限流、TCP／IPC背壓 | slowloris、6秒失聯、持續超額及慢Client都只隔離正確範圍；其他連線與Room tick仍前進 |
| B06 | 早期slice：B01至B03、A03 logger；最終：另需B04的STOP處理 | SIGINT／SIGTERM通知、STOP、SERVER_SHUTDOWN、waitpid、FD與logger有期限關閉 | 重複signal與子程序卡住時仍在總5秒內回收；無zombie、Port可重用；signal handler不寫log、free或join |
| B07 | B04、B05、B06 | Worker故障隔離、Room故障轉整場關閉、STATS上報與Master回收 | 單Worker退出只移除其session；Room退出觸發B06；其餘Worker玩家繼續，沒有幽靈玩家或舊generation誤路由 |

#### 第四階段review門

| 契約 | 必要review | 未通過前限制 |
| --- | --- | --- |
| B04事件／EOF／queue-full矩陣 | C提出Room handler與測試，B審IPC結果、route及backpressure | C可用固定DTO做adapter測試，但不可宣稱真Room整合完成 |
| B05限流與2秒request timeout責任 | B提出Server數值；A／D確認Client正常流量、PING及request timer；C確認Room可承受 | 可實作計時器與注入測試，不把數值視為跨模組固定契約 |
| B06 shutdown reason、grace與5秒時間線 | B提出；C確認Room STOPPING／logger；A／D確認Client收到或收不到通知時的行為 | 可用stub children測Master，不把B06標DONE |
| B07故障與STATS語意 | B提出Master／Worker部分，C確認Room session清理及counter消費 | 可注入Worker EOF，不宣稱其他玩家已在真Room繼續 |

review意見若改動公開opcode／Body、IPC type或既有2／3／6秒協定值，必須先同步`03_protocol_v1.md`、`02_architecture_interfaces.md`及測試，不得只改某一端程式。以下數值是待review的工程預設，不是已取得A／C／D同意的課程要求。

#### B04真Room接線的B端審查契約

##### Room event來源與分派

Room event loop同時等待四個Worker資料channel與自己的Master control channel。C透過`ipc_channel_fd`加入poll／epoll，透過`ipc_channel_recv`、`enqueue`、`flush`及`has_pending`處理資料，不讀`ipc_channel_t`內部、不自行呼叫`recvmsg`／`sendmsg`。B審查下列固定分派：

| 事件 | Room必做 | B審查重點 |
| --- | --- | --- |
| `CLIENT_FRAME` HELLO | 驗證route尚未綁定、公開session=0、WAD／狀態／容量。允許時配置 session 與 player，依原 route 回 `TO_CLIENT` WELCOME。要求拒絕並關閉時，依原 route 回帶 `IPC_FLAG_CLOSE_AFTER_SEND` 的 `TO_CLIENT` ERROR | Worker 依 IPC header 的 route 驗證，並負責實際送出及關閉。WELCOME 前不自行配置 session |
| `CLIENT_FRAME` PING | 完成session／狀態驗證，原樣回PONG | 仍走Room端到端路徑，不由Worker短路；PONG保持request ID與8-byte值 |
| `CLIENT_FRAME` READY／INPUT／LEAVE等 | decode Body、驗證session與phase，呼叫C的`room_on_*`／遊戲DTO，逐請求回ACK／ERROR | 一個合法request有明確回覆；Worker不合併帶request ID的INPUT |
| `CLIENT_GONE` | 先比對完整route。session非0再比對session。session為0依加入取消契約清掉同route已占用的名額 | 包含尚未取得WELCOME的斷線。route不符、重複GONE或EOF不重複釋放 |
| `STATS` | 驗證`worker_id`等於收到record的channel所屬Worker，`connection_id`與`generation`皆為0，再保存counter | 驗證Worker 0及非0 Worker都能正常上報 |
| control `STOP` | 進入STOPPING，停止接受新業務與產生新tick／snapshot，走C的資源及logger關閉 | STOP不混入Worker資料channel；重複STOP idempotent |
| Worker channel `IPC_EOF`／fatal | 一次清除該worker全部session，丟棄該channel待送資料並標DEAD | 其他worker channel及Room tick繼續；不以FD值判定玩家 |

Room收到完整`CLIENT_FRAME`後仍要做Body schema、direction、session、phase與遊戲值驗證；Worker完成CRC不代表業務合法。所有回覆以`TO_CLIENT`帶原route，所有共用快照以每個仍ACTIVE的Worker一則`ROOM_BROADCAST`模板送出，不在Room逐Client迴圈。模板的公開Header session固定0，SNAPSHOT self欄位使用私有sentinel，由Worker依第三階段契約patch。

##### Room公平性與輸出失敗

初始公平預算建議為每個Worker每輪最多64則、全部Worker合計最多256則；每批後重新讀`CLOCK_MONOTONIC`，已到期的35 Hz tic優先於繼續清IPC backlog。這是profiling前的工程預設，C可提出調整，但必須保存數值、理由及tick延遲結果，不能用無界drain餓死模擬。

Room→Worker的pending snapshot只依B03規則替換舊snapshot。可靠`TO_CLIENT`或其他不可替換record若遇queue full，Room不能靜默丟棄；將該Worker channel標為失效、關閉link並以同一idempotent路徑清除該Worker session。單一Worker失效不得停止其他Worker；Room自己的control channel失效則視為無法安全受Master管理，記錄原因後退出，Master由`waitpid`觀察並由B07觸發整場關閉。

B04整合測試至少使用兩個Worker各一名Client，完成HELLO→WELCOME→READY→MATCH_START→INPUT／ACK→PING／PONG→SNAPSHOT→一方斷線。另用固定同步點讓Room在配置後延遲WELCOME，驗證Client先斷線或join逾時後名額回收、同slot新generation可加入、舊WELCOME無法誤送。涵蓋Room拒絕HELLO、重複GONE、Worker EOF與輸出queue滿。正常流程比對session／self／CRC。IPC高負載時記錄tick遲到及積欠，確認停止輸入壓力後可恢復。

#### B05 timeout、限流與背壓

##### monotonic deadline狀態

所有deadline使用A03的`dnet_now_ns`／`dnet_deadline_after_ms`，不使用wall clock。每條連線至少保存`accepted_ns`、`hello_deadline_ns`、`join_reply_deadline_ns`、`frame_deadline_ns`、`last_admitted_frame_ns`、`ipc_pause_started_ns`與rate bucket狀態。

| 計時 | 起點 | 清除／重設 | 到期處理 |
| --- | --- | --- | --- |
| HELLO 3秒 | `accept4`成功當下 | 完整合法HELLO成功enqueue至Room後清除並進WAIT_ROOM_JOIN；收到bytes不延長 | 若尚未完成合法HELLO，關閉Client；能安全編碼時可先回timeout ERROR，但不為等ERROR超過deadline |
| join回覆2秒 | HELLO成功enqueue至Room當下 | 收到同route WELCOME或ERROR後清除 | 關閉Client並記Room reply timeout；不得由Worker偽造WELCOME或業務ERROR |
| 單一frame 3秒 | 該frame第一個byte被`recv`讀入的monotonic時間 | 取出完整frame後清除。依`NEED_MORE`與`buffered_bytes`判定半包。同一批完成舊frame又留下新半frame時，以該批接收時間起算新期限 | 後續零星bytes不延長，半frame到期則關閉Client |
| 活動6秒 | HELLO成功後以最近一個admitted frame時間計算 | frame通過CRC、Body、direction、session／state及rate limiter才更新；錯誤或被限流frame不更新 | 送一次`CLIENT_GONE`並關閉；Client的6秒PONG判定仍由A／D實作 |
| Client 請求期限（按 opcode 待定） | B 提出各訊息的起算點 | A／C／D 核對回覆配對及晚到 ACK | 現行 v1 一般請求為 2 秒。A／D 管理 Client 計時，Worker 保持 request ID 並量測 Room 回覆，不自行偽造業務結果 |

公平預算耗盡且decoder仍存有待處理資料時，把該連線排到下一輪可執行工作，先處理同一recv批次的完框或半包判定，再等待新的`EPOLLIN`。PING每2秒由Client產生並經Room回PONG。IPC high-water暫停`EPOLLIN`時仍檢查絕對deadline，關閉時若有本地背壓則記錄為診斷原因。

##### per-connection限流工程預設

各連線分開計額，LAN上共用同一IP的Client各有額度。以下計時均使用`CLOCK_MONOTONIC`。

| 類別 | sustained rate | burst | 超額處理 |
| --- | --- | --- | --- |
| 所有Client→Server frame總量 | 100 frames/s | 200 | 不送Room；受限回`RATE_LIMIT`並計數 |
| INPUT | 滾動1秒最多70筆 | 與70筆上限共用，不另加burst | 超額回`RATE_LIMIT`政策，不送Room |
| PING | 2 frames/s | 4 | 超額不送Room |
| Client→Server完整frame總bytes | 16 KiB/s | 16 KiB | 以含24-byte Header的實際長度扣額度，超額不送Room |

皆在通過外層驗證後、送往Room前檢查。除INPUT以固定容量的時間戳記錄維持滾動上限外，其餘採token bucket。同一frame只計一次拒絕；以既有request ID進行有界錯誤回覆。Worker仍受B02每輪read byte預算約束。附加門檻均屬待審工程預設，既有70筆上限沿用protocol v1。

HELLO、READY與LEAVE仍由狀態機限制次數，不因總bucket有token就允許重複。每連線最多每秒送一則`RATE_LIMIT` ERROR，避免錯誤放大；其餘超額只計數。任意10秒窗口累積20次限流拒絕就關閉連線。門檻定稿前分別驗證正常35 Hz負載與卡頓尖峰，分工和對端見[跨組驗收](cross_team_integration.md#b05每條連線的流量與等待時間abcd)。

##### 背壓矩陣

| 壓力點 | 第一動作 | 持續／滿載政策 | 隔離範圍 |
| --- | --- | --- | --- |
| 單一Client TCP sendq | 先替換尚未開始的舊SNAPSHOT，可靠frame保持順序 | 新snapshot仍放不下或可靠framepush為FULL時，不保證ERROR／SERVER_SHUTDOWN送達，直接走Client close＋一次`CLIENT_GONE` | 只限該Client；同Worker其他Client繼續 |
| Worker→Room IPC queue | 75% message或byte high-water時暫停本Worker Client的`EPOLLIN`，仍flush IPC、處理TCP write及control；兩項皆低於50%才恢復 | 可靠record無法入列或2秒沒有送出任何手頭record時，關閉該資料channel並清理本Worker Client | 最多單一Worker；Room靠EOF清理 |
| Room→Worker IPC queue | 先替換未開始的pending snapshot，Room繼續處理其他Worker及tick | 可靠record FULL、無法執行規定的快照替換或2秒無進展即關閉該Worker link，C清其session | 單一Worker |
| logger queue | 依11_logging做level drop／降級 | 不阻塞網路或Room tick | 只影響日誌完整度，不改遊戲結果 |

兩個IPC發送方向各自計時。從queue第一次非空起算，每成功送出一則完整record重設，queue排空即清除計時。`EAGAIN`、新enqueue及替換快照均不算有進展。即使流量超過2秒維持在high-water，只要持續有進展且未到可靠record的容量上限，就保持暫停與排空。記錄隔離原因、route、queue峰值及pause時間。測試要分開驗證「持續暫停但有進展」與「整整2秒無進展」，以及同Worker的正常Client仍可取得ACK／snapshot。

#### B06五秒安全關閉

##### 狀態與絕對deadline

Master使用`RUNNING -> STOP_REQUESTED -> GRACE_DRAIN -> TERM_REMAINING -> KILL_REMAINING -> REAPED`。`t0`是Master主迴圈首次接受操作員關閉請求或判定Room故障的monotonic時間。重複事件可推進階段，原本的`t0`與最晚期限保持有效。signal handler只更新有界的`sig_atomic_t`通知狀態並寫self-pipe。Socket、logger、kill與waitpid由主迴圈操作。

| 相對時間 | Master | Worker | Room |
| --- | --- | --- | --- |
| `t=0` | 進STOP_REQUESTED。以獨立control channel發送原因與`t0+1000 ms`絕對排空期限，關閉自己不再需要的listener副本 | 收到STOP即停止accept與新業務。仍在期限內且已有session時，依STOP原因盡力enqueue `SERVER_SHUTDOWN` | 收到STOP後進STOPPING。完成當前handler，停止新tick、snapshot與業務 |
| `0至1000 ms` | 以`waitpid(WNOHANG)`回收，重試尚未送出的control STOP | 依連線順序排空現有TCP queue與最後的SERVER_SHUTDOWN。處理write與control，停止新增普通TCP回覆且無需等待Client ACK | 依剩餘期限處理既有IPC queue，然後關閉Worker channels與遊戲資源。已進STOPPING的Worker可丟棄遲到的業務回覆 |
| `1000 ms` | 進GRACE_DRAIN後段 | 無論通知是否送達都關閉Client與IPC；呼叫`n_log_close`，timeout取不超過2秒且不跨Master hard deadline | 關IPC並以相同logger規則退出 |
| `3000 ms` | 對仍存活child送SIGTERM，標TERM_REMAINING | 不適用 | 不適用 |
| `4000 ms` | 對仍存活child送SIGKILL，標KILL_REMAINING | 不適用 | 不適用 |
| `4500至5000 ms` | 完成最後`waitpid`；以剩餘時間（最多2秒）關Master logger；關self-pipe／control／listener，產生exit status | 已由正常退出或OS回收 | 已由正常退出或OS回收 |

上述是hard-deadline設計，實作不得假設每個階段一定耗滿。正常路徑若子程序早退，Master立即reap並提早關logger；強制路徑若剩餘不足2秒，Master將實際剩餘時間傳給`n_log_close`，接受尾端log未排空，不為保log突破5秒。各子程序logger並行關閉，不能由Master逐一等待2秒相加成12秒以上。

shutdown reason提案為1 `OPERATOR_REQUEST`、2 `ROOM_FAILED`、3 `INTERNAL_FAILURE`。Master透過私有STOP提供原因與絕對排空期限，Worker以封包入列時的剩餘毫秒填公開`grace_ms`，上限1000，期限已到就直接關連線。`grace_ms`是排空提示，Client收到時可能已耗掉一部分。通過A／C／D review後同步公開enum及黃金測資。TCP queue已滿或Client不讀時，期限內盡力送出並記錄實際送達證據或EOF。

Worker同輪同時收到控制通知與Room資料EOF時先處理control。若資料EOF先到，Worker立即停止accept及新業務，保留控制FD和TCP可寫事件，最多等待1秒讓Master送STOP。收到後仍用Master的絕對排空期限。若控制EOF或等待逾時，Worker直接關Client並退出，交由Master回收。這也涵蓋Room仍健康但主動隔離單一Worker資料channel的情況。進入STOPPING後再看到Room EOF，不覆蓋既有關閉原因或重啟計時。

Master觀察到第二次SIGINT／SIGTERM可提早送TERM，第三次可提早送KILL。標準signal可能合併，驗收重複signal時逐次確認Master已消費通知。control queue滿或child control EOF時，該child留在待終止集合。退出碼優先序提案為強制KILL／內部失敗4、Room意外退出3、啟動／config失敗2、正常0；實際常數由`i_server.h`與啟動器測試對照。

B06可以先用stub Worker／Room與故障注入做到REVIEW；只有真Room能處理STOP、所有程序logger及FD都在5秒內完成，T14才可讓B06進DONE。

#### B07程序故障與STATS

##### 故障矩陣

| 事件 | Master動作 | Room／Worker動作 | 整體結果 |
| --- | --- | --- | --- |
| Worker正常或異常退出，Master不在STOPPING | `waitpid`一次、標該worker DEAD、關control、不重啟 | Room由對應IPC EOF idempotent清除該worker全部session；其他Worker不受影響 | 降為較少Worker繼續服務，記錄exit／signal |
| Room看到Worker IPC corruption／持續queue失效 | Worker端或Room端關閉link；Master最終由child exit／control狀態得知 | C走同一`worker_mark_dead`清理，重複EOF不重複移除 | 等同Worker故障，不停止全場 |
| Room意外退出／Room control EOF | Master標reason `ROOM_FAILED`並進B06 STOP_REQUESTED | Worker收到STOP後在grace內通知Client；不得繼續獨立世界 | 整場在總5秒內停止 |
| shutdown期間任何child退出 | 正常reap並從待終止集合移除 | 不觸發新的故障廣播或第二輪清理 | 原B06時間線繼續 |
| Master失去單一control channel但child仍在 | Worker child先SIGTERM，1秒仍存活則SIGKILL並`waitpid`；Room child則立即以ROOM_FAILED進B06整場時間線 | Worker data channel EOF走相同idempotent session清理；Room不再可管理時其他Worker停止 | 無無主child或幽靈session；單Worker control故障不停止其他Worker |

Master的SIGCHLD與Room的IPC EOF是兩個觀察，不要求到達順序。Master的child table與C的worker state都使用ALIVE／DEAD單向轉移；重複通知只增加diagnostic counter，不重複close、free、扣玩家或產生擊殺。第一版不重啟Worker，因此不重用同一worker epoch；若未來增加重啟，必須另加跨程序epoch後重新設計，不能只把generation歸零。

##### STATS語意

每個ALIVE Worker以`CLOCK_MONOTONIC`每秒取樣。STATS的`worker_id`等於該channel所屬Worker，`connection_id`及`generation`為0。Body保留connections、rx_frames、tx_frames、queued_bytes。counter採飽和`uint64_t`，connections與queued_bytes是即時量。資料queue非空時略過該次上報並計數，下一筆累計counter涵蓋差量，避免監測資料占用可靠遊戲操作的容量。已排入的STATS維持FIFO。若存活Worker降為0，Master以`INTERNAL_FAILURE`走B06，此行為與B／C一起審閱。

Room收到某Worker第一筆sample時建立baseline，rx／tx delta記0；後續以目前值減前值。若目前counter小於前值，視為不合法reset／corruption，該次delta為0並記WARN，不做無號下溢。Worker DEAD時移除baseline並輸出最後已知值；STATS遺失不影響遊戲判定，也不能當作session數的唯一真相。queue壓力與每秒摘要同時保留Worker本地原始counter及Room彙總，不能把logger written數當網路吞吐。

B07測試在至少兩個Worker各有ACTIVE玩家時，以SIGKILL終止其中一個：Master必須reap，Room只清其session，其他玩家至少持續30秒取得INPUT_ACK與遞增snapshot tick，且不存在被清玩家或舊route。另獨立終止Room，確認所有Worker不建立各自世界、Client收到通知或在grace後EOF、全部程序於B06期限內回收。測試也要交換SIGCHLD／IPC EOF順序、重複注入EOF及提供STATS counter下降值。

#### 第四階段測試與完成門檻

| 任務 | 必測案例 | DONE證據 |
| --- | --- | --- |
| B04 | 兩Worker真Room主流程、PING經Room、重複GONE、舊route、IPC flood、輸出queue full | C的Room測試＋B的Worker整合檢查；35／10 Hz實測與各Client CRC／self比對 |
| B05 | HELLO 3秒、第一byte後3秒slowloris、合法活動6秒、限流burst／持續超額、TCP慢讀、雙向IPC high／low water及2秒hard deadline | T11／T12命令、隔離範圍、其他Client進度、queue峰值與無無界記憶體增長 |
| B06 | SIGINT、SIGTERM、連續兩／三次signal、control滿／EOF、child忽略STOP、logger阻塞／逾時、SIGKILL升級、同Port重啟 | T14 monotonic時間線、exit status、PID／FD／Port清單；總時間不超過5秒 |
| B07 | Worker SIGKILL、Room SIGKILL、SIGCHLD／EOF反序與重複、STATS首筆／差量／下降／dead worker | T13／T20；存活玩家30秒進度、session清單與Master waitpid證據 |

B04由C主責且須由C完成原碼導讀；B只對IPC／Worker review結果負責，不代替C宣稱理解。B05／B06／B07在未取得非作者review、B的正常／異常路徑導讀及上述Linux證據前保持REVIEW。假Room、Windows文件檢查或單一Worker測試均不足以標DONE。

## 當前關鍵路徑

```text
A01 -> A07早期測試骨架 -> A02通過protocol測試 -> A03最小庫 -> A07假Server -> A04／D02早期互通
A01 -> B03早期IPC標頭／固定測資 -> C03／B04 adapter的固定DTO測試
B01 socketpair規則 + B03早期IPC標頭 -> B03 IPC transport（首批正式 socket 驗收）
B01 + B03 IPC transport + A02 + A03 sendq -> B02連線與事件迴圈
B02連線與事件迴圈 -> B03指定連線回覆 -> B02假Room驗收 -> B03廣播扇出
B02 + B03 + A03(time／sendq) -> B05早期timeout／背壓
B02 + B03 + C03 + C08 -> B04(C) -> B05最終驗收
B01 + B02 + B03 + A03(logger) -> B06早期stub驗證；B04 -> B06最終STOP驗收
B04 + B05 + B06 -> B07
A03 + 各模組來源清單 -> A07最終建置整合
```

A／D先走公開協定、最小共用庫與假Server。C同步取得B03早期IPC標頭及測資。完整logger、正式建置及跨Worker整合分別保留驗收。B04真Room最先採證的是兩人同房、伺服器裁定射擊、Client看到結果及斷線清理，再依10、50、100人逐步擴展。若兩人閉環尚未通過，整合先修該流程並用實測更新排程風險。

## 仍待團隊確認的開發事項

下列項目尚未定案，不應由單一模組自行選擇：

1. 多Worker的accept分配方式。B在B01／B02前以Linux spike比較共享listen配合EPOLLEXCLUSIVE、SO_REUSEPORT或Master傳FD，再記錄選擇與證據。
2. Master與各子程序的獨立控制通道要採用何種READY／FATAL／STOP record與啟動逾時。B提出、C確認Room接入後同步架構文件。
3. IPC除256則外的每方向byte cap。B先驗證65,556-byte seqpacket record與實際RSS，C確認Room可接受的背壓語意後定案。
4. B04在IPC EOF／queue full時採單Client、單Worker或整場隔離的矩陣。C確認session／Room loop，B確認transport，可靠record不得靜默丟棄。
5. B05 依訊息用途定義期限。B 提出計時起點、回覆配對、晚到 ACK 與逾時動作，由 A／D 核對 Client 行為、C 核對 Room 負載。限流數字用正常尖峰驗證。
6. B06的SERVER_SHUTDOWN reason、絕對排空期限映射成`grace_ms`的方式、重複signal與exit status。B提出，A／C／D review後同步公開enum／黃金測資。
7. B07的1秒STATS sample、counter reset／下降及SIGCHLD與IPC EOF重複通知語意。B與C共同確認後凍結。
8. 實名owner、reviewer、共同Linux環境與每日可投入時間仍須回填，否則日期只能視為目標而非承諾。

## 每項任務的交付節奏

每個任務保持可審查範圍。依[協作流程](../../07_ai_collaboration.md#開始一項任務)核准計畫、驗證並交接；正式任務狀態以任務板為準。

任務先在 `b` 開發，經檢查、至少一位非作者review與B的原碼導讀後，才提出合併 `b -> main-dev` 的人工確認。push、PR與merge分別依協作規則取得授權；不直接提交到 `main` 或 `main-dev`。

## B 的理解與報告準備

B 每完成一小批程式，都要能從入口追到結果，不能只交付可執行檔。至少要能解釋：

- TCP半個Header、合包與部分send如何不破壞framing。
- CRC覆蓋哪些bytes，以及為何CRC不是認證或加密。
- fork後各程序保留與關閉哪些FD，logger為何必須在fork後初始化。
- `connection_id + generation` 如何避免slot或FD重用造成錯誤路由。
- 慢Client、滿send queue、IPC EOF、Worker退出與SIGINT時的資源清理。
- `libdnet.a` 如何同時被Server、A的loadgen與D的圖形Client使用，又不依賴Room遊戲邏輯。

每日保留至少30分鐘閱讀diff、追呼叫流程與重現一個測試。任務即使測試通過，在B尚不能說明主要函式、資料結構、OS機制、資源生命週期及錯誤案例前，狀態仍保持REVIEW。

## 時程風險與門檻

原排程預期12月9日前已推進A01至A03、A07早期骨架及B02／B03。這些 B 任務的實際進度依正式任務板與交付證據。團隊回填可投入時間後，先驗證兩人連線、Server裁定射擊及假／真快照呈現，再擴至10人、50人與100人。

12月13日仍作為新增功能結束目標，12月14日進行穩定版驗證，12月15日完成個人導讀，12月16日與17日演練，12月18日報告。若前置門檻未通過，必須公開記錄阻礙與調整，不得把只有連線或座標廣播的版本稱為百人DOOM射擊完成。
