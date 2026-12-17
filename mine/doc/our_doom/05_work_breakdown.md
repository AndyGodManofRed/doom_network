# 四人工作分配與兩週里程碑

## 責任與審查

A 至 D 是角色占位，不是假設的實際姓名。開始開發時在根 README 與本文件填實名。每項任務有一個主責及至少一個不同人的審查者；可以用各自 AI 開發，但由組員負責理解與提交證據。

報告日已確認為2026年12月18日。主責必須能解釋自己模組，reviewer也要能追蹤其介面與重要錯誤路徑。每項功能任務的DONE同時要求測試證據與主責導讀；若程式會動但主責無法解釋，保留REVIEW並列出待釐清內容。具體驗收見 [個人理解與報告準備](09_code_ownership_report.md)。

| 成員 | 功能與檔案邊界 | Logging 責任 | 審查者 |
| --- | --- | --- | --- |
| A | 模擬／測試：`n_loadgen.*`、loadgen測試、行為與統計、`tools/run_1plus99`類啟動清理腳本；不寫圖形或Server邏輯 | 接入模擬session、啟動／超時／清理事件、每秒與最終摘要；保存run日誌及掉筆統計 | B 審協定與負載，D 審圖形程式的啟動介面 |
| B | Server基礎：`i_svmain.c`、`i_server.*`、`i_worker.*`、`i_ipc.*`的傳輸／格式／路由；`n_proto.*`／`n_socket.*`／`n_crc.*`／`n_log.*`／`n_time.*`／`n_hash.*`／`n_types.h`與原Makefile | A03實作與測試共用logger、整合libdnet.a；接入Master／Worker／IPC傳輸事件與程序關閉 | C 審Server／IPC，A與D審共用協定消費方式 |
| C | 直接修改 `d_main.c`、`g_game.c`、玩家／地圖／碰撞／射擊等 `p_*`、原共用遊戲標頭；新增 `d_room.*`、`i_headless.c`；B04的Room端IPC接線與遊戲DTO轉換 | 接入房間階段、出生／擊殺／重生、tick超時、每秒遊戲摘要與Room端IPC異常 | B 審程序／IPC接線與DTO的wire一致性、D 審呈現契約 |
| D | 直接修改 `i_net.c`／`i_net.h`、`d_net.c`／`d_net.h`、`i_video.c`、`r_*`與HUD；維護圖形專用測試與使用說明，不維護A的1＋99啟動器 | 接入連線、資源檢查、client_ready、READY／START、快照異常、失聯與退出；兩執行緒共用logger | C審引擎鏈結，B審Client協定，A審啟動介面 |

表內程式路徑均相對於 `linuxdoom-1.10`，測試放其 `tests` 子目錄。B、C是Server組；D獨立負責修改原DOOM成圖形Client；A負責模擬端與1＋99啟動，直接啟動D的執行檔，不重做圖形Client。

`d_main.c`、`g_game.c`、`doomdef.h`等共用引擎檔由C統整，D先提出所需hook。`i_net.c`／`d_net.c`與顯示修改由D主責，C審查Client不再自行裁定世界。wire標頭、libdnet.a及原Makefile改由B統整，A／C／D提供需求和target來源清單；`d_net.h`涉及引擎與快照時由C、D共同review。單一共用庫與少量初始化hook是必要共用區，業務程式與主責仍分開。

任務ID保持穩定，不再代表目前主責：A01／A02／A03／A07由B負責，B04移交C並由B審查IPC契約，D06由A負責並由D審查圖形展示結果。Logging確認保留B的A03，各人接入自己的事件。仍共34項任務，依下方分組與任務板的主責欄判斷，不按ID字首推測。整合依賴不禁止先依mock與測資開發，交付契約見 [分工邊界](10_team_boundaries.md)。

固定分支依角色為A→a、B→b、C→c、D→d，不按Task ID另外開分支。例如B04由C在c完成，A03由B在b完成；PR目標為main-dev，整合發布才到main。Git操作先經人確認，合併另需檢查、非作者review與主責導讀，詳見 [協作流程](07_ai_collaboration.md)。

## A 的模擬與展示任務

| ID | 工作 | 依賴 | 驗收證據 |
| --- | --- | --- | --- |
| A04 | pthread loadgen，一名玩家一 Socket，同步加入與接收迴圈 | 單session：A03最小庫、A07假Server。百人驗收：真Server與B04，logger接入用A03完整庫 | 100個執行緒／session，記錄barrier與加入結果 |
| A05 | 模擬行為：移動、轉向、瞄準、開火、死亡與重生反應 | A04、C06 | 只走公開協定，Server 確認互相傷害，不以直接修改 Server 假造 |
| A06 | 統計：ACK RTT、吞吐、錯誤率、CSV、環境與Logging設定／掉筆；接入loadgen摘要 | A04、A03 logger契約 | request配對、不跨機時鐘相減；統計不依log寫入筆數計算，原始效能資料與診斷log分開 |
| D06 | 啟動D的1個圖形Client與99個無介面session，檢查人數、執行模擬腳本、收集證據與清理自有PID；支援獨立100連線壓測 | A05、B05、D05 | 正式展示總數100、不重寫UI；雙向射擊由D與C確認，故障時不遺留子程序 |

## B 的 Server 基礎與共用邊界任務

| ID | 工作 | 依賴 | 驗收證據 |
| --- | --- | --- | --- |
| A01 | 維護 `n_types.h`／`n_proto.h`、v1協定與黃金測資；先交付兩端共同使用的版本 | 規劃共識，A／C／D語意review | header／record大小與CRC一致，Client不需知道Room／IPC私有型別 |
| A02 | 完成共用stream decoder／encoder與負向測試 | A01 的標頭與黃金測資。標準驗證使用 A07 早期切片的 protocol 測試入口 | 逐byte、合包、最大值、錯誤長度與CRC測試；A／D連結同一實作 |
| A03 | `libdnet.a`先交付codec／CRC／time／hash／sendq，再加入`n_log` | 最小庫用A02；logger可依穩定API獨立開發 | 三種consumer用同版archive，完整版本通過T19，庫無遊戲邏輯 |
| A07 | 整合原Makefile與config；早期測試骨架、假Server fixture、正式client／server／loadgen targets分批交付 | 測試骨架用A01，假Server用A03最小庫，正式整合另需完整庫及各模組來源清單 | 假Server可獨立提供A／D互通。正式建置各target物件分離且可乾淨重建 |
| B01 | Master、fork、監聽與設定、FD 擁有權 | 無 | Master＋4 Worker＋Room PID 可見，無不必要 FD 繼承 |
| B02 | Worker accept／epoll、framing、連線狀態與假Room接線 | 連線表／event loop用B01、A02、A03 sendq、B03 IPC傳輸。假Room驗收另需B03指定連線回覆；Worker 完整送出 `LEAVE_ACK` 後才關閉該連線 | 至少兩個Worker以正式TCP codec與IPC往返。假Room可替換成真Room |
| B03 | IPC標頭／傳輸、指定連線回覆、跨Worker廣播三批，含generation、斷線、session／self與CRC | 標頭用A01，傳輸用B01 socketpair規則，指定回覆用B02連線表，廣播用通過假Room往返的Worker | C先拿到可編譯的標頭與固定records。指定回覆驗舊generation／加入取消，最終驗廣播模板 |
| B05 | 心跳、握手／frame timeout、per-connection流量限制、TCP／IPC背壓 | 早期timeout／queue slice：B02、B03、A03 time／sendq；最終真Room驗收：B04 | 3秒HELLO／frame、6秒活動、slowloris、持續超額與慢接收端只隔離正確範圍；同Worker其他Client與Room tick持續前進。A 量 100 bot 正常 35 Hz 負載。卡頓尖峰另由 D 的替身案例及 B 的正式 Worker 案例驗證。[#30 決議](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7800696191) |
| B06 | SIGINT／SIGTERM、安全關閉、waitpid與IPC FD清理；主迴圈停止logger並排空 | 早期Master／stub child：B01至B03、A03 logger；最終：B04的STOP處理 | Server總5秒包含Client grace、logger最長2秒及TERM／KILL升級；重複signal仍無zombie、殘留FD且Port可重用 |
| B07 | Worker故障隔離、Room故障整場關閉與STATS上報 | B04、B05、B06 | 單Worker結束後僅其玩家離線且其他玩家至少30秒持續前進；Room退出觸發全場5秒關閉；STATS差量不下溢 |

### B 接續工作與跨組確認

[B 接續工作與跨組確認](plans/B/cross_team_integration.md)記錄 B03 分批交付、B04 固定測資與真 socket 的交接、B05 至 B07 驗收，以及 1＋99 現場展示門檻。

## C 的任務

| ID | 工作 | 依賴 | 驗收證據 |
| --- | --- | --- | --- |
| C01 | 直接修改原初始化與tic呼叫點，做headless spike；必要stub置於同目錄 | 無 | 使用原WAD／模擬，無DISPLAY可載圖，不連X11／音效，35 Hz可量測 |
| C02 | 固定地圖幾何與規則；判斷 E1M1 空間可用性 | C01 | 兩端幾何摘要可比對；停用道具／怪物／機關，確定出生策略 |
| C03 | Room state machine、session 與玩家slot、READY／倒數 | A01、B03早期標頭與固定測資；真IPC整合歸B04 | 容量100、倒數取消、錯誤時機、WAD mismatch皆可用固定DTO重現 |
| B04 | Room端IPC接線：在d_room.*以B的API分派CLIENT_FRAME／CLIENT_GONE／STATS／STOP，對接room_on_*及原模擬；將遊戲DTO轉成TO_CLIENT／ROOM_BROADCAST回覆與模板 | B02、B03、C03、C08；可先用固定DTO測資接線 | C主責、B審查；不同Worker玩家共享真Room，加入／輸入／快照／斷線可追蹤；session／self由B的Worker填寫且結果正確，Room不操作Client TCP FD |
| C04 | 安全擴充玩家資料、顏色與生成 API | C01 | 無旗標污染、ID不借用 thing type、不越界訪問四人名稱 |
| C05 | 35 Hz 輸入套用、牆面與玩家碰撞、無輸入逾時歸零 | C02、C04 | turn 不重複套用；非法位置／速度不被採納 |
| C06 | 手槍 hitscan、冷卻、血量、擊殺、死亡與重生 | C05 | 兩名真實玩家資料互相射擊，牆面遮擋、死者不能開火 |
| C07 | 100 名玩家初始出生、安全重生與有界屍體 | C02、C04、C06 | 百人位置合法、不強制堆疊，無空位時等待 |
| C08 | 原g_game.c快照／事件匯出、d_room.c接線、life_id／sequence與Room Logging | C03、C06、A01，logger接入用A03 | 40-byte紀錄一致；Room階段／擊殺重生／每秒遊戲摘要可追蹤，不逐tic dump世界或把引擎指標交給writer。另驗無攻擊者環境傷害只計數，並在編碼前略過其 HIT／KILL；玩家互擊、自傷、死亡快照及重生照常。[#30 決議](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7798047407) |
| C09 | 壓測 profiling 與模擬修正 | C07、C08、A05 | 持續35 Hz、無失控 catch-up、每 tic 耗時與瓶頸記錄 |

## D 的任務

| ID | 工作 | 依賴 | 驗收證據 |
| --- | --- | --- | --- |
| D01 | 原單機基線；直接修改 `d_net.c` 與原圖形迴圈，以假快照顯示兩玩家 | 無；C 提供位置 helper 契約 | 原linuxxdoom可移動顯示兩角色，不啟用舊lockstep |
| D02 | 修改原 `i_net.c` 增加TCP／pthread／有界佇列與退出，原迴圈透過hook交換輸入 | D01、A03最小庫與A07假Server可做早期互通，logger接入用A03完整庫 | 主執行緒唯一碰 DOOM／X11；無資料競爭、可正常退出 |
| D03 | 真實 WELCOME／READY／START、相機與本地輸入封包 | D02、B04 | 與模擬端同協定，載入正確 WAD／map |
| D04 | 快照套用、玩家新增／移除、life_id、姿態、HUD／手槍 | D03、C08 | 自己血量與遠端角色結果一致，移動不破壞 sector／blockmap |
| D05 | 顯示上限、屍體清理、100人視角與渲染 profiling | D04、C07 | 無 sprite overflow 導致的不明角色消失；記錄 FPS 與視角 |
| D07 | 圖形文件／截圖、client_ready與失聯log、與A啟動器對接、統整各人成果 | D06、A06、B06、A03 logger契約 | 圖形交戰可重現；主／網路執行緒共用logger，Console狀態與JSONL有一致欄位，各組交付自身證據 |

## 全員整合任務

| ID | 工作 | 依賴 | 驗收 |
| --- | --- | --- | --- |
| I01 | 填實名、統一環境、啟動規則與 v1 介面 review | 無 | 四人可找到同版規格，各有可執行工作 |
| I02 | D2 風險門檻 review | C01、C02、C06 的兩人原型、D01 | headless／射擊／呈現原型可行；問題有責任人和期限 |
| I03 | D8 百人整合 review | A05、B04、C07、C08、D04 | 同一房間100人；未通過先修核心，暫停加功能 |
| I04 | 最終回歸、乾淨環境、四人程式碼理解與報告演練驗收 | 全部核心任務 | 測試矩陣與文件一致；四人各完成導讀、問答與可重現操作，演練缺口已處理 |

I02可以先在原檔案的修改呼叫點使用固定測資驗證，不等待所有正式版模組完成。spike成功不等於完整任務DONE，也不建立另一套遊戲實作。

## 依賴與整合節奏

以下列主要整合路徑，完整前置條件以任務表為準。B04現由C主責，完整驗收需要C08的真快照；早期可用固定DTO驗證IPC接線，不把測資當作真遊戲結果。

```text
A01 → A07早期測試骨架 → A02通過protocol測試 → A03最小庫 → A07假Server → A04／D02早期互通
A01 → B03 IPC標頭／固定測資 → C03／B04 adapter早期測試
B01 socketpair規則／B03早期標頭 → B03 IPC傳輸
B01／A02／A03 sendq／B03 IPC傳輸 → B02連線表 → B03指定連線回覆 → B02假Room驗收 → B03廣播扇出
C01 → C02／C04 → C05 → C06 → C07／C08 → C09
B02／B03／A03 time／sendq → B05早期timeout／背壓；B02／B03／C03／C08 → B04(C) → B05最終驗收
B01至B03／A03 logger → B06早期stub驗證；B04 → B06最終STOP驗收
B04／B05／B06 → B07
D01／A03最小庫／A07假Server → D02；D02／B04 → D03 → D04 → D05
C08 → D04；A05／B05／D05 → D06(A)
```

新分工的第一批交付：B先提供黃金封包、最小libdnet.a與假Server／假Room；A先做單session、pthread與啟動器；C用固定輸入測原引擎並交付快照測資；D以測資顯示假快照。測試替身符合共同契約並明確標示用途，不能當正式百人或射擊證據。

每天同步：已完成哪個任務與證據、下一個依賴誰、是否更動共同介面，以及負責人今天能解釋哪段新程式。每人每天保留至少30分鐘閱讀／執行／記錄當天改動；不要把理解工作全留到最後三天。不要用「AI寫完了」取代驗收。

## 報告日前的日期安排

| 日期與開發日 | A | B | C | D | 門檻 |
| --- | --- | --- | --- | --- | --- |
| 12月4至7日 D1至D4 | 舊計畫期間，實際進度待確認 | 同左 | 同左 | 同左 | 歷史目標不當完成證據；未完成的I01／I02先補驗證 |
| 12月8至9日 D5至D6 | A04／A05、啟動器骨架與mock測試 | A01至A03、A07早期骨架、B02／B03與假Room測試 | headless與兩人射擊優先，C07／C08、B04接線 | D01至D04、固定快照與真Server對接 | 先固定契約與最小閉環，再確認百人出生；全TODO不得假設前置已完成 |
| 12月10至11日 D7至D8 | 50→100負載、D06的1＋99流程 | 背壓與統計、A07整合 | C09 | D05、雙向射擊圖形驗證 | I03，1＋99核心展示 |
| 12月12至13日 D9至D10 | A06效能資料、D06清理與採證 | B06／B07、建置與函式庫回歸 | 同步／戰鬥修正 | D07、圖形呈現修正 | 完成故障矩陣，13日結束新增功能 |
| 12月14日 D11 | 全員乾淨環境回歸與穩定版整理 | 全員 | 全員 | 全員 | 記錄可重現commit、真實數據、截圖與備援錄影 |
| 12月15日 D12 | A程式碼導讀與互問 | B程式碼導讀與互問 | C程式碼導讀與互問 | D程式碼導讀與互問 | 每人能從入口追到結果，補齊不懂之處 |
| 12月16日 D13 | 全員第一次完整演練與問題修補 | 全員 | 全員 | 全員 | 串聯架構、程式碼、測試與展示；老師問答模擬 |
| 12月17日 D14 | 全員最終演練、交付檢查與備份 | 全員 | 全員 | 全員 | I04，固定展示版本與步驟，避免大改 |
| 12月18日 報告 | 各自說明負責模組與程式碼，參與10分鐘整體展示和問答 | 全員 | 全員 | 全員 | 報告時段待確認；暫以當日為程式／文件deadline |

表中日期沿用 12 月 8 日新分工及原 D1 至 D14 的排程目標。請各組員依實際提交與驗收證據回填進度、可投入時數及共同測試版本。報告長度已確認為 10 分鐘，12 月 18 日是程式與文件截止日的工程假設。依 12 月 17 日盤點，正式 IPC、Worker、真 Room 接線與百人驗收仍有缺口。報告前由全員依可重現的測試結果確認展示範圍，列出未驗收項目與後續負責人，保留程式碼導讀與演練。依原排程，12 月 14 日後只做必要修正並重跑適用測試。

若 D2 或 D8 未通過，優先修最小閉環。任何改成純網路服務、減少玩家、改用其他引擎等重大範圍變動，都需使用者／團隊明確決策；不得為趕時程默默降低完成定義。
