# A04／D06 任務實作計畫：loadgen 與 1＋99 啟動器接入共用 Logger

## 核准內容

- 現任主責 A，審查者尚未指定。依據是 [Logging 規格](../../../11_logging.md)的主責表：A 負責把 loadgen 和 1＋99 啟動器接入 Logger，接入工作屬於 A 原本的 A04（loadgen）和 D06（啟動器）任務，B 不代寫。
- 計畫 v1：A 主責於 2026-12-14 在與 Agent 的工作對話中核准，沒有團隊頻道或 PR 引用。
- 依賴：
  - B 的 PR #18（A03 Logger，`b@bd52210`，尚未合併）提供 `n_log.h` 與 `libdnet.a` 裡的 logger。
  - 本機尚未提交的 [A04 轉接層](A04.md)。測試腳本靠它連結 `libdnet.a`。
- 基準：`a@619ee2d` 加上 A04 轉接層的工作樹。依團隊規則，要等 PR #17、PR #18 合併，並把 main-dev 合回 `a` 之後才 commit。
- 任務類別：實作。只改 A 的檔案，不改 `n_log.*`、協定或其他角色的介面。

### 目標與驗收

規格要 A 做到的事：

- 記錄模擬 session 的結果、啟動失敗、超時、清理，以及每秒與最終統計。
- 一個 loadgen 程序共用一個 logger，不替每個 bot 開 writer。
- 核對統計數字與日誌掉筆。
- 啟動器保留 run 資料，同一個 run 的 log 放在一起。

驗收方式：

- 100 個 bot 只寫一個 log 檔，檔案內容是合法的 JSON Lines，`tid` 可以分出 100 個 bot 執行緒。
- 加入、開局、斷線、加入失敗都有對應事件，原因用固定的代碼。
- 每秒一筆統計，結束時一筆總結。不會每個 INPUT 都寫一筆。
- `summary.txt` 和 `summary.csv` 記錄 logger 的寫入數與掉筆數；寫入數等於檔案行數。
- 啟動器和 loadgen 的 log 在同一個 `<log-dir>/<run-id>/logs`。
- 原有的 A04、A05、A06、D06 測試全部通過，ThreadSanitizer 和 ASan／UBSan 沒有回報。

### 範圍、介面與實作步驟

| 檔案 | 變更 |
| --- | --- |
| `linuxdoom-1.10/n_loadgen.c` | 新增 `log_start()`、`log_finish()`、`lg_event()`、`lg_emit()`、`lg_session()`，以及 `--log-dir` 選項；summary 檔多 logger 統計；第 2 輪：logger 關閉逾時後以 `_exit()` 結束；建立 logger 時擋住 SIGINT／SIGTERM |
| `linuxdoom-1.10/tools/run_1plus99.c` | 新增 `lg()` 與 `--log-dir`（也傳給 loadgen）；在每個步驟記事件；子程序 exec 失敗時改用 `write()` 輸出錯誤；v1.1 新增 `pick_run_id()`，沿用既有的 `DNET_RUN_ID`；第 2 輪：logger 關閉逾時後以 `_exit()` 結束；子程序改用 `posix_spawnp()` 啟動；建立 logger 時擋住 SIGINT／SIGTERM／SIGCHLD |
| `linuxdoom-1.10/tests/a_log_summary.py` | 新增。檢查 JSONL 格式，並依事件、原因統計筆數 |
| `linuxdoom-1.10/tests/a04_loadgen_smoke.sh`、`d06_launcher_smoke.sh` | 每次執行都指定 log 目錄，新增 log 檢查；啟動器改連 `libdnet.a`；v1.1 在 D06 新增預設 run ID 與不合規 run ID 兩個情境；第 2 輪新增 A04 第 10、D06 第 13 情境（log 寫檔卡住）與 A04 第 11、D06 第 14 情境（執行緒訊號遮罩），D06 第 7 情境改檢查 `posix_spawnp` 回傳的錯誤 |
| `linuxdoom-1.10/tests/a_slow_flush.c` | 第 2 輪新增。測試用 LD_PRELOAD 小程式：寫入總結事件後的下一次 `fflush` 握住 FILE 鎖睡 10 秒，模擬磁碟卡住 |

事件（component：loadgen 或 launcher）：

| 程序 | 事件 | 等級 | 內容 |
| --- | --- | --- | --- |
| loadgen | `loadgen_start` | INFO | 人數、seed、送出頻率、warmup、時長；reason 為同步方式 |
| loadgen | `session_joined` | INFO | player_id、session_id、bot 編號 |
| loadgen | `join_failed` | WARN | reason：room_full、match_in_progress、timeout、connect_failed 等；有 ERROR 時加 code |
| loadgen | `match_start` | INFO | 每個 bot 一筆，帶 server_tick |
| loadgen | `start_failed` | WARN | reason：ready_ack_timeout、match_start_timeout、server_error 等 |
| loadgen | `connection_lost` | WARN | reason：silence（6 秒沒收到資料）或 closed |
| loadgen | `loadgen_stats` | INFO | 每秒一筆：active、input_per_s、ack_per_s、snap_per_s、timeouts_total、errors_total |
| loadgen | `loadgen_traffic` | INFO | 每秒一筆：全體與最忙 bot 的 frame 數、位元組數（[大廳心跳與流量統計](A04-lobby-traffic.md)新增） |
| loadgen | `stop_requested` | INFO | 收到 SIGINT／SIGTERM |
| loadgen | `loadgen_summary` | INFO | joined、started、input_sent、input_ok、input_timeouts、lost、ack_p99_us、hits |
| launcher | `launcher_start` | INFO | bots、expect_players |
| launcher | `child_started`、`child_exit` | INFO | reason 為 client 或 loadgen；pid、exit_code 或 signal |
| launcher | `child_start_failed` | ERROR | reason 為 client 或 loadgen；message 為 `posix_spawnp` 的錯誤（第 2 輪） |
| launcher | `child_killed` | WARN | SIGTERM 後未結束，改送 SIGKILL |
| launcher | `client_ready`、`bots_joined`、`match_start` | INFO | 人數檢查用的數字 |
| launcher | `launcher_result` | INFO／ERROR | reason：ok、failed、interrupted；message 為失敗原因 |

設計要點：

- 檔案位置沿用 n_log：`<log-dir>/<run-id>/logs/<role>-<pid>.log`。`--log-dir` 預設為 `artifacts`。啟動器的預設輸出目錄是 `artifacts/<run-id>`，所以 log 就在 run 資料夾底下的 `logs/`。
- run id：環境已有 `DNET_RUN_ID` 時，啟動器沿用它，讓先啟動的 Server 和啟動器、loadgen 的 log 放在同一個 run 目錄。沒有時才自己產生 `run-日期-時間-pid`。沿用前依 n_log 的規則檢查（1～63 個英數、`_`、`-`），不合規就以 exit 2 結束，因為這個值也是輸出目錄名稱。loadgen 單獨執行時，由 n_log 自動產生本機 ID。（v1.1）
- loadgen 在建立 bot 執行緒之前就初始化 logger，結束時先寫總結再關閉 logger，然後才把 logger 統計寫進 summary 檔。
- 啟動器在 logger 執行緒啟動之後才建立子程序，改用 `posix_spawnp()`：另開 process group、SIGINT／SIGTERM／SIGCHLD 還原為預設、清空 signal mask、stdin 接 `/dev/null`、stdout／stderr 接 pipe，都由參數設定，子程序裡不執行我們的程式碼，碰不到從 logger 執行緒複製過去的鎖。exec 失敗（例如找不到檔案）由 `posix_spawnp` 直接回傳錯誤，啟動器記 `child_start_failed`。log 檔由 n_log 以 `O_CLOEXEC` 開啟，子程序不會繼承。（第 2 輪，原本是 fork 加 `execvp`）
- logger 的 writer 執行緒會繼承建立時的 signal mask。loadgen 與啟動器在 `n_log_init` 前後暫時擋住 SIGINT、SIGTERM（啟動器再加 SIGCHLD），所以只有主執行緒會執行訊號處理函式。（第 2 輪）
- 啟動器把 n_log 的 Console 輸出關掉，因為 `ev()` 已經會印出每個步驟。loadgen 維持預設，WARN 以上會印到 stderr。
- Logger 初始化失敗不會中止壓測，summary 會記成 `logger off`。
- Logger 關閉逾時（2 秒）時，writer 執行緒可能卡在 log 檔的 `fflush` 裡並握著該 FILE 的鎖；`exit()` 會 flush 所有 FILE 而跟著等。所以逾時後，loadgen 與啟動器先關掉自己的輸出檔、flush stdout／stderr，再用 `_exit()` 結束。（第 2 輪）

### 驗證計畫

環境：nsp-final（Ubuntu VM，gcc 15.2）。暫存資料夾放 `origin/b`（`bd52210`）的檔案，再覆蓋本機 A 的工作樹檔案；測完刪除。

- 必要：`tests/a_unit_tests.sh`、`tests/a04_loadgen_smoke.sh`、`tests/d06_launcher_smoke.sh`。
- 必要：以 ASan／UBSan、ThreadSanitizer 分別編譯啟動器和 loadgen，用 30 個 bot 跑完整流程。

### 核准版本紀錄

| 版本 | 日期 | 內容 | 核准 |
| --- | --- | --- | --- |
| v1 | 2026-12-14 | loadgen 與啟動器接入 n_log，加上 log 檢查；等 #17、#18 合併再提交 | A 主責 |
| v1.1 | 2026-12-15 | 啟動器沿用既有的 `DNET_RUN_ID`，讓 Server 與啟動器的 log 在同一個 run 目錄；D06 加兩個情境。起因是 PR #21 實測時發現兩邊的 run ID 不同。基準改為 `a@d45d556`（#17、#18、#20 已合併） | A 主責，2026-12-15 在工作對話中核准 |

## 執行紀錄

- 修復輪次：`2/3`。
- 2026-12-14：依 v1 實作。驗證時發現我寫的 ASan 驗證腳本把執行檔和輸出目錄取了同一個名字，第一次那段沒有跑到；改名後重跑，結果如下表。這是驗證腳本的問題，不是程式的問題，不計入修復輪次。
- 2026-12-14 第 1 輪：PR #18、#20 合併後，`a` 快轉到 main-dev `d45d556` 重跑。A04 第 3 個情境（Server 停住）沒有帶 `--log-dir`，會在 `linuxdoom-1.10/artifacts/` 留下一份 loadgen log。先前只檢查上一層的 `artifacts/`，所以沒發現。已補上 `--log-dir "$LOGS"`，改為檢查所有 `artifacts/` 目錄後重跑。
- 2026-12-15：依 v1.1 實作 run ID 沿用（`pick_run_id()`），D06 新增第 12 情境。一次通過，不計修復輪次。
- 2026-12-15 第 2 輪：B 在 PR #22（`eb67306`）審查提出三點。第 1 點「logger 關閉逾時後程序仍晚結束」先在 VM 重現再修，見下表。第 2 點（fork 後的 `execvp`）依 B 的建議改用 `posix_spawnp()`；第 3 點在建立 logger 時以 `pthread_sigmask` 擋住停止訊號。三點都在這一輪處理，A 主責於工作對話中決定。

### 驗證結果

| 檢查 | 必要／選擇性 | 環境與命令 | Exit code | 結果與證據 |
| --- | --- | --- | --- | --- |
| 單元測試 | 必要 | `tests/a_unit_tests.sh` | 0 | PASS（轉接層、A05、A06） |
| A04 smoke | 必要 | `tests/a04_loadgen_smoke.sh` | 0 | PASS。100 人：1 個 log 檔，100 筆 session_joined 來自 100 個執行緒，100 筆 match_start，每秒 1 筆統計（共 11 筆），掉筆 0，寫入 213 筆＝檔案 213 行。101 人：1 筆 join_failed room_full。開局後加入：join_failed match_in_progress。Server 停住：10 筆 connection_lost silence。SIGINT：stop_requested 與總結都有寫入 |
| D06 smoke | 必要 | `tests/d06_launcher_smoke.sh` | 0 | PASS。啟動器與 loadgen 的 log 在同一個 run 目錄；啟動器 log 有 2 筆 child_started、client_ready、bots_joined、match_start、result ok；loadgen log 有 99 筆 session_joined；loadgen 路徑錯誤時子程序印出 `exec failed: /nonexistent/doom-loadgen`，啟動器 log 記 result failed |
| ASan／UBSan | 必要 | 30 bot 完整流程 | 0 | 無回報；啟動器 logger 寫入 9 筆、掉筆 0 |
| ThreadSanitizer | 必要 | 同上 | 0 | 無回報 |
| 路徑含空格 | 必要 | 套用 A04 第 1 輪的陣列修正（PR #20 `d8a1c23`）後，在 `~/sp test/…` 重跑三組測試 | 0 | PASS。單元測試全過，A04 41 項、D06 39 項全過 |
| 測試不留多餘的 log | 必要 | 檢查暫存資料夾裡的 `artifacts/` | — | 第一次只查上一層，結論不完整，見第 1 輪 |
| 正式分支重跑（第 1 輪後） | 必要 | `a@d45d556`（已含 n_log 與轉接層）加本次修改，在 `~/lt2` 與 `~/sp test/lt2` 各跑單元測試、A04、D06；另以 ASan／UBSan、ThreadSanitizer 跑 30 bot 完整流程 | 0 | PASS。兩個資料夾都是單元測試全過、A04 41 項、D06 39 項；所有 `artifacts/` 只剩 smoke 的證據目錄。兩種 sanitizer 皆無回報，啟動器 logger 寫入 9 筆、掉筆 0 |
| v1.1 run ID 沿用 | 必要 | 同上兩個資料夾重跑全部測試；D06 第 12 情境 | 0 | PASS。單元測試全過、A04 41 項、D06 43 項（多 4 項：沿用 `d06-shared`、兩份 log 都在該目錄、`bad/id` 以 exit 2 拒絕、未建立輸出目錄）。ASan／UBSan、ThreadSanitizer 無回報 |
| v1.1 與真 Server 同一 run | 選擇性 | `b@2cf4710` 的 `doom-server` 與啟動器設同一個 `DNET_RUN_ID`，啟動器 `--watch-pid` 指向 Master | 啟動器 1（預期） | 8 份 log 在同一個 run 目錄：Server 6 份、啟動器與 loadgen 各 1 份；監看找到 Master 底下的子程序。B01 的 Worker 還不 accept，bot 加入不了，所以啟動器回 1 |
| 第 2 輪重現（修正前） | 必要 | `eb67306`，LD_PRELOAD 讓 log 檔的某次 `fflush` 卡 6 秒；三組：不卡、卡但不握 FILE 鎖（對照）、卡且握鎖；5 bot、3 秒 | 0 | loadgen 結束於 3.68／5.70／9.13 秒；啟動器 4.00／5.92／9.87 秒。只有握鎖組等到卡住結束才離開。gdb：主執行緒停在 `exit()`→`_IO_cleanup`→`_IO_flush_all` 等鎖，writer 停在 `n_log_sink_flush`→`fflush`。loadgen 的 summary 檔在逾時後立即寫出（5.58 秒） |
| 第 2 輪新測試抓得到問題 | 必要 | 新的 A04 第 10、D06 第 13 情境跑在未修正的 `eb67306` 程式上（一般路徑與含空格路徑） | 1（預期） | 兩個情境都 FAIL：12.6 秒、12.9 秒才結束，卡住結束訊息有出現 |
| 第 2 輪修正後 | 必要 | `eb67306` 加本輪修改，在 `~/fix22` 與 `~/sp test/fix22` 各跑單元測試、A04、D06 | 0 | PASS。單元測試全過、A04 44 項、D06 46 項。log 寫檔卡 10 秒時，loadgen 4.6 秒、啟動器 4.9～5.0 秒結束（逾時 2 秒後立即離開），summary 與 `close_timeout` 都有記錄。所有 `artifacts/` 只剩 smoke 證據；`/tmp` 的暫存 shim 目錄已清除 |
| 第 2 輪第 2、3 點新測試抓得到問題 | 必要 | 新的 A04 第 11、D06 第 7、第 14 情境跑在未修正的 `eb67306` 程式上 | 1（預期） | 都 FAIL：舊程式的 logger 執行緒沒有擋 SIGINT／SIGTERM；loadgen 路徑錯誤時沒有 `child_start_failed` |
| 第 2 輪三點都修正後 | 必要 | 在 `~/fix22` 與 `~/sp test/fix22` 各跑單元測試、A04、D06 | 0 | PASS。單元測試全過、A04 46 項、D06 48 項。路徑錯誤時啟動器記 `cannot start /nonexistent/doom-loadgen: No such file or directory`；logger 執行緒的 SigBlk 含 SIGINT、SIGTERM（啟動器再含 SIGCHLD） |
| 第 2 輪子程序狀態 | 選擇性 | 5 bot 跑啟動器，讀 `/proc/<pid>/status` | 0 | client 的 pgid 等於自己的 pid（自己一個 group）；SigBlk 為 0、SIGINT 未被忽略也沒有處理函式。SIGPIPE 仍為忽略，與修改前相同 |
| 第 2 輪 sanitizer | 必要 | ASan／UBSan、ThreadSanitizer，30 bot 完整流程 | 0 | 無回報；啟動器 logger 寫入 9 筆、掉筆 0 |
| 跨角色同一 run（T19） | 必要 | 真 Server、Room、圖形 Client | — | BLOCKED。等 B、C、D 的接入與真 Server |

### 交接與主責導讀

- 未完成：T19 跨角色整合。PR #17、#18、#20 已合併，正式分支重跑已完成。
- 主要入口：
  - loadgen 的 `log_start()`、`lg_session()`（bot 執行緒呼叫）、`run_progress()` 內的每秒統計，以及 `log_finish()`。
  - 啟動器的 `pick_run_id()`、`setup()` 尾段（擋訊號後建立 logger）、`spawn()`（`posix_spawnp`）與 `lg()`。
- 資源與執行緒：
  - 整個 loadgen 程序只有一個 `n_log_t`。主執行緒在建立 bot 執行緒前開啟，等所有 bot 執行緒 join 之後才關閉，所以關閉時已經沒有其他執行緒在寫。
  - `n_log_emit` 在回傳前會複製事件，所以 bot 傳給它的是自己堆疊上的區域變數也沒問題。
- 錯誤案例：Logger 佇列滿時，`n_log_emit` 回 `N_LOG_DROPPED`。bot 不會等待，掉筆數記在 `summary.csv` 的 `log_dropped`。
- 錯誤案例：磁碟卡住導致 logger 關閉逾時時，`g_log` 仍不是 NULL。loadgen 的 `main()` 與啟動器的 `cleanup()` 據此改用 `_exit()`，不讓 `exit()` 去等 writer 握住的 FILE 鎖。
- 主責導讀與審查：尚未進行。
