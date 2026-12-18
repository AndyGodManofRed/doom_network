# D06 任務實作計畫：圖形 Client 的日誌放進 launcher 的 run 目錄

## 核准內容

- 現任主責 A（D06 由 A 負責，D 審查圖形端行為）。來源是 A 在 [PR #36 的審查](https://github.com/AndyGodManofRed/doom_network/pull/36#pullrequestreview-6394073000)答應：#36 合併後由 A 讓 launcher 幫圖形 Client 設 `DNET_LOG_ROOT`。
- 計畫 v1：A 主責 2026-12-18 回覆「Approve plan v1」核准。
- 基準：`a@187e26f`（#36 合併後的 main-dev）。`a` 目前沒有開著的 PR。
- 任務類別：實作。只改 A 的檔案，不改協定、`libdnet`、圖形 Client 或 D 的測試。

### 目標與驗收

問題：launcher 和 loadgen 的 JSONL 日誌寫在 `<--log-dir>/<run-id>/logs/`。D07 之後圖形 Client 也寫 JSONL 日誌，會沿用 launcher 設的 `DNET_RUN_ID`，但根目錄看 `-logroot`、`DNET_LOG_ROOT`，都沒有時用目前目錄下的 `artifacts`。launcher 沒有設 `DNET_LOG_ROOT`，同一個 run 的日誌會分在兩個地方（#36 審查時在 d03 第 7 段的證據裡看到）。

驗收：

- launcher 啟動子程式前把 `DNET_LOG_ROOT` 設成 `--log-dir`（預設 `artifacts`）。呼叫端另外設的值也以 `--log-dir` 取代，三個程式的日誌一定在同一個目錄。
- d06 驗證 Client 收到的 `DNET_LOG_ROOT` 等於 `--log-dir`，呼叫端另設不同值時也一樣；舊版 launcher 在新檢查會失敗。
- d03 第 7 段用真的圖形 Client，Client 的日誌和 launcher、loadgen 在同一個 `<run-id>/logs/`。
- 原有的 D06、D03、A04、單元測試不退步。

### 範圍

| 檔案 | 變更 |
| --- | --- |
| `linuxdoom-1.10/tools/run_1plus99.c` | 緊接 `setenv("DNET_RUN_ID", …)` 加 `setenv("DNET_LOG_ROOT", o.log_dir, 1)`；檔頭註解與 `--log-dir` 說明加上 Client |
| `linuxdoom-1.10/tests/lg_fake_client.c` | 第一行輸出多印 `DNET_LOG_ROOT=` |
| `linuxdoom-1.10/tests/d06_launcher_smoke.sh` | 情境 12 加兩項檢查 |
| `mine/doc/our_doom/plans/A/tasks/D06-client-log-root.md` | 本紀錄 |

D 的 `d03_smoke.sh` 呼叫 launcher 時，`DNET_LOG_ROOT` 和 `--log-dir` 給同一個值（第 336、353 行），不受影響。

### 驗證計畫

環境：nsp-final（Ubuntu VM），gcc 15.2，基準 `187e26f`。

- 必要：`d06_launcher_smoke.sh`、`d03_smoke.sh`、`a04_loadgen_smoke.sh`、`a_unit_tests.sh`。
- 必要，一次性對照：改動前的 launcher 配新的 d06，新檢查要失敗。

### 核准版本紀錄

| 版本 | 日期 | 內容 | 核准 |
| --- | --- | --- | --- |
| v1 | 2026-12-18 | launcher 把 `DNET_LOG_ROOT` 設成 `--log-dir` | A 主責 2026-12-18 確認 |

## 執行紀錄

- 修復輪次：`0/3`。
- 2026-12-18：依 v1 實作。

### 驗證結果

| 項目 | 結果 |
| --- | --- |
| 舊版對照 | `187e26f` 原本的 launcher 配新的 d06：兩項新檢查失敗（Client 收到空的 `DNET_LOG_ROOT`、呼叫端的值沒有被取代），其餘通過 |
| `d06_launcher_smoke.sh` | ALL PASS，含兩項新檢查 |
| `d03_smoke.sh` | ALL PASS。第 7 段用真的圖形 Client，`client-*.log`、`launcher-*.log`、`loadgen-*.log` 都在同一個 `<run-id>/logs/`。d03 本來就把 `DNET_LOG_ROOT` 和 `--log-dir` 設成同一個值，這項只證明沒有退步，區分新舊行為靠 d06 |
| `a04_loadgen_smoke.sh`、`a_unit_tests.sh` | ALL PASS |
| 建置 | `make`、`make lib`、`make server` 通過 |
