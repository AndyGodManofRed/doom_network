# 角色 D 個人程式碼導讀筆記（草稿，待組員互問驗收）

> **狀態說明**：本檔依據 `d@187e26f`（已合併 PR #4、#11、#19、#25、#28、#34、#36）實際原始碼整理，供主責 D 自行開原碼練習口述與接受組員導讀問答。**非已完成驗收紀錄**；正式導讀日期、reviewer 與理解追蹤表（[09_code_ownership_report.md](../09_code_ownership_report.md)）仍為「待驗收」。

- **姓名／角色與 Task ID**：姓名待本人填入 ／ 角色 D（GitHub：`t115ab8044`） ／ D01、D02（a／b）、D03、D04、D05、D07（第一段 `n_log` 接入）
- **原始碼 commit**：`187e26f`（分支 `d`，對應合併 PR #36 後的 `main-dev`；另 PR #34 為 `fb4c2ee`、PR #28 為 `d351abd`、PR #25 為 `caa2cac`）

---

## 1. 主要檔案、函式與呼叫流程

### 主責檔案一覽（均位於 `linuxdoom-1.10/`）
- `d_net.h` / `d_net.c`：圖形 Client 模式主迴圈分流、快照驗證與套用、玩家動態增減／隱藏重用、戰鬥事件與 HUD 呈現、渲染統計、Logger 彙整與安全收尾。
- `i_netq.h`：無 DOOM 型別相依的有界執行緒安全通道（`i_netlink_t`）與執行緒啟停／喚醒 pipe。
- `i_net.h` / `i_net.c`：網路執行緒（`I_NetTcpThread` 與假來源 `I_NetFakeThread`）、非阻塞 TCP + `libdnet.a` 編解碼、握手與心跳狀態機、`n_log` handle 封裝與訊號旗標。
- `r_things.h` / `r_things.c`：`MAXVISSPRITES` 由 128 提高至 512、單格峰值與溢出丟棄計數（`R_NewVisSprite`、`R_VisSpriteStats`）。

### 主流程追蹤（入口 → 畫面呈現 → 收尾）
1. **啟動與分流（主執行緒）**：
   - `D_CheckNetGame`（`d_net.c:2693`）→ `D_ClientCheckParms`（`d_net.c:2617`）：偵測 `-connect <host>`（或 `-fakesnap` / `-fakesnap_thread`），設定 `d_clientmode = true`，保持 `netgame = false`、`demoplayback = false`。
   - `D_ClientStartTcp`（`d_net.c:2493`）：
     - 設定 `fixedrules = true`（D05，使關卡載入與 Room 固定世界規則一致）。
     - 依序解析 `-logroot` → `DNET_LOG_ROOT` → 預設 `artifacts`，呼叫 `I_NetLogOpen`（`i_net.c:1737`）開啟程序共用 `n_log`。
     - 呼叫 `I_NetClientInstallSignals`（`i_net.c:1858`）安裝僅寫 `volatile sig_atomic_t` 的 `SIGINT`/`SIGTERM` handler。
     - 呼叫 `I_NetClientStartTcp`（`i_net.c:1691`）：解析 IPv4、以 `I_NetQInit` + `I_NetQInitCombat` 初始化四條通道、以 `I_NetQStart`（阻塞 `SIGINT`/`SIGTERM` 後 `pthread_create`，讓訊號必送主執行緒）啟動 `I_NetTcpThread`。
2. **網路執行緒（`I_NetTcpThread`，`i_net.c:1508`）**：
   - 僅此執行緒操作 TCP socket 與 `libdnet.a`，**絕不呼叫 DOOM 引擎或 X11**。
   - 非阻塞 `connect()` → `I_NetTcpConnected` → `I_NetTcpSendHello`（附 WAD SHA-256）→ 收到 `WELCOME`（`I_NetTcpWelcome`）後送 `I_NETEV_WELCOME` 給主執行緒並停在 `joined` 狀態定期 `PING`（每 2 秒）。
   - 主執行緒待視窗與關卡載入就緒後呼叫 `I_NetClientLevelReady`（`i_net.c:1794`），網路執行緒才送 `READY`（`I_NetTcpSendReady`）並分段計時等待 `READY_ACK`（`I_NetTcpReadyFlushed`），收到後送 `I_NETEV_READY_ACK` 並寫 `client_handover_ready` 日誌。
   - 對戰中以 `poll()` 同時等 TCP socket 與 `wakefd[0]`：收 `SNAPSHOT` 轉成 `d_snapshot_t` 寫入 `snap` 最新槽；收 `COMBAT_EVENT` 轉成 `i_netcombat_t` 推進 `combat` 佇列；收 `ROOM_STATUS` 更新最新房間狀態；將主執行緒推進 `inputs` 佇列的輸入經 `I_NetTcpTakeInputs` 合併（最新轉向 + 開火聯集，至少間隔 20 ms）送往 TCP。
3. **主迴圈（`TryRunTics` → `D_ClientRunTics` → `D_ClientTic`）**：
   - `TryRunTics`（`d_net.c:2779`）與 `NetUpdate`（`d_net.c:395`）在 `d_clientmode` 下直接分流，**不呼叫 `G_Ticker` / `P_Ticker` 與舊 P2P 鎖步**。
   - `D_ClientRunTics`（`d_net.c:2406`）：以 `CLOCK_MONOTONIC`（`D_ClientNowUs`）節流至 35 Hz 並計量每格繪製與 tic 耗時。
   - `D_ClientTic`（`d_net.c:2343`）：
     1. 檢查 `I_NetClientQuitSignal()`（收到 `SIGINT`/`SIGTERM` → `D_ClientFinish(CLIENT_END_SIGNAL)`）。
     2. `D_ClientProcessEvents`（`d_net.c:1908`）：處理視窗事件；若使用者在選單按 `Quit Game` 並確認 `y`（`messageRoutine == M_QuitResponse`），先攔截改走 `D_ClientFinish(CLIENT_END_QUIT)`。
     3. `D_ClientRoomTic`（`d_net.c:1997`）：取所有可靠事件（`I_NetClientGetEvent`）與最新 `ROOM_STATUS`；收到 `I_NETEV_WELCOME` 後設相機、收到 `I_NETEV_READY_ACK` 於 stdout 印出唯一一次 `client_ready player_id=... session=...`；檢查 `I_NetClientOverflow()`。
     4. `I_NetClientGetSnapshot` → `D_ApplySnapshot`（`d_net.c:1370`）：整份合法性驗證通過後才套用，依序動態新增（`D_ClientAddPlayer`）、隱藏未出現或等待重生者（`D_ClientHidePlayer`）、偵測 `life_id` 變化重設角色（`D_ClientResetPlayer`）、以 `P_UnsetThingPosition` → 更新座標／角度 → `P_SetThingPosition` 維持 sector／blockmap 鏈結、更新自己血量／武器姿態與相機（`D_ClientCamera`）。
     5. `D_ClientCombatTic`（`d_net.c:2222`）：取出 `COMBAT_EVENT` 更新戰鬥訊息與紅閃（若收到未來 `life_id` 的自身受傷事件，先透過 `D_ClientPendingDamage` 暫存，等重生快照到達再觸發）。
     6. 每秒由 `D_ClientLogSecond`（`d_net.c:867`）寫出 `client_stats`、`render_stats` 與彙整 WARN `client_anomalies`。
4. **安全收尾（`D_ClientFinish`，`d_net.c:1885`）**：
   - `I_NetClientStop`（設 `atomic stop=1` → 寫 `wakefd[1]` → 網路執行緒送 `LEAVE` 並關 socket → `pthread_join`）→ `D_ClientReport`（單次防重入，印 `d05 summary:` / `d07 summary:`、寫 `client_exit_summary` JSONL）→ `I_NetLogClose`（最長等待 `I_NETLOG_CLOSE_MS = 2000 ms`）→ 正常 `exit`。

---

## 2. 重要資料結構、欄位單位與擁有權

| 結構與位置 | 核心欄位與單位 | 擁有權與同步方式 |
| --- | --- | --- |
| `i_netlink_t`（`i_netq.h:54`） | `snap`（單槽覆蓋最新快照）、`events`（可靠環形佇列，滿時設 sticky `overflow=1`）、`inputs`（滿時丟最舊）、`combat`（滿時覆蓋最舊並計 `dropped`）、`atomic_int stop`、`wakefd[2]` | 單一 `pthread_mutex_t lock` 保護四條通道與計數器；`stop` 為 atomic、`wakefd[1]` 僅 `write()`（async-signal-safe，不拿鎖） |
| `d_snapshot_t` / `d_snap_player_t`（`d_net.h:176-204`） | `server_tick`、`phase`、`player_count`（≤100）、`self_id`、`x/y/z`（DOOM `fixed_t` 16.16）、`angle`（BAM `angle_t`）、`health`（0..100）、`life_id`、`pose`（0..3）、`weapon_pose`（0..3） | 引擎端 host byte order 副本（非 wire 格式）；網路執行緒寫入副本、主執行緒整份複製取出，絕不傳遞引擎指標 |
| `i_netevent_t`（`i_net.h:95`） | `kind`（`I_NETEV_*`）、`code`（如 `player_id` 或 `I_NETEND_*`）、`arg`（如 `session_id`） | 透過可靠佇列由網路執行緒傳給主執行緒；滿載視為連線損壞 |
| `i_netcombat_t`（`i_net.h:124`） | `event_id`、`server_tick`、`attacker`、`victim`、`victim_life_id`、`damage`、`health_after`、`kind`（HIT/KILL/RESPAWN） | 僅供畫面與 HUD 呈現，世界權威狀態仍以快照為準 |
| `netlog`（`n_log*`，`i_net.c:1737`） | 程序共用 logger handle，寫入 `<root>/<run_id>/logs/client-<pid>.log` | 主執行緒在網路執行緒啟動前開啟、在 `pthread_join` 後關閉，因此網路執行緒讀取 handle 無須額外加鎖；嚴禁在持 `i_netq.h` 鎖或 signal handler 內呼叫 `n_log_emit` |
| `vissprites[MAXVISSPRITES]`（`r_things.h:35`、`r_things.c:289`） | 上限 512（原 128，陣列 40 KB）；`vissprite_framepeak`、`vissprite_dropped` | 僅主執行緒讀寫，`R_VisSpriteStats` 提供唯讀查詢 |

---

## 3. 與其他模組交換的資料

- **與 B（`libdnet.a` / `n_log`）**：共用協定 v1 編解碼、CRC、sendq 與 `n_log` API；不複製 codec，不依賴 Server 私有結構。
- **與 A（`tools/run_1plus99.c` 啟動器）**：接受 `-connect <host> -port <port>` 及環境變數 `DNET_RUN_ID`、`DNET_LOG_ROOT`（PR #39 已由 D 審查確認，`-logroot` 仍優先）；於收到 `READY_ACK` 後在 stdout 印出唯一一次 `client_ready player_id=... session=...`；收到 `SIGTERM` 後安全關閉。
- **與 C（引擎共用與 Room 契約）**：連線模式啟用 `fixedrules = true` 對齊 C02 地圖規則；角色移動透過 `P_UnsetThingPosition` / `P_SetThingPosition` 維護地圖鏈結；消費 Room 經 Worker 轉發的 `SNAPSHOT` 與 `COMBAT_EVENT`。

---

## 4. 原 DOOM 行為與本次修改的差異

1. **網路模式**：原版為 4 人 UDP P2P 鎖步並於本機執行 `G_Ticker` / `P_Ticker`；Client 模式完全旁路本地模擬與舊 P2P，只將權威快照套用到渲染物件。
2. **玩家與屍體生命週期**：原版重生會把舊 `mobj` 留在 `bodyque`（上限 32）再生成新物件；Client 對每個 `player_id` 僅保留一個 `mobj`，死亡時切姿態、等待重生時解除地圖鏈結隱藏、`life_id` 改變時重設重用，不累積屍體。
3. **Sprite 上限**：`MAXVISSPRITES` 128 → 512（以 `#ifndef` 允許測試覆寫），滿載時計入 `vissprite_dropped` 不再無聲丟棄。
4. **選單退出**：原版 `M_QuitResponse` → `I_Quit` → `M_SaveDefaults` 在 64 位元會因 `m_misc.c:326` 指標截斷而當機；連線模式改於 `D_ClientProcessEvents` 攔截確認退出，直接走 `D_ClientFinish` 確保送出 `LEAVE` 並排空 logger。

---

## 5. 設計理由與曾考慮的替代方案

- **為何網路執行緒不直接修改 `mobj`？** 原 DOOM 引擎狀態（thinker 串列、blockmap、sector 鏈結）與 X11 均非執行緒安全；讓網路執行緒只產出值副本、主執行緒單一寫入，可避免在引擎內大量加鎖與產生資料競爭（TSan 23 場驗證為 0 筆警告）。
- **四條佇列採不同滿載策略**：
  - `snap`：舊快照立刻過時，只留最新一份避免畫面累積延遲。
  - `events`：握手與斷線狀態不可遺失，滿載設 sticky `overflow` 強制當成斷線處理。
  - `inputs` / `combat`：過載時丟最舊保最新／保畫面流暢，並以 counter 記錄掉筆，不拖垮連線。
- **為何 `READY_ACK` 日誌事件命名為 `client_handover_ready`？** A 的啟動器把 Client stdout 與 stderr 合併掃描 `client_ready` 字樣；避開 `n_log` Console 事件白名單可防止該字樣被印出兩次導致啟動器誤判時機（已獲 A 在 PR #36 Approve）。

---

## 6. 正常案例與異常案例流程

### 正常案例（連線 → 對戰 → 選單退出）
1. 啟動 `./linux/linuxxdoom -connect 127.0.0.1 -port 55029` → `D_ClientStartTcp` 開啟 `n_log` 與網路執行緒。
2. `I_NetTcpThread` 完成非阻塞 `connect` → 送 `HELLO`（帶 WAD SHA-256）→ 收 `WELCOME` → 投遞 `I_NETEV_WELCOME`。
3. 主執行緒載完 E1M1（`fixedrules = true`）呼叫 `I_NetClientLevelReady` → 網路執行緒送 `READY` → 收 `READY_ACK` → 主執行緒在 stdout 印出 `client_ready`。
4. 收到 `MATCH_START` 後進入對戰：主執行緒 35 Hz 收集鍵鼠輸入送入 `inputs`；網路執行緒以 ≥20 ms 間隔送 `INPUT`，收 10 Hz `SNAPSHOT` 與 `COMBAT_EVENT` 推進佇列；主執行緒套用快照、更新 HUD 並每秒寫 `client_stats` / `render_stats`。
5. 使用者按 Esc → Quit Game → `y`，`D_ClientProcessEvents` 攔截並呼叫 `D_ClientFinish(CLIENT_END_QUIT)`：送 `LEAVE`、join 網路執行緒、寫 `client_exit_summary`、在 2 秒內關閉 logger、`exit(0)`。

### 異常案例（6 秒無 PONG 失聯，畫面不阻塞）
1. 對戰中 Server 停止回覆 `PONG`（即使仍在送快照或靜默）。
2. `I_NetTcpThread` 在 `I_NetTcpTimeout`（`i_net.c:1485`）偵測距上次有效 `PONG` 逾 6 秒 → 呼叫 `I_NetTcpEnd(t, I_NETEND_LINK)` → 寫 `WARN` 事件 `pong_timeout`（`code=5, errno=110`）→ 關閉 TCP socket → 投遞 `I_NETEV_DOWN(I_NETEND_LINK)` 並結束執行緒。
3. 主執行緒在 `D_ClientRoomTic` 取到 `I_NETEV_DOWN`，全程未曾卡在阻塞式 `recv()`；呼叫 `D_ClientFinish` 印出斷線原因、寫 `client_exit_summary`、排空 logger 後以非 0 退出碼結束。

---

## 7. 執行命令、觀察結果與證據（均在 `linuxdoom-1.10/` 執行，需先啟動 8-bit Xephyr）

```bash
bash tests/d01_fakesnap_smoke.sh      # PR #36 實測：兩次 17/17，另一次開視窗逾時（見 Issue #37）
bash tests/d02_net_thread_smoke.sh    # 34/34
bash tests/d02_tcp_smoke.sh           # 73/73（TSan 4 場 0 筆）
bash tests/d03_smoke.sh               # 77/77（TSan 6 場 0 筆，含 launcher client_ready 防誤判）
bash tests/d04_smoke.sh               # 94/94（TSan 8 場 0 筆，紅閃峰值 85）
bash tests/d05_smoke.sh               # 40/40（TSan 2 場 0 筆，固定規則同屏 99 sprite、34.91 FPS）
bash tests/d07_nlog_smoke.sh          # 90/90（TSan 3 場 0 筆，含選單 Quit 與 LD_PRELOAD 2 秒關閉逾時）
```

詳細數字與各輪證據目錄紀錄於 [D02.md](../plans/D/tasks/D02.md)、[D03.md](../plans/D/tasks/D03.md)、[D04.md](../plans/D/tasks/D04.md)、[D05.md](../plans/D/tasks/D05.md)、[D07.md](../plans/D/tasks/D07.md)。

---

## 8. 已知限制與待釐清問題

- **尚未對真 Server / 真 Room 聯測**：目前所有證據皆對 D 測試替身或 A07 假 Server／A mock server 跑過，T09、T10、T16、T19 跨程序日誌關聯待 B02／B04b 接通後補齊。
- **尚未補真實畫面截圖與人工目視確認**（D07 後段）。
- **Issue #37（Open）**：WSL2 / Xephyr 下 `f_wipe.c:190-196` `wipe_doMelt` 偶發卡住導致 timeout（已分析與 `i_system.c` `gettimeofday()` 時間回撥導致 `tics < 0` 傳入 `while (ticks--)` 高度相關，待確認修正方式）。
- **`I_Error` 與 `SIGKILL`** 不經 `D_ClientFinish`，不會寫入 `client_exit_summary`。

---

## 9. 導讀日期、Reviewer 與待修正項目

- **導讀日期**：待排程
- **Reviewer**：待指派（非作者組員 A／B／C 任一位）
- **驗收狀態**：待驗收

### 口述自測練習題（建議先不看筆記自行從原碼追蹤）
1. 網路執行緒收到一個 `SNAPSHOT` frame 後，經過哪些函式與佇列，最後才讓畫面上另一個玩家移動？為什麼不能直接在網路執行緒改 `mo->x` / `mo->y`？
2. `D_ApplySnapshot` 為什麼一定要先呼叫 `P_UnsetThingPosition(mo)` 再改座標，改完再呼叫 `P_SetThingPosition(mo)`？少做會發生什麼事？
3. 同一名玩家死掉又重生時，Client 怎麼區分舊命與新命？如果 `COMBAT_EVENT` 比新命的 `SNAPSHOT` 早到怎麼處理？
4. 沒有收到新快照、或 Server 6 秒沒回 `PONG` 時，主執行緒畫面會發生什麼事？為什麼不會卡死？
5. 為什麼 `I_NetLogOpen` 建出的 handle 讓兩條執行緒共用卻不需要加鎖？在哪些地方絕對不能呼叫 `n_log_emit`？
