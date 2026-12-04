# DOOM 啟動方式與程式閱讀路線

## 執行環境

目前 [根目錄 README](../../../README.md) 使用 Linux、X11 與 Xephyr 啟動 `linuxdoom-1.10`。即使原始碼現在放在 Windows 路徑中，這個 Makefile 產物仍是 Linux 程式，不能直接當成 Windows 執行檔。

可以使用 Linux 主機、VM，或具備適當 Linux 與顯示環境的 WSL。實際顯示設定取決於環境；以下範例沿用現有 README 的 Xephyr 做法，並假設外層 X server 可由 `DISPLAY=:0` 存取。

## 先啟動單機

1. 在 Linux 安裝建置與 X11 依賴。除了 README 列出的套件，`gcc`、`make` 與 X11 開發標頭也必須存在。Ubuntu 或 Debian 類環境的套件範例：

   ```bash
   sudo apt update
   sudo apt install -y build-essential libx11-dev libxext-dev libnsl-dev \
     x11-utils xserver-xephyr x11-apps
   ```

2. 在專案根目錄設定 WAD 路徑，再編譯：

   ```bash
   export DOOMWADDIR="$(pwd)"
   cd linuxdoom-1.10
   mkdir -p linux
   make
   ```

3. 在另一個 Linux 終端機啟動 8-bit Xephyr 顯示環境：

   ```bash
   DISPLAY=:0 Xephyr :3 -screen 1280x800x8 -ac -nolisten tcp
   ```

4. 回到編譯的終端機，保持工作目錄為 `linuxdoom-1.10`，啟動：

   ```bash
   DISPLAY=:3 ./linux/linuxxdoom -3
   ```

`DOOMWADDIR` 是遊戲資料所在目錄。每個新的 Shell 都有自己的環境變數；若換到新終端機，需重新設定或匯入。`DISPLAY=:3` 指向 Xephyr 顯示環境，`-3` 是畫面縮放參數，與玩家數無關。

`-nolisten tcp` 控制的是 Xephyr 的 X11 服務，並沒有改變 DOOM 的 UDP 網路。`-ac` 會停用 Xephyr 存取控制，是現有 README 的測試設定，不是多人遊戲的必要參數。

## 雙人連線範例

假設兩台 Linux 節點已能各自執行單機：

| 節點 | IP | 玩家編號 |
| --- | --- | --- |
| A | `192.168.1.10` | 1 |
| B | `192.168.1.11` | 2 |

兩邊使用相同版本與相同 WAD，各自有自己的顯示環境，並允許來自對方的 UDP 5029 流量。以下命令都在各自的 `linuxdoom-1.10` 目錄執行。

A 執行：

```bash
DISPLAY=:3 ./linux/linuxxdoom -3 -port 5029 -net 1 .192.168.1.11
```

B 執行：

```bash
DISPLAY=:3 ./linux/linuxxdoom -3 -port 5029 -net 2 .192.168.1.10
```

參數的意思是：

| 參數 | 解釋 |
| --- | --- |
| `-port 5029` | 本機接收 Port，也用於所有遠端目的 Port |
| `-net 1` | 本機是 Player 1，內部轉成從 0 起算的編號 |
| `-net 2` | 本機是 Player 2 |
| `.192.168.1.11` | 其他玩家節點，不是本機 IP |

IP 前面多出的 `.` 是原版 `i_net.c` 的特殊數字位址語法。它先檢查第一個字元是否為 `.`，再移除它並呼叫 `inet_addr()`。也可以使用可被解析的 hostname。

啟動後會進行應用層同步；Player 1 發出遊戲設定，其他節點接收。若必要節點尚未啟動或封包無法送達，會等待，並不是打開選單後自動搜尋房間。

合作通關使用上述形式即可；若要對戰，可在 A 命令尾端加上：

```bash
-deathmatch -warp 1 1
```

這表示啟動 Deathmatch 並選擇 DOOM 1 第一章第一關。此處 `-warp` 範例適用 DOOM 1；DOOM 2 的關卡參數形式不同。

## 三至四人連線

每個程序只在參數中列出其他節點，玩家編號從 1 連續分配到玩家總數。四人例子假設 IP 分別為 `.10`、`.11`、`.12`、`.13`：

```bash
# A
./linux/linuxxdoom -port 5029 -net 1 .192.168.1.11 .192.168.1.12 .192.168.1.13
# B
./linux/linuxxdoom -port 5029 -net 2 .192.168.1.10 .192.168.1.12 .192.168.1.13
# C
./linux/linuxxdoom -port 5029 -net 3 .192.168.1.10 .192.168.1.11 .192.168.1.13
# D
./linux/linuxxdoom -port 5029 -net 4 .192.168.1.10 .192.168.1.11 .192.168.1.12
```

這裡省略各機器的 `DISPLAY` 與縮放選項。所有節點必須互通，不能只讓 B、C、D 都連到 A 就期待 A 自動轉送。

## 原版在不同網路環境的限制

| 情境 | 需要處理的問題 |
| --- | --- |
| 不同 IP 的 LAN 電腦 | 各自開放接收用 UDP Port，通常是最容易驗證的方式 |
| 同一台主機直接多開 | 接收端 bind `INADDR_ANY` 與相同 Port 會衝突；原版又以 IP 辨識節點 |
| 多個 VM 或容器 | 應讓節點有可互通且不同的 IP；顯示環境需另外設定 |
| 跨 Internet | 每個節點的接收 Port 都必須可達；可能需要各自轉發 Port，原版不會自動穿透 NAT |
| 多名玩家共用一個公網 IP | 來源 IP 配對與固定目的 Port 無法清楚識別不同玩家，需要改造或額外網路安排 |

不能只給同一台主機的兩個程序設定不同 `-port` 就認為問題已解決：每個程序會把同一個 `-port` 同時用於本機接收和所有遠端目的地，原版沒有每個 peer 各自指定 Port 的語法。

## 實測時如何判斷進度

先確認兩邊單機正常，再測雙人合作，最後才增加玩家或跨網段。啟動後進入同一關卡、能看到彼此移動與交互作用，才算多人遊戲流程成功；只有看見 UDP 封包還不夠。

可用以下命令觀察接收 Port 與封包，介面名稱依環境調整：

```bash
ss -lunp
sudo tcpdump -ni any udp port 5029
```

| 現象 | 優先檢查 |
| --- | --- |
| `bind` 失敗 | 同 Port 是否已被其他程序占用 |
| 一直等待啟動資訊 | 其他節點是否啟動、編號與 IP 是否正確、UDP 是否可達 |
| `Different DOOM versions` | 程式版本是否一致 |
| `consistency failure` | WAD、程式行為、初始狀態與平台差異 |
| 進入遊戲後停頓 | 所有節點間是否持續互通、是否掉包或有節點停止回應 |

`-extratic` 可在每個節點啟用，讓封包多帶前一個 tic。`-debugfile` 可記錄收送 tic 等資訊；先保留原始失敗紀錄，再判斷是否需要改程式。

## 建議閱讀原始碼順序

1. [i_main.c](../../../linuxdoom-1.10/i_main.c) 與 [d_main.c](../../../linuxdoom-1.10/d_main.c)：找 `main()`、`D_DoomMain()`、`D_DoomLoop()`，了解整體入口。
2. [doomdef.h](../../../linuxdoom-1.10/doomdef.h)：找 `MAXPLAYERS`、`TICRATE`，理解人數與時間單位。
3. [d_ticcmd.h](../../../linuxdoom-1.10/d_ticcmd.h) 與 [g_game.c](../../../linuxdoom-1.10/g_game.c)：看操作指令如何由 `G_BuildTiccmd()` 建立，再由 `G_Ticker()` 使用。
4. [d_net.h](../../../linuxdoom-1.10/d_net.h)：分清楚內部控制結構 `doomcom_t` 和網路資料 `doomdata_t`。
5. [i_net.c](../../../linuxdoom-1.10/i_net.c)：找 `I_InitNetwork()`、`UDPsocket()`、`PacketSend()`、`PacketGet()`，理解參數、Socket 和實際收送。
6. [d_net.c](../../../linuxdoom-1.10/d_net.c)：依序看 `D_CheckNetGame()`、`D_ArbitrateNetStart()`、`NetUpdate()`、`GetPackets()`、`TryRunTics()`，串起啟動、補包與同步。

## 若之後要實作

下一步取決於目標，可以分成三種工作量差異很大的方向：

| 目標 | 主要工作 |
| --- | --- |
| 跑通現有多人 | 建置、雙節點測試、抓包、排除相容性與同步問題 |
| 改成中央轉送 | 加入 relay 與玩家識別，由中央節點轉送操作；各玩家仍自行模擬世界 |
| 改成 authoritative Client Server | 讓伺服器執行並裁定世界，重新設計輸入、狀態同步與客戶端呈現 |

中央轉送可以改變封包走向，但不會自動讓遊戲世界由伺服器裁定。完整 Client/Server 也不是把 `sendto()` 換成 TCP `send()` 就完成。

開始修改前，先確定要採哪一種架構、測試在同機或 LAN 或 Internet、是否保留原版協定相容性，再提出具體檔案與驗證步驟。目前這批文件僅記錄現有專案，沒有實作上述改造。
