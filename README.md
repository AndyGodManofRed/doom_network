# DOOM 百人射擊服務

把 Linux DOOM 1.10 改造成 Client/Server 射擊服務。目標是讓 100 名玩家進入同一個房間：正式展示時有 1 個圖形客戶端，另外 99 個是模擬客戶端，由伺服器判定移動、射擊、傷害、死亡與重生。

> **目前狀態：規劃階段。** 這個 repo 目前只有原版 Linux DOOM（含本地 64-bit 相容性修改）和規劃文件。百人 Server、Client、IPC、協定函式庫、loadgen 與 Logging **都還沒實作**。文件裡出現的命令、API 和效能目標都是規劃內容，不能當成已經可以使用的功能。

## 專案一覽

| 項目 | 內容 |
| --- | --- |
| 遊戲範圍 | 單張地圖、只有手槍、沒有怪物也沒有撿道具，所有玩家加入後才開戰 |
| 架構 | 由單一 Room 程序持有權威世界狀態，搭配多個 Network Worker 程序，程序之間用 UDS IPC 溝通 |
| 傳輸 | 原生 TCP 加上自訂二進位協定（禁止 HTTP 和 WebSocket），Client 與 Server 共用 `libdnet.a` |
| 範圍外 | TLS、Payload 加密、登入認證；最新加入範圍的只有 [Logging](mine/doc/our_doom/11_logging.md) |
| 報告 | 2026-12-18，長度 10 分鐘 |
| 工程 deadline | 暫以 2026-12-18 作為程式與文件的截止日（這是工程假設，課程尚未正式公告） |

## 從哪裡開始讀

1. [現有 DOOM 入門](mine/doc/old_doom/README.md)：原版的運作方式，以及 4 人 P2P 多人連線。
2. [改寫規劃總覽](mine/doc/our_doom/README.md)：目標、閱讀順序與分工。
3. 接著依角色閱讀：

| 你要做的事 | 必讀 |
| --- | --- |
| 任何實作 | [範圍與驗收](mine/doc/our_doom/01_scope_acceptance.md)、[架構與介面](mine/doc/our_doom/02_architecture_interfaces.md)、[工作分解](mine/doc/our_doom/05_work_breakdown.md)中自己負責的任務 |
| 網路、協定、IPC | 以上文件，再加上 [協定 v1](mine/doc/our_doom/03_protocol_v1.md) |
| 引擎、Room、圖形 Client | 以上文件，再加上 [DOOM 改寫路線](mine/doc/our_doom/04_doom_integration.md) |
| 跨組交付與測試替身 | [分工邊界](mine/doc/our_doom/10_team_boundaries.md) |
| Git 操作、使用 AI | [AGENTS.md](AGENTS.md)、[協作流程](mine/doc/our_doom/07_ai_collaboration.md) |
| 查看狀態與決策 | [決策與任務板](mine/doc/our_doom/08_decisions_tasks.md) |
| 準備報告 | [程式碼理解與報告準備](mine/doc/our_doom/09_code_ownership_report.md)、[測試與交付](mine/doc/our_doom/06_test_delivery.md) |

## 目錄結構

```
.
├── linuxdoom-1.10/     原版 DOOM 原始碼與 Makefile；新的 Server/IPC/協定/loadgen 也會加在這裡
├── mine/doc/old_doom/  現有 DOOM 的分析文件
├── mine/doc/our_doom/  百人改寫的規劃、協定、分工與任務板（mine 只放文件）
├── .github/            Issue 與 PR 範本
├── ipx/ sersrc/ sndserv/  原版 DOS 網路驅動與音效伺服器（保留不動）
├── doom1.wad           遊戲資料（來源與再散布條件尚待確認）
└── AGENTS.md           AI 與組員的協作規則
```

所有實作都直接修改 `linuxdoom-1.10` 裡的原始檔案，並沿用原本的 `Makefile`。不要另外建立引擎副本或獨立的實作目錄。

## 團隊分工

A 至 D 是角色代號，姓名還沒填。正式交付前要填上實際姓名、GitHub 帳號和成果 PR。

| 角色 | 姓名／GitHub | 功能責任 | Logging 責任 | 成果 |
| --- | --- | --- | --- | --- |
| A | 待填 | 模擬與壓測：99 或 100 個無介面 Client、統計數據，以及「1 個圖形 + 99 個模擬」的啟動與清理流程 | 模擬與啟動／清理事件、負載摘要、保存 run 日誌 | 待實作 |
| B | 待填 | Server 基礎：多程序、Worker、IPC 傳輸／格式／路由、自訂協定與共用 `libdnet.a`、建置與可靠性 | 實作共用的 `n_log`；接入 Master／Worker／IPC 事件 | 待實作 |
| C | 待填 | DOOM headless 模式、Room、百人世界與射擊規則；Room 端 IPC 接線與資料轉換（B04） | 房間階段、擊殺／重生、tick 耗時、Room 端 IPC 異常 | 待實作 |
| D | 待填 | 修改原 DOOM 成為圖形 Client：TCP／網路執行緒、快照顯示、HUD | 連線、READY／START、快照異常、失聯與退出 | 待實作 |

- Server 由 B、C 兩人負責。A 啟動的是 D 寫的圖形程式，A 不另寫圖形 Client。
- 任務 ID 的字首不代表目前負責人：A01、A02、A03、A07 由 B 負責，B04 由 C 負責，D06 由 A 負責。以[任務板](mine/doc/our_doom/08_decisions_tasks.md)為準。

## 重要時程

| 日期 | 目標 |
| --- | --- |
| 12-13 | 停止新增功能（feature freeze） |
| 12-14 | 驗證穩定版本 |
| 12-15 | 個人程式碼導讀 |
| 12-16 至 12-17 | 報告演練 |
| 12-18 | 10 分鐘報告 |

每位成員都必須能解釋自己負責的程式：主要呼叫流程、資料結構、OS 機制、資源清理，以及錯誤處理。只有測試通過還不能把任務標成 DONE。

## 分支與 PR 流程

```
main（穩定版）  ←  main-dev（整合）  ←  a / b / c / d（每人固定分支）
```

- 日常工作在自己角色的分支上進行，PR 方向是 `a|b|c|d → main-dev → main`。不要直接 commit 到 `main` 或 `main-dev`。
- 建立分支、commit、push、開 PR 之前，要先讓人確認具體操作。合併需要通過檢查、至少一位非作者的組員 review，以及負責人的程式導讀。
- 目前遠端只有 `main`；`main-dev` 和 `a`／`b`／`c`／`d` 分支還沒建立，也還沒設定 branch protection。

## 建置與執行原版 DOOM（Linux）

以下只適用於**現有的單機版**。新的 Server、Client、loadgen 建置目標還不存在。產生的執行檔是 Linux 程式，不能在 Windows 上直接執行；可以用 Linux 主機、VM 或 WSL。

**1. 安裝依賴**（Ubuntu／Debian）

```bash
sudo apt update
sudo apt install -y build-essential libx11-dev libxext-dev libnsl-dev \
  x11-utils xserver-xephyr x11-apps
```

**2. 編譯**（在 repo 根目錄執行）

```bash
export DOOMWADDIR="$(pwd)"   # doom1.wad 所在目錄
cd linuxdoom-1.10
mkdir -p linux               # .o 檔與執行檔會輸出到這裡
make
```

**3. 開一個 8-bit 的 Xephyr 視窗**（在另一個終端機執行）

```bash
DISPLAY=:0 Xephyr :3 -screen 1280x800x8 -ac -nolisten tcp
```

**4. 啟動遊戲**（回到 `linuxdoom-1.10` 目錄）

```bash
DISPLAY=:3 ./linux/linuxxdoom -3
```

`-3` 是畫面縮放倍數，與玩家人數無關。開新的終端機時要重新設定 `DOOMWADDIR`。更多說明與原版雙人連線範例見 [啟動方式與程式閱讀路線](mine/doc/old_doom/03_running_and_reading.md)。

## 授權與來源

原始碼來自 [id Software DOOM](https://github.com/id-Software/DOOM)，授權見 [LICENSE.TXT](LICENSE.TXT)，原版發布說明見 [README_BK.TXT](README_BK.TXT)。`doom1.wad` 已經在 repo 裡，但檔案存在不代表來源與再散布條件已經確認，交付前要查清楚。
