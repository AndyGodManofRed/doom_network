# Logging 設計與驗收

## 範圍

使用者確認本次只加入Logging，不新增TLS、Payload加密、room／session key或Login Authentication。保留原TCP、自訂協定、CRC與可靠性設計。HELLO／WELCOME仍是版本與資源初始化，不稱為登入認證。

Logging是共用函式庫 `libdnet.a` 的一部分，用來除錯、串接跨程序事件與提供報告證據；它不取代CRC，不代表加密、認證或完整防作弊。本文件是待實作規格，以下執行緒、API、設定和測試均未完成。

## 主責與模組接入

| 成員 | 責任 | 驗收重點 |
| --- | --- | --- |
| B | 在原目錄新增n_log.c／n_log.h，提供共用API、背景writer、有界佇列、輸出、輪替與故障處理；接入Master／Worker／IPC傳輸，整合Makefile | 多程序檔案隔離、執行緒安全、限流、停止與I/O錯誤；不讀寫C的遊戲內部資料 |
| C | 在Room／原遊戲模擬記錄房間階段、出生、擊殺、重生、tick超時與每秒遊戲統計；接入B04的Room端IPC異常與清理事件 | 在正確業務位置發事件，Server結果可追溯，不逐tic輸出完整世界 |
| D | 在原圖形Client記錄連線、資源驗證、READY／START、失聯、快照／life_id錯誤與退出 | 主執行緒與網路執行緒共用同一程序logger，畫面不直接做檔案I/O |
| A | 接入loadgen與1＋99啟動器，記錄模擬session結果、啟動失敗、超時、清理、每秒與最終統計，保存run資料 | 一個loadgen程序共用一個logger，不替每個bot開writer；核對數據與日誌掉筆 |

沿用任務A03（現主責B）完成共用logger，不新增一個獨立Logging服務程序。各人的接入屬其既有功能任務，不由B代寫所有模組。

使用者確認Logging保留B；為分擔B的工作，Room端IPC接線與遊戲DTO轉換（B04）交由C。此調整不移交n_log.*，也不改變logger的API與驗收要求。

## 輸出與檔案歸屬

預設檔案層級INFO；Console顯示WARN／ERROR，另外顯示啟動、client_ready、match_start及退出摘要，方便操作與A的啟動器判斷狀態。DEBUG需明確啟用，效能報告記錄實際設定。

每次測試以公開的 `DNET_RUN_ID` 識別執行批次，可由A啟動器配置；外部Server也需使用相同值才能方便彙整。未提供時各程序產生本地run ID並印出，不能假設跨主機自動一致。run ID不是秘密，也不透過新增玩家連線取得。

檔案輸出在 `artifacts/<run-id>/logs`，例如 `server-master-1234.log`、`server-worker-0-1235.log`、`server-room-1239.log`、`client-1240.log`、`loadgen-1241.log`。每個程序只擁有自己的檔案；名稱碰撞時建立帶instance後綴的新檔，不截斷其他執行結果。100個bot通常是同一loadgen程序的100個執行緒，共用一份log，以player／session與producer thread ID區分。

Server完成fork並關閉不需要的FD後，各程序才分別初始化logger和writer執行緒，不繼承同一個已開啟的log檔、mutex或writer。Master也在初始fork全部完成後才啟動自己的logger。不得在已有logger執行緒時再fork Worker；未來若增加程序重啟，須另設安全的spawn／exec流程。

檔案writer預設每檔5 MiB輪替，保留2份備份，加當前檔案共約15 MiB／程序；由檔案大小而非每筆紀錄開檔。只有該程序writer能輪替自己的檔案。舊run資料不自動跨目錄刪除；需保留的報告證據由組員挑選，不把全部原始log提交Git。

## 格式與欄位

採UTF-8 JSON Lines，每筆一行合法JSON，換行與控制字元必須正確escape。JSONL只用於本機日誌，不是Client／Server網路Body；公開網路仍使用既有二進位協定。

| 欄位 | 必要性與意義 |
| --- | --- |
| schema | 固定1，日誌格式版本，與網路protocol version分開 |
| ts_utc | UTC RFC3339時間，至少毫秒精度，用於閱讀與跨檔案查找 |
| mono_ns | producer取得的單調時間，僅在相同主機／clock domain內比較；RTT使用同一Client時鐘 |
| run_id、role、pid、tid | 批次、程序角色、程序ID與產生日誌的執行緒ID；tid不是writer的ID |
| level、event | 固定等級與事件名稱，不以自由字串當事件分類 |
| component | network、ipc、room、render、loadgen、logger等來源 |
| worker_id、connection_id、generation | Server有對應路由時記錄，便於排查FD／slot重用；其他場合省略 |
| room_id、player_id、session_id | 已配置時記錄；當前session_id是公開協定的非秘密識別碼，不是登入token |
| request_id、input_seq、server_tick、life_id | 該事件有關聯時記錄，不用0假裝已取得有效值 |
| code、reason、errno | 機器可判斷的錯誤代碼、固定原因與系統錯誤；不解析自由文字決定業務 |
| counters | 統計事件的計數、窗口、佇列峰值、suppressed／dropped數量等 |

示例只展示格式，不是已執行結果：

```json
{"schema":1,"ts_utc":"2026-12-08T02:00:00.000Z","mono_ns":123456789,"run_id":"demo-01","role":"worker","pid":1235,"tid":1235,"level":"INFO","event":"player_joined","component":"network","worker_id":0,"connection_id":7,"generation":1,"room_id":1,"player_id":3,"session_id":12,"request_id":1}
```

每筆上限2048 bytes，固定欄位先完整保留，自由訊息以UTF-8邊界截斷並加 `truncated:true`，不能輸出半行JSON。用白名單欄位與型別產生紀錄，不把收到的完整Payload當printf格式字串或原封輸出。

## 等級與應記事件

| 等級 | 內容 |
| --- | --- |
| ERROR | 初始化／記憶體／I/O失敗、關鍵IPC不可用、Room失敗、無法安全繼續的情況 |
| WARN | 錯誤CRC／Body／session、限流、超時、異常斷線、慢接收端隔離、日誌掉筆 |
| INFO | 程序啟停、連線建立／關閉、資源檢查、player_joined／ready、房間階段、match_start、擊殺／重生、每秒與最終統計 |
| DEBUG | 經抽樣的frame方向／opcode／長度、INPUT sequence、快照tick與佇列變化；不含raw Body |

不記login_success／login_failed，因為第一版沒有登入驗證。資源不符記wad_mismatch，HELLO失敗記handshake_rejected，不冒稱Authentication失敗。

每秒彙整connections、joined／ready／alive、accepted／rejected／processed inputs、快照收送、bytes、IPC積壓、send queue峰值與logger掉筆。Room另外提供shots／hits／kills／respawns、tick耗時與超時次數。各欄位標明是當前值、累計或本窗口增量，避免把累計當吞吐量。

正常每個INPUT／SNAPSHOT不產生INFO紀錄。完整位置、每發子彈與每次recv／send只在需要時做受限DEBUG；DEBUG最多100筆／秒／程序，並記被抑制數。同一連線的同類重複錯誤每秒彙整一次，首次事件保留，避免錯誤封包造成log洪水。

## 有界佇列與背景 writer

每個程序一個logger、最多一個writer執行緒。各業務執行緒將已複製的紀錄放入最多1024筆的有界佇列，由writer序列化、寫入、輪替與Console輸出；不得把短生命週期指標、引擎物件或Client緩衝地址交給writer延後讀取。

producer只短暫持logger mutex，不等檔案寫入，不在持有引擎、網路send queue或IPC鎖時呼叫logger。依序號記錄本程序的enqueue順序，但跨程序log沒有全域總順序，跨程序分析依run／session／request／tick關聯。

佇列滿時不阻塞遊戲等待空位：捨棄新紀錄並分等級累計dropped，writer恢復後回報logger_overflow摘要。WARN／ERROR也可能在持續故障時掉筆，不能宣稱日誌永不遺失。INFO抑制／DEBUG抽樣／queue dropped分開計數；效能報告必須列出。

一般flush每秒一次及正常結束時執行，不對每筆log做fsync。writer可能因檔案或Console I/O而阻塞，有界佇列只隔離業務端，不保證日誌落盤時間。日誌不是交易持久化或崩潰復原資料。

檔案建立失敗時以限量stderr提示並切到受限Console模式；執行中ENOSPC／權限／輪替失敗時停用失敗的檔案sink並記錄降級，不重試無限迴圈、不遞迴呼叫自己的logger。業務繼續是否成功與日誌保存是否成功分開回報，採證失敗不能宣稱證據完整。

## 關閉與 API 契約

規劃的共用API為 `n_log_init`、`n_log_emit`、`n_log_get_stats`、`n_log_close`，置於n_log.h。實際簽名由B在A03定義，A／C／D審查；不另開一套與libdnet.a分離的logger。

- init：在fork後建立程序自己的sink／佇列／writer，可回報降級狀態。
- emit：驗證型別與大小後複製資料，非阻塞enqueue，回報接受／抑制／掉筆；不在熱路徑做檔案I/O。
- get_stats：提供enqueued、written、suppressed、各等級dropped與I/O失敗等數值，不能用written代替Server請求處理量。
- close：停止接受新紀錄，有期限地排空、flush與結束writer，預設最長2秒，須落在Server既有5秒關閉預算內。

signal handler不得寫log、取得logger鎖或join；只通知主迴圈。正常主迴圈記shutdown並關閉。若close期限已到而writer仍卡住，回報未寫完並讓程序按原關閉政策退出；不能free仍被writer使用的記憶體、強制取消持鎖執行緒或無限等待。SIGKILL／程序崩潰的尾端紀錄不保證存在。

## 敏感資料與注入防護

不記密碼、金鑰、認證token、環境變數全文、整個設定檔或raw Payload；未來增加認證時重新審視識別碼的秘密性。目前session_id不是token，可作關聯，但不要把未來秘密憑證放進同一欄位。

玩家名稱、錯誤文字與路徑先做長度限制與JSON escape，控制字元不能生成額外紀錄。日誌檔預設僅擁有者可讀寫，目錄與run ID使用合法字元白名單，不能讓Client提供路徑或以../跳出輸出目錄。

## 驗收與證據

1. schema可解析、單行不交錯、UTF-8／控制字元／超長字串處理正確；欄位不足時明確省略。
2. Master／4 Worker／Room各有自己的檔案；程序fork後才啟動writer，未繼承共用log FD或鎖。
3. 同一loadgen程序的99／100個pthread共用logger，tid正確；D的網路／主執行緒也使用同一程序logger。
4. 重現join→READY→START→INPUT接受→擊殺／重生或離線，能以session／request／tick串接B、C、D、A紀錄；不存在登入成功假事件。
5. 測試INFO／DEBUG過濾、限流、queue滿、磁碟／權限失敗、輪替、Console阻塞、正常關閉deadline，檢查業務仍能推進及掉筆如實上報。
6. 一次100人INFO負載測試與一次短時間DEBUG診斷，記錄各自設定、延遲、tick耗時、佇列與dropped；不能把開DEBUG的低吞吐誤判成純網路容量。
7. 每程序log大小與備份數受控，A的啟動器保留run資料，報告引用真實commit與執行命令；沒有壓測結果時不填假數據。
