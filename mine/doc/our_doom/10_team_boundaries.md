# Server Client 與模擬分工邊界

## 四人分工

2026年12月8日修訂：兩人負責Server，一人直接修改原DOOM圖形Client，一人負責模擬與「1個圖形＋99個無介面Client」的啟動、測試與統計。功能範圍與協定wire格式不因分工而改變。

| 成員 | 所屬 | 主要功能模組 | Logging 責任 | 交付給誰 |
| --- | --- | --- | --- | --- |
| A | 模擬與測試端 | pthread loadgen、模擬移動與射擊、99／100獨立session、統計、1＋99啟動與清理 | 模擬與啟動／清理事件、負載摘要、run日誌保存 | B／C取得Server負載與結果；D的圖形程式被啟動展示 |
| B | Server基礎與共用邊界 | Master／Worker、多程序、IPC傳輸／格式／路由、Socket服務、自訂協定與libdnet.a、可靠性、建置整合 | 共用n_log實作／測試與建置；Master／Worker／IPC傳輸事件 | C取得IPC API；A／C／D取得logger；A／D取得協定、函式庫與假Server |
| C | Server遊戲邏輯與Room接線 | Room端IPC分派與遊戲DTO轉換（B04）、原DOOM headless、地圖與百人角色、移動碰撞、射擊傷害、死亡重生、快照匯出 | 房間階段、擊殺／重生、tick耗時與Room端IPC異常 | B取得Room回覆／快照模板；D透過公開快照取得結果 |
| D | 圖形Client | 修改原linuxxdoom、TCP與網路pthread、鍵鼠輸入、快照套用、相機、HUD與角色呈現 | 連線、READY／START、快照異常、失聯與退出 | A取得圖形執行檔、CLI與啟動／失聯狀態；玩家看到真實結果 |

A啟動的是D完成的原DOOM圖形程式，再加自己實作的99個無介面session。A不另寫另一套有畫面的Client，D不負責99個bot或壓測統計。Server對兩種Client套用相同驗證與遊戲規則，模擬端沒有直接指定命中或傷害的權限。

## 各人不需要接手的部分

- A不修改Server的fork／IPC／Room，也不修改原DOOM渲染；有問題提供封包、session與測試重現。
- B不實作碰撞、傷害或Client畫面；接收C的房間結果，再依協定送給Client。
- C不accept Client TCP連線，也不讀鍵鼠或處理X11；由Room API接收輸入，匯出狀態。
- D不計算權威命中／傷害、不建立模擬玩家；只讀Server結果呈現，透過輸入封包請求操作。

## B、C 的 IPC 工作切分

Logging留給B；為分擔B的工作，既有B04真房間接線改由C主責，B審查，不重編任務ID。

| 工作 | 主責與檔案 | 交付邊界 |
| --- | --- | --- |
| UDS建立、IPC格式／編解碼、非阻塞收送、有界佇列、錯誤與EOF回報 | B：i_server.*／i_ipc.*，B01／B03 | 提供同一套可供Worker與Room使用的API，不依賴引擎結構 |
| Client連線路由與generation、將回覆送回TCP、廣播填session／self及CRC | B：i_worker.*，B02／B03 | 先用假Room及固定模板驗證；不呼叫原遊戲模擬 |
| Room主迴圈接收及分派CLIENT_FRAME／CLIENT_GONE／STATS／STOP | C：d_room.*，B04 | 使用B的IPC API，做session／路由綁定及業務驗證，安排tic與快照；不重寫UDS收送 |
| 公開訊息與遊戲DTO轉換、呼叫room_on_*與原引擎、產生回覆／快照模板 | C：d_room.*及原g_game.c，B04／C08 | 用共用codec產生TO_CLIENT／ROOM_BROADCAST；不新增另一份協定實作或把引擎指標送出 |

Room端的EOF／背壓／STOP由B的API回報，C在Room迴圈處理玩家清除、有界佇列政策與退出；Master的signal／waitpid及整體關閉期限仍由B負責。雙方以同一套IPC契約整合，不同時修改i_ipc.*；需要新增API時由C提出、B維護。B04完成須包含C的Room接線測試及B的Worker端整合檢查。

## 必要的共同區

課程要求Client與Server共用.a／.so，因此不能把兩端切成互不相關的兩套codec。共用libdnet.a由B維護，A／D使用同一版本；庫內只含序列化、Socket工具、CRC、logging、時間與WAD hash等共用功能，不含Room、DOOM全域變數、Server內部IPC或Client畫面狀態。

公開Header／Body、opcode、欄位單位與錯誤碼由B維護，A／D審查Client可用性，C審查遊戲語意。雙方只需要共享這個契約，不需要知道彼此的私有結構。B先交付最小穩定函式庫與測資，不讓兩端等到完整Server才開始。

直接修改同一套原引擎仍有共用初始化、標頭與角色鏈結helper：C統整 `d_main.c`、`g_game.c`、`p_*` 與共用遊戲型別，D提出Client所需hook後由C提供；D主責 `i_net.c`、`d_net.c`、渲染及HUD。共用原始碼不代表執行時共同寫世界；Server與Client仍是獨立程序。

原Makefile由B整合。A、C、D提供自己的來源清單、相依庫、編譯選項與測試命令，不同時重寫全域規則。每個模式的.o分開，不複製整個引擎來避免衝突。

## 固定交付契約

| 交付 | 主責 | 接收方 | 最低內容 |
| --- | --- | --- | --- |
| protocol v1與黃金測資 | B | A、C、D | 明確bytes、大小、CRC、單位、成功／錯誤案例；規格變更同步所有消費者 |
| libdnet.a與公開標頭 | B | A、D及Server | 先交付最小庫與可執行的loopback假Server，再交付含Logging的完整archive。同一次互通驗收使用同一版本 |
| n_log與Logging契約 | B | A、C、D | 每程序獨立檔案與writer、有界佇列、欄位／等級／輪替、fork後初始化、掉筆統計與截止關閉；各人接入自身業務點 |
| IPC傳輸／格式與Worker路由API | B | C | CLIENT_FRAME／CLIENT_GONE／TO_CLIENT／ROOM_BROADCAST／STATS／STOP；generation、佇列、EOF與生命週期；固定模板填session／self及CRC |
| 真Room的IPC接線與遊戲DTO轉換（B04） | C，B審查 | B及整合測試 | Room迴圈分派事件、呼叫遊戲邏輯、回覆／快照模板及斷線清理；使用B的API，不操作Client TCP FD |
| 遊戲DTO與快照測資 | C，B確認wire一致 | B、D、A | player_id／life_id、座標與角度、血量、姿態、事件、合法上限；不傳引擎指標 |
| 圖形Client執行介面 | D | A | executable路徑、host／port、WAD／DISPLAY、READY流程、啟動成功／失敗log、退出方式 |
| 模擬與展示介面 | A | 全員 | 99或100session、固定seed、持續收送、執行時間、輸出目錄、可重現報告 |

CLI沿用測試文件中的規劃，不在這次建立實作。D在地圖載入與HELLO／WELCOME成功後才進READY；A不以「程序啟動」或視窗出現當作加入成功。可用穩定log欄位交付session與ready狀態，不從另一程序的私有記憶體取資料。

Logging依 [11_logging](11_logging.md) 實作，n_log.c／n_log.h由B維護；C不將遊戲物件交給writer，D的網路／主執行緒共用本程序logger，A的99／100個bot共用loadgen程序logger並配置run ID。多一個logger helper thread不改變兩人Server／一人圖形／一人模擬的分工，也不新增Logger服務程序。

## 不必等對方完成的開發方式

1. B依A07交付使用真協定的loopback假Server，驗證WELCOME、READY_ACK、MATCH_START、固定快照、錯誤與失聯。命令與fixture見 [B的開發規劃第二階段](plans/B/development_plan.md#第二階段-建置骨架與最小共用庫)。
2. A先用假Server驗證單session，再做pthread、同步請求、99／100session、統計與清理。
3. D先以C提供的快照測資顯示角色，再用假Server接上真TCP；Client畫面不依賴Room先完成。
4. C先以固定合法輸入直接測試原引擎呼叫點，不等Worker全部完成；IPC則依B的契約接入。
5. C拿到B03早期`i_ipc.h`與固定records即可驗證C03及B04 adapter。B以假Room驗證指定連線回覆及後續模板扇出，B與C再共同驗證真Room與跨Worker接線。
6. 最後用同一版協定與函式庫整合：2人射擊→10人→50人→100人。假Server／假Room的測試不算正式百人遊戲證據。

## A 的一加九十九啟動流程

1. 接收Server host／port、D的圖形執行檔路徑、WAD、DISPLAY、seed、時長與輸出目錄。預設只管理Client，Server由B／C獨立啟動。
2. 以參數陣列啟動D的1個圖形程序，確認其真正加入與READY；不要再建立第101個監控玩家session。
3. 啟動自己的loadgen程序，建立99個pthread／獨立Socket，完成相同HELLO／WELCOME／READY流程。
4. 透過Server的ROOM_STATUS與Server日誌交叉確認1個圖形＋99個模擬，等Server MATCH_START。不是只在終端機印出100。
5. 模擬玩家持續發送移動／轉向／開火，讀取快照與事件，依死亡／重生調整行為。圖形端由人操作，或由D提供明確的測試輸入模式；A不直接寫D的引擎資料。
6. 收集自己的延遲／吞吐／錯誤與事件結果，配合B／C的Server計數及D的圖形證據。視窗、bot和Server必須是同一房間與同一局。
7. 正常結束、SIGINT、圖形啟動失敗或等待超時時，通知並清理自己啟動的Client PID與Socket；不廣泛pkill，不終止外部Server。

100條並行壓測另用 `--clients 100`，不加圖形玩家。正式1＋99展示與100條同步請求壓測是不同驗收，不要求再展示第二場100bot遊戲。

## 任務移交與理解責任

為避免舊Issue／交接失效，保留原任務ID。A01、A02、A03、A07由B負責，B04移交C，D06由A負責；其餘維持原主責。編號字首不是目前負責人，固定分支按角色使用a／b／c／d，詳見工作分解、協作流程與任務板。

A要深入理解模擬執行緒、Socket、barrier、行為腳本、統計與PID清理；B理解共用協定、函式庫、logger、多程序、IPC傳輸與故障；C理解Room端IPC分派、遊戲DTO轉換、權威模擬與原引擎；D理解Client網路執行緒、快照與畫面。全員理解公開協定與完整資料旅程，但不要求A能維護Server私有引擎或D能重寫Master。

B新增共用庫責任後，應先完成最小庫／假Server／早期建置骨架，避免把其他Server功能一起塞進第一個巨大PR。C的headless與D的快照呈現也是早期門檻。實名、可投入時數與未完成的前置工作須回填任務板，不能把分工完成當功能完成。
