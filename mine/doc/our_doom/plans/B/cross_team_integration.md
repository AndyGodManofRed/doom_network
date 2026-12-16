# B 接續工作與跨組確認

2026-12-17 核對 GitHub，`main-dev` 位於 `c9cad7c`。B01 啟動批次（#21）、B03 標頭與固定測資（#23）、C03 房間狀態機（#24）和 D03 READY／倒數接線（#25）已合併。**B 的下一步仍是 B03 正式 IPC 傳輸。** 容量與滿載規則在 Draft PR #29，已提出審查請求，查詢時尚無留言或審查回覆。以下記錄開工順序與交接檢查點，正式任務狀態由任務板維護人更新。[B01 交接](tasks/B01.md) · [B03 任務紀錄](tasks/B03.md) · [Draft PR #29](https://github.com/AndyGodManofRed/doom_network/pull/29) · [任務板](../../08_decisions_tasks.md)

與下一次整合相關的開放 PR 包括 A 的 loadgen／launcher Logging（[#22](https://github.com/AndyGodManofRed/doom_network/pull/22)）、C 的 E1M1 固定世界規則與 T16 摘要（[#27](https://github.com/AndyGodManofRed/doom_network/pull/27)），以及 D 的遠端玩家、戰鬥事件與 HUD（[#28](https://github.com/AndyGodManofRed/doom_network/pull/28)）。安排共同測試時，應列明實際使用的 commit 和各模組驗收結果。

| 順序 | 工作 | 開工條件與交付 |
| --- | --- | --- |
| 1 | B03 正式 IPC 傳輸 | B、C 確認每方向容量與滿載規則後，交付非阻塞通道、待送佇列、錯誤與 EOF 回報。 |
| 2 | B02 Worker 連線表與事件迴圈 | 以 B01、A02、A03 sendq 和 B03 傳輸接上共用 listener、accept／epoll、封包解析及連線狀態。A 已確認共用 listener 的量測足以接續 B02，正式 Worker 接上後再用 100 個 bot 重跑。 |
| 3 | B03 指定連線回覆 | 有 B02 連線表後，用 Worker、connection ID 與 generation 將回覆送回原連線，驗證舊 generation 和加入取消。 |
| 4 | B02 假 Room 驗收 | 至少兩個 Worker 使用正式 TCP codec 與 IPC 跑通請求和回覆。 |
| 5 | B03 跨 Worker 廣播 | 假 Room 往返通過後，驗證快照扇出、各 Client 的 session／self 及 CRC。 |
| 6 | B04 真 Room 整合 | C 負責 Room 接線，B 審查 IPC 與 Worker 路由。C 可先用固定資料驗證接線，完整驗收需 B02、B03、C03、C08。 |
| 後續 | B05、B06、B07 | B05 早期逾時與佇列測試、B06 stub 子程序關閉可在各自前置到齊後進行。B05 真 Room 驗收及 B06 正式 STOP 依賴 B04。B07 依賴 B04、B05、B06。 |
| 配合整合 | A07 正式建置 | B 統一 Makefile、共用函式庫與測試入口。隨 A／C／D 模組交付核對目標、來源檔和啟動參數。 |

## 跨組提案與驗收方式（待確認）

以下是 B 建議的接線方式與驗收案例。各主責可直接回覆「同意」或列出要調整的條件、原因與替代做法。B03 優先在 [PR #29](https://github.com/AndyGodManofRed/doom_network/pull/29) 討論，其餘項目在各自任務審查時定案。共享契約由團隊指定的架構負責人核准，並把結論與審查連結補入[決策紀錄](../../08_decisions_tasks.md)。

### B03／B04｜通道塞住時怎麼處理（B、C）

- **容量**。每條 Worker ↔ Room 通道的兩個方向各限 256 則、256 KiB，任一上限先到就回報滿載。依完整 record 計算大小。B 建議每端向 Linux 請求 128 KiB 收送緩衝區，讀回實際值並實送最大 record。[WSL 量測](tasks/B03.md)
- **暫時送不出去**。B 在 `EAGAIN` 時保留整筆，等可寫再試。同一通道只替換允許合併的未送 SNAPSHOT，新快照排在既有可靠回覆後面。B 用真 socket 驗證恢復讀取後的內容與順序。
- **可靠訊息放不下**。例如 Room 已替新玩家保留名額，卻連 `WELCOME` 都排不進去。B 回報 `IPC_QUEUE_FULL`，C 在 B04 關閉該資料通道並呼叫 `room_on_worker_lost()`，移除這個 Worker 的玩家與預留名額。B 的 Worker 停止接新連線並清理自己管理的 Client。請 C 確認可接受同一 Worker 上原有玩家也斷線的代價，並驗證重複 EOF 只清理一次。
- **驗收分工**。B03 驗證滿載回報、截斷、EOF 與佇列上限。B04 驗證 Room 清理和其餘玩家狀態。其他 Worker 能否在程序退出後持續服務，依 B07 的整合測試判定。

### B01／B04｜Room 何時可接玩家（B、C）

沿用 B01 已討論的啟動順序。B 提供控制訊息共用標頭與收送函式。收到 `GO` 後，B 建立 Logger 和 epoll，C 載入 WAD、地圖，檢查出生點數量，執行 `room_init()` 並將四條資料通道註冊到 epoll。全部成功才回 `READY`，任一步失敗先回 `FATAL` 再收尾。[B01 啟動交接](tasks/B01.md)

建議以 `d_room_main(control, data[4], config, log)` 作為入口草案，由 B、C 在共用標頭定義參數型別並明列 epoll FD 如何傳入及由誰關閉。建議沿用 B01 的 `03 03` 提案回報 WAD、地圖或出生點檢查失敗，詳細原因寫入 Room 日誌。驗收時分別用正常設定和錯誤地圖啟動，核對 Master 收到的結果與程序回收。

### B05｜每條連線的流量與等待時間（A、B、C、D）

| 情境 | 建議行為 | 誰負責驗證 |
| --- | --- | --- |
| 正常輸入與瞬間尖峰 | 沿用 v1 每個滾動秒最多 70 筆 INPUT。建議每條連線總量 100 frames/s、突發 200 筆，資料量 16 KiB/s、突發 16 KiB，PING 每秒 2 筆、突發 4 筆。 | A 用 100 bot、D 用圖形 Client 跑 35 Hz 輸入與短暫卡頓後的尖峰。B 核對正常流量通過，C 回報 Room 負載與延遲。 |
| 持續超額 | Worker 擋下超額資料，每條連線每秒最多回一次 `RATE_LIMIT`，10 秒內達 20 次拒絕即關閉該連線。 | B 同時跑超額與正常 Client，確認同一 Worker 的正常玩家仍收到回覆。 |
| 心跳與請求 | 依 v1，HELLO 和收齊一個 frame 各限 3 秒。Client 每 2 秒 PING，6 秒無有效 PONG 判失聯。Server 依 6 秒無有效 frame 判斷。一般請求等 2 秒，由 A、D 依 request ID 記錄逾時。 | C 收到合法 READY 即回 ACK，A、D 驗證等待其他玩家期間仍能維持連線。 |
| IPC 壓力 | Worker → Room 的筆數或 bytes 達 75% 就暫停讀取 Client，兩者都低於 50% 才恢復。每個方向各自從佇列非空開始計時，每送完一筆重設，排空即停止。連續 2 秒無進展就隔離該通道。 | B、C 分別測持續有進展與完全停滯。可靠訊息無法入列時立即依 B03 處理。 |

### B06｜操作員關閉 Server（A、B、C、D）

建議以 Master 第一次收到關閉要求或判定 Room 故障的時間為起點。重複訊號可加快終止，沿用原本的 5 秒總期限。

1. B 透過控制通道送 `STOP`，原因碼提案為 1 操作員要求、2 Room 故障、3 內部失敗。Worker 停止接新連線，盡力送 `SERVER_SHUTDOWN`，以入列時剩餘的排空毫秒數填 `grace_ms`，上限 1000。
2. C 完成當前處理後停止新 tick 和快照，於第 1 秒截止前排空既有資料並收尾。A 停止 bot 並保存統計，D 顯示關閉提示並結束網路執行緒。A、D 都要測收到通知與直接收到 EOF 的路徑。
3. B 在第 3 秒對殘留程序送 TERM，第 4 秒送 KILL，5 秒內完成回收與 Logger 關閉。建議退出碼為正常 0、設定或啟動失敗 2、Room 意外退出 3、強制 KILL 或內部失敗 4。B 與 A 核對啟動器判讀，驗證重複 Ctrl+C 後無殘留程序且 port 可重用。

### B07｜程序故障與統計（B、C，A、D 驗證連線結果）

目前 C03 可依 Worker 清理玩家，B01 的 Master 遇到 Worker 退出仍會回收其他程序。建議 B07 依下表調整。[Master 退出路徑](../../../../../linuxdoom-1.10/i_server_startup.c) · [Room 清理函式](../../../../../linuxdoom-1.10/d_room.c)

| 事件 | 提案與驗收 |
| --- | --- |
| 單一 Worker 退出 | Master 回收該程序，Room 依資料 EOF 清理對應玩家。交換 SIGCHLD 與 EOF 的順序並重複通知，確認每個玩家只移除一次。A、D 核對其他 Worker 上的玩家至少 30 秒持續收到 INPUT_ACK 和更新的快照。 |
| 所有 Worker 或 Room 退出 | 分別以內部失敗或 Room 故障啟動 B06，驗證整場在 5 秒內關閉。 |
| STATS | 每個 Worker 每秒取樣，資料佇列忙時略過該次上報。Room 以首筆建立基準，後續算收送差量。計數器下降時該次差量記 0 並警告，Worker 離線時移除基準。 |

### A07｜共同建置與展示（全員）

建議 B 在 `linuxdoom-1.10` 提供 `make client server loadgen lib`，產出 `linux/linuxxdoom`、`linux/doom-server`、`linux/doom-loadgen` 與 `linux/lib/libdnet.a`。C 列出無畫面引擎來源，B 以 `-std=gnu89 -DDOOM_HEADLESS` 編譯到建議目錄 `linux/server/headless/`，驗證 Server 可在無 DISPLAY 環境啟動。以上是正式建置目標，待整合後以乾淨重建驗收。

A 的 launcher 沿用 `--client`、`--loadgen` 指定實際執行檔，D 沿用 `client_ready player_id=… session=…` 通知 A 啟動模擬玩家。先驗證 1 個圖形 Client 加 1 個 bot 在不同 Worker 經真 Room 互動，再依 10、50、100 人擴大，最後核對 1＋99 同房與共同 run ID。[啟動器](../../../../../linuxdoom-1.10/tools/run_1plus99.c) · [圖形端就緒訊息](../../../../../linuxdoom-1.10/d_net.c) · [交付與驗收](../../06_test_delivery.md)

### 報告前的共同安排（提案）

- 請組長召集 A、B、C、D，在共同 Linux 測試前指定架構核准人與任務板維護人，並約定測試時段。每人回填「可測 commit、啟動命令、已通過案例、缺口、可配合時段」。B 彙整同一整合版本和建置命令，四人以同版重跑。
- 請任務板維護人依 B01、B03 已交付批次補上證據，並記錄 A 對共享 listener 的確認。B 在各批開工前補齊 B02、B05、B06、B07 個別計畫。12 月 18 日展示範圍以共同重現的結果為準，未通過項目記下負責人和下一次驗證方式。[B 開發路線圖](development_plan.md) · [任務板](../../08_decisions_tasks.md)

回到[團隊任務分解](../../05_work_breakdown.md)或[B 規劃索引](README.md)。
