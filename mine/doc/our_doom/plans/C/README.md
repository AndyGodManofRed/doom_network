# 角色 C 規劃索引

固定分支為 `c`。主要責任為Room、原 DOOM 模擬與 Room 端 IPC 接線。

| 文件 | 用途 | 相關 Task ID |
| --- | --- | --- |
| [C 開發路線圖](development_plan.md) | v0.2 凍結前臨時版，C 主責 2026-12-11 核准；凍結前補完整版 | B04、C01–C09 |
| [百人玩家上限盤點](12_c04_player_limit_audit.md) | 盤點四人上限相關原碼與修正責任 | C04 |
| [C01 任務紀錄](tasks/C01.md) | headless 原型的核准補登、驗證與交接 | C01 |
| [C02 任務紀錄](tasks/C02.md) | E1M1 固定規則、T16 地圖摘要、出生空間評估；實作計畫 v1.1，C 主責 2026-12-16 核准 | C02 |
| [C03 任務紀錄](tasks/C03.md) | Room 狀態機、slot 與 READY／倒數；實作計畫 v1.1，C 主責 2026-12-15 核准 | C03 |
| [C04 任務紀錄](tasks/C04.md) | 盤點核准補登、全域 `MAXPLAYERS=100` 決定；實作計畫待提出 | C04 |
| [C05 任務紀錄](tasks/C05.md) | 輸入套用（turn 只用一次、250 ms 歸零）、碰撞、死者 status 1、`-headless_input` 測試掛鉤；實作計畫 v1，C 主責 2026-12-16 核准 | C05 |
| [B04 任務紀錄](tasks/B04.md) | Room 端 IPC 接線：B04a 轉接層（IPC record ↔ `room_on_*`）已合併（PR #31）；B04b b1（引擎初始化、開戰出生、比賽中移除、tick 計時、`-iwad`）PR #35 已合併；b2（4 條資料通道、每 tick 收送）送 PR 審查；b3、B04c 待 B 的控制 API；實作計畫 v1，C 主責 2026-12-17 核准 | B04 |
| [C06 任務紀錄](tasks/C06.md) | 無限彈藥、死後 3 秒自動重生、沒有空位就等待、`lifeid`、傳送霧角度溢位修正；實作計畫 v1，C 主責 2026-12-17 核准 | C06 |
| [C07 任務紀錄](tasks/C07.md) | 百人出生點表（E1M1 中央大房間、間距 64、236 點）、開局不疊人、重生改用出生點表、屍體上限 32；實作計畫 v1，C 主責 2026-12-17 核准 | C07 |
| [C08 任務紀錄](tasks/C08.md) | C08a：40 byte 快照紀錄、HIT／KILL／RESPAWN 事件（256 筆佇列）、10 Hz 節奏；送出待 B04b，Logging 待 C08b；實作計畫 v1，C 主責 2026-12-17 核准 | C08 |
| [C09 任務紀錄](tasks/C09.md) | C09a：A05 bot 接在 headless 引擎的 profiling；100 人 35 Hz、p99 0.49 ms（預算 28.57 ms）、5 分鐘記憶體不增加、不需要修正；完整伺服器待 B04b；實作計畫 v1，C 主責 2026-12-17 核准 | C09 |

資料夾：[設計](design/) · [測試](testing/) · [任務](tasks/)

依[任務板](../../08_decisions_tasks.md)確認現任主責，並參考[分工邊界](../../10_team_boundaries.md)。新增文件後更新本索引。
