# 測試矩陣與交付證據

## 測試層次

所有測試在實作完成後執行，目前沒有百人效能結果。單機 loopback 用於自動化與除錯，至少另做一次 LAN 測試；報告分開標示，不能把 localhost 延遲當跨機網路延遲。

| ID | 測試 | 通過條件 | 主責 |
| --- | --- | --- | --- |
| T01 | 協定黃金測資與 CRC | 固定bytes可跨模組一致解碼，CRC標準測值正確；A／D使用B交付的同一codec | B，A／D交叉驗證 |
| T02 | TCP 分片／合包／短寫 | 逐 byte、任意切分、多包合讀、EAGAIN／EINTR、部分 send 均不遺失或重複 frame | A、B |
| T03 | 格式與外層容量 | 65,536-byte合成frame通過外層後由Body decoder拒絕，65,537在Header階段拒絕；另驗證截斷、錯誤CRC／version／opcode／session與越界pose_frame | A、B |
| T04 | 多程序與 IPC | 6個服務PID，至少兩個Worker真正處理玩家。延遲WELCOME並先斷線或逾時後，名額回收且新generation可用。加入、PING、輸入、快照經真Room，IPC高負載時記錄tick遲到、補跑次數、恢復及其他Worker進度；以accept_tick對照INPUT受理時間，用快照的last_processed_seq／self_last_processed_seq及位置核對實際套用 | B、C |
| T05 | 房間狀態機 | expected可設2／10／100；READY 即時 ACK；未滿不開戰，倒數離線取消 | C |
| T06 | 100模擬玩家同步加入 | 100條獨立 TCP，同步 HELLO，100個不同 session／player；記錄實際發送窗口 | A |
| T07 | 第 101 人與倒數／進行中加入 | 正常可寫時，Client 在 EOF 前解出完整 ERROR。LOBBY 滿員回 ROOM_FULL，COUNTDOWN／RUNNING 回 MATCH_IN_PROGRESS。拒絕只影響新連線，既有玩家照常 | A、C，B 驗 Worker 關線 |
| T08 | 兩人射擊正確性 | 移動合法、牆擋子彈、射速限制、扣血、死亡、3秒安全重生與擊殺更新 | C |
| T09 | 圖形與模擬互射 | 人能殺bot，bot能殺人，事件／快照／HUD一致；無本地第二次傷害 | C、D |
| T10 | 1＋99持續負載 | 同房100 session，雙向資料持續，無崩潰與無界記憶體增長 | 全員 |
| T11 | 慢接收端與背壓 | 慢讀只隔離該Client，同Worker的正常Client仍前進。Worker→Room在高低水位暫停／恢復，有送出進展時維持排空，兩個IPC方向另驗證2秒無任何完整record送出才觸發無進展隔離，可靠record滿仍立即處理 | B |
| T12 | 心跳／HELLO／半包／限流 | accept後3秒未HELLO、首byte後3秒未完成frame、6秒無admitted frame均移除。已完成舊frame同批接新半包時重新起算。分別驗證INPUT的70筆上限、總frame／總byte限額。A 量 100 bot 正常 35 Hz 負載。卡頓尖峰獨立驗收：D 的替身案例只查 Client 送出端的合併與節流；Worker 到達端尖峰、TCP 積壓後集中交付、限流、恢復及其他連線進度由 B 的正式 Worker 案例驗證。窗口與門檻待 B05 定稿，並考慮 TCP 積壓使正常 Client 在到達端超過 70 筆。缺 PONG 判失聯另驗大廳等待期間（D 目前只在遊戲中測過） | B、A、D，C 提供真 Room tick 資料 |
| T13 | Worker異常結束 | SIGKILL一個有ACTIVE玩家的Worker；Master回收、Room只清其session，其餘Worker玩家至少30秒持續收到ACK／遞增snapshot；無幽靈玩家／舊generation誤路由 | B、C |
| T14 | SIGINT／SIGTERM安全關閉 | 從Master接受首次關閉請求起算，單次／重複signal、child忽略STOP、logger阻塞皆在總5秒內走完清理及必要升級。無zombie或殘留FD，同Port可再啟動，exit status符合原因 | B |
| T15 | 原引擎不同target | Server使用修改後的原模擬且無DISPLAY可運作、不連X11；原linuxxdoom可開畫面並以-connect連線，沒有另一套遊戲引擎 | C、D |
| T16 | 同版資源與幾何 | 使用同一已驗證commit；WAD不一致被拒絕；同目錄放有多份WAD時，驗證Room載入--wad指定檔案且握手SHA-256對應同一檔案；非標準IWAD檔名、不存在或不可讀、內容無效的WAD使Server啟動失敗且無殘留程序；Server與圖形Client的固定map摘要完全一致，無穿門／錯誤遮擋。案例見下方說明 | C、D，B負責Server啟動失敗案例 |
| T17 | 舊單機回歸 | 舊建置方式通過，原單機可啟動；已知舊問題明確註記 | C、D |
| T18 | 個人程式碼理解 | 四人各自在實際原碼中追主流程、解釋結構與資源／異常處理、重現測試並接受另一人問答；記錄未解缺口 | 全員 |
| T19 | Logging | 共用API、合法JSONL、欄位關聯、fork後初始化、每程序獨立檔案、100pthread安全、抽樣／溢位／輪替／寫入失敗與截止關閉；依Logging文件驗收 | B主責，共同驗證各模組接入 |
| T20 | Room異常結束 | 分別驗證STOP先到及Room資料EOF先到。STOP在期限內送達、Client正常讀取且TCP queue可用時，核對SERVER_SHUTDOWN原因為ROOM_FAILED。另注入控制失敗與慢讀，驗證有界EOF。自Master確認Room故障起5秒內全部回收 | B、C |

測試分工：B維護common／logger／Server基礎／IPC傳輸與Worker路由測試，C維護Room端IPC接線／遊戲DTO轉換（B04）及遊戲模擬測試，D維護圖形Client／執行緒與快照測試，A維護loadgen、負載、展示啟動與清理測試。T04、T13及T20由B、C共同確認；T19仍由B主責，各人驗證自身Logging接入。跨模組測試共同確認，不能由負載腳本主責代替其他人理解實作。

Logging測試見 [詳細規格](11_logging.md)。測試使用可控制的滿佇列／失敗sink／阻塞sink注入，不用填滿真實系統磁碟或破壞其他測試資料。只用測試暫存目錄驗證輪替，既有run證據不被測試刪除。

CRC 只偵測傳輸／封裝錯誤，不證明對抗攻擊者。測試程序可產生故意錯誤的 CRC，但不能把測試結果描述成已完成加密或安全認證。

T16採固定展示版本方案，不增加網路geometry digest。C提供共同的地圖摘要定義或helper，Server headless與D的圖形Client在載入同一episode／map並套用固定規則後，各自輸出map ID、vertices／linedefs／sectors數量、固定門狀態及停用的switch／lift／exit／傷害地板等決定性資料。兩份摘要必須完全一致；不一致時測試失敗並停止採用該build。證據同時記錄commit、WAD SHA-256、map與設定。這是整合驗證，不宣稱握手能自動偵測任意不同版本Client。

T16的WAD案例依[#30 WAD決議](plans/B/cross_team_integration.md)：本階段`--wad`只接受引擎認得的標準IWAD檔名，可放在其他目錄，Server設定、握手SHA-256與Room實際載入須為同一檔。正式證據使用真`doom-server`，C在B04b b1的程序內測試只作為前期證據。

| 案例 | 預期結果 | 主責 |
| --- | --- | --- |
| a．Server目錄同時有`doom1.wad`與另一份WAD，`--wad`指定`doom1.wad` | Room以`-iwad`載入指定檔並READY，Room的SHA-256與`sha256sum`相同；使用同檔的Client收到WELCOME | C，B協助啟動 |
| b．Client載入另一份WAD | 收到`WAD_MISMATCH`後連線關閉，其他玩家不受影響 | D觀察Client，C確認Room |
| c．`--wad`為非標準檔名、不存在或不可讀 | Server在fork前停止：印出欄位與原因、非0退出、無`B01_READY`、無殘留程序、port可重用 | B |
| d．標準檔名但內容無效 | Room初始化失敗，以FATAL或控制EOF進入同一回收路徑，3秒內完成且無`B01_READY` | C、B |
| e．DOOM II系列標準檔名（`doom2.wad`、`plutonia.wad`、`tnt.wad`、`doom2f.wad`） | 已知限制，不列入通過條件：引擎依檔名設`gamemode = commercial`，改載`MAP01`而不會失敗。本階段部署須使用DOOM 1系列IWAD，T16以`doom1.wad`驗收 | C記錄，B在部署說明註明 |
| f．固定map摘要 | Server與圖形Client的MAPSUMMARY完全一致 | C、D |

圖形Client沿用D現有的選檔流程：launcher將`DOOMWADDIR`設為`--wad`所在目錄，Client依舊引擎檔名優先順序選檔，以實際載入檔案計算SHA-256。該目錄中優先順序最高的IWAD須為目標WAD，否則會被`WAD_MISMATCH`拒絕。

## 壓測流程

### 一百個模擬玩家

這是課程100條並行連線與多執行緒Client的負載驗證；`doom-loadgen`必須支援100條獨立連線。正式遊戲展示只要求下一節的1＋99，不需要再把100個bot測試包裝成第二場正式遊戲展示。

1. 啟動 expected=100 的 Server，確認 Master／Worker／Room 狀態。
2. loadgen 建立100個 pthread，各自持有自己的 Socket、decoder、request表與輸入狀態。
3. 分別測「同時 connect」與「先連線後同步 HELLO」。兩種情境不可混為一個指標；後者最能重複量測應用請求。
4. 使用屏障同步釋放請求；記錄每條連線的實際送出時間，目標窗口100 ms內，但以實測為準。OS 不保證100執行緒在同一奈秒執行。
5. 全部成功加入後 READY，自動倒數開始；暖機10秒，再量測至少300秒。
6. 每玩家35 Hz送輸入、持續讀取10 Hz快照與事件，定期PING。負載報告包含實際達成發送率，不只列目標值。

### 一個畫面與九十九個模擬玩家

A撰寫啟動器，以D交付的CLI啟動原linuxxdoom，確認圖形端真正加入並READY，再啟動自己實作的99個模擬session；或相反，最後一位到齊才倒數。A不重寫圖形Client。這是遊戲展示，不要求圖形端和99執行緒真的同時呼叫connect。各程序啟動失敗、等待超時或SIGINT時，啟動器只清理自己的Client PID／Socket，不關閉B／C另行啟動的Server。

模擬端從公開 SNAPSHOT 取得目標位置，用程式產生瞄準與移動；不向 Server 指定必中目標。固定seed讓結果可重現。腳本分配一部分玩家在可見交戰區，一部分移動／重生，避免全部卡在牆角而無法驗證射擊。不可給bot特殊命中或無碰撞權限。

正式展示只使用1＋99，共100名；100人是同房的有效玩家／session，不要求單一視角同時顯示全部100個sprite。若另啟100個bot再開畫面，那是101人，應被容量限制拒絕，不能繞過限制。

## 指標定義

| 指標 | 計算方式 |
| --- | --- |
| 加入成功率 | 成功WELCOME數／嘗試HELLO數；滿房拒絕另外統計 |
| 並行數 | Server目前有效session與Room玩家數，Client自報僅供交叉檢查 |
| INPUT ACK RTT | 同一Client monotonic收到匹配ACK時間減送出時間；是接受延遲，不是畫面或命中延遲 |
| 吞吐量 | 量測窗口內Room接受INPUT數／秒，另列實際game消費輸入數／秒與被合併數 |
| Snapshot接收率 | 每session每秒完整驗證通過的快照數，另列因背壓合併／丟棄 |
| Snapshot新鮮度 | 連續收到快照的Client本地間隔、server_tick推進率；不把不同機器時間直接相減 |
| Tick耗時 | Room每次game_tick的monotonic耗時與超過28.57 ms次數 |
| 遊戲結果 | shots、hits、kills、respawns，並用固定場景確認傷害正確 |
| 資源 | 每程序CPU、RSS、FD數、送包佇列峰值、IPC積壓與總bytes |
| 圖形 | 畫面FPS、呈現玩家數、sprite上限／丟棄數與測試視角 |
| Logging | level、queue容量／峰值、enqueued／written／suppressed／各級dropped、I/O降級、檔案bytes與關閉未排空數；不拿written當請求吞吐 |

延遲至少列p50／p95／p99、最大值、樣本數與timeout數。失敗樣本不可悄悄從統計排除，成功延遲與錯誤率並列。精確 percentile 用原始樣本或有精度說明的histogram，不取各執行緒p95平均冒充全體p95。

### 初始效能目標

100人持續300秒無服務崩潰、預期外斷線或明顯記憶體線性增長。參考環境下目標INPUT成功率至少99%、p95 ACK RTT低於100 ms、Room持續35 Hz且不持續累積tic落後。這些是待驗證的工程目標，不是老師明定門檻或已達成結果。

記錄CPU型號、核心、記憶體、OS、編譯器、commit、loadgen是否與Server共機、LAN連線方式與實際執行參數。若壓測端自己跑不滿，先辨識產生器瓶頸，不能只看Server空閒就宣稱高負載通過。

正式100人基準採預設INFO與每秒摘要；另做短時間受限DEBUG診斷並分開記錄，必要時加一組相同負載的logging停用比較。報告明列設定及logger掉筆／I/O降級，不能只用日誌行數推估Server已處理多少請求。Logging不作Authentication／加密的替代證據。

## Baseline 驗證與 PR 分類

開始前依實際基準選可執行的檢查，在任務檔列出 commit、Linux 環境、命令與結果。每項檢查先分必要／選擇性，執行後記 PASS、FAIL、NOT RUN、BLOCKED 或 NOT APPLICABLE，附 exit code 或原因。既有失敗與本次造成的失敗分開記。有必要檢查未能通過就維持 BLOCKED，由人員確認是否調整驗收方案。

| PR 類別 | 驗證範圍 |
| --- | --- |
| 一般文件或規劃 | 檢查相對連結、Task ID／主責、核准狀態與內容一致性，並執行已有的通用必過檢查。交付非作者的文件內容審查紀錄。對應功能和程式導讀依各自的交付紀錄驗收。 |
| 程式、驗證控制或混合變更 | 依受影響範圍跑可重現建置、測試及契約檢查。共享契約、Makefile、測資、測試門檻及 CI 由適用的主責審查。 |
| 發布至 `main` | 依發布計畫執行適用的 Linux 建置、整合、回歸與功能驗收。 |

分類須檢查全部變更路徑，含刪除、重新命名前後路徑。只有全部落在團隊核准的非執行文件範圍才走文件流程。核心治理或共享契約即使使用 Markdown，也要取得相應核准；驗證控制變更依其影響執行適用的檢查。核准清單尚未建立時，逐項人工審查。

## 現有驗證入口與 CI 導入

在基準 `d32e8d5`，`make -C linuxdoom-1.10 all` 指向既有圖形程式 `linuxxdoom`。依[根 README](../../../README.md)準備 Linux 建置環境，並從實際 checkout 選取適用的測試。

| 任務 | 從 repo 根目錄執行的入口 | 驗證範圍 |
| --- | --- | --- |
| A04 | `bash linuxdoom-1.10/tests/a04_loadgen_smoke.sh` | loadgen 與測試 framing 的假 Room |
| A05／A06 | `bash linuxdoom-1.10/tests/a_unit_tests.sh` | bot 與統計的 C 單元測試，需 GCC 及 ASan／UBSan |
| C01 | `bash linuxdoom-1.10/tests/c01_headless_smoke.sh` | headless 原型建置及推進，不含真 Room 的 IPC |
| D01 | `bash linuxdoom-1.10/tests/d01_fakesnap_smoke.sh` | 8-bit Xephyr 下的假快照圖形原型及舊單機啟動 |
| D06 | `bash linuxdoom-1.10/tests/d06_launcher_smoke.sh` | 測試 framing、假 Room、99 個模擬 session 和未入房的圖形替身，含人數檢查與清理 |

正式多程序與 1＋99 驗收須在真 Server／Room 與 D 的圖形 Client 另行取證。

B 依 A07 統整原 Makefile。A／C／D 提供各自可重現的命令和依賴。先在人工審查採用適用的既有檢查，確認 Linux 環境和命令可在 CI 重現後，才逐步啟用建置與已實作的測試。待 `verify` 和整合測試可重現後再考慮設為必過。文件與程式 PR 的路由，以及失敗、取消、預期外略過的狀態，須由團隊驗證後才設定 required gate。

### 預計的整合命令

以下為 A07 與整合計畫的目標介面。A／D 預計以 `make -C linuxdoom-1.10 test-mock-server` 做早期 TCP 互通，詳見 [A07 假 Server 規劃](plans/B/development_plan.md#第二階段-建置骨架與最小共用庫)。以實際基準可用的 target、binary 和 CLI 決定驗證命令。

```bash
make -C linuxdoom-1.10 all
make -C linuxdoom-1.10 test
make -C linuxdoom-1.10 test-integration
export DOOMWADDIR="$(pwd)"
./linuxdoom-1.10/linux/doom-server --config linuxdoom-1.10/config/lan.conf --expected-players 100
./linuxdoom-1.10/linux/doom-loadgen --host 127.0.0.1 --port 55029 --wad ./doom1.wad --clients 100 --duration 300 --seed 1
DISPLAY=:3 ./linuxdoom-1.10/linux/linuxxdoom -connect SERVER_IP -port 55029 -3
./linuxdoom-1.10/linux/doom-loadgen --host SERVER_IP --port 55029 --wad ./doom1.wad --clients 99 --duration 300 --seed 1
```

以上在repo根目錄執行；Server與Client／loadgen可先分別在終端機啟動，A再將1＋99操作封裝為可重現啟動器，其CLI隨D的圖形啟動契約交付後記錄。100bot與1＋99分開測試。直接擴充原Makefile與linuxxdoom，沒有額外doom-client。TCP預設55029；DISPLAY=:3假設Xephyr已啟動。A07已移交B，CLI調整需A／D同步更新此文件與腳本。

## 交付與證據清單

1. 根README：實名分工、環境、建置、Server／圖形／loadgen命令、已知限制。
2. 自訂協定：版本、Header／Body、CRC測值、狀態機、錯誤、解析與timeout。
3. 架構：程序樹、執行緒圖、IPC流向、資料擁有權及選擇理由。
4. 執行證據：100人房間／跨Worker分布、圖形互射與死亡重生、IPC統計、CRC拒絕、斷線與SIGINT清理。
5. 效能報告：原始CSV、統計摘要、參數與環境；可選曲線，不能只提供終端機數字截圖。
6. 重現腳本與原Makefile：同一原始碼建置圖形／dedicated模式，分開各模式的.o避免編譯旗標污染；能在組員另一台Linux執行，腳本只清理自己啟動的PID。
7. 原始碼與Git紀錄：共用函式庫連結證據、各人成果PR；遵守倉庫LICENSE，WAD來源與使用範圍如實說明。
8. 個人理解與演練紀錄：各自負責範圍、來源commit、實際函式／資料流、測試、reviewer與問答缺口。依 [導讀標準](09_code_ownership_report.md) 驗收，12月15日導讀，16與17日演練，18日進行10分鐘報告。報告時段待確認；暫以12月18日為程式／文件deadline，但這不是已確認的課程公告。
9. Logging證據：B／C／D／A同一run的事件檔、欄位與filter設定、logger統計、跨程序關聯範例、故障與關閉測試。明確標註JSONL僅為本機日誌，不是替換網路二進位協定。

每次執行輸出放 `artifacts/<run-id>`，不要提交大量原始dump。挑選去除個資且尺寸適當的證據到 `mine/doc/our_doom/evidence`，報告連回對應commit、命令與結果。截圖必須來自真實執行，不以mockup代替runtime證據。

## #30 聯測證據與展示門檻

先以同一 commit、WAD、E1M1 和 DNET_RUN_ID 驗證兩人跨 Worker，再做 10／50／100 人和 1＋99。記錄對端是替身還是真 Room。正式現場聯機須完整通過 1 個圖形 Client＋99 個 bot 的同房驗收，包括 100 個不同 session、開始遊戲、輸入與快照、雙向射擊和圖形結果。未通過時於報告列出已驗證成果與缺口。[跨組聯測](plans/B/cross_team_integration.md)
