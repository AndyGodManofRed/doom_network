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

工程選擇是目前可實作的共同基線，不表示使用者逐項指定。I01 review若要變更，記錄新決策、理由、受影響任務與驗收；不要只改某一支AI的prompt。

## 尚待團隊填入或驗證

| 項目 | 處理人與期限 | 解法／門檻 |
| --- | --- | --- |
| A至D實名、GitHub帳號與review分配 | 全員，I01 | 填根README，不阻擋閱讀與原型 |
| 建立main-dev與各人的固定角色分支 | 全員，I01 | 本批文件先提交main；後續先確認remote及角色，列具體操作取得人工確認，再從main建立main-dev、從main-dev建立a／b／c／d；目前尚未建立或配置branch protection |
| 報告時段、程式／文件正式繳交截止與每天可投入時間 | 全員，I01 | 已確認12月18日進行10分鐘報告；時段待確認，暫以12月18日為程式／文件deadline；12月4至17日不是14個全工作日 |
| Heartbeat是否必須搭配遊戲中自動重連 | 全員向老師確認，I01 | 現規劃以timeout與graceful shutdown獨立滿足可靠性；確認前不得宣稱老師已接受不做重連 |
| `doom1.wad`來源與交付再散布方式 | 全員，交付前 | 檔案已存在工作區；存在不等於來源與再散布條件已確認，README須如實記錄 |
| 共同Linux環境、TA機器與圖形展示方式 | A、D，D1 | 記錄OS／compiler／X11，另一名組員重現 |
| 原DOOM能否改出headless路徑 | C，D2 | 在原初始化與模擬中驗證；失敗優先整理呼叫點，不另寫遊戲引擎 |
| 快照驅動畫面能否安全取代本地模擬 | D、C，D2 | D01兩角色顯示與位置鏈結驗證 |
| E1M1能否提供100個安全初始位置 | C，D2先估、D6實證 | 不足需提出固定場地／區域方案，不能無碰撞堆疊假裝成功 |
| 固定門／地板兩端一致 | C、D，D2 | 摘要比對；否則補幾何同步或明確場地變更 |
| LAN效能可否達初始目標 | 全員，D8初測 | 真實profiling，不能用AI估算代替 |
| 同一tick多筆INPUT的turn語意 | B、C，A／D審查Client用法，A01/C05前 | 決定累積turn delta、改絕對角度或允許只取最新；同步修改協定與測試 |
| Client／Server固定地圖規則如何驗證 | B、C、D，C02前 | 決定WAD hash加ruleset／geometry digest，或同步必要sector狀態 |
| E1M1無法提供100個安全出生位置時的處理 | 全員，C02門檻 | 決定固定競技區、合法其他地圖或保持等待；不得重疊強制出生 |
| RUNNING中玩家斷線後的房間行為 | 全員，C03前 | 確認其他玩家繼續、不補入，或改成結束／回LOBBY／允許補入 |
| 多Worker的accept分配機制 | B、A，B01/B02前 | 在共享listen＋EPOLLEXCLUSIVE、SO_REUSEPORT、Master傳FD或Linux spike後選擇間定案 |
| 百人上限與legacy四人常數策略 | C、B、D，C04前 | 決定新增DNET_MAX_PLAYERS、全域提高MAXPLAYERS，或先做完整source audit後定案。C已完成source audit：[C04盤點](12_c04_player_limit_audit.md)，建議全域提高MAXPLAYERS並逐項修正，待B、D確認 |
| D2風險門檻失敗時是否暫停其他功能 | 全員，I02 | 確認是否先修到headless、兩人Server裁定射擊與假快照圖形三項成立 |
| 四人成員、A至D角色與每日可投入時數 | 全員，I01 | 填實名／代號、角色與12月4至17日可投入時數，據此重排critical path |
| A07早期骨架與後期整合的實際交付時間 | B主責，A／C／D提供自身target資料，I01 | 任務已移交B，先交付common／server／client／loadgen骨架，後補完整測試與採證；按12月8日實際進度回填日期 |

## 任務板

詳細內容與依賴見 [工作分解](05_work_breakdown.md)。這張表是目前狀態的唯一入口；後續每個任務填Issue、branch／PR、證據與阻礙。全部功能任務目前為TODO，文件完成不代表實作完成。

12月8日重新分工後，任務ID保留，字首不代表現任owner：A01／A02／A03／A07由B，B04移交C並由B審查IPC契約，D06由A。Logging仍屬B的A03；各人接入自己模組的事件。共34項任務，不重編既有Issue／分支；程式尚未實作，無需假造代碼移交或完成證據。

| 任務 | 主責 | 狀態 | Issue或PR及驗收證據 |
| --- | --- | --- | --- |
| A01 公開型別與測資 | B | TODO | 主責移交B，待建立 |
| A02 編解碼 | B | TODO | 主責移交B，待建立 |
| A03 共用函式庫 | B | TODO | 主責B，含11_logging的n_log與T19驗收，尚未實作 |
| A04 pthread壓測 | A | TODO | 待建立 |
| A05 模擬行為 | A | TODO | 待建立 |
| A06 指標統計 | A | TODO | 待建立 |
| A07 建置入口 | B | TODO | 主責移交B，早期骨架優先 |
| B01 Master與fork | B | TODO | 待建立 |
| B02 Worker與epoll | B | TODO | 待建立 |
| B03 IPC與路由 | B | TODO | 含IPC傳輸／格式／佇列及Worker回覆／模板填session／self與CRC；待實作 |
| B04 真房間接線 | C | TODO | 主責移交C，B審查；d_room.*的IPC分派、遊戲DTO轉換與回覆／快照模板；依賴B02／B03／C03／C08，待實作 |
| B05 心跳與背壓 | B | TODO | 待建立 |
| B06 安全關閉 | B | TODO | 待建立 |
| B07 Worker故障 | B | TODO | 待建立 |
| C01 headless原型 | C | ACTIVE | 分支c；`i_headless.c`、`d_main.c`的`DOOM_HEADLESS`分流與`tests/c01_headless_smoke.sh`；2026-12-09於WSL Ubuntu 26.04／gcc 15.2實測：ldd無X11、無DISPLAY載入E1M1、350 tic平均35.00 Hz、原linuxxdoom仍可建置（需`-std=gnu89`）。暫用printf待A03 n_log；過渡建置待B加入server target；待主責導讀與非作者review |
| C02 固定世界 | C | TODO | 待建立 |
| C03 房間狀態機 | C | TODO | 待建立 |
| C04 百人資料與生成 | C | ACTIVE | 2026-12-09完成原始碼盤點（[12_c04_player_limit_audit.md](12_c04_player_limit_audit.md)），程式尚未修改；上限策略待B、D確認 |
| C05 移動與碰撞 | C | TODO | 待建立 |
| C06 射擊與生命週期 | C | TODO | 待建立 |
| C07 百人出生 | C | TODO | 待建立 |
| C08 快照與事件 | C | TODO | 待建立 |
| C09 模擬效能 | C | TODO | 待建立 |
| D01 圖形原型 | D | TODO | 待建立 |
| D02 執行緒與佇列 | D | TODO | 待建立 |
| D03 握手與輸入 | D | TODO | 待建立 |
| D04 真快照呈現 | D | TODO | 待建立 |
| D05 顯示上限 | D | TODO | 待建立 |
| D06 一加九十九啟動與測試 | A | TODO | 主責移交A，D確認圖形交戰 |
| D07 報告與採證 | D | TODO | 待建立 |
| I01 啟動共識 | 全員 | TODO | 待填實名與環境 |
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
