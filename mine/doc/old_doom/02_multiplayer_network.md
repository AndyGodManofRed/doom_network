# DOOM 多人連線與通訊協定

## 現有功能

Linux 版本保留多人連線程式，支援合作通關與 Deathmatch 對戰。遊戲玩家上限為 4，基本模擬頻率為每秒 35 tic。

| 項目 | 現有 Linux 實作 |
| --- | --- |
| 遊戲架構 | P2P，採用 deterministic lockstep |
| 網路位址 | IPv4 |
| Socket 類型 | `SOCK_DGRAM`，資料報 Socket |
| 傳輸層 | UDP |
| 應用層 | DOOM 自製二進位協定 |
| Port | 程式預設為 `IPPORT_USERRESERVED + 0x1d`，傳統 Linux 定義下為 5029；可用 `-port` 明確設定 |
| 玩家加入方式 | 啟動時指定玩家編號與其他節點位址 |
| 遊戲中途加入 | 沒有提供動態加入與同步完整世界的流程 |

玩家數來源是 [doomdef.h](../../../linuxdoom-1.10/doomdef.h) 的 `MAXPLAYERS = 4`。雖然 [d_net.h](../../../linuxdoom-1.10/d_net.h) 定義 `MAXNETNODES = 8`，但節點不等於玩家；結構還保留額外顯示視角的 drone 設定，註解也提醒該模式可能已無法運作。不能因此宣稱支援 8 名玩家。Linux 的參數解析又直接將節點數當成玩家數，實際使用應限制在 2 至 4 名玩家。

## P2P 與 Client Server 的差別

P2P 表示參與者直接互傳資料。三人遊戲時，A 的操作分別送給 B、C；B 和 C 也各自把自己的操作送給另外兩人。

```text
Player A ←────→ Player B
    ↖              ↗
      ↘          ↙
         Player C
```

原版在程式迴圈中依序呼叫每個節點的傳送函式。這是以 UDP 單播送給多個目的地，不是使用 IP broadcast 廣播位址。

典型 authoritative Client/Server 則由伺服器保存並裁定世界狀態，客戶端送出操作，再接收伺服器的結果。現有 DOOM 每個玩家節點都執行完整模擬，並沒有這種中央裁定角色。

Player 1 在啟動時是 `key player`，負責發出地圖、難度、怪物及對戰模式等設定。它也作為節奏調整的參考；但一般遊戲輸入仍由各玩家直接交換，所以不能把 Player 1 當成專用遊戲伺服器。

來源：[d_net.c](../../../linuxdoom-1.10/d_net.c) 的 `NetUpdate()`、`D_ArbitrateNetStart()` 與 `TryRunTics()`。

## Lockstep 如何同步

Deterministic 指相同初始條件和相同輸入順序，應產生相同結果。Lockstep 指各節點必須取得某個時間步驟所需的全部輸入，才能一起推進模擬。

假設兩人正在執行第 100 個 tic：

1. A 產生「前進」指令，B 產生「向右轉」指令。
2. A 把自己的指令傳給 B，B 把自己的指令傳給 A。
3. 兩邊都取得 A 與 B 的指令後，執行第 100 個 tic。
4. 各自計算出相同世界，再從自己的視角繪製畫面。

如果 A 收不到 B 的必要指令，就必須等待或要求補傳。某個節點的延遲或掉包因此可能讓大家停頓。這套設計沒有現代網路遊戲常見的完整狀態快照修正流程。

`G_Ticker()` 另外比較 `consistancy` 值以偵測部分同步差異；不一致時可出現 `consistency failure`。它不是完整世界的雜湊，也不是自動修復機制。

## Socket 實際如何使用

Socket 是程式向作業系統收送網路資料的介面。UDP 資料報保留每次傳送的訊息邊界，但本身不保證送達、順序或不重複。

[i_net.c](../../../linuxdoom-1.10/i_net.c) 的 `UDPsocket()` 使用：

```c
socket(PF_INET, SOCK_DGRAM, IPPROTO_UDP);
```

`PF_INET` 選 IPv4，`SOCK_DGRAM` 選資料報，`IPPROTO_UDP` 選 UDP。這裡使用的是作業系統標準 UDP，並不是自己實作新的傳輸層。

每個玩家程序建立兩個 Socket：

| Socket | 行為 |
| --- | --- |
| `insocket` | 綁定 `INADDR_ANY` 與遊戲 Port，以 `recvfrom()` 接收；使用 `FIONBIO` 設為非阻塞 |
| `sendsocket` | 沒有明確 bind 固定來源 Port，以 `sendto()` 傳送到其他節點的遊戲 Port |

非阻塞表示目前沒封包時會立即返回，讓遊戲繼續處理其他工作。傳送 Socket 的來源 Port 通常由作業系統自動分配，不應假設所有封包的來源 Port 都是 5029；目的 Port 才是所設定的遊戲 Port。

程式沒有 TCP 的 `listen()`、`accept()`，也沒有呼叫 UDP `connect()`。啟動同步握手是 DOOM 應用層行為，與 TCP 建立連線不同。Client/Server 與 TCP/UDP 也是不同層次的選擇：即使將來改成 Client/Server，仍然可以使用 UDP。

## 程式內部如何分層

```text
玩家輸入與遊戲模擬
    ↓ G_BuildTiccmd 產生操作
d_net.c
    ↓ 封裝 tic 指令、處理啟動、補包、等待同步
doomcom_t 與 I_NetCmd
    ↓ CMD_SEND 或 CMD_GET
i_net.c
    ↓ sendto 或 recvfrom
作業系統 IPv4 UDP
```

`doomcom_t` 是遊戲層與傳輸層共用的控制結構，含有命令、目的節點、資料長度與遊戲設定。實際封包資料是其中的 `doomdata_t data`，不是整個 `doomcom_t` 都會傳到網路。

DOS 驅動同樣使用 `doomcom` 概念，透過中斷與遊戲溝通；Linux 版本則直接呼叫函式。這讓遊戲層的 tic 同步邏輯可與不同平台的收送方式分開。

## 自製封包傳什麼

[d_net.h](../../../linuxdoom-1.10/d_net.h) 定義 `doomdata_t`：

| 欄位 | 作用 |
| --- | --- |
| `checksum` | 低位保留 checksum 用途，高位承載命令旗標 |
| `retransmitfrom` | 補傳要求的起始 tic；啟動封包也借用此欄位放設定 |
| `starttic` | 本包第一筆指令的 tic 低 8 位；啟動時借用來放關卡 |
| `player` | 一般遊戲封包放玩家編號；啟動封包放版本 |
| `numtics` | 本包含有幾筆 tic 指令 |
| `cmds` | 最多 `BACKUPTICS = 12` 筆操作指令 |

傳輸長度隨 `numtics` 改變，並非每次把 12 筆都送出。接收端用 `ExpandTics()` 還原 tic 編號。

[d_ticcmd.h](../../../linuxdoom-1.10/d_ticcmd.h) 定義每筆 `ticcmd_t` 的內容：

| 欄位 | 意義 |
| --- | --- |
| `forwardmove` | 前進或後退的移動量 |
| `sidemove` | 橫向移動量 |
| `angleturn` | 轉向量 |
| `consistancy` | 模擬一致性檢查用值，保留原始拼字 |
| `chatchar` | 聊天字元 |
| `buttons` | 開火、使用等按鈕與特殊命令旗標 |

這些資料是操作，並不是完整座標、怪物列表或畫面。`i_net.c` 也對部分多位元組欄位進行網路位元組順序轉換。

## 掉包與 checksum

DOOM 的應用層會偵測重複、過舊或缺少的 tic。發現缺少指令後，透過 `NCMD_RETRANSMIT` 和 `retransmitfrom` 要求對方補傳。啟用 `-extratic` 時，後續封包額外帶前一個 tic，可減少單次掉包造成的等待。

這是 DOOM 自己在 UDP 之上實作的有限補包機制，並沒有讓 UDP 變成 TCP，也不能保證任意網路環境都能順暢遊玩。

目前 [Makefile](../../../linuxdoom-1.10/Makefile) 啟用 `-DNORMALUNIX`，而 `NetbufferChecksum()` 在該條件下直接回傳 0。因此雖然封包有 checksum 欄位與比較程式，目前建置設定並未啟用有效的 DOOM 封包內容 checksum 計算。命令高位旗標仍然使用；這也不影響作業系統 UDP 層本身的處理。前述 `consistancy` 則是另一套遊戲模擬檢查。

## 連線與安全限制

目前沒有加密、玩家認證、密碼或完整 session 管理。接收程式以來源 IP 配對既定節點，這不是可靠的身分驗證。

此外，`PacketGet()` 在高層封包長度檢查之前，就依收到的 `numtics` 迴圈複製內容；缺少先確認長度與陣列上限的防護。後續若改造網路，應先驗證長度、`numtics`、玩家編號與節點範圍，再讀寫資料。

原版沒有 NAT 穿透，來源識別也沒有區分同一 IP 後的不同玩家。這會影響同一台主機多開、同一 NAT 下多名玩家，以及跨 Internet 的可用性。較適合先在受控 LAN、不同 IP 的節點驗證。

## 倉庫中的其他傳輸方式

| 來源 | 平台與協定 | 玩家限制 |
| --- | --- | --- |
| `linuxdoom-1.10/i_net.c` | Linux IPv4 UDP | 遊戲上限 4 人 |
| `ipx/` | DOS IPX 驅動，透過 IPX 介面開啟 Socket | 遊戲上限 4 人 |
| `sersrc/` | DOS 序列埠與 Modem 驅動，不是 TCP 或 UDP Socket | `SERSETUP.C` 固定為 2 個節點與 2 名玩家 |

IPX 是另一套網路協定，不是 UDP 的別名。這裡的三種方式是不同平台的實作，現有 Linux 程式啟動時實際走 UDP 路徑。
