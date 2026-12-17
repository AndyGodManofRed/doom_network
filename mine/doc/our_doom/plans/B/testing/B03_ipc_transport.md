# B03 IPC 傳輸測試矩陣 v1

由 B 維護。依據為[資料通道契約](../design/B03_ipc_channel.md)。所有命令在 Linux 的 linuxdoom-1.10 執行，根目錄需有既有 doom1.wad 供 B01 回歸。先用 make test-ipc-records 建立 codec 基準。

## 獨立 Linux 測試

入口 make test-ipc-sockets。每次記錄核心版本、要求與實際 SO_SNDBUF／SO_RCVBUF、停止讀取後成功筆數及第一個 EAGAIN。容量隨 Linux 核心而異。歷史 WSL 數據見 [B03](../tasks/B03.md)。

| 案例 | 刺激 | 成功條件 |
| --- | --- | --- |
| S01 | 以 B01 旗標建立 socketpair | 兩端為非阻塞、CLOEXEC |
| S02 | Worker 送 65,556-byte record | 逐 byte 相符並通過 IPC decode；只驗 framing 上限 |
| S03 | Room 送 4,060-byte 百人快照模板 | 逐 byte 相符，方向與 record 合法 |
| S04–S05 | 兩種尺寸各暫停讀取再恢復 | 可重現 EAGAIN，排空後同筆可重試，沒有多餘資料 |
| S06 | 降低發送緩衝區再傳最大 record | EMSGSIZE，對端無殘片 |
| S07 | 太小的接收區 | MSG_TRUNC，下一筆仍能獨立讀取 |
| S08–S09 | 兩端輪流送資料後關閉 | 對端先收既有資料再讀到 EOF |
| S10 | 重複開關並比對 /proc/self/fd | 無 FD 淨增加 |

## 2026-12-17 Linux 實測

基準 b@1268760，另套用本批 Makefile 和 tests/b03_ipc_socket_test.c。在 WSL2 Ubuntu 24.04、5.15.167.4-microsoft-standard-WSL2 的隔離目錄執行。S01–S10 PASS。每次兩方向各做 100 次送出後關閉，FD 數量無淨增加。額外連跑 10 次均成功。

| record | SO_SNDBUF／SO_RCVBUF 請求值 | 實際讀回 | 暫停讀取結果 |
| --- | --- | --- | --- |
| 最大外層 record 65,556 bytes | 各 131,072 | 各 262,144 | 第 5 筆 EAGAIN |
| 百人快照模板 4,060 bytes | 各 131,072 | 各 262,144 | 第 33 筆 EAGAIN |
| 最大外層 record 65,556 bytes | 僅設定發送端 32,768 | 發送端 65,536 | 第一筆 EMSGSIZE，接收端無殘片 |

恢復讀取後兩種尺寸均可完整重送。小接收區觸發 MSG_TRUNC，後續獨立 record 正常解碼。每次均對照實際 bytes 和 codec 結果。百人模板只用於驗傳輸尺寸。

重跑 sanitizer 前先清理同一隔離建置目錄，避免沿用一般物件。

```bash
make clean
san="-std=gnu11 -Wall -Wextra -Wpedantic -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -no-pie"
make test-ipc-sockets test-ipc-records COMMON_TEST_CFLAGS="$san -Werror" DNET_CFLAGS="$san"
```

## 正式資料通道測試

入口 `make test-ipc-channel`。案例以真 `AF_UNIX/SOCK_SEQPACKET` 端點呼叫正式 `ipc_channel_*` API，使用固定及合成 records 驗傳輸。

| 案例 | 驗證內容 |
| --- | --- |
| C01 | 成功接管 FD，失敗仍由呼叫端持有 |
| C02 | 256 筆小 record 成功，第 257 筆同步 FULL |
| C03 | 以合法長度組合填滿 262,144 bytes，再加一筆拒絕 |
| C04 | EAGAIN 後保留隊首，恢復讀取後重試 |
| C05 | 逐筆序號與 bytes 對照可靠 FIFO，已送出部分不重複 |
| C06 | 只替換未送的同通道快照，可靠回覆在新快照前 |
| C07 | 替換後超額回 FULL，原內容和順序完整 |
| C08 | 非法、截斷、超長、對端 EOF、系統錯誤分類，錯誤時不交付 view |
| C09 | 收到其他 Worker ID 時拒絕並可定位原通道 |
| C10 | close 清空 handle，重複清理不誤關其他 FD |
| C11 | byte 預算不足時保留隊首，給足一筆的預算後完整送出 |
| C12 | 統計含峰值、替換和 FULL，兩方向容量獨立，sanitizer 無異常 |

### 2026-12-17 正式資料通道驗收

WSL2 Ubuntu 24.04（Linux 5.15.167.4、GCC 13.3.0）。以 `git archive 1268760` 匯出原引擎和既有 WAD，只覆加 `i_ipc.c`、`i_ipc.h`、`Makefile`、`tests/b03_ipc_socket_test.c` 與 `tests/b03_ipc_channel_test.c`。測試輸出留在隔離目錄。

| 命令 | 結果 |
| --- | --- |
| `make -j4 all server test-ipc-channel test-ipc-sockets test-ipc-records test-server-config test-server-startup test-proto test-common test-logger test-mock-server` | PASS。C01–C12、S01–S10、6 組 IPC 固定 records 和既有回歸通過。 |
| `bash tests/c03_room_smoke.sh` | PASS。GNU89、GNU11 各 259 項，零失敗。 |
| `linux/tests/b03_ipc_channel_test` | 額外連跑 10 次均通過。 |
| `make clean` | 清除三個 IPC 測試執行檔，保留測試輸出樹中不屬於 Make 的檢查檔。 |
| 依下方旗標重新編譯三個 IPC 目標 | ASan／UBSan 通過。 |

```bash
san="-std=gnu11 -Wall -Wextra -Wpedantic -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -no-pie"
make -j4 test-ipc-channel test-ipc-sockets test-ipc-records COMMON_TEST_CFLAGS="$san -Werror" DNET_CFLAGS="$san"
```

### 2026-12-17 Code Review 契約補記回歸

本次以 `main-dev@cc347ec032c2be3780c46434369fef75f9e5bb14` 的隔離副本覆加相同五個 B03 受測檔案。與 Code Review 時相比，受測來源只有 `i_ipc.h` 的註解改動。Linux 預處理輸出逐 byte 相同，受測檔案 SHA-256 在建置前後一致。環境為 WSL2 Ubuntu 24.04.1、Linux 5.15.167.4、GCC 13.3.0。

| 檢查 | 結果 |
| --- | --- |
| 原始基準與受測版的 `all`、`server`、IPC 固定 records、Server 設定及啟動、協定、共用庫、Logger、假 Server、C03 smoke | 均通過。圖形端驗證建置。 |
| 受測版的 `test-ipc-sockets`、`test-ipc-channel`、連續重跑正式通道測試 10 次 | 均通過。 |
| 隔離 `make clean`、三個 IPC 入口以 ASan／UBSan 重建並執行 | 均通過，`clean` 保留獨立標記檔。 |

測試輸出與雜湊存於本機獨立證據目錄。以下正式接線與部署驗收尚待實際環境執行。

## 後續接線與部署驗收

下表是 Code Review 後確認的驗收條件，待各批接線或部署時重跑並記錄結果。

| 時點 | 驗收條件 |
| --- | --- |
| B02／B04b 事件迴圈 | 每個端點由單一事件迴圈操作。每輪 byte 預算至少為 `IPC_MAX_RECORD_SIZE`（65,556 bytes），另限制筆數並輪替通道。用兩條通道檢查最大 record 能送出，且一條持續有積欠時，另一條仍能回覆。用完單輪預算後確認積欠會繼續排程。`IPC_AGAIN` 等可寫後再 flush，`IPC_SYSERR` 保存 errno 並解除監聽後關閉。 |
| B04b／B07 Worker 故障 | 用真 Room 與多個 Worker，交換 EOF 與子程序退出的通知順序，並驗證重複通知。故障 Worker 的玩家與角色只清一次，離線不計擊殺，後續快照不再列出他們。其他 Worker 的玩家至少持續 30 秒收到 `INPUT_ACK` 和更新的快照。 |
| 正式部署前 | 在部署主機的實際設定下，以正式 `ipc_channel_*` API 實送 65,556-byte record，對照接收 bytes，保存核心版本、socket buffer 讀回值及結果。未通過先暫停該環境的部署。自動化構想見[共用 Future Work](../../../future_work.md)。 |
