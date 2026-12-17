# 自訂二進位協定第一版

## 適用範圍與編碼

公開傳輸使用 IPv4 TCP，不使用 HTTP、WebSocket、JSON 或原版 DOOM 封包。協定版本為 1。所有多位元組整數採 network byte order；有號數使用指定寬度的二補數位元表示。用 `uint16_t` 等固定寬度型別，不把 C struct、指標、enum 大小或編譯器 padding 當 wire format。

單一 frame 最多 65,536 bytes，包含 24-byte Header；Body 最多 65,512 bytes。Body 長度由 opcode 決定，固定格式不得接受多餘尾端資料。TCP 可能拆包或合併封包，decoder 必須累積 Header、驗證 frame length，再讀取完整 Body。

本文件是共同實作契約。變更欄位、單位、opcode 或流程前，先修改規格與黃金測資，取得受影響模組審查。第一版尚未上線前以同一 PR 同步調整所有消費者；已有可重現版本後，破壞性修改必須升版本。

協定與共用編解碼的維護主責為B；A負責模擬Client用法、D負責圖形Client用法、C負責遊戲欄位語意審查。這次調整只改責任，不更動wire格式。A、D透過同一份標頭／libdnet.a開發，不修改Server內部結構，也不各自建立另一套協定。

後續確認只新增本機Logging，不新增加密、room key或Authentication。Header／Body與opcode不因Logging改變；n_log的JSONL是本機輸出格式，不是網路訊息。HELLO／WELCOME仍不能稱為登入驗證，日誌不得記不存在的登入成功事件。

## Header

| Offset | Bytes | 欄位 | 定義 |
| --- | --- | --- | --- |
| 0 | 4 | magic | ASCII `DNET`，hex `44 4e 45 54` |
| 4 | 2 | version | `1` |
| 6 | 2 | opcode | 下表操作碼 |
| 8 | 4 | frame_len | Header 加 Body 的總 bytes，24 至 65,536 |
| 12 | 4 | request_id | Client 每個請求遞增且不為 0；回應沿用；主動通知為 0 |
| 16 | 4 | session_id | HELLO 為 0；WELCOME 配置非 0 ID，後續使用該 ID |
| 20 | 4 | crc32 | Header bytes 0 至 19，接著 Body 的 CRC32；不含此欄位本身 |

CRC 使用 CRC-32/ISO-HDLC，又稱常見 IEEE CRC32：反射多項式 `0xedb88320`、初值 `0xffffffff`、最終 XOR `0xffffffff`、輸入與輸出反射。字串 `123456789` 的標準測值是 `0xcbf43926`。CRC 整數本身仍以 network byte order 儲存。

Server 分配的 session 綁定實際連線與 Worker generation，Client 不能換成別人的 session。這個 ID 不是安全登入憑證，第一版不宣稱加密或抵抗惡意封包偽造。

## 操作碼與方向

| Hex | 名稱 | 方向 | request_id |
| --- | --- | --- | --- |
| 0001 | HELLO | C → S | 非 0 |
| 0002 | WELCOME | S → C | 對應 HELLO |
| 0003 | READY | C → S | 非 0 |
| 0004 | READY_ACK | S → C | 對應 READY |
| 0005 | ROOM_STATUS | S → C | 0 |
| 0006 | MATCH_START | S → C | 0 |
| 0101 | INPUT | C → S | 非 0 |
| 0102 | INPUT_ACK | S → C | 對應 INPUT |
| 0201 | SNAPSHOT | S → C | 0 |
| 0202 | COMBAT_EVENT | S → C | 0 |
| 0301 | PING | C → S | 非 0 |
| 0302 | PONG | S → C | 對應 PING |
| 0303 | LEAVE | C → S | 非 0 |
| 0304 | LEAVE_ACK | S → C | 對應 LEAVE |
| 7ffe | SERVER_SHUTDOWN | S → C | 0 |
| 7fff | ERROR | S → C | 對應請求，無法辨識時為 0 |

C 代表 Client，S 代表 Server。PING／PONG 也經 Room 回應，測量的是端到端應用路徑而非只到 Worker。

## 加入與開始的 Body

| 訊息 | Body，依順序排列 | 長度 |
| --- | --- | --- |
| HELLO | kind:u8、name_len:u8、reserved:u16、wad_sha256:32 bytes、name:name_len bytes | 36＋name_len |
| WELCOME | player_id:u16、capacity:u16、tick_hz:u16、snapshot_hz:u16、episode:u16、map:u16 | 12 |
| READY | 無 | 0 |
| READY_ACK | 無 | 0 |
| ROOM_STATUS | phase:u16、joined:u16、ready:u16、expected:u16、countdown_ms:u32 | 12 |
| MATCH_START | server_tick:u32、player_count:u16、reserved:u16、match_seed:u32 | 12 |

kind 為 0 圖形、1 模擬；兩者享有相同遊戲權限，不給模擬端免驗證路徑。名稱是 1 至 24 bytes 的 ASCII 英數、底線或短橫線，不是 24 個任意 Unicode 字元；重名允許，以 player_id 識別。reserved 必須為 0。

Client 與 Server 都計算實際 WAD 的 SHA-256 bytes，HELLO 不一致就拒絕。這用來避免資源不同，不是驗證玩家身分。所有程序從同一份設定取得 map／rules；Client 必須確認 WELCOME 的 tick 與 map 是否支援，不支援就中止。

第一版採固定展示版本方案，不在HELLO、WELCOME或READY增加ruleset／geometry digest欄位。正式整合使用同一個已驗證commit建置Server與Client，並由C、D在T16比較套用固定門與停用機關後的地圖狀態摘要。WAD SHA-256只能證明資源檔相同，不能單獨證明執行期幾何規則相同；T16不通過就不得使用該build作正式展示。這項測試不代表Server會在每次連線時自動拒絕不同程式版本。

player_id 範圍 0 至 99，WELCOME 僅在 Room 接受並配置玩家slot後送出，不必等待物理角色全部出生。房間 player slot 可以在 LOBBY 離開後重用，但 session_id 在同一次 Server 執行期間不能重用；溢位時拒絕新 session，不能回繞。

## 操作與回應的 Body

INPUT 固定 16 bytes：`input_seq:u32, observed_server_tick:u32, forward:i16, strafe:i16, turn:i16, buttons:u16`。

forward／strafe 使用 DOOM ticcmd 的移動命令單位，合法範圍 -50 至 50；turn 是 DOOM `angleturn` 單位的有號 16 位轉向增量。buttons bit 0 為持續開火，其餘位必須為 0。第一版不支援跳躍、垂直瞄準、換武器或使用開關。Client 以 35 Hz 送出，Server 限制每 session 每秒最多 70 筆 INPUT，並限制總 bytes。

input_seq 從 1 遞增；同 session 不允許倒退或重複。超過 u32 範圍須結束 session，不回繞。observed_server_tick 是除錯與新鮮度資訊，不作 Client 改寫伺服器時間或延遲補償的依據。

Room 在每個 tic 取最新有效輸入。如果同一tic開始前收到多筆有效INPUT，只套用其中最新一筆的turn；被取代INPUT的turn不累加、不延後補算，但仍記錄被取代數量。每個input_seq的轉向增量最多使用一次；如果沒有新輸入，不重複套用上次的turn。forward／strafe／fire可維持至最後有效INPUT後250 ms，之後歸零，避免斷線玩家一直走路開火。

INPUT_ACK 固定 12 bytes：`input_seq:u32, accept_tick:u32, status:u16, reserved:u16`。status 0 表示 Room 已驗證並接受，不表示已命中，也不保證這一筆未被後續輸入取代。真正被模擬消費的 sequence 放在 SNAPSHOT。死者的移動與開火不生效，回應 status 1；違法數值則 ERROR。

負載測試的 INPUT ACK 延遲是「Room 接受操作的往返時間」，不能寫成畫面延遲或命中延遲。

## 完整玩家快照

SNAPSHOT Body 前綴為 16 bytes：`server_tick:u32, phase:u16, player_count:u16, self_id:u16, reserved:u16, self_last_processed_seq:u32`，接著 player_count 筆 40-byte record。

Worker 取得 Room 共用快照後，為每個 Client 填 Header session_id、self_id／self_last_processed_seq，重新計算 CRC。其餘玩家內容相同。不能直接把含有別人 session 或 self_id 的完整 frame 原封廣播。每筆 record 的 last_processed_seq可提供對應自己的self_last_processed_seq。

| Record offset | Bytes | 欄位與解釋 |
| --- | --- | --- |
| 0 | 2 | player_id |
| 2 | 2 | flags：bit 0 alive、bit 1 waiting_spawn；其他 0 |
| 4 | 4 | life_id，每次成功重生遞增，用於區分舊角色事件 |
| 8 | 4 | x:i32，DOOM 16.16 fixed point |
| 12 | 4 | y:i32，同上 |
| 16 | 4 | z:i32，同上 |
| 20 | 4 | angle:u32，DOOM BAM，完整一圈為 2^32 |
| 24 | 2 | health:u16，0 至 100 |
| 26 | 2 | kills:u16，飽和於 65,535 |
| 28 | 2 | pose:u16，0 站立、1 移動、2 開火、3 死亡 |
| 30 | 2 | pose_frame:u16，由共享 pose 對照表限制合法值，不是任意引擎 state index |
| 32 | 4 | last_processed_seq:u32 |
| 36 | 2 | ammo:u16，65,535 表示第一版無限彈藥 |
| 38 | 2 | weapon_pose:u16，0 待機、1 開火、2 恢復、3 死亡隱藏 |

Body 長度必須恰等於 `16 + player_count * 40`；player_count 不超過 100，ID 不可重複。接收新快照後，不在名單的舊玩家要移除。未出生玩家的座標只能當占位值，不渲染成活角色。life_id 改變則重建相應角色呈現，不能沿用屍體狀態。

`pose_frame` 對照提案由 B／C／D 在 A01 審閱。序號在各 pose 內從 0 起算。

| pose | 合法 `pose_frame` | 對應畫面順序 |
| --- | --- | --- |
| 0 站立 | 0 | `S_PLAY` |
| 1 移動 | 0–3 | `S_PLAY_RUN1`至`S_PLAY_RUN4` |
| 2 開火 | 0–1 | `S_PLAY_ATK1`、`S_PLAY_ATK2` |
| 3 死亡 | 0–6 | `S_PLAY_DIE1` 至 `S_PLAY_DIE7`。`S_PLAY_XDIE1` 至 `S_PLAY_XDIE9` 一律輸出 `pose_frame=6`，Client 顯示 `S_PLAY_DIE7`。 |

C將引擎狀態轉成表內序號，B檢查組合，D用本地對照表呈現。引擎狀態名稱只供對照，wire欄位維持`u16`。黃金測資覆蓋各列上界及越界拒絕。

100 人時完整 frame 是 `24 + 16 + 100 * 40 = 4,040 bytes`。10 Hz 發給 100 名玩家，應用資料約 4.04 MB/s，不含 TCP/IP、ACK、操作回應與事件。這是估算，不是實測；單機 loopback 也不能代表 LAN 頻寬表現。

## 戰鬥與控制 Body

COMBAT_EVENT 固定 24 bytes：`event_id:u32, server_tick:u32, attacker:u16, victim:u16, victim_life_id:u32, damage:u16, health_after:u16, kind:u16, reserved:u16`。kind 為 1 命中、2 擊殺、3 重生；重生時 attacker 為 65,535，damage 為 0。命中回覆攻擊者與受害者，擊殺／重生可通知全房。沒命中不產生命中事件。世界最終狀態仍以 SNAPSHOT 為準。

固定 E1M1 採方案 2。HIT 與 KILL 的 attacker 為有效玩家 ID（0–99），自傷時可等於 victim。C08 對無攻擊者的環境傷害記錄計數，並於編碼前略過該筆 HIT 或 KILL。血量與死亡狀態照常經 SNAPSHOT 同步，重生照常送 RESPAWN。[#30 決議](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7798047407)

PING／PONG Body 是 `client_monotonic_ns:u64`，PONG 原樣回傳。只以同一 Client 時鐘算 RTT，不拿 Client 與 Server 的 monotonic timestamp 相減。每 2 秒送 PING；6 秒沒有有效 PONG 則 Client 判定失聯。Server 以最後有效 frame 為準，6 秒無有效 frame 就移除。

LEAVE／LEAVE_ACK 無 Body。SERVER_SHUTDOWN 為 `reason:u16, grace_ms:u16`。ERROR 為 `code:u16, text_len:u16, text:最多128 bytes UTF-8`；text 只供閱讀，程式依 code 決定行為。

## 狀態機

```text
TCP_CONNECTED → HELLO → WELCOME → JOINED → READY → READY_ACK
                                      │
                          房間達 expected 且全部 READY
                                      ↓
                              COUNTDOWN 五秒
                                      ↓
                              MATCH_START → RUNNING
```

phase 值為 0 LOBBY、1 COUNTDOWN、2 RUNNING、3 STOPPING。進入COUNTDOWN還必須完成全部玩家的合法初始出生；沒有安全空間就保持LOBBY並記錄waiting_spawn原因，不能重疊強制開戰。COUNTDOWN 少一人就取消並回 LOBBY，原有 READY 保留。正式 expected=100，開發允許 2、10 等人數，不偽造測到 100。

RUNNING 中玩家斷線即移除，其他人繼續；目前工程預設是不補入新玩家、不自動重連，新一輪由重新啟動 Server 建立，不做複雜換圖與房間重置。第一版暫以 graceful shutdown 和 timeout 作為獨立的可靠性驗收，不把未實作的重連列為成果；老師是否要求Heartbeat必須搭配自動重連仍列在待確認清單，若確認為必須，需先更新範圍、狀態機與測試再實作。

READY 只允許 JOINED／READY 狀態，重複 READY 可回 ACK；INPUT 僅在 RUNNING 接受。WELCOME 前 Header session 必須為 0，其後必須等於該連線綁定值。HELLO 不可重複。request_id 在同 session 內遞增，Client 維持請求對照表，通知不占用 request ID。

## 錯誤與解析規則

| code | 名稱 | 行為 |
| --- | --- | --- |
| 1 | BAD_FRAME | 長度／magic 錯誤；關閉，無法安全解析時不回 ERROR |
| 2 | UNSUPPORTED_VERSION | 可安全辨識時回 ERROR 後關閉 |
| 3 | BAD_CRC | 回 ERROR 後關閉，計數 |
| 4 | BAD_STATE | 回 ERROR，不執行操作；持續違規可關閉 |
| 5 | ROOM_FULL | LOBBY 已滿，回 ERROR 後關閉 |
| 6 | MATCH_IN_PROGRESS | 新連線在 COUNTDOWN／RUNNING 送 HELLO 時，回 ERROR 後關閉這條連線。維持既有玩家的連線及房間狀態 |
| 7 | WAD_MISMATCH | 拒絕加入，回 ERROR 後關閉 |
| 8 | INVALID_INPUT | 不合法數值／按鈕／sequence，拒絕 |
| 9 | SESSION_MISMATCH | 拒絕該請求，回 ERROR 後關閉 |
| 10 | RATE_LIMIT | 拒絕超額操作，持續超額則關閉 |
| 11 | SERVER_BUSY | 有界佇列容量不足，不能先 ACK 再靜默遺失控制請求 |
| 12 | UNKNOWN_OPCODE | 回 ERROR，不執行 |

驗證順序是固定 Header → magic／version／總長度 → 完整 frame → CRC → opcode 與 Body 格式 → session／狀態 → 業務數值。配置記憶體前檢查長度。HELLO 逾時 3 秒；讀取一個 frame 的截止時間 3 秒；一般請求等待回覆上限 2 秒。等待全房到齊不是請求逾時，不可讓 READY_ACK 等到第 100 人才發。

不可用 `recv()` 回傳值當單一封包長度；不可從 Socket 讀到幾個 bytes 就直接 cast 成 struct。解析與錯誤測試見測試文件。
