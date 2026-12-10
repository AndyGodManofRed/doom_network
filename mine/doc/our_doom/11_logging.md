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

每個程序一個logger、最多一個writer執行緒。各業務執行緒將已複製的紀錄放入最多1024筆的有界佇列，由writer序列化、寫入、輪替與Console輸出；不得把短生命週期指標、引擎物件或Client緩衝地址交給writer延後讀取。writer只在取出queue item與更新stats時短暫持logger mutex，實際JSON序列化、sink I/O與輪替時不得持有該鎖，避免producer、get_stats與close被慢sink連帶阻塞。

producer只短暫持logger mutex，不等檔案寫入，不在持有引擎、網路send queue或IPC鎖時呼叫logger。依序號記錄本程序的enqueue順序，但跨程序log沒有全域總順序，跨程序分析依run／session／request／tick關聯。

佇列滿時不阻塞遊戲等待空位：捨棄新紀錄並分等級累計dropped，writer恢復後回報logger_overflow摘要。WARN／ERROR也可能在持續故障時掉筆，不能宣稱日誌永不遺失。INFO抑制／DEBUG抽樣／queue dropped分開計數；效能報告必須列出。

一般flush每秒一次及正常結束時執行，不對每筆log做fsync。writer可能因檔案或Console I/O而阻塞，有界佇列只隔離業務端，不保證日誌落盤時間。日誌不是交易持久化或崩潰復原資料。

檔案建立失敗時以限量stderr提示並切到受限Console模式；執行中ENOSPC／權限／輪替失敗時停用失敗的檔案sink並記錄降級，不重試無限迴圈、不遞迴呼叫自己的logger。業務繼續是否成功與日誌保存是否成功分開回報，採證失敗不能宣稱證據完整。

## 關閉與 API 契約

共用API置於`n_log.h`並封裝進`libdnet.a`。採opaque handle，每個程序只建立一個實例；實際header仍須由A／C／D review後凍結。

```c
typedef struct n_log n_log_t;
typedef struct n_log_config n_log_config_t;
typedef struct n_log_event n_log_event_t;
typedef struct n_log_stats n_log_stats_t;

typedef enum
{
    N_LOG_OK = 0,
    N_LOG_DEGRADED = 1,
    N_LOG_SUPPRESSED = 2,
    N_LOG_DROPPED = 3,
    N_LOG_CLOSED = 4,
    N_LOG_TIMEOUT = 5,
    N_LOG_ERR_INVALID = -1,
    N_LOG_ERR_NOMEM = -2,
    N_LOG_ERR_IO = -3,
    N_LOG_ERR_THREAD = -4,
    N_LOG_ERR_FORKED = -5
} n_log_result_t;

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

DEGRADED表示file sink不可用但受限Console仍可工作；init只有在沒有任何安全輸出方式或核心同步資源無法建立時才完全失敗。THREAD表示mutex、condition variable或writer建立失敗；FORKED只表示在錯誤PID使用繼承handle，不取代fork後重新init的正常流程。

`n_log_config_defaults`先填入完整安全預設，呼叫者再覆寫role、run ID、輸出根目錄與instance等必要值。`n_log_config_t`包含role、run ID、輸出根目錄、instance名稱、file／Console level、queue容量、每檔輪替bytes、備份數、DEBUG每秒上限與flush間隔。預設值分別遵守本文件的INFO、WARN／ERROR、1024筆、5 MiB、2份備份、100 DEBUG／秒與1秒flush。run ID、role與instance在init時複製並以白名單驗證；未先初始化、必要欄位缺少或數值超限回INVALID。

`n_log_event_t`包含level、component、固定event名稱、optional欄位presence bitmask、路由／玩家／request／tick等固定寬度值、code／errno、可選reason／message及有限個`name:u64`counter。不存在的欄位由presence bitmask省略，不能用0假裝有效。event、reason、message與counter名稱在emit返回前完成長度檢查、escape需求判斷與複製；不得保留呼叫端指標。

`n_log_stats_t`至少包含enqueued、written、suppressed、各level dropped、I/O失敗、rotation次數、queue目前／峰值、file bytes、降級次數與close未排空數。get_stats取得一致快照，但不把written當Server請求量。

- init：只在fork完成且程序關閉無關FD後建立自己的sink／queue／writer。handle記錄owner PID；fork後子程序若誤用繼承handle，在取得mutex前回FORKED，避免碰可能不一致的鎖。
- emit：多producer thread安全，短暫取得logger自己的鎖，複製事件後非阻塞enqueue；回報accepted、suppressed或dropped，不在熱路徑做檔案I/O，也不在持有引擎／send queue／IPC鎖時呼叫。
- get_stats：可與producer／writer並行，回傳計數快照；STOPPING期間仍可取得統計，NULL或無效handle回INVALID，不讀已釋放記憶體。
- close：停止接受新事件並要求writer排空，使用`CLOCK_MONOTONIC`的condition wait等待writer回報退出，只有確認退出後才join。成功時flush、釋放資源並將`*log`設為NULL；預設timeout 2秒，須落在Server總5秒預算內。

close逾時時回TIMEOUT，`out_final_stats`若非NULL則取得當下快照；handle保持STOPPING且不釋放writer仍可能使用的記憶體。之後emit回CLOSED，呼叫者只能再次close或讓程序依原關閉政策退出。不得用`pthread_cancel`、free仍被writer使用的狀態或無限join。signal handler不得寫log、取得logger鎖或join，只通知主迴圈。SIGKILL／程序崩潰的尾端紀錄不保證存在。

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
