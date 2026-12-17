# A04 任務實作計畫：大廳心跳與每秒流量統計

## 核准內容

- 現任主責 A。來源是 B 的跨組整合提案 [PR #30](https://github.com/AndyGodManofRed/doom_network/pull/30) 第 3 項，A 在[回覆](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7793809958)中答應補上兩件事，B 已記入 #30。
- 計畫 v1：A 主責 2026-12-17 在與 Agent 的工作對話中指示「繼續把可以做的做完整」後實作。2026-12-17 A 主責回覆「OK，照你的做」確認計畫與提交。
- 基準：`a@127ab4b`（#22 合併後的 main-dev）。`a` 目前沒有開著的 PR。實作期間 main-dev 合併 #27 到 `cc347ec`，沒有改到本任務的檔案；最終驗證在 `cc347ec` 上做。
- 任務類別：實作。只改 A 的檔案，不改協定、`libdnet` 或其他角色的介面。

### 目標與驗收

問題：

1. loadgen 從收到 WELCOME 到開始送 INPUT 之間只收不送。B05 上線後，Server 會把 6 秒沒有收到 frame 的連線判為失聯。早加入的 bot 若在大廳或倒數中等超過 6 秒，就會被斷線。
2. 每秒統計只有 INPUT、ACK、快照的筆數，位元組只有整場總數。B05 要用正常流量的尖峰驗證每條連線的限流（#30 建議 100 frames/s、16 KiB/s），需要每秒、每條連線的數字。

驗收：

- 從 WELCOME 起，bot 每 2 秒送一次 PING，直到開始送 INPUT 為止。等待其他執行緒、等 READY_ACK、等 MATCH_START 時都會送。
- 大廳的 PONG 只計數，不算進 PING RTT 統計。
- 每秒一列流量：全體 bot 送出與收到的 frame 數、位元組數，以及送出最多的那個 bot 的 frame 數與位元組數。
- 等待超過 6 秒仍能開局，有可重跑的測試；舊版在同樣條件下會失敗。
- 原有的 A04、D06、單元測試不退步，ThreadSanitizer 沒有回報。

### 範圍、介面與實作步驟

| 檔案 | 變更 |
| --- | --- |
| `linuxdoom-1.10/n_loadgen.c` | 大廳 PING（`lobby_ping()`、`gate()`）、每秒流量（`traffic_second()`、`traffic.csv`） |
| `linuxdoom-1.10/n_lgstats.h`、`n_lgstats.c` | 每個執行緒加 `frames_tx`、`frames_rx` 計數 |
| `linuxdoom-1.10/tests/lg_fake_room.c` | 新增 `--idle-kick-ms MS`：連線 MS 毫秒沒送 frame 就關閉（模擬 B05 的 6 秒規則，預設關） |
| `linuxdoom-1.10/tests/a04_loadgen_smoke.sh` | 情境 1 加流量檢查，新增情境 12、13 |
| `mine/doc/our_doom/plans/A/tasks/A04-D06-logging.md` | 事件表加 `loadgen_traffic` |
| `mine/doc/our_doom/plans/A/README.md`、本紀錄 | 索引與紀錄 |

做法：

1. **大廳 PING**。收到 WELCOME 時設 `lobby = 1`，下一次 PING 排在 2 秒後。`wait_for()` 每輪處理完收到的資料後呼叫 `lobby_ping()`，時間到就送 PING。開始送 INPUT 前把 `lobby` 清為 0，之後由原本的 steady-state 迴圈每 2 秒送 PING。
2. **等其他執行緒時也送**。原本 `joined`、`started` 兩道 barrier 會讓 bot 卡住不收不送。改成先進 `gate()`：每個執行緒到了就把計數加 1，還沒到齊前，已加入的 bot 每 100 ms 呼叫一次 `wait_for()` 收資料、送 PING。到齊後再進原本的 barrier，這時 barrier 立刻放行；main 照舊只等 barrier，所以 main 設定 `g_t0` 時沒有 bot 還在讀它。
3. **等待中斷線**。`gate()` 裡讀到 EOF 時，標記 lost 並記 `connection_lost closed`。`do_ready()` 讀到 EOF 時停止 PING，原本的 `start_failed closed` 紀錄不變。
4. **frame 計數**。`send_msg()` 每送一個 frame 加 `frames_tx`，`handle()` 每解出一個 frame 加 `frames_rx`。
5. **每秒流量**。main 每秒印進度時呼叫 `traffic_second()`：用每個 bot 上一秒的累計值算出這一秒的差，加總成全體，並記下最大的那個 bot。結果存成一列，另寫一筆 `loadgen_traffic` log；結束時寫 `traffic.csv`。起點是開局後，所以不含大廳流量。

輸出：

- `traffic.csv`：`second,phase,frames_tx,frames_rx,bytes_tx,bytes_rx,max_bot_frames_tx,max_bot_bytes_tx`。phase 是 warmup、measure 或 drain。秒數對齊 stdout 的 `[ Ns]` 進度列，是整秒區間，不是滾動視窗。
- `summary.csv` 新增 `lobby_pings`、`lobby_pongs`、`peak_bot_frames_tx_per_s`、`peak_bot_bytes_tx_per_s`；`summary.txt` 新增對應兩行。
- log 事件 `loadgen_traffic`（INFO，每秒一筆）：`frames_tx_per_s`、`frames_rx_per_s`、`bytes_tx_per_s`、`bytes_rx_per_s`、`max_bot_frames_tx_per_s`、`max_bot_bytes_tx_per_s`。`loadgen_stats` 已有 6 個計數，加上去會超過 Logger 上限 8，所以分成另一筆。

不做的事：

- 大廳裡不判斷 6 秒沒收到 PONG 就斷線。等待時間由原本的 `--start-timeout` 限制；逾時表等 B 在 B05 定案後再核對。
- 不做「卡頓後補送」的尖峰模式。loadgen 落後時照舊跳過，不補送。

### 驗證計畫

環境：nsp-final（Ubuntu VM），gcc 15.2。在 main-dev 的 git 工作樹套上本次變更（先在 `127ab4b`，最終在 `cc347ec`）。

- 必要：`bash linuxdoom-1.10/tests/a04_loadgen_smoke.sh`（含情境 12、13 與情境 1 的流量檢查）。
- 必要：`bash linuxdoom-1.10/tests/d06_launcher_smoke.sh`、`bash linuxdoom-1.10/tests/a_unit_tests.sh`。
- 必要，一次性對照：舊版 loadgen（`127ab4b`）在情境 12 的條件下，10 個 bot 都被假房間斷線。
- 路徑含空白的目錄也跑一次 A04。

### 核准版本紀錄

| 版本 | 日期 | 內容 | 核准 |
| --- | --- | --- | --- |
| v1 | 2026-12-17 | 大廳每 2 秒 PING、每秒 frame／位元組統計、`--idle-kick-ms` 測試 | A 主責 2026-12-17 確認 |

## 執行紀錄

- 修復輪次：`1/3`。
- 2026-12-17：依 v1 實作。
- 2026-12-17：main-dev 前進到 `cc347ec`（#27），在新基準上重跑全部測試。
- 2026-12-17：第 1 輪修正。B 在 #33 審查（`7b8617b`）指出：`do_ready()` 插入「斷線就停止心跳」的判斷後，原本接在 `if (r != 1)` 的 `else` 改接到新的 `if`，READY 逾時或被拒絕後 bot 仍會等 MATCH_START，失敗原因被 `match_start_timeout` 蓋掉。修正：用大括號把 READY 失敗的處理包起來，只有收到 READY_ACK 才等開局。假房間加 `--ready silent|refuse`，A04 加情境 14、15。A 主責 2026-12-17 回覆「Approve the fix」核准本輪修正。

### 驗證結果

| 項目 | 結果 |
| --- | --- |
| 舊版對照 | `127ab4b` 的 loadgen，10 bot、倒數 8 秒、`--idle-kick-ms 6000`：假房間斷線 10 個，開局 0／10，exit 1 |
| 新版同條件 | 開局 10／10，exit 0；大廳 PING 送 40、回 40；假房間斷線 0 |
| 流量 | 10 bot 量測中每秒全體約 340～360 frames；最忙 bot 35～36 frames/s、約 1.4 KB/s |
| `a04_loadgen_smoke.sh`（`cc347ec`） | ALL PASS，含情境 1 流量檢查、情境 8 ThreadSanitizer 30 bot 無回報、情境 12、13 |
| A04，路徑含空白（`cc347ec`） | ALL PASS |
| `d06_launcher_smoke.sh`、`a_unit_tests.sh`（`cc347ec`） | ALL PASS |
| 其他組的測試（`cc347ec`） | `make`、`make lib`、`make server`、全部 `make test-*`，C01–C04、D01、D02a、D02b 都通過 |
| 第 1 輪，舊版對照 | `7b8617b` 的 loadgen 配新測試（main-dev `337df9d`）：情境 14、15 失敗 4 項，兩種情況都約 4.76 秒才結束，原因記成 `match_start_timeout` |
| 第 1 輪，修正後（`337df9d` 合併本分支） | 情境 14：5 個 `ready_ack_timeout`，1.27 秒結束；情境 15：5 個 `ready_refused`，0.26 秒結束。`a04_loadgen_smoke.sh`、`d06_launcher_smoke.sh`、`a_unit_tests.sh` ALL PASS；`make`、`make lib`、`make server` 與 7 個 `make test-*` 通過；`d03_smoke.sh` 補第 318 行的暫時副本 ALL PASS |
| `d03_smoke.sh`（`cc347ec`） | 第 7 段失敗：launcher 沒連 `libdnet.a`，是 main-dev 原有問題（#22 起），已在 #28 告知 D。把 `d03_smoke.sh:318` 加上 `linux/lib/libdnet.a -lcrypto` 的暫時副本 ALL PASS，第 7 段用本次的 loadgen 和真圖形 Client 開局成功 |
