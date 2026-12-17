# 小組後續工作（Future Work）

- **Server 啟動時自動驗證 IPC 最大 record**。後續由 B、C 規劃在 Room 和 Worker 開始接收玩家前，自動收送 65,556-byte record。需約定兩端的收送順序、逾時、失敗紀錄與清理，確保驗證資料不會進入遊戲流程。這能提早發現主機的 socket buffer 限制，降低換機後漏驗的風險。目前仍採[部署前實送驗收](plans/B/testing/B03_ipc_transport.md#後續接線與部署驗收)。
- 恢復其他玩家受傷時的原版 DOOM 動畫。由 B、C、D 一起決定如何在快照中表示 `S_PLAY_PAIN` 和 `S_PLAY_PAIN2`，並驗證圖形 Client 正確顯示、血量與 Server 一致。v1 受傷時仍使用站立圖。
- **彈性人數提案**。玩家在大廳按「準備」。例如已有 4 人準備好，房主可以繼續等第 5 人，也可以按「開始遊戲」。Room 收到請求後，確認房內所有玩家都已準備好且都有可用的出生位置，才開始倒數。

- **圖形 Client 顯示失聯或 Server 關閉原因**。由 D 規劃在關閉視窗前顯示原因，並和 A 核對 launcher 等待及退出行為。本階段沿用終端的原因與退出碼。
- **公開協定支援環境傷害事件（方案 1）**。若要通知 Client 無攻擊者的 HIT／KILL，由 B 對齊規格、共用 codec 與測資，C 核對匯出，A、D 核對 bot 統計及 HUD。本次固定 E1M1 採方案 2，C08 記錄計數並在編碼前略過該筆 HIT／KILL。[#30 決議](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7798047407)
- **Server 支援任意檔名的 WAD**。由 C 規劃 Room 依 WAD 內容判斷 `gamemode`，B 放寬 `--wad` 的檔名檢查，並補改名檔案、不支援內容與錯誤診斷的測試。本階段只接受引擎認得的標準 IWAD 檔名。[WAD 選檔與啟動失敗](plans/B/cross_team_integration.md)
- **圖形 Client 指定 WAD 路徑**。由 D 規劃讓 Client 直接載入指定檔案，不依 `DOOMWADDIR` 的檔名優先順序選檔，A 核對 launcher 的參數傳遞。本階段 T16 沿用 D 現有的選檔流程。
