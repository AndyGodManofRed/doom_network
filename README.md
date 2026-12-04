# DOOM 百人射擊服務

目前保留原版 Linux DOOM 與本地 64-bit 相容性修改；百人 Client/Server 功能尚在規劃，還未實作。目標是在同一房間以 1 個圖形客戶端加 99 個模擬玩家，展示手槍射擊、傷害、死亡與重生。

開發方式為直接修改 `linuxdoom-1.10` 的原始程式與 Makefile，沿用現有遊戲迴圈、碰撞、射擊和繪圖。必要的新 Server、IPC、協定函式庫與 loadgen 也放在同一目錄；`mine` 僅放說明與規劃文件。功能待四人分工後實作。

報告日為2026年12月18日，報告長度為10分鐘；在課程另行通知前，工程排程暫以12月18日同時作為程式與文件deadline，但這不是已確認的繳交公告。每位成員都須深入理解自己負責的程式碼。排程預留12月15日至17日作個人導讀與演練；功能完成也需要負責人能解釋與重現。詳見 [個人程式碼理解與報告準備](mine/doc/our_doom/09_code_ownership_report.md)。

先讀 [現有 DOOM 入門](mine/doc/old_doom/README.md)，再讀 [改寫規劃與分工](mine/doc/our_doom/README.md)。AI 或組員開始工作前請讀 [AGENTS.md](AGENTS.md) 與 [協作流程](mine/doc/our_doom/07_ai_collaboration.md)。

## 團隊功能分工

下列 A 至 D 是待填姓名的角色，不代表已完成貢獻。正式交付前填寫實際姓名、GitHub 帳號與成果 PR。

| 角色 | 姓名與 GitHub 帳號 | 功能責任 | 成果 |
| --- | --- | --- | --- |
| A | 待填 | 自訂協定、共用靜態函式庫、多執行緒 loadgen 與統計 | 待實作 |
| B | 待填 | 多程序 Server、Worker、IPC、可靠性與清理 | 待實作 |
| C | 待填 | DOOM headless、Room、百人世界與射擊規則 | 待實作 |
| D | 待填 | DOOM 圖形 Client、網路執行緒、快照顯示與展示 | 待實作 |

詳細工作、依賴與兩週安排見 [工作分解](mine/doc/our_doom/05_work_breakdown.md)，狀態見 [任務板](mine/doc/our_doom/08_decisions_tasks.md)。本次只建立本地文件與 GitHub 範本，未建立遠端 Issue 或 PR。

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
