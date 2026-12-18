# B 接續工作與跨組確認

2026-12-18 核對 GitHub，遠端 `main-dev` 位於 `449db4e`（本文件的原始程式比對基準為 `c9cad7c`）。B01 啟動批次（#21）、B03 標頭與固定測資（#23）、C03 房間狀態機（#24）、D03 READY／倒數接線（#25）已合併。**B03 正式 IPC 資料通道首批已由 [#32](https://github.com/AndyGodManofRed/doom_network/pull/32) 合併（`a584e06`）。** 六項問題的回覆集中在 [PR #30](https://github.com/AndyGodManofRed/doom_network/pull/30)。以下記錄開工順序與交接檢查點，正式任務狀態由任務板維護人更新。[B01 交接](tasks/B01.md) · [B03 任務紀錄](tasks/B03.md) · [任務板](../../08_decisions_tasks.md)

已合併：A 的 loadgen／launcher Logging（[#22](https://github.com/AndyGodManofRed/doom_network/pull/22)）與大廳 PING、每秒流量統計及 READY_ACK 失敗處理（[#33](https://github.com/AndyGodManofRed/doom_network/pull/33)），C02 固定世界規則（[#27](https://github.com/AndyGodManofRed/doom_network/pull/27)），C05–C09 與 B04a（[#31](https://github.com/AndyGodManofRed/doom_network/pull/31)），D04（[#28](https://github.com/AndyGodManofRed/doom_network/pull/28)）及 D05（[#34](https://github.com/AndyGodManofRed/doom_network/pull/34)）。審查中：C 的 B04b b1（[#35](https://github.com/AndyGodManofRed/doom_network/pull/35)）、D07（[#36](https://github.com/AndyGodManofRed/doom_network/pull/36)）。共同測試需記錄實際版本、對端與驗收結果。

| 順序 | 工作 | 開工條件與交付 |
| --- | --- | --- |
| 1 | B03 正式 IPC 傳輸 | 首批已合併：非阻塞通道、待送佇列、錯誤與雙向 EOF 回報。真 Room 接線驗收依 B04。 |
| 2 | B02 Worker 連線表與事件迴圈 | 以 B01、A02、A03 sendq 和 B03 傳輸接上共用 listener、accept／epoll、封包解析及連線狀態。B 已核准 v1.1 首批範圍（連線表、TCP 接收、HELLO 轉送與加入取消），任務紀錄隨 B02 實作 PR 提交。A 已確認共用 listener 的量測足以接續 B02，正式 Worker 接上後再用 100 個 bot 重跑。 |
| 3 | B03 指定連線回覆 | 有 B02 連線表後，用 Worker、connection ID 與 generation 將回覆送回原連線，驗證舊 generation 和加入取消。 |
| 4 | B02 假 Room 驗收 | 至少兩個 Worker 使用正式 TCP codec 與 IPC 跑通請求和回覆。 |
| 5 | B03 跨 Worker 廣播 | 假 Room 往返通過後，驗證快照扇出、各 Client 的 session／self 及 CRC。 |
| 6 | B04 真 Room 整合 | C 負責 Room 接線，B 審查 IPC 與 Worker 路由。C 可先用固定資料驗證接線，完整驗收需 B02、B03、C03、C08。 |
| 後續 | B05、B06、B07 | B05 早期逾時與佇列測試、B06 stub 子程序關閉可在各自前置到齊後進行。B05 真 Room 驗收及 B06 正式 STOP 依賴 B04。B07 依賴 B04、B05、B06。 |
| 配合整合 | A07 正式建置 | B 統一 Makefile、共用函式庫與測試入口。隨 A／C／D 模組交付核對目標、來源檔和啟動參數。 |

## 跨組決議、待確認事項與驗收

以下以 `main-dev@c9cad7c` 為原碼基準。v1 已規定的封包與時限沿用[公開協定](../../03_protocol_v1.md)。下表列出這次要一起決定的實作方式。六項提案統一回覆在 [PR #30](https://github.com/AndyGodManofRed/doom_network/pull/30)。共享契約由團隊指定的架構負責人核准，並把結論與審查連結補入[決策紀錄](../../08_decisions_tasks.md)。

### 請各主責逐項回覆

請引用項目編號，寫明「同意」或「需調整」及替代做法，再附能交付的版本或預計時間。已有測試時，附命令、結果及使用的對端（測試替身或真實程序）。請核對下表的既有回覆，並補上各列待確認的細節。A 請看 3–6，B、C 請看 1–6，D 請看 3–6，並一起核對第 2 項的玩家端行為。

| 編號與時點 | 請誰回覆 | 要決定的事情 | 回覆與證據 |
| --- | --- | --- | --- |
| 1．B03 傳輸前 | B、C | 每方向 256 則／256 KiB、快照替換、可靠訊息滿載及雙向 EOF 處理能否採用？ | B 獲授權核准本批契約，以 C 確認 Room 端行為為前提。[C 附三項條件同意](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7789058633)。`ipc_channel_recv` 已確認對錯誤 Worker ID 回 `IPC_INVALID`。通道 API 與獨立真 socket 驗證已隨 [#32](https://github.com/AndyGodManofRed/doom_network/pull/32) 合併，真 Room 接線待 B04。 |
| 2．B02／B04 接線前 | B、C | 是否採用下列 FD 交接、控制訊息、加入取消、拒絕後關線與回覆順序？C03 的輸出如何交給 B？ | [C 同意分工與啟動流程](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7791251362)。B 已選定由 Worker 送完 `LEAVE_ACK` 再關線；C 已確認。B04a 的 WELCOME 固定測資成果見 [#31](https://github.com/AndyGodManofRed/doom_network/pull/31)。B04b 負責離線時移除世界角色，不計擊殺；C08 核對快照省略離線者。 |
| 3．接入 B05 前 | A、B、C、D | 能否在大廳及倒數維持心跳、按請求配對回覆，並通過延遲開始與正常尖峰測試？ | A 的大廳心跳（從 WELCOME 起每 2 秒 PING）及每秒 frame／bytes 已隨 [#33](https://github.com/AndyGodManofRed/doom_network/pull/33) 合併；C 提供 Room 回覆；D 已有替身測試，缺 PONG 判失聯目前只在遊戲中測過。B 已選定依訊息用途定義期限，具體規則仍待 A、C、D 核對。 |
| 4．B03 廣播與 C08 前 | B、C、D，A 驗證 | B 提供私有快照編碼入口，C 提供玩家資料與事件，A、D 核對各自收到的內容。是否接受下列欄位、順序和溢位處理？ | C 同意欄位及事件分工，A 同意在 C08 後驗證。固定 E1M1 採 [方案 2](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7798047407)，C08 記錄無攻擊者的環境傷害並在編碼前略過該筆 HIT／KILL。方案 1 列入 [Future Work](../../future_work.md)。 |
| 5．B06／B07 前 | B、C，A、D 驗證 | 是否接受停止原因、時限、Worker 隔離、控制與資料通道先後中斷的處理？ | B 選定延用 `FATAL` 並新增運行中原因碼，控制 EOF／子程序退出作為備援。C 核對控制契約；A、D 依 B06 定案核對退出與紀錄。 |
| 6．共同建置前 | A、B、C、D | 請各自提供來源清單、執行命令、測試版本與時段。能否共用下列地圖、啟動順序、run ID 與驗收方式？ | A、C、D 已提供替身測試或建置資訊。待同版命令、測試時段及真 Room 證據；完整 1＋99 通過才安排現場聯機。 |

第 1 項直接影響 B03 通道實作。第 2 至 6 項可同步討論，依各自時點確認。C 可先用 B03 固定測資接 B04 adapter，A、D 可用假 Server 或測試替身重現大廳等待。各批仍需主責核准該批範圍，驗收以實際整合結果為準。

### B03／B04｜通道塞住時怎麼處理（B、C）

- **容量**。每條 Worker ↔ Room 通道的兩個方向各限 256 則、256 KiB，任一上限先到就回報滿載。依完整 record 計算大小。B 建議每端向 Linux 請求 128 KiB 收送緩衝區，讀回實際值並實送最大 record。[WSL 量測](tasks/B03.md)
- **暫時送不出去**。B 在 `EAGAIN` 時保留整筆，等可寫再試。同一通道只替換允許合併的未送 SNAPSHOT，新快照排在既有可靠回覆後面。B 用真 socket 驗證恢復讀取後的內容與順序。
- **可靠訊息放不下**。例如 Room 已替新玩家保留名額，卻連 `WELCOME` 都排不進去。B 回報 `IPC_QUEUE_FULL`，C 在 B04 關閉該資料通道並呼叫 `room_on_worker_lost()`，移除這個 Worker 的玩家與預留名額。B 的 Worker 停止接新連線並清理自己管理的 Client。C 已接受同一 Worker 的其他玩家一併斷線，要求 enqueue 同步回報 FULL、Room 可辨識 Worker 與錯誤原因，且 RUNNING 時完成世界角色清理。重複 EOF／lost 只清一次仍待 B04 驗證。
- **反方向與單一慢玩家**。Worker 送往 Room 的可靠訊息（包括 `CLIENT_GONE`）若無法入列，Worker 關閉自己的資料通道，Room 收到 EOF 後依同一路徑清理。若只有某玩家的 TCP 待送佇列滿，僅關閉該玩家並依加入狀態通知 Room。兩端都要驗證同一 Worker 的其他玩家在單一慢玩家測試中仍能收到回覆。
- **邊界與錯誤**。允許剛好填滿上限，下一筆超限才拒絕。替換先扣舊快照再試算，失敗保留原佇列並回報 FULL，Room 依失效通道處理。B 檢查 Worker ID 與通道相符，收到截斷、非法 record 或無法恢復的 socket 錯誤時回報原因，由持有端關閉該通道。測試 256／257 則、剛好 256 KiB／再多一筆、替換後超額及跨 Worker 誤送。
- **驗收分工**。B03 驗證滿載回報、截斷、EOF 與佇列上限。B04 驗證 Room 清理和其餘玩家狀態。其他 Worker 能否在程序退出後持續服務，依 B07 的整合測試判定。

### B01／B04｜Room 何時可接玩家（B、C）

沿用 B01 已討論的啟動順序。B 提供控制訊息共用標頭與收送函式。收到 `GO` 後，B 建立 Logger 和 epoll，C 載入 WAD、地圖，檢查出生點數量，執行 `room_init()` 並將四條資料通道註冊到 epoll。全部成功才回 `READY`，任一步失敗先回 `FATAL` 再收尾。[B01 啟動交接](tasks/B01.md)

**入口提案**。B01 的 `child_main()` 已建立 epoll 並註冊控制端，建議把這個 FD 一併傳入。B 在共用啟動標頭維護控制 API，C 實作下列入口。B、C 各自編譯一個呼叫端與實作端，連結後測成功及中途失敗。

```c
int d_room_main(int control_fd, int epoll_fd, int data_fd[4],
                const i_server_config_t *config, n_log_t *log);
```

| 資源或階段 | 建議分工與驗收 |
| --- | --- |
| 控制端、epoll、設定、Logger | C 在函式期間借用，沿用已註冊的控制端。B 的子程序外層負責最後關閉 FD 與 Logger。控制 EOF 時 C 停止新工作並返回，測試 Master 提早消失。 |
| 4 個資料 FD | 陣列索引對應 Worker 0–3。入口接手資料端，C 逐一呼叫 B 的 `ipc_channel_init`，成功由 channel 接管，失敗由 C 關閉尚未移交的 FD。出錯或返回前移除事件監聽並關閉已建立的 channel。注入第 3 個初始化失敗，核對無重複關閉及 FD 殘留。 |
| Room 設定 | C 將 `expected_players`、episode、map 帶入 `room_config_t`，用 `-iwad` 載入的同一路徑計算 WAD SHA-256（見下節），設 35 Hz 模擬、10 Hz 快照、預設 5 秒倒數。C 選定並記錄本局 `match_seed`。正式倒數前接 C07 的 `can_spawn_all`，無合法位置就留在大廳並記錄原因。 |
| 就緒 | 保留兩個 byte 的 GO／READY／FATAL。Room 由 C 回報一次，Worker 由 B 在 listener 和 IPC 都能處理事件後回報。外層移除重複 READY。沿用 B01 的 3 秒啟動期限，地圖初始化失敗建議回 `03 03`。驗證錯誤地圖、逾時和子程序提早退出時 Master 回收程序，只有五個子程序都就緒才印出 `B01_READY`。 |

### B01／B04／T16｜WAD 選檔與啟動失敗（B、C，D、A 配合）

**決議（B，2026-12-17）。** 本階段 `--wad` 只接受引擎認得的標準 IWAD 檔名，不支援任意檔名。WAD 可放在 Server 工作目錄以外的位置，但必須是有效檔案。Server 設定、握手 SHA-256 與 Room 實際載入的必須是同一個檔案。T16 沿用 D 現有的選檔流程，不擴大 Client 範圍。依 WAD 內容判斷 `gamemode` 與 Client 指定 WAD 路徑列入 [Future Work](../../future_work.md)。C 在 [#35](https://github.com/AndyGodManofRed/doom_network/pull/35) 加入的 `-iwad` 與此方向一致。[C 的提問](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7809510631)

| 階段 | 主責與檢查 | 失敗時 |
| --- | --- | --- |
| ① Server 讀設定（fork 前） | B：`--wad` 須可讀、是一般檔案，檔名為引擎認得的 7 個標準名之一（與 `D_IdentifyIwad` 相同清單）。現行 `i_server.c` 只檢查可開啟，檔名檢查隨 B04b b3 的 B 端接線補上。 | 印出欄位與原因，非 0 退出。不開 listener、不 fork、不印 `B01_READY`。 |
| ② Room 初始化 | C：b3 組引擎參數時傳 `-iwad <--wad 的路徑>`，不靠 `DOOMWADDIR` 選檔。引擎驗檔頭，依檔名決定 `gamemode` 並載入設定的地圖，檢查出生點數量，再以同一路徑計算 SHA-256 填入 `room_config_t`。 | 依 B01 約定先回 `FATAL 03 03` 再結束。若 `I_Error` 直接結束程序，Master 由控制 EOF 或子程序退出進入同一條回收路徑。C 在 b3 確認能否在 `I_Error` 前送出 FATAL。 |
| ③ 玩家加入 | C（已實作於 C03）：HELLO 的 `wad_sha256` 與 Room 不符時回 `WAD_MISMATCH`。 | 該連線收到 ERROR 後關閉，其他玩家不受影響。 |

Master 在所有子程序 READY 前收到 FATAL、控制 EOF 或超過 3 秒，會回收全部子程序且不印 `B01_READY`；退出碼對照待 B06 定稿。C 以 headless 量測 E1M1 載入與百人生成約 106–113 ms，正式 Room 的初始化時間於 B04c 重測。

**已知限制：DOOM II 系列檔名。** 7 個標準名中，`doom2.wad`、`plutonia.wad`、`tnt.wad`、`doom2f.wad` 會使引擎設定 `gamemode = commercial`，地圖改找 `MAP01`（`p_setup.c`），不會因為沒有 E1M1 而失敗。B 決定本階段維持 7 個標準名、不另外限制，部署須使用 DOOM 1 系列 IWAD（`doom1.wad`、`doom.wad`、`doomu.wad`），T16 以 `doom1.wad` 驗收。此行為依程式碼判讀，沒有合法的 DOOM II 檔案可實測。[#35 審查](https://github.com/AndyGodManofRed/doom_network/pull/35#pullrequestreview-6396914447)

**部署限制。** A 的 launcher 把 Client 的 `DOOMWADDIR` 設為 `--wad` 所在目錄，Client 依舊引擎檔名優先順序選檔，並以實際載入檔案計算 SHA-256。該目錄中優先順序最高的 IWAD 必須就是目標 WAD，否則連線會被 `WAD_MISMATCH` 拒絕而不會用錯圖。T16 的案例與主責見[測試矩陣](../../06_test_delivery.md)。

### B02／B03／B04｜從加入到離開（B、C，A、D 驗證）

B 負責 TCP 拆包、長度、版本、CRC、連線狀態與限流。C 在 B04 用共用 codec 解出 Body，檢查路由、session、房間階段及操作語意。每筆通過限流的 INPUT 按序送 Room，C 逐筆回 ACK 或 ERROR，只有實際模擬時才能合併同一 tick 的輸入。C 回覆沿用原 request ID，主動通知填 0。PING 由 Room 原樣回傳時間戳，讓 A、D 量到完整往返。

建議 C 將 `ROOM_ACT_REPLY` 轉為同路由的 `TO_CLIENT`，將 `ROOM_ACT_BROADCAST` 轉為每個連通 Worker 一筆 `ROOM_BROADCAST`。C 使用 `ipc_channel_recv` 取得的資料須在接收 buffer 重用前處理或複製，送出時由 B 的 enqueue 複製。四條通道輪流處理，控制通知優先，接近下一個 tick 時讓出執行時間。B、C 壓滿一條通道，記錄其餘通道的回覆延遲、35 Hz tick 積欠與解除壓力後的恢復時間。

| 情境 | B 與 C 的交接 | 對端應觀察到的結果 |
| --- | --- | --- |
| 加入 | B 在 accept 後 3 秒內完成 HELLO 驗證與入列，接著等 Room 回覆最多 2 秒。C 依收到的 `worker_id + connection_id + generation` 回覆，B 核對三欄後綁定 session 和 player ID。 | WELCOME 先進該連線 TCP 佇列，才納入廣播。已加入但尚未 READY 也會收到 ROOM_STATUS。 |
| 中途斷線 | HELLO 已入列才在同一方向依序送一次 CLIENT_GONE。未知 session 填 0，C 依完整路由取消，已知時另核對 session。B 丟棄過期 WELCOME。 | 刻意延遲 WELCOME，斷線後重用同一 slot。新 generation 可加入，舊回覆與重複通知都不影響新玩家。 |
| 拒絕與離開 | C 在大廳滿員回 ROOM_FULL，倒數或遊戲中回 MATCH_IN_PROGRESS，WAD 不符回 WAD_MISMATCH。終止連線的 ERROR 使用 `IPC_FLAG_CLOSE_AFTER_SEND`。B 保序排空並停止追加廣播。正常離開由 C 回 LEAVE_ACK 並移除玩家。Worker 辨識 LEAVE_ACK，送完整筆後才關閉該 Client TCP。C 待核對原回覆方式；ERROR 旗標契約沿用。 | 正常可寫時，A、D 在 EOF 前能解出完整回覆。建議 B 對末筆回覆採入列起 2 秒固定期限，測短寫、不可寫及逾時，其他玩家繼續。 |
| 準備與倒數 | C 依序交付 READY_ACK、ROOM_STATUS，所有預期玩家準備且可出生才倒數。倒數每秒更新，有人離線就回大廳並保留其餘玩家 READY。C 先送 MATCH_START 再送第一份遊戲快照。 | D 開窗和地圖就緒後送 READY，收到 READY_ACK 才印 `client_ready`。A、D 處理多次狀態更新，等補人和重新倒數後才送 INPUT。進入 RUNNING 後離線者移除，本局不補人，下一局重啟 Server。 |

C 依序處理每次 `room_on_*` 或 `room_tick` 的輸出，先消費再重設 `room_out_t`。目前一次最多 8 個動作。`overflow` 按 Room 內部錯誤處理。方向是記錄當次事件，沿用 `FATAL` 並帶運行中原因碼，由 Master 啟動 B06 有界關閉；控制 EOF 或子程序退出作為備援。確切原因碼與 C 的接法待核對。這種錯誤與單一 Worker 通道滿載的影響範圍不同。[Room 輸出結構](../../../../../linuxdoom-1.10/d_room.h) · [IPC 與路由規格](../../02_architecture_interfaces.md)

### B03／C08／D04｜快照與事件如何對齊（全員）

1. **C 提供資料，B 提供私有模板編碼入口**。C 送出包含每名玩家 `player_id`、`life_id` 和實際消費的 `last_processed_seq` 的資料。B 在 IPC 層重用既有序列化邏輯，建立 session 0、`self_id=65535` 的私有模板，逐通道填目標 Worker ID。公開 Body codec 會拒絕這個 self 值，需保留此檢查。B 先交付 C 可呼叫的入口、範例和測資。[公開驗證](../../../../../linuxdoom-1.10/n_proto_body.c) · [私有模板檢查](../../../../../linuxdoom-1.10/i_ipc.c)
2. **B 依收件者填值**。Worker 依 player ID 查找對應紀錄，填 session、self ID 及該紀錄的 `last_processed_seq` 到 `self_last_processed_seq`，重算 CRC。建議缺少收件者紀錄時跳過該份快照並記錄異常。以兩個 Worker、不同 ID 和不同序號驗證各人收到自己的資料，且原模板保持完整。
3. **C 匯出遊戲狀態，A、D 交叉驗證**。INPUT_ACK 表示已受理，實際套用進度看快照。C 在 C05／C06 接上死亡期間的拒絕狀態與重生，C08 以獨立的有界輸出處理事件和快照。命中事件送雙方，擊殺與重生建議全房廣播。A、D 依 `life_id` 和事件 ID 處理過期或重複事件，核對快照、血量、移除與重生。D 在 [PR #28](https://github.com/AndyGodManofRed/doom_network/pull/28) 提出本地呈現佇列滿時覆寫最舊事件並計數，請確認掉事件後畫面能依下一份快照恢復。B 的傳輸佇列只合併未送快照。

### B05｜每條連線的流量與等待時間（A、B、C、D）

**優先聯測大廳等待**。基準版 A 的 `do_ready()` 等待 MATCH_START 時只收資料，定期 PING 排在開始遊戲後。若提早加入的人等了 2 秒，再加上預設 5 秒倒數，B05 的 6 秒無有效輸入期限可能先到。建議 A 從 WELCOME 起持續收送心跳，含等待其他執行緒、倒數取消與重新倒數。A、D 各測等待超過 6 秒仍能開始遊戲，再測持續收到狀態廣播但缺少有效 PONG 時能判定失聯。[A 的等待流程](../../../../../linuxdoom-1.10/n_loadgen.c) · [D 的網路執行緒](../../../../../linuxdoom-1.10/i_net.c)

**回覆配對**。A、D 從請求完整送出起算一般回覆期限，按 session、request ID 與預期 opcode 配對，INPUT_ACK 另核對 input sequence。WELCOME 是新 session 的綁定點，拒絕加入的 ERROR 可使用 session 0。測試錯誤 ID、重複 ACK、延遲 PONG 與通知穿插。READY_ACK 到達後改等房間事件，A 的整場等待上限與個別請求期限分開記錄。

| 情境 | 建議行為 | 誰負責驗證 |
| --- | --- | --- |
| 正常 35 Hz 負載 | 沿用 v1 每個滾動秒最多 70 筆 INPUT。A 的 loadgen 落後時跳過錯過的 INPUT 時槽。 | A 用 100 bot 量正常流量，依既有計畫補每秒 frame／bytes。B 核對流量可通過，C 在真 Room 聯測回報 tick 負載與延遲。 |
| 卡頓尖峰 | 獨立驗證短時間 INPUT 集中到達及恢復正常流量。尖峰長度、短窗口粒度與通過門檻待 B05 定稿。 | D 的 `tests/d02_tcp_smoke.sh` 第 10 步只驗 Client **送出端**：主執行緒每 tic 給多筆輸入時只留最新、開火取聯集，兩筆至少間隔 20 ms；不含短時間集中到達與恢復。Worker **到達端**的尖峰、TCP 積壓後集中交付、限流與恢復，由 B05 的正式 Worker 案例驗證，並確認同一 Worker 的其他連線持續前進。分別記錄短窗口流量及每秒總量。TCP 積壓可能讓守規矩的 Client 在到達端超過 70 筆，B05 訂門檻時須納入。[#30 確認](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7800696191) · [D 的說明](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7809311045) |
| 持續超額 | Worker 擋下超額資料，每條連線每秒最多回一次 `RATE_LIMIT`，10 秒內達 20 次拒絕即關閉該連線。 | B 同時跑超額與正常 Client，確認同一 Worker 的正常玩家仍收到回覆。 |
| 心跳與請求 | 依 v1，HELLO 和收齊一個 frame 各限 3 秒。Client 每 2 秒 PING，6 秒無有效 PONG 判失聯。Server 依 6 秒無有效 frame 判斷。現行規格寫一般請求等 2 秒。B 已決定提出逐種訊息的期限與逾時動作表，由 A、C、D 核對計時起點、回覆配對及晚到 ACK。單筆 INPUT_ACK 遺失先記錄、維持連線是待確認提案。 | C 收到合法 READY 即回 ACK，A、D 驗證等待其他玩家期間仍能維持連線。 |
| IPC 壓力 | Worker → Room 的筆數或 bytes 達 75% 就暫停讀取 Client，兩者都低於 50% 才恢復。每個方向各自從佇列非空開始計時，每送完一筆重設，排空即停止。連續 2 秒無進展就隔離該通道。 | B、C 分別測持續有進展與完全停滯。可靠訊息無法入列時立即依 B03 處理。 |

### B06｜操作員關閉 Server（A、B、C、D）

建議以 Master 第一次收到關閉要求或判定 Room 故障的時間為起點。重複訊號可加快終止，沿用原本的 5 秒總期限。

1. B 透過控制通道送 `STOP`，原因碼提案為 1 操作員要求、2 Room 故障、3 內部失敗。Worker 停止接新連線，盡力送 `SERVER_SHUTDOWN`，以入列時剩餘的排空毫秒數填 `grace_ms`，上限 1000。
2. C 完成當前處理後停止新 tick 和快照，於第 1 秒截止前排空既有資料並收尾。A 停止 bot 並保存統計。D 結束網路執行緒，在終端印出原因並以退出碼結束；畫面提示列入 [Future Work](../../future_work.md)。A、D 都要測收到通知與直接收到 EOF 的路徑。
3. B 在第 3 秒對殘留程序送 TERM，第 4 秒送 KILL，5 秒內完成回收與 Logger 關閉。建議退出碼為正常 0、設定或啟動失敗 2、Room 意外退出 3、強制 KILL 或內部失敗 4。B 與 A 核對啟動器判讀，驗證重複 Ctrl+C 後無殘留程序且 port 可重用。

**控制與資料同時中斷**。建議 STOP 沿用架構提案，在獨立控制 FD 送 type 6、12-byte Body（原因、保留欄、同機 monotonic 絕對排空期限）。B 提供控制收送與固定測資，C 接 `room_on_stop()`。同輪先處理控制通知。若 Room 資料 EOF 先到，Worker 停止接收新業務，保留控制端與 TCP 可寫事件最多 1 秒。若收到 STOP 就沿用 Master 原期限，控制 EOF 或逾時就關閉連線並退出。B、C 交換事件順序驗 T20。另檢查 B01 子程序繼承的 SIGTERM 遮罩，驗證 TERM 能生效或依期限升級，並記錄實際退出原因。

### B07｜程序故障與統計（B、C，A、D 驗證連線結果）

目前 C03 可依 Worker 清理玩家，B01 的 Master 遇到 Worker 退出仍會回收其他程序。建議 B07 依下表調整。[Master 退出路徑](../../../../../linuxdoom-1.10/i_server_startup.c) · [Room 清理函式](../../../../../linuxdoom-1.10/d_room.c)

| 事件 | 提案與驗收 |
| --- | --- |
| 單一 Worker 退出 | Master 回收該程序，Room 依資料 EOF 清理對應玩家。交換 SIGCHLD 與 EOF 的順序並重複通知，確認每個玩家只移除一次。A、D 核對其他 Worker 上的玩家至少 30 秒持續收到 INPUT_ACK 和更新的快照。 |
| 所有 Worker 或 Room 退出 | 分別以內部失敗或 Room 故障啟動 B06，驗證整場在 5 秒內關閉。 |
| STATS | 每個 Worker 每秒取樣，資料佇列忙時略過該次上報。Room 以首筆建立基準，後續算收送差量。計數器下降時該次差量記 0 並警告，Worker 離線時移除基準。 |

### A07｜共同建置與展示（全員）

建議 B 在 `linuxdoom-1.10` 提供 `make client server loadgen lib`，產出 `linux/linuxxdoom`、`linux/doom-server`、`linux/doom-loadgen` 與 `linux/lib/libdnet.a`。C 列出無畫面引擎來源，B 以 `-std=gnu89 -DDOOM_HEADLESS` 編譯到建議目錄 `linux/server/headless/`，驗證 Server 可在無 DISPLAY 環境啟動。以上是正式建置目標，待整合後以乾淨重建驗收。

1. **同版建置**。B 彙整四人已整合的 commit、實際建置命令、WAD SHA-256、地圖、設定、執行檔及日誌目錄。A 提供 loadgen 與 launcher 的來源和依賴，建議 B 另提供 `make launcher` 產出 `linux/run-1plus99`。D 提供 X11、顯示環境和 Client 參數。B 保留原單機建置並測試啟動。
2. **地圖一致**。以 E1M1 為共同基準。依 [PR #27](https://github.com/AndyGodManofRed/doom_network/pull/27) 已合併的固定世界規則，C 在 Room 載圖前啟用固定規則，D 在相同規則下產生 MAPSUMMARY。雙方比對摘要、地圖與 WAD，任一不符就停止使用該版展示。另測錯誤 WAD 連線被拒，WAD 選檔與啟動失敗依上方「WAD 選檔與啟動失敗」小節及 T16。
3. **同一批次**。測試人員先指定唯一 `DNET_RUN_ID`，分別傳給外部 Server 與 launcher。已合併的 [PR #22](https://github.com/AndyGodManofRed/doom_network/pull/22) 讓 launcher 沿用外部值。整合時核對 Server、Room、各 Worker、launcher、loadgen 與圖形端日誌能依同一 ID 查到。各角色依[Logging 規格](../../11_logging.md)驗證欄位、掉筆與關閉。
4. **啟動順序**。B 先以 `--workers 4 --expected-players N --episode 1 --map 1` 和約定的 `--listen`、`--port`、`--wad` 啟動 Server。A 等待 Master 的 `B01_READY`，以 `--client`、`--loadgen`、`--host`、`--port`、`--wad`、`--bots` 啟動 launcher。D 印出 `client_ready player_id=… session=…` 後才啟動 N−1 個 bot。建議沿用 launcher 等畫面 60 秒、等 bot 加入 30 秒，任一步失敗只清理 A 啟動的子程序，由 B 負責 Server 收尾。[啟動器](../../../../../linuxdoom-1.10/tools/run_1plus99.c) · [圖形端就緒訊息](../../../../../linuxdoom-1.10/d_net.c)

### 共同驗收順序與失敗處理

| 順序 | 主責與情境 | 可交付的證據 |
| --- | --- | --- |
| 1．建置與介面 | B 跑既有 `make test-ipc-records test-proto test-common test-server-config test-server-startup test-logger test-mock-server`，C 跑 `bash tests/c03_room_smoke.sh`，A 跑 `bash tests/d06_launcher_smoke.sh`，D 跑 `bash tests/d03_smoke.sh`。B03 補真 socket 與 sanitizer，B02 補假 Room 往返。 | 從 `linuxdoom-1.10` 執行，記錄各命令、退出碼、使用的對端。各批依 T01–T03、T15–T17、T19 驗證。 |
| 2．兩人真 Room | B、C 設 N=2，A 的 launcher 啟動 D 的圖形端和 1 個 bot。測加入、取消倒數、補人、開始遊戲、輸入與回覆、雙向互動、角色移除及重生。 | T04、T05、T07–T09。保存六程序 PID、兩名玩家的 Worker ID、session 與快照。共用 listener 不保證兩人分屬不同 Worker，若落在同一個，另以受控測試連線取得跨 Worker 證據。 |
| 3．異常路徑 | B、C 依 T11–T14、T20 注入慢讀、半包、無進展、程序退出與重複關閉。A、D 核對未受影響的連線。 | 保存原因、受影響 session、佇列峰值、持續回覆與快照、關閉耗時及 port 重用結果。 |
| 4．擴大人數 | 全員依 10、50、100 人逐級驗證。A 另跑 100 bot 的同步 connect 和同步 HELLO。正式展示用 1＋99。 | T06、T10。100 bot 暖機 10 秒、量測至少 300 秒，記錄真實發送窗口與頻率。1＋99 核對 100 個不同 session、雙向資料、Room tick 和圖形結果。 |

每次聯測留下「commit、環境、命令、run ID、預期、實際、日誌位置、負責人」。任一步失敗，先用相同版本重現並定位到第一個不符合預期的交接點，由該模組主責修正、對端重跑。修正涉及共享契約時同步規格、測資與使用端。四人另依 T18 完成原碼導讀。完整判定依[測試矩陣](../../06_test_delivery.md)。

### 報告前的共同安排（提案）

- 請組長召集 A、B、C、D，在共同 Linux 測試前指定架構核准人與任務板維護人，並約定測試時段。每人回填「可測 commit、啟動命令、已通過案例、缺口、可配合時段」。B 彙整同一整合版本和建置命令，四人以同版重跑。
- 請任務板維護人依 B01、B03 已交付批次補上證據，並記錄 A 對共享 listener 的確認。B 在各批開工前補齊 B02、B05、B06、B07 個別計畫。完整 1＋99 通過同版驗收才安排現場聯機。若未通過，報告列出已驗證成果、缺口、負責人與下次驗證方式。[B 開發路線圖](development_plan.md) · [任務板](../../08_decisions_tasks.md)

回到[團隊任務分解](../../05_work_breakdown.md)或[B 規劃索引](README.md)。

## 實作前的確認與審查證據

- [A 的回覆](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7793809958)涵蓋第 3–6 項。 [D 的回覆](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7794081870)記錄圖形端的 2 秒逾時落差和終端退出原因。本階段採終端與退出碼，畫面提示見[後續工作](../../future_work.md)。
- C 的正式批准適用於當時文件與回覆條件，A、D 的留言按各自內容記錄。後續實作與整合仍需各批證據。B 的核准權限於 B03 傳輸批次，以 C 確認 Room 端的 API 行為為前提。
- B、C 接線前定義 STOP 的 12-byte Body 解析與測資、運行中 FATAL 原因碼與 Master 行為。重複 FATAL／EOF／子程序退出只能啟動一次 B06 收尾。A、D 待核對退出碼及紀錄。各角色另提供可測 commit、對端與共同測試時段。
- C 已回覆 B04b 的實作提案：拆出可返回的 `D_DoomInit()`，由 Room 組合舊引擎所需參數並接管事件迴圈。開局載圖順序、來源清單與旗標由 B／C 在 B04b 核對，正式 `doom-server` 由 B 從 Room 子程序接入口。[C 的接線提案](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7805183468)
- B 側確認的 WAD 方向是讓 Room 載入 `--wad` 指定的確切檔案，握手 SHA-256 對應同一檔。只設定 `DOOMWADDIR` 會讓舊引擎依名稱優先順序選檔。[B 回覆](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7807256047) C 在 B04b b1 加入 headless 專用的 `-iwad`，以同目錄多份 WAD 重現問題並驗證修正，並詢問是否支援任意檔名。[C 的回覆](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7809510631) B 決定本階段只接受標準 IWAD 檔名，分工與失敗處理見 WAD 小節，待 C 在 #30 確認。
- 排程先驗證 C 提案的 `CLOCK_MONOTONIC` 絕對期限、`epoll_wait()` 與有界補跑。聯測記錄 tick 遲到、補跑次數和其他 Worker 進度。INPUT 的 `accept_tick` 用於對照受理時間，實際套用由快照的 `last_processed_seq`／`self_last_processed_seq` 及位置驗證。正式驗收留在 B04b／B04c，C 依 #31 合併後的流程補任務計畫。
- **#31 審查**。B 在 `d89a346` 要求修正兩項：`accept_tick` 只表示 Room 接受輸入的 tick，實際套用看快照的 `last_processed_seq`；C08a 仍有 `KILL(attacker=65535)` 進入編碼，須補齊方案 2。C 以 `5f5c77f`（無攻擊者傷害只計數、不進事件佇列）與 `cad9aa4`（`B04.md` 說明）修正，B 於 `cad9aa4` 核准，#31 已合併。[B 的 Request Changes](https://github.com/AndyGodManofRed/doom_network/pull/31#pullrequestreview-6388657318) · [B 的核准](https://github.com/AndyGodManofRed/doom_network/pull/31#pullrequestreview-6391886738)
- **`9a1fa37` 複核**。A 核准 B05 負載分工。[A 的核准](https://github.com/AndyGodManofRed/doom_network/pull/30#pullrequestreview-6392716869) D 維持核准，請 B 修正 B06 終端輸出與 B05 卡頓尖峰的證據範圍，兩處已更新。[D 的複核](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7809311045)
