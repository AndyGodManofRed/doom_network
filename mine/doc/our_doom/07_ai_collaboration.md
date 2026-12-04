# 四人與 AI Agent 協作流程

## 使用方式

AI協作環境採一般Git與Markdown，不綁定特定AI產品。根目錄 [AGENTS.md](../../../AGENTS.md) 提供repo共同規則，本資料夾提供設計與任務上下文。各組員使用自己的clone或獨立worktree與分支，不讓多個AI在同一個checkout同時修改共同檔案。

直接修改原 `linuxdoom-1.10` 程式與Makefile，WAD保留原位置。必要新模組也位於該原目錄，`mine`只放文件；不複製引擎、不另建遊戲實作。這次只修訂規劃與協作規則，功能待分工後實作，不自動commit或push。

## 開始一項任務

1. 讀根AGENTS、規劃README、範圍與自己相關的介面規格。
2. 到任務板確認任務ID、狀態、主責、依賴與修改邊界。沒有通過依賴時可先做符合契約的測試stub，但需明確標示。
3. 在GitHub以任務範本開Issue，將其連結寫回任務板，填實名owner與reviewer。
4. 從最新共同基線建立 `feat/A02-stream-codec` 等分支。一個PR只解決一個可驗收功能或明確的小群相依任務。
5. AI先列將修改的檔案、依賴的API與驗收方式，再實作。遇到範圍變更先提出具體差異，不自行換架構。
6. 實測後填命令、環境、結果與未完成項目，更新文件與任務狀態，再送另一位成員review。
7. 主責讀diff、追實際函式並向reviewer導讀正常與異常流程，確定理解後再完成任務。不要等到12月18日報告前才第一次讀AI產生的程式碼；依 [個人理解與報告準備](09_code_ownership_report.md) 逐日累積。

分支名稱使用task ID即可，不需要將真實個資放進名稱。每個組員使用自己的工作樹，避免AI的暫存檔／套件安裝影響其他人。

## 給 AI 的任務模板

```text
任務：A02 完成 v1 stream decoder 與 encoder。
先讀：AGENTS.md、our_doom README、03_protocol_v1.md、A01已合併標頭。
主責／審查：填實際人名。
允許修改：linuxdoom-1.10/n_proto.c、n_proto.h、n_types.h與tests對應測試。
路徑原則：直接改原專案；必要新模組也在linuxdoom-1.10，不在mine放程式。
共用標頭變更需列出Server、原linuxxdoom與loadgen消費者。
不在範圍：Server程序、Room業務、DOOM圖形。
驗收：逐byte／合包／錯誤長度／CRC／部分輸入測試。
先說明：要改哪些檔案、沿用哪些API、如何驗證，再開始實作。
完成時提供：變更摘要、測試命令與結果、介面變動、已知缺口。
理解交付：依實際原碼列出入口、呼叫流程、主要欄位、資源清理和一個錯誤案例。
練習方式：提出問題讓負責人先回答，不要替人宣稱已理解或已通過review。
不要：假造通過結果、修改別人的未提交變更、推送或合併未授權的PR。
```

路徑應使用repo相對位置，例如 `mine/doc/our_doom/03_protocol_v1.md`，不要要求組員具有作者電腦的Windows絕對路徑。

## 共同檔案如何避免衝突

原目錄的 `n_*` 協定／函式庫／loadgen及原Makefile由A統整；Server／IPC的 `i_server.*`、`i_worker.*`、`i_ipc.*` 與 `i_svmain.c` 由B；`d_room.*`、`i_headless.c`與原核心模擬由C；原 `i_net.c`、`d_net.c`與圖形由D。主責不代表禁止別人提修改，跨邊界須列出影響並讓相關主責review。

改協定的PR要同時改文件、編解碼、黃金測資與使用者，不能只改自己的struct。改遊戲規則需同步Server與圖形端初始世界。若同時需要改`g_game.c`或`d_main.c`，C先在原檔案提供hook，D從hook整合，避免整檔重寫衝突。`d_net.h`由C、D共同review，wire的`n_*.h`由A統整；不要為了避開衝突就複製舊檔案成第二套實作。

有人正在改共同檔案時，在任務板／Issue記錄短期占用範圍和結束條件；不要只在私訊中口頭鎖檔。合併順序優先是契約／函式庫、Server接線、真實遊戲、圖形消費者。

## PR 審查與合併

使用 [.github PR範本](../../../.github/pull_request_template.md)，附任務ID、範圍、協定／IPC／引擎影響與驗收證據。規格與mockup不是測試通過證據。

審查者至少檢查：程序／執行緒資料擁有權、長度與ID驗證、部分讀寫、佇列上限、資源清理、版本相容與是否仍符合課程要求。引擎PR要看角色鏈結、顏色flags、碰撞與雙端狀態，不能只確認可編譯。

每個PR至少一位非作者組員review。先合併必要小PR，避免等兩週才整合四個巨大分支。main保持能建置；功能凍結後只修復可重現問題。

## 任務狀態與交接

狀態只用TODO、ACTIVE、BLOCKED、REVIEW、DONE。DONE必須同時符合功能驗收與主責理解驗收；只通過測試但還說不清楚程式時保留REVIEW，列出待釐清的函式或概念。BLOCKED要寫明依賴、已做的安全替代檢查與需要誰處理，不把「AI還沒寫完」當原因。

每次交接附：branch／commit、已改檔案、可用API、測試結果、未解問題、下一步。新AI從任務板與文件恢復上下文，不依賴某個聊天視窗才知道設計。

不要將聊天全文、私人token、個人設定、巨大封包dump或編譯產物提交Git。對外的README填入實名分工，但不需要私人聯絡資訊。
