# 小組後續工作（Future Work）

- 恢復其他玩家受傷時的原版 DOOM 動畫。由 B、C、D 一起決定如何在快照中表示 `S_PLAY_PAIN` 和 `S_PLAY_PAIN2`，並驗證圖形 Client 正確顯示、血量與 Server 一致。v1 受傷時仍使用站立圖。
- **彈性人數提案**。玩家在大廳按「準備」。例如已有 4 人準備好，房主可以繼續等第 5 人，也可以按「開始遊戲」。Room 收到請求後，確認房內所有玩家都已準備好且都有可用的出生位置，才開始倒數。

- **圖形 Client 顯示失聯或 Server 關閉原因**。由 D 規劃在關閉視窗前顯示原因，並和 A 核對 launcher 等待及退出行為。本階段沿用終端的原因與退出碼。
- **公開協定支援環境傷害事件（方案 1）**。若要通知 Client 無攻擊者的 HIT／KILL，由 B 對齊規格、共用 codec 與測資，C 核對匯出，A、D 核對 bot 統計及 HUD。本次固定 E1M1 採方案 2，C08 記錄計數並在編碼前略過該筆 HIT／KILL。[#30 決議](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7798047407)
