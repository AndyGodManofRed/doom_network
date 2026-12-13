# C04 百人玩家上限原始碼盤點

任務 C04（主責 C）的第一步：把玩家上限從原版 4 人擴充到 100 人之前，先找出原始碼中所有依賴玩家數量的地方。依 [DOOM 改寫路線](../../04_doom_integration.md) 的要求，不能只搜尋 `MAXPLAYERS`，還要檢查寫死的 4、顏色位元、出生點和名稱陣列。

本文件是盤點結果與建議，**還沒有修改任何程式碼**。盤點時間為 2026-12-09，基準為分支 `c` 的 commit `4c8380a`。每一項都讀過原始碼確認，程式路徑相對於 `linuxdoom-1.10`。

## 結論

- 約 80 處 `MAXPLAYERS`（陣列大小、`for` 迴圈）在常數改變後會自動跟著擴大，不需要個別修改。改成 100 後記憶體增加很少，最大的是 `wi_stuff.c` 的 `dm_frags[100][100]`，約 40 KB。
- 真正的問題在於**繞過 `MAXPLAYERS` 的地方**：寫死的 4、位元運算、WAD 中只有 4 份的圖片，以及把玩家編號當成地圖物件類型使用。
- 只把 `MAXPLAYERS` 改成 100 會造成好幾處越界存取或當掉，不能當成完成 C04。

## 一、Server 必須修正（C）

| # | 位置 | 問題 | 100 人時的後果 | 處理任務 |
| --- | --- | --- | --- | --- |
| 1 | `p_mobj.c:668-669` | 顏色以 `(玩家編號) << MF_TRANSSHIFT` 寫進 `flags`，但 `MF_TRANSLATION` 只占第 26、27 兩個位元（`p_mobj.h:199`） | 第 5 名玩家起寫到第 28 位元以上，污染其他旗標；編號 ≥ 32 時左移超出 `int`，屬於未定義行為 | C04：映射到安全的四種 palette |
| 2 | `p_mobj.c:729-732` | 地圖只把 thing type 1 到 4 記錄到 `playerstarts` | `playerstarts[4..99]` 全部是 0 | C04／C07 |
| 3 | `g_game.c:917-918` | 死鬥隨機找 20 次空位失敗後，改用 `playerstarts[playernum]` | 第 5 名以後拿到全 0 的出生點，type 為 0，`p_mobj.c:654` 讀取 `playeringame[-1]`，越界 | C07：無安全位置時等待，不使用未初始化的出生點 |
| 4 | `p_mobj.c:654-657`、`g_game.c:911` | 玩家身分透過 `mapthing.type - 1` 傳遞，出生時直接改寫地圖出生點資料（`.type = playernum+1`） | 數值上可運作，但違反 C04 驗收「ID 不借用 thing type」 | C04：新增以 player_id 為參數的出生 API |
| 5 | `p_setup.c:109`、`p_mobj.c:720`、`g_game.c:903` | 死鬥出生點最多 10 個（`p_mobj.c:720` 又寫死一次 `10`），少於 4 個時 `I_Error` | E1M1 只有 5 個死鬥出生點，不足以讓 100 人出生 | C02／C07：出生點候選產生器 |
| 6 | `g_game.c:857-861` | `G_CheckSpot` 首次出生時讀取所有編號較小玩家的 `players[i].mo->x`，沒有先檢查 `playeringame[i]` | 玩家編號有空缺時（例如開戰前有人離開），讀取 NULL 或已釋放的指標而當掉 | C04／C07 |
| 7 | `d_player.h:182` | 過關結算結構 `wbplayerstruct_t` 的 `frags[4]` 寫死 4，`wi_stuff.c:828`、`898` 卻以 `i < MAXPLAYERS` 讀取 | 進入過關畫面時越界讀取 | C04：改為 `MAXPLAYERS`；C02 確保新模式不會過關 |
| 8 | `g_game.c:210` | 屍體佇列 `BODYQUESIZE 32` | 已經有上限，符合「有界屍體」；數量待定 | C07 |

## 二、圖形 Client 會遇到（D 主責顯示，共用檔案由 C 協調）

| # | 位置 | 問題 | 後果 |
| --- | --- | --- | --- |
| 9 | `st_stuff.c:1170` | 狀態列背景讀取 `STFB<consoleplayer>`，WAD 只有 `STFB0` 到 `STFB3` | Client 的玩家編號 ≥ 4 時，啟動就 `I_Error`。Server 的 consoleplayer 是 0，不受影響 |
| 10 | `am_map.c:1244`、`1275` | 自動地圖顏色陣列 `their_colors` 只有 4 個，以最多 `MAXPLAYERS` 的索引讀取 | 越界讀取 |
| 11 | `hu_stuff.c:79`、`559` | `player_names` 只有 4 個，聊天訊息以 `player_names[i]` 讀取 | 越界；新模式停用聊天，但仍要確保不會觸發 |
| 12 | `wi_stuff.c:1698-1702` | 過關畫面載入 `STPB%d`、`WIBP%d` 共 `MAXPLAYERS` 張，WAD 只有 4 張 | 進入過關畫面時當掉；新模式不過關。補註（2026-12-12）：改成 `MAXPLAYERS=100` 後，舊單機過關也會觸發（D 於 PR #9 實測，C04 以 headless 重現為 `STPB4 not found`）。C04 依 D 的條件把載入與釋放迴圈限制在前 4 張；過關畫面畫出 4 名以上玩家仍會越界，由 C02 停用出口 |
| 13 | `r_things.h:31` | `MAXVISSPRITES 128` | 100 人加屍體可能超過，屬於 D05 |

## 三、看似可疑但確認無問題

- `g_game.c:673-676` 的 turbo 訊息使用 `player_names[i]`，但條件 `((gametic>>5)&3) == i` 只在 i < 4 時成立，不會越界。
- `hu_stuff.c:629` 的 `destination_keys[MAXPLAYERS]` 只初始化 4 個，其餘為 0，不會被按鍵觸發，無害。
- `p_mobj.c:506` 的 `lastlook = P_Random() % MAXPLAYERS` 只影響怪物；新模式沒有怪物。

## 四、不屬於 C04 範圍

- 舊 P2P 網路：`d_net.h:45` 的 `MAXNETNODES 8`、`doomdata_t` 中 1 byte 的玩家欄位，以及 `d_net.c`／`i_net.c` 的 lockstep 流程。新模式繞過這些程式（Server 見 C01 的 `D_HeadlessLoop`，Client 由 D02 處理）。
- 存檔與 demo 格式：依 ADR11，新模式不保留相容。補註（2026-12-13）：B 在 PR #12 指出 `MAXPLAYERS=100` 也改到舊單機路徑的 demo 格式。C04 修復第 1 輪讓 demo 檔頭維持 4 個玩家旗標，並把上一節 `lastlook` 的初始值改回 0–3；存檔格式仍未處理，見 [C04 任務檔](tasks/C04.md)。

## 建議的上限策略（待 C、B、D 共同決定）

對應任務板待決問題「百人上限與 legacy 四人常數策略」。

**建議：** 全域將 `MAXPLAYERS` 提高到 100，讓 Server 與圖形 Client 共用同一套引擎陣列；C 修正第 1 至 7 項，D 處理第 9 至 13 項。協定的玩家上限由 B 定義在 wire 標頭，不直接引用引擎常數。

**理由：** 原始碼已經用 `MAXPLAYERS` 管理大部分陣列，提高常數比另外建立一套平行上限的改動少。需要修正的地方都已在本文件列出，可以逐項驗證。

**尚未驗證：** 本文件只是閱讀原始碼的結果。實際把常數改成 100 後的編譯與執行結果，要在 C04 實作時以 headless 版本（`tests/c01_headless_smoke.sh`）實測補上。
