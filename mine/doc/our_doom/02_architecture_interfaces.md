# 程序架構與模組介面

## 資料如何流動

```text
linuxxdoom 一個畫面          doom-loadgen 九十九名模擬玩家
 主執行緒＋網路執行緒          一名模擬玩家一個 pthread／Socket
             └──────── TCP 自訂協定 ────────┘
                              │
Master ─ 管理 ─ Network Worker 1 至 4
   └─ 管理 ─ Room Process        │
                ↑                │
                └─ Unix Domain Socket IPC ─┘
```

Master、Worker、Room 是不同的 OS process，不是同一程序中的物件名稱。預設共有 6 個服務程序。各 Worker 以非阻塞 Socket 和 level-triggered epoll 管理多條連線；不要求 100 個程序。

開發責任為B維護Master／Worker、IPC傳輸／格式／路由與共用協定／Logging；C維護Room端IPC接線（B04）、遊戲DTO轉換與原遊戲模擬；D修改原linuxxdoom的完整圖形Client；A撰寫loadgen及展示啟動器。A的啟動器只啟動D的圖形執行檔與99個模擬session，並檢查加入人數和清理自己的PID，不重寫另一套圖形Client。

## 程序與資料擁有權

| 角色 | 唯一負責的狀態 | 不應負責 |
| --- | --- | --- |
| Master | 子程序 PID、啟停與退出碼、服務設定 | 每 tic 玩家模擬 |
| Network Worker | 自己接受的 Client FD、收包緩衝、送包佇列、連線 generation、流量限制 | 最終位置與命中結果 |
| Room | 玩家 ID／session、名單、房間階段、引擎世界、輸入、快照、統計 | 直接讀寫 Client TCP FD |
| 圖形主執行緒 | 本地輸入採樣、畫面、快照套用與渲染物件 | 在背景執行緒改引擎鏈結 |
| 圖形網路執行緒 | TCP FD、編解碼、心跳與網路佇列 | 修改 DOOM 世界或呼叫 X11 |
| loadgen 玩家執行緒 | 自己的 TCP FD、操作腳本、request 計時與接收 | 共用一條 Socket 冒充 99 人 |

同一房間的世界只由 Room 寫入，避免 4 個 Worker 各有一份互相矛盾的世界。這個選擇以狀態一致性為主；Room 可能是效能瓶頸，須量測每 tic 耗時，而不是假設多程序就能讓同一世界線性加速。

Logging另由共用n_log提供每程序最多一個背景writer執行緒與有界佇列，不新增服務程序。Server仍是預設6個程序；圖形端除主／網路執行緒外，可有logger helper；loadgen的99／100個玩家pthread也共用同一程序logger。writer只拿複製好的事件，不碰Room、DOOM物件或網路session狀態。

初始fork全部完成、各程序關閉不需要的FD後，才建立自己的logger／writer；不能先開logger執行緒或檔案再fork共享。檔案歸屬、掉筆、輪替與2秒關閉預算見 [Logging設計](11_logging.md)。B維護API，A／C／D自行在業務點接入，不經公開協定新增Logging封包。

## 啟動與關閉

1. Master 讀設定、建立監聽 Socket，以及每個 Worker 對應的 UDS socketpair。
2. fork 建立 Room 與預設 4 個 Worker。Worker 繼承監聽 FD，自行 accept；Room 只保留它需要的 IPC FD。所有程序立即關閉不屬於自己的 FD，避免 EOF 永遠不出現。
3. Worker 驗證 Client frame，將加入或操作經 IPC 送到 Room。Room 成功配置 session 後，回到原 Worker，再發 WELCOME。
4. Room 以 `CLOCK_MONOTONIC` 排程 35 Hz 模擬，累積相位產生 10 Hz 快照；35 與 10 不整除，不用固定每 3 tic 當作 10 Hz。
5. 每個快照只送給各 Worker 一次，由 Worker 對自己的 Client 扇出。不得在 Room 中逐一阻塞等待 100 個 Client。
6. Master 主迴圈首次接受 SIGINT／SIGTERM 關閉請求或判定 Room 故障時，以 `CLOCK_MONOTONIC` 記錄 `t0`，停止新加入並通知子程序。Worker 在排空期限內盡力送 SERVER_SHUTDOWN。Master 在 `t0` 後 5 秒內完成排空、必要的分階段終止、回收與 logger 關閉。時間線依 [B06 規劃](plans/B/development_plan.md#b06五秒安全關閉)。

B01 的 `B01_READY` 表示 Master 與五個子程序的啟動骨架已就緒。正式接線後，B02 的 Worker 要等監聽 FD 加入 `epoll`、能接受 TCP 連線才回 `READY`。B04 的 Room 要等地圖與房間狀態初始化完成、各 Worker 的資料通道加入事件迴圈且能處理第一筆加入請求，才回 `READY`。Master 收到五個 `READY` 後，才以原有單行格式通知啟動器。[B01 啟動與控制](plans/B/tasks/B01.md#啟動與控制)

Master 透過 `signalfd` 接收訊號，並用 `waitpid` 回收子程序。仍使用 signal handler 的路徑只設旗標或寫 self-pipe，將 logging、釋放資源和等待程序留給事件迴圈。

## IPC 契約

選用 Linux `AF_UNIX`、`SOCK_SEQPACKET` socketpair，保留訊息邊界，不建立外部可連的 IPC 檔案。IPC 與公開 TCP 是不同協定，不把私有指標或 DOOM 結構直接傳過去。

B擁有i_ipc.*的IPC格式／編解碼／非阻塞收送與有界佇列，以及Worker端路由；C在d_room.*使用其API完成Room端事件分派、遊戲DTO轉換與回覆／快照模板，B04主責改為C。標頭欄位為 `type:u16, flags:u16, payload_len:u32, worker_id:u16, reserved:u16, connection_id:u32, generation:u32`，共 20 bytes；使用network byte order與明確序列化，不依 C struct padding。payload_len只計Body，最多65,536 bytes，因此每則IPC訊息含Header上限為65,556 bytes，可容納最大的完整公開frame。`reserved` 必須為 0。只有承載公開 `ERROR` 的 `TO_CLIENT` 可設 `flags` bit 0（`IPC_FLAG_CLOSE_AFTER_SEND`，`0x0001`）。其他類型的 `flags` 與所有未定義的 bit 必須為 0。違反這些限制的 record 無效。

`connection_id` 是 Worker 的本地連線識別，`generation` 防止 FD／slot 重用後把舊回覆送給新連線。這組路由資訊不能由 Client 指定。Room 依綁定的 worker／connection／generation 驗證 session。

| IPC 類型 | 方向 | Body 與作用 |
| --- | --- | --- |
| CLIENT_FRAME，type=1 | Worker → Room | 已通過基本 framing／CRC 的公開 frame；Room 再做 session 與業務驗證 |
| CLIENT_GONE，type=2 | Worker → Room | session_id:u32、reason:u16、reserved:u16。加入取消提案允許session尚未知時送0，以完整route取消 |
| TO_CLIENT，type=3 | Room → Worker | 路由指定的一個完整公開 frame。Room 要求在送出 `ERROR` 後關閉該連線時，設定 `IPC_FLAG_CLOSE_AFTER_SEND` |
| ROOM_BROADCAST，type=4 | Room → Worker | 廣播 frame 模板；Worker 對每個 Client 填 Header session 與必要的 self 欄位，再重新計算 CRC |
| STATS，type=5 | Worker → Room | connections:u32、rx_frames:u64、tx_frames:u64、queued_bytes:u64 的當前值；Room 用rx／tx累計差量彙總，connections／queued_bytes則直接取目前值 |
| STOP，type=6 | Master 控制路徑 → 子程序 | B／C待審的12-byte Body：`reason:u16, reserved:u16, drain_deadline_ns:u64`。獨立控制FD承載同格式IPC，期限為同機的monotonic絕對時間 |

Room 拒絕新玩家加入或要求因業務錯誤關線時，以原 route 送出附旗標的 `TO_CLIENT`。Worker 核對完整 route，依序送完已排入的 frame 和這筆 `ERROR`。當 `ERROR` 的最後一個 byte 交給本機 TCP，Worker 即關閉該連線。送出逾時、TCP 傳送佇列已滿或 socket 發生不可恢復的錯誤時，也由 Worker 關閉。關線走同一清理路徑，對已通報 Room 的連線最多送一次 `CLIENT_GONE`。細節見 [B03 路由規格](plans/B/development_plan.md#路由與sessionself-patch)。

加入取消提案由B／C在IPC介面審查時定案。HELLO成功排入IPC後，若Client斷線或等加入回覆逾時，仍在運作的Worker依同一資料channel的FIFO送`CLIENT_GONE`。若session未知，Room只按`worker_id + connection_id + generation`完整比對取消。已知session則另比對session值。Room沒有配置、已清理或route不符時不動任何玩家。可靠通知無法入列時關閉該channel，由Room依Worker EOF清理。延遲的WELCOME由Worker按原route丟棄。

Room 的 player ID 與 session ID 分別配置，不使用 Client FD 當玩家 ID。Worker IPC 中斷時，Room 立即清除該 Worker 的 session；其他 Worker 玩家仍可繼續。Master 第一版不自動重啟 Worker，記錄失敗並保持其他程序服務；Room 崩潰則停止整場，不能假裝世界已恢復。

廣播模板的 Header session 為0，SNAPSHOT 的self_id為65,535，僅允許在私有IPC中使用。Worker必須個別填入正確session／self再發公開TCP；其他主動通知也要填該連線的session。IPC模板不能不經轉換送出，測試需跨Worker檢查此項。

一般worker_id為0至3；Master控制訊息使用65,535。廣播、統計與STOP的connection_id／generation為0，路由訊息則必須是該連線的有效非0值。UDS接收需檢查截斷旗標與實際長度，不能接受半則IPC或信任截斷的Body。計數器溢位或generation用盡時停用該slot並回報，不能把舊身份回繞成新連線。

## 佇列與背壓

每條 Client 傳送佇列上限 256 KiB，IPC 待送上限每方向 256 則。超限要記錄原因並隔離該連線／Worker，不無限擴張記憶體。

只允許以新快照替換「尚未開始寫入 TCP／IPC」的舊快照。已部分寫出的 TCP frame 必須繼續送完，不能丟掉剩餘 bytes，否則整條 stream 失去 framing。WELCOME、START、ERROR、傷害事件與關閉通知不得當快照丟棄。

Worker不得在Room回應前靜默合併帶request_id的INPUT，否則被丟棄的請求永遠沒有ACK。每筆通過限流的INPUT都傳給Room並取得接受／拒絕回應；Room在實際game_tick階段才以session最新input sequence合併尚未消費的操作。fire表示按鈕持續按下，不能把一次射擊封包直接當一次必中事件，仍依Server武器冷卻時間發射。

## 跨模組 C 介面草案

以下是名稱與責任契約，實際標頭由主責在最早任務建立並審查，這些 API 目前尚未實作。

| 介面 | 提供者 | 消費者 | 契約 |
| --- | --- | --- | --- |
| `dnet_decoder_feed`／`dnet_decoder_next` | B | B、D、A的loadgen | 可接收任意 TCP 切片，輸出完整、已驗證 frame；不足時不丟資料 |
| `dnet_encode_frame`／`dnet_crc32` | B | 全員 | 固定寬度型別、長度上限、network byte order；與協定測資一致 |
| `dnet_sendq_*`／`dnet_now_ns` | B | B、D、A的loadgen | 處理部分寫入；單調時鐘；不假定一次 send 完成 |
| `n_log_init`／`n_log_emit`／`n_log_get_stats`／`n_log_close` | B，新增n_log.c／n_log.h | 全員各自的程序 | 複製事件進有界佇列；writer獨立檔案、INFO摘要與受限DEBUG、掉筆統計、fork後初始化與有期限關閉 |
| `ipc_encode`／`ipc_decode` | B | B、C | 有長度和 generation 驗證，不暴露 FD／指標 |
| `room_on_join`／`room_on_frame`／`room_on_disconnect` | C，新增 `d_room.c` | C的Room端IPC分派（B04） | 接收業務事件、轉換遊戲DTO並回覆；使用B的IPC API，不執行Client TCP Socket I/O |
| `D_InitGameData` | C，修改 `d_main.c` | 原單機啟動與 Room | 共用原資源／地圖初始化，dedicated 路徑不建立圖形或音效 |
| `P_SpawnNetPlayer`／`P_RemoveNetPlayer` | C，修改 `p_mobj.c` | Room | 沿用原角色與鏈結機制；失敗可回報，無安全出生點就等待 |
| `G_ServerSetInput`／`G_ServerTick`／`G_BuildPlayerSnapshot` | C，修改 `g_game.c` | Room | 從原模擬整理出單 tic 呼叫點；Room 單執行緒呼叫，不另寫碰撞／射擊引擎 |
| `I_ClientQueueInput`／`I_ClientPollSnapshot` | D，修改 `i_net.c` | 原圖形迴圈與 `d_net.c` | 有界 pthread 佇列，網路執行緒只交換資料副本 |
| `D_ApplySnapshot` | D，修改 `d_net.c`，C 審查位置 helper | 原圖形主迴圈 | 使用原渲染物件並更新 blockmap／sector 鏈結，不直接盲寫位置 |

公開 wire 型別與函式庫標頭放 `linuxdoom-1.10/n_types.h`、`n_proto.h`、`n_socket.h` 等 `n_*.h`；它們不 include `doomstat.h` 等引擎全域標頭。DOOM 內部呼叫點則延伸原本 `d_main.h`、`g_game.h`、`p_local.h`、`i_net.h` 與 `d_net.h`。資料轉換直接在原檔案內完成，以穩定 DTO 作模組邊界；這不要求建立另一套 adapter 引擎。

## 預計的目錄與建置入口

```text
linuxdoom-1.10/
  d_main.c / i_main.c          修改原初始化與圖形執行入口
  d_net.c / i_net.c            修改原網路與快照路徑，新增 Client TCP／pthread
  g_game.c / p_*.c / r_*.c     修改原模擬、角色、碰撞、射擊與顯示
  n_*.c / n_*.h               新增共用協定、Socket、CRC、時間、logging、WAD hash
  n_loadgen.c / n_loadgen.h    新增 pthread 壓測與模擬玩家，不納入 libdnet.a
  i_svmain.c                  新增專用 Server 的薄入口
  i_server.c / i_server.h     新增 Master 與程序生命週期
  i_worker.c / i_worker.h     新增 Network Worker
  i_ipc.c / i_ipc.h           新增 IPC
  d_room.c / d_room.h         新增房間調度，呼叫修改後的原模擬函式
  i_headless.c                新增無畫面平台必要 stub，與圖形實作擇一連結
  tests/                     黃金封包、整合、壓測與故障測試
  config/                    非機密設定範例
  tools/                     啟動與採證腳本
  Makefile                   修改原建置規則
  linux/                     忽略的產物，細分 client／server／common／loadgen／lib
mine/doc/                    old_doom 與 our_doom 文件
artifacts/                   執行證據，本機產生後挑選小型結果進文件
```

這是目標布局，尚未建立新模組。原 `linuxdoom-1.10/Makefile` 預計增加 `server`、`client`、`loadgen`、`test`、`test-integration`、`test-load`，保留 `all` 與 `clean`。`all` 建立 `linux/linuxxdoom`、`linux/doom-server`、`linux/doom-loadgen` 和 `linux/lib/libdnet.a`。圖形端仍是修改後的原 `linuxxdoom`，不是另一套新 Client；以 `-connect` 選擇新模式，未指定時走單機。根 Makefile 若新增，只轉發到這份原 Makefile。

共用的 `n_proto.c`、`n_socket.c`、`n_crc.c`、`n_log.c`、`n_time.c`、`n_hash.c` 等模組由B維護並封裝成 `libdnet.a`，不得包含Room遊戲邏輯或引擎全域變數。A只維護 `n_loadgen.*` 等模擬／統計程式；`n_loadgen.c` 含獨立main，不放進函式庫。headless Server不連結X11；圖形端才需要X11。WAD SHA-256使用OpenSSL libcrypto的EVP介面；任務A03、A07保留原ID但主責移交B，分別封裝與記錄依賴。

原Makefile由B整合，A、C、D只提供各自target的來源清單、編譯需求與驗證命令，不在不同分支各改一套全域規則。兩端共同使用同一份函式庫，不以複製codec來追求表面上的零依賴。B先提供最小穩定版本與可重現建置，再開發Server其餘功能；開發解耦方式見 [分工邊界](10_team_boundaries.md)。

同一原始檔可能以圖形／dedicated條件編譯，`.o` 必須分開放在 `linux/client` 與 `linux/server`，不可混用。`i_headless.c` 只能實作該target未連入的平台函式，不能與 `i_video.c` 等產生重複符號。Makefile須列出共用／圖形／headless／loadgen的物件集合，不把Server main或pthread負載main連進圖形程式。不能把尚未存在的命令寫成現在可執行。
