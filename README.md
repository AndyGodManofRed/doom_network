# DOOM 百人射擊服務

目前保留原版 Linux DOOM 與本地 64-bit 相容性修改；百人 Client/Server 功能尚在規劃，還未實作。目標是在同一房間以 1 個圖形客戶端加 99 個模擬玩家，展示手槍射擊、傷害、死亡與重生。

開發方式為直接修改 `linuxdoom-1.10` 的原始程式與 Makefile，沿用現有遊戲迴圈、碰撞、射擊和繪圖。必要的新 Server、IPC、協定函式庫與 loadgen 也放在同一目錄；`mine` 僅放說明與規劃文件。功能待四人分工後實作。

報告日為2026年12月18日，報告長度為10分鐘；在課程另行通知前，工程排程暫以12月18日同時作為程式與文件deadline，但這不是已確認的繳交公告。每位成員都須深入理解自己負責的程式碼。排程預留12月15日至17日作個人導讀與演練；功能完成也需要負責人能解釋與重現。詳見 [個人程式碼理解與報告準備](mine/doc/our_doom/09_code_ownership_report.md)。

先讀 [現有 DOOM 入門](mine/doc/old_doom/README.md)，再讀 [改寫規劃與分工](mine/doc/our_doom/README.md)。AI 或組員開始工作前請讀 [AGENTS.md](AGENTS.md) 與 [協作流程](mine/doc/our_doom/07_ai_collaboration.md)。

團隊分支採 `main → main-dev → a／b／c／d` 建立，各人使用自己的固定分支；成果以PR反向合併至main-dev，再整合發布至main。Git修改操作先由人確認，合併另須相關檢查、非作者review與主責導讀。此批規劃文件與新規則經使用者同意先提交main作為初始化共同起點；其他分支尚待確認建立，詳見協作流程。

## 團隊功能分工

下列 A 至 D 是待填姓名的角色，不代表已完成貢獻。正式交付前填寫實際姓名、GitHub 帳號與成果 PR。

| 角色 | 姓名與 GitHub 帳號 | 功能責任 | Logging 責任 | 成果 |
| --- | --- | --- | --- | --- |
| A | 待填 | 模擬／壓測：99或100個無介面Client、統計、啟動1個圖形＋99個模擬Client的展示流程 | 模擬與啟動／清理事件、負載摘要、保存run日誌 | 待實作 |
| B | 待填 | Server基礎：多程序、Worker、IPC傳輸／格式／路由、自訂協定與共用libdnet.a、建置及可靠性 | 實作與測試共用n_log；接入Master／Worker／IPC傳輸事件 | 待實作 |
| C | 待填 | DOOM headless、Room、百人世界與射擊規則；Room端IPC接線與遊戲資料轉換（B04） | 房間階段、擊殺／重生、模擬耗時與Room端IPC異常 | 待實作 |
| D | 待填 | DOOM 圖形 Client、網路執行緒、快照顯示與展示 | 連線、READY／START、快照異常、失聯與退出 | 待實作 |

Server由B、C兩人負責；D獨立修改原DOOM圖形Client；A負責模擬與測試並啟動D的程式，不另寫圖形Client。共用協定與函式庫由B維護、兩端使用同一份。Logging留給B；為分擔B的工作，B04移交C，負責Room端IPC接線與遊戲資料轉換，B保留IPC傳輸、格式與Worker路由。跨組交付與可獨立開發的測試替身見 [分工邊界](mine/doc/our_doom/10_team_boundaries.md)。

新增範圍只包含 [Logging規劃](mine/doc/our_doom/11_logging.md)：B提供共用n_log，其他人接入自身模組；預設重要事件與每秒統計、每程序獨立檔案、有界背景writer。不增加加密或登入認證，原CRC與可靠性規劃保留。Logging尚未實作。

詳細工作、依賴與兩週安排見 [工作分解](mine/doc/our_doom/05_work_breakdown.md)，狀態見 [任務板](mine/doc/our_doom/08_decisions_tasks.md)。交付範圍是規劃文件與GitHub範本，未建立遠端Issue或PR，也未配置分支保護。

## 現有單機建置與啟動

以下保留既有 Linux 操作筆記。新 Server／Client／loadgen 的預計命令見規劃，尚不可當成現成功能執行。

## install dependency
```
sudo apt update
sudo apt install -y \
    x11-utils \
    xserver-xephyr \
    x11-apps \
    libnsl-dev:amd64
```

## compile
```
cd linuxdoom-1.10/
mkdir linux # *.o will put in this dir
make
```

## run doom

change below path to absolute path
```
export DOOMWADDIR=/......./DOOM/
```

open xephyr disply window
```
DISPLAY=:0 Xephyr :3 \
    -screen 1280x800x8 \
    -ac \
    -nolisten tcp
```

open a new terminl and execute doom
```
DISPLAY=:3 ./linux/linuxxdoom -3
```
