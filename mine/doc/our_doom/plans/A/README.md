# 角色 A 規劃索引

固定分支為 `a`。主要責任為模擬 Client、壓測與 1＋99 啟動。

| 文件 | 用途 | 相關 Task ID |
| --- | --- | --- |
| [A 開發路線圖](development_plan.md) | 待角色主責填寫的草案 | A04、A05、A06、D06 |
| [A04 改用 libdnet](tasks/A04.md) | loadgen 協定轉接層的計畫、核准與驗證紀錄 | A04 |
| [A04／D06 接入 Logger](tasks/A04-D06-logging.md) | loadgen 與啟動器接入共用 Logger 的計畫、核准與驗證紀錄 | A04、D06 |
| [A05 交戰區](tasks/A05.md) | bot 交戰區的計畫、核准與驗證紀錄 | A05 |
| [A04 大廳心跳與流量統計](tasks/A04-lobby-traffic.md) | 等待開局時送 PING、每秒 frame 與位元組統計（回應 #30） | A04 |

資料夾：[設計](design/) · [測試](testing/) · [任務](tasks/)

依[任務板](../../08_decisions_tasks.md)確認現任主責，並參考[分工邊界](../../10_team_boundaries.md)。新增文件後更新本索引。
