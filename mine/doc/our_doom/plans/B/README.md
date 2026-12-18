# 角色 B 規劃索引

B 負責 Server 基礎、共用網路庫、Logging 與 Makefile 整合。A／C／D 提供各自的來源、依賴及測試入口。

| 文件 | 用途 | Task ID |
| --- | --- | --- |
| [B 開發路線圖](development_plan.md) | 公開協定、共用庫與建置、多程序與 IPC、真 Room 整合與可靠性 | A01、A02、A03、A07、B01、B02、B03、B05、B06、B07 |
| [B 接續工作與跨組確認](cross_team_integration.md) | 開工順序、待確認提案、組員分工與驗收 | A07、B01–B07 |
| [A01 公開協定與黃金測資](tasks/A01.md) | 介面、固定測資、驗證與共用審查 | A01 |
| [A07 圖形 Client 的 pthread 建置](tasks/A07.md) | Makefile 旗標、隔離建置與 D02a 驗證 | A07 |
| [B01 Master 啟動與設定](tasks/B01.md) | Server 設定契約、解析與驗證 | B01 |
| [B02 Worker 計畫](tasks/B02.md) | 連線表、事件迴圈和假 Room 交接 | B02 |
| [B03 IPC 與路由](tasks/B03.md) | [通道契約草案](design/B03_ipc_channel.md)、[Linux 測試矩陣](testing/B03_ipc_transport.md)與固定測資 | B03 |
| [I01 導入紀錄](tasks/I01.md) | 四角色 Agent 流程的本機導入範圍與驗證 | I01 |

先核對[任務板](../../08_decisions_tasks.md)的現任主責，再讀[分工邊界](../../10_team_boundaries.md)、[公開協定](../../03_protocol_v1.md)、[Logging](../../11_logging.md)及相關路線圖階段。B04 是 C 的任務，B 審查其 IPC／Worker 相容性。B 的個別任務計畫在核准後放入 `tasks/`，並更新本索引。

資料夾：[設計](design/) · [測試](testing/) · [任務](tasks/)
