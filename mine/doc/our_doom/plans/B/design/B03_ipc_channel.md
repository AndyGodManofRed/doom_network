# B03 資料通道契約 v1

2026-12-17，由 B 核准正式傳輸首批。適用 Worker ↔ Room 的單條雙向資料通道。控制通道、TCP 和 Worker 路由依各批次驗收。[i_ipc.h](../../../../../../linuxdoom-1.10/i_ipc.h) · [架構](../../../02_architecture_interfaces.md) · [B／C 交接](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7796934608)

## 呼叫順序與所有權

每個端點的 handle 由自己的事件迴圈操作，涵蓋入列、收送、統計讀取與關閉。其他執行緒有送出或關閉需求時，由它通知持有端的事件迴圈代為處理。

1. 呼叫端建立非阻塞 SOCK_SEQPACKET，保存可信的 worker_id 和端點方向。呼叫 ipc_channel_init(config, fd, …)，成功才移交 FD。失敗由呼叫端關閉。第 3 條失敗時，先前成功的兩條經 close 回收，剩下未移交的兩端由呼叫端清理。
2. ipc_channel_fd 僅借出供 epoll 監聽，無效 handle 回 -1。可讀時用 ipc_channel_recv 取得一筆，只有 IPC_OK 會更新 view。成功的 view 借用接收 buffer，重用之前消費或複製。Worker ID 取自初始化參數，與 record 標頭不符時回 IPC_INVALID，呼叫端以自己保留的通道對照記錄。
3. ipc_channel_enqueue 複製完整 record。成功後呼叫端可重用來源。可寫時呼叫 ipc_channel_flush，筆數與 byte 預算都必須大於零。隊首放不進剩餘預算時保留原 record。B02／B04b 每輪 byte 預算至少為 `IPC_MAX_RECORD_SIZE`（65,556 bytes），並限制筆數、輪替通道。`IPC_OK` 後用 `ipc_channel_has_pending()` 檢查積欠，安排下一輪處理。`IPC_AGAIN` 時等通道可寫，再呼叫 `flush` 即可，原筆已在佇列中。
4. ipc_channel_get_stats 讀取成功收送的 records／bytes、佇列當前值、峰值、替換與滿載次數。結束前先保存統計、移除監聽，再以 ipc_channel_close 關閉 FD、釋放佇列並清空 handle。close 可接受 NULL。Room 清玩家與 Worker 清 TCP 由各自呼叫端負責。

## API 結果與處理

| 結果 | 觸發情境 | 呼叫端處理 |
| --- | --- | --- |
| IPC_OK | 初始化、入列、接收成功，或本輪 flush 無送出錯誤 | recv 時可取用 payload。flush 後另查是否仍有積欠 |
| IPC_AGAIN | 暫無可讀資料或 socket 暫時收不下隊首 | recv 等可讀，flush 等可寫。隊首整筆保留，無須重新入列 |
| IPC_EOF | 收到零長度結果，通常是對端關閉且資料已讀畢。資料通道沒有合法的零長度 record | 按綁定的 Worker 清理一次 |
| IPC_QUEUE_FULL | 入列或替換後超限 | 當次回傳，保留原佇列；可靠訊息放不下時，持有端依失效流程關閉 |
| IPC_TRUNCATED | record 比宣告短，或 recvmsg 回報 MSG_TRUNC | 丟棄受損資料，記錄並隔離該通道，不能接續拼包 |
| IPC_INVALID | 非法方向、身分、格式或呼叫參數 | 對端資料錯誤與本機程式錯誤分別診斷 |
| IPC_TOO_LARGE | 超過協定上限或編碼輸出區不足 | 區分非法輸入及本機配置不足 |
| IPC_SYSERR | 不可恢復的系統錯誤 | 保存 errno，記錄操作、方向和 Worker。flush 遇到此結果時，由持有端解除監聽並關閉通道，停止重試 |

out_errno 可為 NULL，IPC_SYSERR 帶 errno，其餘結果寫 0。EINTR 重試。EMSGSIZE 會保留隊首並回 IPC_SYSERR。若作業系統回報短送，亦保留佇列並以 EIO 回報，呼叫端關閉通道。初始化向 Linux 請求 128 KiB 收送緩衝區並讀回實際值。以真 socket 實送最大 record 驗證，因核心配置可能限制緩衝區。

## 容量與順序

每方向最多 256 則、262,144 bytes，完整計入 20-byte Header。呼叫端可設定較小的正數上限。允許等於上限。只有同通道尚未送出、入列時標記可替換的 ROOM_BROADCAST SNAPSHOT 可替換。先試算扣舊加新，在配置成功後才移除舊快照並將新快照排到佇列尾端。替換失敗保留原內容及順序。單一慢 TCP 玩家按 B05 個別處理。可靠訊息無法入列時，B、C 依各自端點關閉並清理該 Worker 的連線或玩家。B04b、C08 和 B07 分別驗證角色移除、快照結果與其他 Worker 持續服務。

可靠的 `COMBAT_EVENT` 若已排入同一通道，會先於替換後的新 `SNAPSHOT` 送出，即使被替換的舊快照原本排得更前面。收件端可能先收到戰鬥事件，再收到反映該事件的快照。保留排到隊尾的行為。現有通道測試以可靠 `ERROR` 驗證此排序，實際戰鬥事件與畫面由 B03 廣播和 B04c 聯測驗證。[D 的審查](https://github.com/AndyGodManofRed/doom_network/pull/32#issuecomment-7804152571)

## 接線時驗證

- C 以通道槽位取得可信的 worker_id，配合 API 結果與 errno 寫 log。驗證同步 FULL 時在同一輪移除 epoll 監聽、關閉通道並使 lost／EOF 只清理一次。B 驗證反方向 CLIENT_GONE 無法入列後的 Worker 清理。
- 各程序清理自己管理的資源。Room 按 Worker 身分移除對應玩家與引擎角色，離線不計擊殺。仍活著的 Worker 清理自己管理的 TCP 連線，Master 回收已退出的程序。B04b／B07 驗證通知重複或換序時只清理一次，其他 Worker 繼續服務。
- 真 socket 的傳輸驗收與 Room／Worker 接線證據記於[測試矩陣](../testing/B03_ipc_transport.md)。
