# 角色 D 開發規劃

- 角色主責：D（圖形 Client）。架構核准人：團隊尚未指定。
- 版本與狀態：v1，已核准。凍結前臨時版（最小 L2），適用至 2026-12-13 功能凍結；凍結前須補成完整 L2 並重新核准。
- 核准：角色 D 主責於 2026-12-11 在任務對話中核准本版內容，並指示以「已由角色 D 負責人核准」記錄。非作者審查尚未進行。
- 來源基準：`main-dev@291241c`（合併進 `d` 後的 `d@5851343`）。任務狀態以[任務板](../../08_decisions_tasks.md)為準，查證日期 2026-12-11。

## 目標與責任邊界

把原 `linuxxdoom` 改成圖形 Client：網路執行緒、快照套用與顯示、HUD、D 端 Logging 接入。依[分工邊界](../../10_team_boundaries.md)與[工作分解](../../05_work_breakdown.md)確認跨角色交付。

主責任務為 D01、D02、D03、D04、D05、D07。D06 由 A 主責，D 只審查圖形展示結果，計畫檔在 `plans/A/tasks/`。

主責檔案：`i_net.*`、`i_netq.h`、`d_net.*`、`i_video.c`、`r_*`、HUD。`d_net.h` 的變更須請 C 共審。`d_main.c`、`g_game.c`、`doomdef.h`、`p_*` 由 C 協調；`Makefile` 與 `n_*` 共用庫由 B 主責。

已核對的原碼現況（2026-12-11，`d@4ca0411`）：

- `d_net.c` 有 D01 的快照 Client 模式（`-fakesnap`）與 D02a 的執行緒來源接點（`-fakesnap_thread`）。
- `i_net.c` 仍保留原版 UDP P2P，並新增 D02a 的網路執行緒；沒有 TCP。
- `Makefile` 仍是原版單一 `linuxxdoom` target，沒有 `-pthread`，沒有 `libdnet.a`。
- B 的 A01／A02／A03／A07 在任務板為 TODO，基準上沒有正式協定標頭、共用庫或假 Server。
- `MAXPLAYERS` 仍為 4；C04 只完成盤點。

進度更新（2026-12-14，`d@4e21539`，基準 `main-dev@39ac79e`；上面五點是 12-11 的紀錄，保留不改）：

- `i_net.c` 新增 D02b 的 TCP 來源（`-connect <host>`），透過 `libdnet.a` 走協定 v1；`-fakesnap_thread` 的假來源仍在。
- `Makefile` 已由 B 加入 `-pthread` 並連結 `libdnet.a`（PR #15、PR #16 之後的 `main-dev`）；兩支既有 smoke 腳本改用預設 `make`。
- B 的 A07 假 Server 在 PR #18（`b@5840e61`），尚未合併。
- `MAXPLAYERS=100` 在 C 的 PR #12，尚未合併。

進度更新（2026-12-15，基準 `main-dev@dd82c3a`；上面的紀錄保留不改）：

- D02b 已由 PR #19 合併；B 的 A07 假 Server（PR #18）與 B01 也已在 `main-dev`。
- C04 已由 PR #12 合併，`doomdef.h` 的 `MAXPLAYERS` 是 100。關卡只生成 `playeringame` 的玩家，所以 D 的相機仍檢查該編號是否有角色。
- D03 已合併（PR #25，2026-12-16 進 `main-dev`）：已實作並本機驗證（延後 READY、`client_ready` 就緒行、相機、大廳與倒數顯示），對象是 D 的替身、A07 假 Server 與 A 的啟動器加一個 bot；真 Room（B04）尚不存在。細節見 [D03](tasks/D03.md)。
- D04 已實作並本機驗證，PR #25 合併後帶回 `d`（基準 `main-dev@c9cad7c`，2026-12-17）、解除 TSan 限制後重跑通過，送 PR 審查；對象只有 D 的替身，真 Room（C08、B04）尚不存在。細節見 [D04](tasks/D04.md)。

進度更新（2026-12-18，對照遠端 `main-dev@7c94fcd` 與 `d@187e26f`；上面紀錄保留不改）：

- D04（PR #28）、D05（PR #34，含 `MAXVISSPRITES=512`、溢出計數、FPS 量測與 TCP 固定規則載入）、D07 第一段（PR #36，主／網路執行緒共用 `n_log` JSONL、選單 Quit 完整收尾、啟動行去路徑化）皆已合併進 `main-dev`。
- A 的 PR #39（D06 launcher 設定 `DNET_LOG_ROOT` 使 launcher／loadgen／Client 日誌同目錄）已由 D 審查 Approve 並合併進 `main-dev`。
- 已知未解問題：GitHub Issue #37（`f_wipe.c:190-196` `wipe_doMelt` 在 WSL2／Xephyr 偶發卡住導致 timeout）仍為 OPEN。
- 尚未完成項目：D07 後段（實機畫面截圖與圖形使用文件、待 B02／B04b 接通後的真 Room T09／T10／T16／T19 跨程序日誌關聯、各人成果統整）與 D01–D05／D07 主責程式碼導讀驗收（草稿已建於 [D.md](../../member_notes/D.md)）。

待驗證假設：

- B 的最小庫與假 Server 的交付日未知。
- `d_snapshot_t`（D01 暫用）在 A01 合併後改用 B 的型別或加轉換層，待 B、C 決定。
- 位置 helper 暫用 `P_UnsetThingPosition`／`P_SetThingPosition`，`netgame` 維持 `false`，兩項待 C 確認。

## 模組設計與協作

- 主迴圈：`TryRunTics`、`NetUpdate`、`D_CheckNetGame` 在 Client 模式分流到 `D_ClientRunTics`，不呼叫 `G_Ticker`／`P_Ticker`。只有主執行緒修改 DOOM 狀態與操作 X11。
- 快照套用：`D_ApplySnapshot` 先驗證整份快照，非法則整份丟棄；再以位置 helper 更新角色，並用本地對照表把姿態轉成原有狀態。
- 網路執行緒：`i_netq.h` 定義三個有界通道（最新快照、可靠事件、輸入）與啟停；執行緒不呼叫 DOOM／X11，錯誤經事件佇列交給主執行緒。
- 協定耦合規則：D02／D03 不可耦合至 A 的臨時協定（`n_lgproto.h`、`n_lgproto_test.c`、`lg_fake_room`），須等 B 的正式 `libdnet.a`。
- 啟動器契約（A 的 `tools/run_1plus99.c`）：以 `-connect <host> -port <port>` 啟動，等待輸出含 `client_ready` 的一行，結束時送 SIGTERM、3 秒後 SIGKILL。`client_ready` 的輸出時機待與 A 約定，屬 D03。2026-12-15：D03 在被接受的 READY_ACK 之後、MATCH_START 之前印出這一行，已用 A 的啟動器實測；仍待 A 確認。

## 任務順序與相依

| Task ID | 交付 | 依賴 | 受影響模組 | 驗收／T ID | 任務計畫 |
| --- | --- | --- | --- | --- | --- |
| D01 | 假快照驅動兩名玩家 | 無 | `d_net.c`、`d_net.h` | T17；T15 的圖形半邊 | 凍結前已合併（PR #4），任務檔未建立 |
| D02 階段 a | 網路執行緒與有界佇列骨架 | D01 | `i_netq.h`、`i_net.*`、`d_net.c` | T17；D02 驗收的執行緒部分 | [D02](tasks/D02.md) |
| D02 階段 b | 真實 TCP 與 codec 串接。進度（2026-12-14）：plan v1 已核准並實作（`d@4e21539`，本機、未推送）；本機替身驗收完成；已對 PR #18 的 A07 假 Server 實測互通；待推送、審查與導讀 | 階段 a；B 的 A03 最小庫（已合併）、A07 假 Server（PR #18，未合併）、Makefile `-pthread`（已合併） | `i_net.*`、`d_net.c`、`tests/d02_tcp_*` | T02 的 Client 用法、T12 正常流量 | [D02](tasks/D02.md) 的「D02b 修訂版」 |
| D03 | WELCOME／READY／START、相機、INPUT、`-connect`。進度（2026-12-16）：已合併（PR #25，2026-12-16 進 `main-dev`），含第 1 輪審查修復（READY 送出與 READY_ACK 分段計時，`d32bc34`）；替身、A07 假 Server 與啟動器驗證完成；真 Room、畫面 HUD 目視與導讀未完成 | D02（已合併）；C 的 B04（未交付） | `i_net.*`、`d_net.c`、`tests/d02_tcp_stub.c`、`tests/d03_smoke.sh` | T15、T16（T16 的地圖摘要等 C02） | [D03](tasks/D03.md) |
| D04 | 真快照套用、玩家增減、life_id、姿態、HUD、手槍。進度（2026-12-18）：已由 PR #28 合併進 `main-dev`（含未來命紅閃延後修正）；替身與 TSan 驗證完成；真 Room、畫面目視與導讀未完成 | D03（PR #25 已合併）；C 的 C08（PR #31 已合併）、C04（PR #12 已合併）；B04（進行中） | `i_net.*`、`i_netq.h`、`d_net.c`、`tests/d02_tcp_stub.c`、`tests/d04_smoke.sh`（沒有改 `r_*` 與 HUD 檔案） | T09、T16 | [D04](tasks/D04.md) |
| D05 | 顯示上限、屍體清理、百人視角、FPS。進度（2026-12-18）：已由 PR #34 合併進 `main-dev`（`MAXVISSPRITES=512`、溢出計數、FPS 量測、TCP 固定規則載入）；替身與 TSan 驗證完成；真 Room 真實站位重測、截圖與導讀未完成 | D04（PR #28 已合併）；C 的 C02（PR #27 已合併）、C07（PR #31 已合併） | `r_things.h`、`r_things.c`、`d_net.c`、`tests/d02_tcp_stub.c`、`tests/d05_smoke.sh` | T10 的圖形指標 | [D05](tasks/D05.md) |
| D07 | 圖形文件與截圖、`client_ready` 與失聯 log、與 A 啟動器對接。進度（2026-12-18）：第一段 `n_log` 接入已由 PR #36 合併進 `main-dev`（`187e26f`），並已配合 A 的 PR #39 確認 `DNET_LOG_ROOT`；後段截圖、真 Room 跨檔日誌關聯、成果統整與導讀未完成 | A 的 D06（PR #39 已合併）、A06；B 的 B06（TODO）、A03 logger（已合併） | `i_net.h`、`i_net.c`、`d_net.c`、`tests/d07_nlog_smoke.sh`、`tests/d07_xkey.c`、`tests/d07_stall.c`、文件 | T19 的 D 端、T18 | [D07](tasks/D07.md) |

跨角色阻塞點：

| 阻塞點 | 提供者 | 影響 | 解除前 D 的做法 |
| --- | --- | --- | --- |
| `libdnet.a`（codec、CRC、sendq、時間）與假 Server | B（A01–A03、A07） | D02 階段 b 起 | 只做與位元組格式無關的部分，不自寫 codec。2026-12-14：`libdnet.a` 已合併（`39ac79e`），這一項已解除；假 Server 在 PR #18，未合併 |
| Makefile 加 `-pthread`、連結 `libdnet.a` | B（A07） | D02 起 | 以 `CC=` 覆寫帶入 `-pthread`，不改 Makefile。2026-12-14：已由 B 完成並合併，已解除 |
| `d_net.h` 共審、位置 helper、`netgame` 值 | C | D01、D04 | 新介面優先放 `i_net.h` |
| 真 Room 接線、真快照、百人出生、`MAXPLAYERS`=100 | C（B04、C08、C07、C04） | D03–D05 | 只用編號 0–3 的玩家。2026-12-15：C04 已合併（PR #12），`MAXPLAYERS`=100；B04、C08、C07 未交付，D03 只在編號 0、1 驗證過相機 |
| `n_log` | B（A03） | D07 | 暫用單行輸出，欄位名對齊 [Logging](../../11_logging.md) |

## 里程碑與驗證

- 驗證環境：WSL2 Ubuntu 26.04、gcc 15.2、8-bit Xephyr（`Xephyr :3 -screen 1280x800x8`）。建置命令 `make CC="gcc -std=gnu17 -fpermissive -pthread"`。
- 既有入口：`bash linuxdoom-1.10/tests/d01_fakesnap_smoke.sh`、`bash linuxdoom-1.10/tests/d02_net_thread_smoke.sh`。兩者都要先開 8-bit 顯示。
- 每個任務都跑 T17（舊單機回歸）。T15 自 D03、T16 等 C02 的摘要定義、T09 等 D04 之後、T19 等 B 的 logger。
- 風險：今天是 12-11，凍結是 12-13。只有 D02 階段 a 不受他人阻塞；B 的交付若未在凍結前進 `main-dev`，階段 b 與 D03 無法完成真連線。是否調整範圍由團隊決定。
- 已知的既有問題（不屬於 D 的檔案，尚待告知其主責，見 [D02](tasks/D02.md) 的交接）：`i_sound.c` 每幀對檔案描述符 0 寫入音效緩衝，stdin 是無人讀取的 socket 時主執行緒會永久阻塞。
- 尚需取得：非作者審查、D01 與 D02 階段 a 的主責導讀、C 對 `d_net.h` 的共審、架構核准人指定後的補核准。

## 版本紀錄

| 版本 | 日期 | 內容 |
| --- | --- | --- |
| v1 | 2026-12-11 | 凍結前臨時版：角色、任務順序、相依與阻塞點。適用至 2026-12-13。 |
