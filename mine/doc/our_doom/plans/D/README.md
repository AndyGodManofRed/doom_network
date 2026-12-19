# 角色 D 規劃索引

固定分支為 `d`。主要責任為圖形 Client、網路執行緒、快照與顯示。

| 文件 | 用途 | 相關 Task ID |
| --- | --- | --- |
| [D 開發路線圖](development_plan.md) | 主責 D。v1，已核准的凍結前臨時版（含 2026-12-14／15／18 進度同步）：任務順序、相依與跨角色阻塞點 | D01–D05、D07 |
| [D02 任務計畫](tasks/D02.md) | 主責 D。D02a（PR #11 已合併進 `main-dev`）與 D02b（PR #19 已合併進 `main-dev`，真實 TCP 與 `libdnet.a` 接入）的核准範圍、執行與驗證紀錄。主責導讀待完成；建議狀態 REVIEW。父計畫為 D 開發路線圖 | D02 |
| [D03 任務計畫](tasks/D03.md) | 主責 D。D03（延後 READY、`client_ready` 就緒行、相機、大廳與倒數顯示）的規格、設計與驗證紀錄；已由 PR #25 合併進 `main-dev`（含 READY 送出與等待 READY_ACK 分段計時修正 `d32bc34`）。對替身、A07 假 Server 與 A 啟動器實測通過；真 Room、畫面目視與主責導讀待完成；建議狀態 REVIEW。父計畫為 D 開發路線圖 | D03 |
| [D04 任務計畫](tasks/D04.md) | 主責 D。D04（遠端玩家動態新增與隱藏重用、`life_id` 重設、任意 `player_id` 相機、`COMBAT_EVENT` 佇列與戰鬥 HUD）的設計、外部假設與驗證紀錄；已由 PR #28 合併進 `main-dev`（含未來命紅閃延後修復 `9c81296`）。對替身與 TSan 驗證通過；真 Room、畫面目視與主責導讀待完成；建議狀態 REVIEW。父計畫為 D 開發路線圖 | D04 |
| [D05 任務計畫](tasks/D05.md) | 主責 D。D05（`MAXVISSPRITES` 128→512 與溢出計數、FPS／繪製耗時量測、屍體清理檢查、TCP 固定規則載入與 100 人視角 profiling）的設計與驗證紀錄；已由 PR #34 合併進 `main-dev`。對替身與 TSan 驗證通過；真 Room 真實站位重測、截圖與主責導讀待完成；建議狀態 REVIEW。父計畫為 D 開發路線圖 | D05 |
| [D07 任務計畫](tasks/D07.md) | 主責 D。D07 第一段（主／網路執行緒共用 `n_log` JSONL 紀錄、選單 Quit 完整收尾、啟動行去路徑化與 TSan 擴充檢查）的設計與驗證紀錄；已由 PR #36 合併進 `main-dev`（`187e26f`）。D07 後段（實機截圖與圖形文件、真 Room 跨程序日誌關聯、各人成果統整）與主責導讀待完成；建議狀態 ACTIVE。父計畫為 D 開發路線圖 | D07 |

補充文件：[個人導讀筆記](../../member_notes/D.md)（待組員互問與理解驗收）。D01 凍結前已由 PR #4 合併進 `main-dev`，未另建獨立任務檔。

資料夾：[設計](design/) · [測試](testing/) · [任務](tasks/)

依[任務板](../../08_decisions_tasks.md)確認現任主責，並參考[分工邊界](../../10_team_boundaries.md)。新增文件後更新本索引。
