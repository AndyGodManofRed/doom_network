# 設計決策與任務追蹤

## 決策紀錄

| ID | 決策 | 狀態與原因 |
| --- | --- | --- |
| ADR01 | 同房100人，正式展示1圖形＋99模擬 | 使用者確認；模擬端要真實參與遊戲 |
| ADR02 | 單圖、手槍、無怪物與撿道具、全員加入後開戰 | 使用者確認；降低同步面向 |
| ADR03 | 保留原始碼位置，新增AGENTS與GitHub範本 | 使用者確認；先建立協作環境 |
| ADR04 | authoritative Room＋多Network Worker | 工程選擇；單寫者確保世界一致，多程序處理連線 |
| ADR05 | TCP與自訂v1二進位協定 | 工程選擇；先降低可靠傳輸實作量，仍需處理stream framing與慢客戶端 |
| ADR06 | UDS seqpacket作跨程序IPC | 工程選擇；實際傳遞遊戲操作與狀態，不另加無必要shared-memory鎖 |
| ADR07 | C＋pthread＋libdnet.a＋Linux | 工程選擇；貼近原始專案與課程要求 |
| ADR08 | 35 Hz模擬、10 Hz完整玩家快照 | 初始預設，需壓測；不是已知效能成果 |
| ADR09 | E1M1固定幾何、無限彈藥、3秒重生、有限屍體 | 初始預設，I01確認；C02檢查場地與可視交戰區 |
| ADR10 | CRC與timeout／graceful shutdown；工程預設不做遊戲中重連 | 第一版暫定；安全以CRC驗收，可靠性暫以timeout與graceful shutdown驗收；Heartbeat是否必須搭配自動重連仍待老師確認，不宣稱已完成登入認證或重連 |
| ADR11 | 不保留舊多人協定／demo／存檔在新模式的相容 | 工程選擇；舊單機建置與啟動仍回歸 |
| ADR12 | 直接修改原DOOM與原Makefile，必要新模組集中原目錄，mine只放文件 | 使用者確認；取代先前將新服務實作集中文件區旁的布局，本輪僅修訂規劃與規則 |
| ADR13 | 2026年12月18日報告，四人各須深入理解負責的程式碼 | 使用者確認；功能驗收加入主責導讀與問答，日期排程預留理解與演練 |
| ADR14 | 課程接受獨立的多執行緒loadgen作為100條並行連線Client | 使用者確認；一個pthread持有一條獨立TCP連線，loadgen仍須支援100條連線與同步請求 |
| ADR15 | 正式遊戲展示只做1圖形＋99模擬，不另展示100個bot的第二場遊戲 | 使用者確認；100-bot仍是負載測試，不是另一場正式遊戲展示 |
| ADR16 | 100人指同房有效玩家／session，不要求單一視角同時顯示全部100個sprite | 使用者確認；仍須量測實際呈現數與renderer上限 |
| ADR17 | 報告長度10分鐘；暫以12月18日為程式／文件deadline | 報告長度由使用者確認；deadline是課程另行通知前的工程假設，不是已確認公告 |
| ADR18 | 兩人Server、一人原DOOM圖形Client、一人模擬與1＋99啟動 | 使用者確認工作切法；角色安排沿用B／C為Server、D為圖形、A為模擬。協定／共用庫／建置主責移交B是本次工程分配；A啟動D的程式，不另寫UI |
| ADR19 | 本次安全功能討論後只加入Logging | 使用者確認新增範圍；不增加TLS、Payload加密、room／session key或Authentication，保留既有CRC。Logging實作細節是工程預設，見11_logging |
| ADR20 | Logging留給B，B04的Room端IPC接線與遊戲DTO轉換移交C | 使用者確認；B保留共用logger、IPC傳輸／格式／佇列與Worker路由；C在d_room.*使用B的API完成真Room接線，分擔B的整合工作；任務ID與協定格式不變 |
| ADR21 | main穩定、main-dev整合、a／b／c／d各人固定分支；Git操作先人工確認 | 使用者確認固定分支及檢查／非作者review／主責導讀門檻；本批文件與新規則先提交main為初始化特例。工程預設以具體操作批次確認、合併另外確認，長期分支以merge commit同步；其他分支建立及GitHub設定未執行 |
| ADR22 | 同一game tick前收到多筆有效INPUT時只套用最新一筆turn | 使用者確認；被取代INPUT的turn不累加、不延後補算，每個input_seq最多套用一次並記錄被取代數量；A／C／D依同一語意實作與測試 |
| ADR23 | 固定地圖一致性採方案A，不新增ruleset／geometry digest欄位 | 使用者確認；正式展示使用同一已驗證commit、WAD SHA-256及WELCOME episode／map，C與D以T16比較套用固定規則後的地圖摘要。這是整合驗證，不宣稱握手能自動拒絕任意不同build |
| ADR24 | 採用人員核准的 Agent 試行流程 | 2026-12-11 組長核准 B 主責的 [I01 導入批次](plans/B/tasks/I01.md)直接在本機 `main-dev` 提交。日常任務仍依 ADR21 使用固定角色分支，B 主責原 Makefile 與共用網路庫，A 主責 loadgen 與 1＋99 啟動。採行規則以[協作流程](07_ai_collaboration.md)和[規劃索引](plans/README.md)為準。團隊審查與實際試行待完成，遠端發布由人員另外安排。 |
| ADR25 | Room 可要求 Worker 送完 ERROR 再關線 | 2026-12-13 B 核准補入規格，依 C 在 [PR #16](https://github.com/AndyGodManofRed/doom_network/pull/16#issuecomment-7671899115) 的建議使用內部 `TO_CLIENT` 旗標。新連線在倒數或比賽中加入也使用此路徑。B03 負責 IPC／Worker，C 在 B04 接入 Room 回覆。詳見 [B03 任務紀錄](plans/B/tasks/B03.md) |

工程選擇是目前可實作的共同基線，不表示使用者逐項指定。I01 review若要變更，記錄新決策、理由、受影響任務與驗收；不要只改某一支AI的prompt。

## 尚待團隊填入或驗證

| 項目 | 處理人與期限 | 解法／門檻 |
| --- | --- | --- |
| A至D實名、GitHub帳號與review分配 | 全員，I01 | 填根README，不阻擋閱讀與原型 |
| 固定角色分支和 GitHub 驗證設定 | 全員，I01 | 依 [協作流程](07_ai_collaboration.md#固定分支與合併方向) 使用現有分支；由人員確認遠端權限與分支保護。 |
| Agent 流程試行與正式任務板維護 | 全員，I01 | 架構核准人、任務板維護人與常用共用公告位置待團隊填寫。指定後選一個低風險任務完成核准、驗證與交接，並在實際使用的 Agent 確認共用規則載入。 |
| 報告時段、程式／文件正式繳交截止與每天可投入時間 | 全員，I01 | 已確認12月18日進行10分鐘報告；時段待確認，暫以12月18日為程式／文件deadline；12月4至17日不是14個全工作日 |
| Heartbeat是否必須搭配遊戲中自動重連 | 全員向老師確認，I01 | 現規劃以timeout與graceful shutdown獨立滿足可靠性；確認前不得宣稱老師已接受不做重連 |
| `doom1.wad`來源與交付再散布方式 | 全員，交付前 | 檔案已存在工作區；存在不等於來源與再散布條件已確認，README須如實記錄 |
| 共同Linux環境、TA機器與圖形展示方式 | A、D，D1 | 記錄OS／compiler／X11，另一名組員重現 |
| 原DOOM能否改出headless路徑 | C，D2 | 在原初始化與模擬中驗證；失敗優先整理呼叫點，不另寫遊戲引擎 |
| 快照驅動畫面能否安全取代本地模擬 | D、C，D2 | D01兩角色顯示與位置鏈結驗證 |
| E1M1能否提供100個安全初始位置 | C，D2先估、D6實證 | 不足需提出固定場地／區域方案，不能無碰撞堆疊假裝成功 |
| 固定門／地板兩端一致 | C、D，D2 | 摘要比對；否則補幾何同步或明確場地變更 |
| LAN效能可否達初始目標 | 全員，D8初測 | 真實profiling，不能用AI估算代替 |
| E1M1無法提供100個安全出生位置時的處理 | 全員，C02門檻 | 決定固定競技區、合法其他地圖或保持等待；不得重疊強制出生 |
| RUNNING中玩家斷線後的房間行為 | 全員，C03前 | 確認其他玩家繼續、不補入，或改成結束／回LOBBY／允許補入 |
| 多Worker的accept分配機制 | B、A，B01/B02前 | 在共享listen＋EPOLLEXCLUSIVE、SO_REUSEPORT、Master傳FD或Linux spike後選擇間定案 |
| Master與子程序的啟動回報／控制通道 | B、C，B01控制介面凍結前 | 確認獨立控制FD的READY／FATAL格式與啟動逾時；STOP提案帶原因及同機monotonic排空期限。核對控制與資料EOF先後 |
| IPC佇列的byte上限與最大record可送性 | B、C，B03前 | 已完成 Linux spike，擬採每方向 256 則／256 KiB；量測與邊界案例見 [B03 任務紀錄](plans/B/tasks/B03.md)。C 核對後由 B 核准通道契約，正式 API 的真 socket 驗收已隨 [#32](https://github.com/AndyGodManofRed/doom_network/pull/32) 合併；真 Room 接線待 B04 |
| A01快照`pose_frame`對照 | B、C、D，A01介面凍結前 | 審protocol v1提案的合法序號、C匯出及D呈現，核對固定bytes與非法端點 |
| B04加入取消、IPC EOF／queue-full隔離 | C、B，B03／B04 IPC介面凍結前 | 核對完整route、`CLIENT_GONE(session=0)`、FIFO及延遲WELCOME，確認可靠通知滿載時由EOF清理 |
| B05限流與2秒request timeout | B提出，A／D審Client，C審Room，B05前 | 確認總frame／byte額度、PING、INPUT滾動上限、兩個IPC方向的無進展條件及Client的2秒請求表 |
| B06 shutdown reason／grace／exit status | B提出，A／C／D審，B06前 | 核對SERVER_SHUTDOWN reason 1至3、`grace_ms`剩餘時間提示、重複signal及5秒起點後同步公開enum與黃金測資 |
| B07 STATS與故障重複通知 | B、C，B07前 | 確認1秒sample、首筆baseline／counter下降、SIGCHLD與IPC EOF反序／重複，以及Room故障轉整場關閉 |
| 百人上限與legacy四人常數策略 | C、B、D，C04前 | 決定新增DNET_MAX_PLAYERS、全域提高MAXPLAYERS，或先做完整source audit後定案。C已完成source audit：[C04盤點](plans/C/12_c04_player_limit_audit.md)，建議全域提高MAXPLAYERS並逐項修正，待B、D確認 |
| D2風險門檻失敗時是否暫停其他功能 | 全員，I02 | 確認是否先修到headless、兩人Server裁定射擊與假快照圖形三項成立 |
| 四人成員、A至D角色與每日可投入時數 | 全員，I01 | 填實名／代號、角色與12月4至17日可投入時數，據此重排critical path |
| A07早期骨架、假Server與正式整合的交付時間 | B主責，A／C／D提供自身target資料，I01 | 分別回填早期測試骨架、A／D可使用的loopback假Server、正式targets的可驗證進度與日期 |

## 任務板

詳細內容與依賴見 [工作分解](05_work_breakdown.md)。這張表是團隊狀態的唯一入口，由團隊指定的人員維護。附分支、PR 或共用公告引用、驗收證據與阻礙。有使用 Issue 時可附上連結。各任務依自己的驗收證據更新狀態。

12月8日重新分工後保留任務ID。A01／A02／A03／A07由B主責，B04由C主責並由B審查IPC契約，D06由A主責。Logging仍屬B的A03，各人接入自己模組的事件。共34項任務，既有Issue與分支沿用原名稱。

| 任務 | 主責 | 狀態 | Issue或PR及驗收證據 |
| --- | --- | --- | --- |
| A01 公開型別與測資 | B | TODO | 主責移交B，待建立 |
| A02 編解碼 | B | TODO | 依賴 A01 核定標頭與黃金測資，標準驗證使用 A07 早期 protocol 測試入口。見 [B 路線圖](plans/B/development_plan.md#第一階段-公開協定與-codec) |
| A03 共用函式庫 | B | TODO | 主責B，含11_logging的n_log與T19驗收，尚未實作 |
| A04 pthread壓測 | A | TODO | 待建立 |
| A05 模擬行為 | A | TODO | 待建立 |
| A06 指標統計 | A | TODO | 待建立 |
| A07 建置入口 | B | TODO | 主責移交B，早期骨架優先 |
| B01 Master與fork | B | TODO | 待建立 |
| B02 Worker與epoll | B | TODO | 待建立 |
| B03 IPC與路由 | B | TODO | 含IPC傳輸／格式／佇列及Worker回覆／模板填session／self與CRC；待實作 |
| B04 真房間接線 | C | ACTIVE | 主責C，B審查IPC。B04a轉接層隨PR #31合併（`337df9d`，2026-12-17），B04a smoke PASS；B04b b1（引擎初始化、開戰出生、比賽中移除、tick計時、`-iwad`）PR #35合併（`140065d`，2026-12-18），D、B核准，smoke 30項PASS；C主責決定在主責導讀前先合併、報告後補（PR留言說明）；b2（4條資料通道、每tick收送，`d_room_loop.c`）迴圈測試374項、突變18／18，送PR審查；b3與B04c BLOCKED：待B的控制API、`child_main`呼叫點、Makefile與Worker。見[B04紀錄](plans/C/tasks/B04.md)；主責導讀尚未進行（DONE 前需向組員說明） |
| B05 心跳與背壓 | B | TODO | 待建立 |
| B06 安全關閉 | B | TODO | 待建立 |
| B07 Worker故障 | B | TODO | 待建立 |
| C01 headless原型 | C | REVIEW | 程式`4c8380a`隨PR #1合併（`7f16076`，2026-12-10），GitHub上沒有該PR的審查紀錄；`i_headless.c`、`d_main.c`的`DOOM_HEADLESS`分流；2026-12-09實測無X11載入E1M1、350 tic平均35.00 Hz；2026-12-17回歸 C01 smoke 7項PASS。暫用printf，待Room程序接n_log。見[C01紀錄](plans/C/tasks/C01.md)；主責導讀尚未進行（DONE 前需向組員說明） |
| C02 固定世界 | C | REVIEW | PR #27合併（`cc347ec`，2026-12-17），D、B核准；E1M1固定規則（只留玩家、門開啟、地形不傷人）與T16地圖摘要；C02 smoke 11項PASS。見[C02紀錄](plans/C/tasks/C02.md)；主責導讀尚未進行（DONE 前需向組員說明） |
| C03 房間狀態機 | C | REVIEW | PR #24合併（`bb7b66a`，2026-12-16），B核准；Room狀態機、slot、READY與倒數；C03 smoke PASS。見[C03紀錄](plans/C/tasks/C03.md)；主責導讀尚未進行（DONE 前需向組員說明） |
| C04 百人資料與生成 | C | REVIEW | PR #12合併（`3c79b03`，2026-12-15），D、B核准：全域`MAXPLAYERS=100`、安全出生與顏色；修正PR #26合併（`b674f6b`，2026-12-16），D、B核准。C04 smoke 13項、demo相容14項PASS。原始碼盤點見[12_c04_player_limit_audit.md](plans/C/12_c04_player_limit_audit.md)，紀錄見[C04紀錄](plans/C/tasks/C04.md)；主責導讀演練停在第2段，尚未完成 |
| C05 移動與碰撞 | C | REVIEW | 隨PR #31合併（`337df9d`，2026-12-17），D、A、B核准；INPUT轉tic指令（turn只用一次、250 ms後歸零）、碰撞、死者status 1；C05 smoke 22項PASS。見[C05紀錄](plans/C/tasks/C05.md)；主責導讀尚未進行（DONE 前需向組員說明） |
| C06 射擊與生命週期 | C | REVIEW | 隨PR #31合併（`337df9d`），D、A、B核准；手槍、無限彈藥、死亡3秒後重生、沒有安全位置就等待、`lifeid`，並修正原版傳送霧角度溢位；C06 smoke 25項PASS。見[C06紀錄](plans/C/tasks/C06.md)；主責導讀尚未進行（DONE 前需向組員說明） |
| C07 百人出生 | C | REVIEW | 隨PR #31合併（`337df9d`），D、A、B核准；E1M1中央大房間236個出生點（間距64）、開局不重疊、重生改用出生點表、屍體上限32；C07 smoke 16項PASS。見[C07紀錄](plans/C/tasks/C07.md)；主責導讀尚未進行（DONE 前需向組員說明） |
| C08 快照與事件 | C | REVIEW | C08a隨PR #31合併（`337df9d`），D、A、B核准：40 byte快照紀錄、HIT／KILL／RESPAWN事件（256筆佇列）、10 Hz；C08 smoke 23項PASS。實際送出在B04b b2（本機完成）。C08b（Room Logging）BLOCKED：待Room程序的logger（B04b b3）。見[C08紀錄](plans/C/tasks/C08.md)；主責導讀尚未進行（DONE 前需向組員說明） |
| C09 模擬效能 | C | REVIEW | C09a隨PR #31合併（`337df9d`），D、A、B核准：A05 bot接headless引擎，100人35.00 Hz、每tic p99 0.494 ms（預算28.57 ms）、5分鐘記憶體不持續上升、不需修正；量測環境為筆電WSL2、headless、不含網路。C09b（真Room程序重量）待B04b b3與B04c。見[C09紀錄](plans/C/tasks/C09.md)；主責導讀尚未進行（DONE 前需向組員說明） |
| D01 圖形原型 | D | REVIEW | 分支d（基準`6771953`，實作commit `912f77d`）；只改`d_net.c`／`d_net.h`並新增`tests/d01_fakesnap_smoke.sh`，未動`d_main.c`／`g_game.c`／`doomdef.h`／Makefile。`-fakesnap`以內建假快照來源（測試替身，非Server）驅動兩名玩家，分流點在`D_CheckNetGame`、`TryRunTics`、`NetUpdate`，不呼叫`G_Ticker`／`P_Ticker`。2026-12-10於WSL2 Ubuntu 26.04／gcc 15.2／Xephyr 8-bit以`make CC="gcc -std=gnu17 -fpermissive"`實測smoke全數PASS：350 tic套用100份快照、`leveltime=0`、`netgame=0`、舊P2P收送0、鏈結錯誤0、life_id重生1次；非法快照19份整份拒絕；單機標題與`-warp 1 1`可啟動。同日主責D手動執行`-fakesnap -3`：方向鍵轉向與前後移動正常，看到玩家1移動、死亡、重生，HUD血量隨快照更新。待辦：約30次執行中出現2次未重現的卡住（其一與`xwd -icmap`同時）；`-timedemo demo1`在未修改基準版即因demo版本不符而segfault，T17改用啟動存活檢查；`d_net.h`新增的`d_snapshot_t`待C共審、待A01後對齊B的DTO；位置helper暫用既有`P_UnsetThingPosition`／`P_SetThingPosition`待C確認；待主責導讀與非作者review |
| D02 執行緒與佇列 | D | TODO | 待建立 |
| D03 握手與輸入 | D | TODO | 待建立 |
| D04 真快照呈現 | D | TODO | 待建立 |
| D05 顯示上限 | D | TODO | 待建立 |
| D06 一加九十九啟動與測試 | A | TODO | 原型已隨 PR #6 進入整合歷史，啟動器骨架 `f6b06f9`、MATCH_START 與人數檢查 `7eeda62`。現有[啟動器 smoke](../../../linuxdoom-1.10/tests/d06_launcher_smoke.sh)使用假 Room 與未入房的圖形替身。正式 1＋99、雙向射擊與清理仍待 A／C／D 取得實機證據 |
| D07 報告與採證 | D | TODO | 待建立 |
| I01 啟動共識 | 全員 | TODO | B 主責 [harness 導入批次](plans/B/tasks/I01.md)。全員待確認實名、共同 Linux 環境、審查分工及試行結果 |
| I02 D2風險門檻 | 全員 | TODO | 待兩人原型 |
| I03 D8百人整合 | 全員 | TODO | 待1＋99實測 |
| I04 最終驗收 | 全員 | TODO | 待完整測試矩陣、四人理解驗收與報告演練 |

## 規劃文件交付狀態

已建立需求、架構、協定、引擎路線、任務、測試與AI協作文件，並依使用者要求修訂為直接修改原 `linuxdoom-1.10`、原 `linuxxdoom` 與原Makefile。所有功能任務仍為TODO，本輪沒有修改任何 `.c`／`.h` 或Makefile，也沒有建立新Server／loadgen、百人測試結果或遠端Issue／PR。

已補入12月18日報告日期、倒推排程與 [個人程式碼理解標準](09_code_ownership_report.md)。這是計畫更新，不代表任何人已完成導讀或演練；四人理解紀錄目前皆待驗收。

已依兩人Server／一人圖形Client／一人模擬的新切法同步責任、介面、課程驗收、理解範圍與 [開發邊界](10_team_boundaries.md)。這次只更新文件與協作規則，沒有修改遊戲原始碼或wire欄位，也沒有commit、push或操作遠端Issue；任務仍待實作與驗收。

已新增 [Logging規格](11_logging.md)，具體化既有A03的logging工作並增加T19驗收；仍為34項功能／整合任務。加密與登入不新增，協定欄位與opcode不變；Logger、執行緒、測試結果和執行證據均尚未實作／產生。

已依ADR20確認Logging仍由B實作與測試，將B04的Room端IPC接線與遊戲DTO轉換移交C；分工表已列出四人的Logging接入責任，並同步架構、依賴、測試與理解範圍。這是責任調整，不代表工作量已實測平衡；所有功能任務仍為TODO。

已依ADR21加入固定分支、Agent人工確認及PR合併門檻，同步AGENTS、協作流程與PR範本。本批文件採使用者授權的main初始化提交／推送流程，實際commit與遠端結果以Git紀錄為準；前述「未commit／push」描述先前規劃修訂當時的狀態。其餘分支、遠端Issue／PR、branch protection與CI尚未建立，不宣稱功能任務已完成。

## #30 決議補記（2026-12-17）

- B 獲授權核准 B03 這一批傳輸契約，以 C 確認 Room 端行為為前提。首批限正式 IPC 資料通道與真 socket 驗收。每方向最多 256 則、256 KiB，允許恰好填滿；可靠訊息無法入列時同步回報 FULL，只替換可替換且未送出的快照。[C 的確認條件](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7789058633) `ipc_channel_recv` 以通道設定核對 Worker ID，不符回 `IPC_INVALID`。[接線確認](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7796934608)
- Worker 完整送出 LEAVE_ACK 後關閉該玩家 TCP；沿用 ADR25 的 ERROR 旗標契約。Room 運行中沿用 FATAL，加專用原因碼；控制 EOF 與子程序退出作為備援。C 確認 B04b 負責運行中角色清除，C08 後續快照省略離線者。STOP 的 12-byte Body 用同機 CLOCK_MONOTONIC 絕對排空期限，解析、測資、FATAL 原因碼及重複通知收尾留待 B06。[C 確認](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7797454130)
- 依訊息用途分別定義期限，細節與公開協定修訂待 A、C、D 核對。圖形斷線提示移到[後續工作](future_work.md)。只有完整 1＋99 通過驗收才安排現場聯機展示。相關任務指派與正式狀態維持原有紀錄。[六項回覆與驗收](plans/B/cross_team_integration.md)
- 固定 E1M1 的 C08 環境傷害採方案 2。A 沿用跳過錯過的 INPUT 時槽，B05 將 100 bot 正常負載與卡頓尖峰分項驗收。測試參數和正式 Worker 門檻待 B05 定稿。[C08 決議](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7798047407) · [B05 決議](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7800696191)
- 本階段 `--wad` 只接受引擎認得的標準 IWAD 檔名，不支援任意檔名；WAD 可放在其他目錄但須有效。Server 設定、握手 SHA-256 與 Room 實際載入須為同一檔。B 在 Server 讀設定時檢查檔名與可讀性，C 以 `-iwad` 載入同一路徑並計算 SHA-256，初始化失敗依 B01 約定回 FATAL，`I_Error` 直接結束時以控制 EOF 為備援。T16 沿用 D 現有選檔流程，依內容判斷 `gamemode` 與 Client 指定 WAD 路徑列入後續工作。B 決定，待 C 在 #30 確認。[C 的提問](https://github.com/AndyGodManofRed/doom_network/pull/30#issuecomment-7809510631) · [WAD 選檔與啟動失敗](plans/B/cross_team_integration.md)
