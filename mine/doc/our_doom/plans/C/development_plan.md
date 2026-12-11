# 角色 C 開發規劃

- 角色主責：C。架構核准人：團隊尚未指定。
- 版本與狀態：v0.2，凍結前臨時版，適用至 2026-12-13 功能凍結；凍結前需補成完整版並重新核准。
- 核准：2026-12-11 C 主責核准 v0.1 的任務順序與依賴，並確認 C02 與 C04 並行；同日核准 v0.2，記錄 C04 採用全域 `MAXPLAYERS=100`。核准發生在主責與 Agent 的工作對話，尚無團隊頻道或 PR 引用。
- 來源基準：分支 `c`，`337c80c`（合併 `main-dev` `ea6fffb` 後，內容與 `main-dev` 相同）。

## 目標與責任邊界

Room、原 DOOM 模擬與 Room 端 IPC 接線。範圍見[工作分解](../../05_work_breakdown.md)的 C01–C09 與 B04，跨角色交付見[分工邊界](../../10_team_boundaries.md)。正式主責與狀態以[任務板](../../08_decisions_tasks.md)為準，本文件不另列團隊狀態。

## 任務順序與相依

| 順序 | Task ID | 交付 | 依賴 | 受影響模組 | 驗收／T ID | 任務計畫 |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | C01 | headless 原型 | 無 | `i_headless.c`、`d_main.c`、`tests/c01_headless_smoke.sh` | 05 的 C01 驗收 | [C01](tasks/C01.md) |
| 2 | C02 | 固定地圖與規則、出生策略 | C01 | `p_setup.c`、`g_game.c` | T16、ADR09、ADR23 | 待建立 |
| 2 | C04 | 百人資料、顏色與生成 API | C01；全域 `MAXPLAYERS=100` 由 B、D 審查 | `doomdef.h`、`d_player.h`、`p_mobj.c`、`g_game.c` | 05 的 C04 驗收；[盤點](12_c04_player_limit_audit.md) | [C04](tasks/C04.md) |
| 3 | C03 | Room 狀態機、slot、READY／倒數 | A01、B03 標頭；先用固定 DTO mock | `d_room.*` | 05 的 C03 驗收 | 待建立 |
| 4 | C05 | 35 Hz 輸入、碰撞、無輸入逾時 | C02、C04 | `g_game.c`、`p_user.c` | ADR22 | 待建立 |
| 5 | C06 | 手槍 hitscan、血量、擊殺、重生 | C05 | `p_pspr.c`、`p_inter.c` | 05 的 C06 驗收 | 待建立 |
| 6 | C07 | 百人出生、安全重生、有界屍體 | C02、C04、C06 | `g_game.c`、`p_mobj.c` | 05 的 C07 驗收 | 待建立 |
| 7 | C08 | 快照／事件匯出、Room Logging | C03、C06、A01、A03 | `g_game.c`、`d_room.c` | 05 的 C08 驗收 | 待建立 |
| 8 | B04 | Room 端 IPC 接線（B 審查） | B02、B03、C03、C08 | `d_room.*` | 05 的 B04 驗收 | 待建立 |
| 9 | C09 | 壓測 profiling 與模擬修正 | C07、C08、A05 | 依量測結果決定 | 05 的 C09 驗收 | 待建立 |

C02 與 C04 都只依賴 C01，兩者並行。受影響模組是預估，以各任務核准的 L3 為準。

## 里程碑與驗證

- 跨角色等待：C04 的全域 `MAXPLAYERS=100` 待 B（wire 上限）與 D（客戶端呈現）審查，盤點第 9–13 項由 D 修正；C03／C08 需要 B 的 A01／B03 標頭；C08 需要 A03 logger；C09 需要 A05 bot。
- 驗證環境：Linux（目前實測為 WSL Ubuntu 26.04／gcc 15.2，原碼需 `-std=gnu89`）。共用 Makefile target 由 B 提供，目前 C01 使用 `tests/c01_headless_smoke.sh`。
- 風險：功能凍結在 2026-12-13，C 仍有 7 項 TODO，依上表依賴，B04 與 C09 很可能無法在凍結前完成。需由團隊決定調整凍結日或範圍，本路線圖不代為決定。
- 尚需審查：C04 實作 PR 的 B、D 審查；共享檔案 `g_game.c`、`d_main.c`、`doomdef.h` 的修改依 AGENTS.md 由 C 協調，D 的 hook 需求另行確認。

## 版本紀錄

| 版本 | 日期 | 內容 | 核准 |
| --- | --- | --- | --- |
| v0.1 | 2026-12-11 | 凍結前臨時版：任務順序、依賴、跨角色等待與風險 | C 主責 2026-12-11 |
| v0.2 | 2026-12-11 | C04 採用全域 `MAXPLAYERS=100`，B、D 由事前確認改為 PR 審查 | C 主責 2026-12-11 |
