# Marble Run Maker（MRM）軟體操作詳細說明書

> **適用版本**：MRM C++20 跨平台重構版（`/home/test/MRM/build/src/app/mrm`）  
> **更新日期**：2026-12-29  
> **支援模式**：本機桌面 3D 互動介面（SDL3 + OpenGL 3.3 Core + Dear ImGui）與命令列無頭模式（Headless CLI）

---

## 目錄
1. [快速啟動與命令列參數](#1-快速啟動與命令列參數)
2. [介面區域總覽](#2-介面區域總覽)
3. [3D 視角與攝影機操作](#3-3d-視角與攝影機操作)
4. [新手實戰：從零建造一條彈珠軌道](#4-新手實戰從零建造一條彈珠軌道)
5. [選取、微調與右側屬性面板（Context Inspector）](#5-選取微調與右側屬性面板context-inspector)
6. [自訂 2D 軌道截面（Track Profile Canvas）](#6-自訂-2d-軌道截面track-profile-canvas)
7. [機關腳本編輯器（Contraption DSL Editor）](#7-機關腳本編輯器contraption-dsl-editor)
8. [內建 15 組範例場景導覽](#8-內建-15-組範例場景導覽)
9. [剪貼簿分享、STL 匯出與 Blender 橋接](#9-剪貼簿分享stl-匯出與-blender-橋接)
10. [完整鍵盤快捷鍵總表](#10-完整鍵盤快捷鍵總表)
11. [常見問題排解（FAQ）](#11-常見問題排解faq)

---

## 1. 快速啟動與命令列參數

### 1.1 啟動桌面 3D 互動視窗（推薦）
在本機桌面開啟終端機並執行：

```bash
# 啟動預設 7 色展示場景（會直接看到彈珠沿 U 型軌滾動、箱子沿輸送帶爬坡）
/home/test/MRM/build/src/app/mrm --ui

# 啟動時直接載入指定範例或存檔（支援 .txt / .mrm / .mrmb）
/home/test/MRM/build/src/app/mrm --load /home/test/MRM/assets/samples/Y-full-scene.txt --ui
```

> 若是在 SSH 或未設定 `DISPLAY` 的終端機要將視窗顯示於本機桌面，請在指令前加上：
> ```bash
> DISPLAY=:0 XAUTHORITY=/home/test/.Xauthority /home/test/MRM/build/src/app/mrm --ui
> ```

### 1.2 完整命令列參數（CLI）
| 參數 | 說明 | 範例 |
| :--- | :--- | :--- |
| `--ui` | 開啟互動桌面視窗（未指定 `--frames` 時持續執行直到關閉視窗） | `mrm --ui` |
| `--load <路徑>` | 載入場景檔（支援 `.mrm` JSON、`.mrmb` 二進位、舊版 `beginscene` `.txt`） | `mrm --load assets/samples/MRMscene.txt --ui` |
| `--headless` | 無頭模式（不開啟桌面視窗，搭配 `--ui --frames N` 用於自動化驗證） | `mrm --ui --headless --frames 60` |
| `--frames <N>` | 執行指定幀數後自動結束（互動模式下預設 `0`＝無限執行） | `mrm --ui --frames 180` |
| `--ticks <N>` | 進入視窗或匯出前先預跑的物理步數（預設 `60`） | `mrm --load scene.txt --ticks 240` |
| `--verify-determinism` | 重置並重跑相同步數，驗證兩次模擬的 64 位元狀態雜湊完全一致 | `mrm --load scene.txt --ticks 120 --verify-determinism` |
| `--export-mrm <路徑>` | 將目前場景存成版本化 `.mrm` 檔 | `mrm --load scene.txt --export-mrm out.mrm` |
| `--export-stl <路徑>` | 將場景內軌道匯出為 ASCII `.stl` 檔 | `mrm --load scene.txt --export-stl tracks.stl` |
| `--screenshot <路徑>` | 輸出 PNG 畫面截圖（GPU 視窗模式於最後一幀擷取含 ImGui 的畫面） | `mrm --ui --frames 120 --screenshot preview.png` |

---

## 2. 介面區域總覽

開啟 `--ui` 後，視窗預設自動停靠成 **5 個區塊**（中央為透明穿透的 3D 即時物理視窗，各面板邊界皆可自由拖曳調整大小或重排）：

| 畫面位置 | 面板名稱 | 主要功能 |
| :--- | :--- | :--- |
| **上方** | `Top Transport HUD` | 播放／暫停、重置、清空動態球／箱、復原／重做、**15 組範例下拉選單**、即時 FPS／活躍物件數／目前工具狀態、底部快捷操作提示列 |
| **左上** | `Tool Palette` | 建置與選取工具按鈕（含白色熱鍵徽章，啟用中的工具會以**藍色高亮**顯示），以及 **`Build Y (m)` 3D 放置高度**數值拖曳欄 |
| **左下** | `Groups and Saved Cameras` | `Main Camera` 回復預設鏡頭、`Camera 1–3` 儲存與快速切換鏡頭、群組 `G1–G9` |
| **右上** | `Context Inspector` | `Scene Objects` 場景物件清單（可點擊選取），以及選中物件的**即時參數編輯區**（修改後立即重建物理並反映於畫面） |
| **右下（三頁籤）** | `Track Profile Canvas`<br>`Contraption DSL Editor`<br>`Graphics Settings` | 分別負責 **2D 軌道截面繪製與套用**、**機關腳本編寫與驗證**、以及 **UI 縮放／畫面設定／場景剪貼簿匯出入** |

### 3D 視窗內的視覺提示說明
- **地面參考格網**：細線每 **1m**（= 1 格網單位）、中線每 **2m**（方便對齊 Blender 接點）、粗線每 **10m**；原點繪有 **紅 X / 綠 Y(上) / 藍 Z** 座標軸。
- **選取物件標記**：選中軌道時，起點顯示**青色圓環**、終點顯示**琥珀色圓環**、軌道上方顯示**亮藍色連接線**；選中其他物件時外圍顯示亮藍色圓環。
- **放置與吸附游標**：非選取工具下移動滑鼠，3D 地面／高度平面會顯示跟隨圓環；使用軌道工具靠近既有軌道端點時，圓環會變成**亮綠色吸附環**。
- **物件材質辨識**：7 色光滑球體為彈珠、霧面方塊為箱子、深灰軌道為靜止 Track、深黑附動畫箭頭為輸送帶 Treadmill、銀灰側板為護牆 Walls、半透明青色方塊為觸發器 Trigger、半透明紅色方塊為殺手 Killer。

---

## 3. 3D 視角與攝影機操作

> 滑鼠指標必須停留在**中央 3D 視窗內**（不可在 ImGui 面板上）才會觸發 3D 攝影機操作。

| 操作目標 | 操作方式 |
| :--- | :--- |
| **旋轉視角（Orbit）** | 按住 **滑鼠右鍵** 拖曳（不要按 `Shift`） |
| **平移視角（Pan）** | 按住 **滑鼠中鍵** 拖曳，或按住 **`Shift` + 滑鼠右鍵** 拖曳 |
| **縮放遠近（Zoom）** | 滾動 **滑鼠滾輪**（縮放距離 `1.5m` ～ `500m`） |
| **回復預設鏡頭** | 點擊左下 `Main Camera [Main]` |
| **儲存自訂鏡頭** | 調好視角後，點 `Camera 1` / `2` / `3` 旁的 **`Save`** 按鈕；之後點對應按鈕即可一鍵切回 |

---

## 4. 新手實戰：從零建造一條彈珠軌道

### 步驟 1：清空場上的彈珠（或暫停模擬）
- 按 **`Space`**（或點上方 `Pause`）可先暫停模擬方便擺設；也可以邊播放邊即時編輯！
- 按 **`Del`**（未選取物件時）或點上方 **`Clear Balls/Boxes`** 可清除目前場上所有滾動中的球與箱子。
- 若想重頭建立，可於右側 `Scene Objects` 逐一選取並刪除既有物件，或直接從空白／範例修改。

### 步驟 2：用滑鼠連續繪製 3D 軌道（Track）
1. 按鍵盤 **`T`**（或點左側 `Tool Palette` 的 **`Track [T]`**，按鈕亮起藍色）。
2. 先決定起始高度：調整左側面板底部的 **`Build Y (m)`**（例如設為 `5.00`），或直接在 3D 視窗中按 **`H`**（每次 `+0.5m`）／**`L`**（每次 `-0.5m`）。
3. 在 3D 視窗中**左鍵點第一下**定出起點（若靠近既有軌道端點，出現**綠色圓環**代表自動吸附對齊）。
4. 移動滑鼠時會看到青色／綠色的 **3D 軌道預覽帶**：
   - 想要往下傾斜讓球滾動，請在移動滑鼠時按幾次 **`L`** 降低終點高度（例如從 `5.0m` 降到 `2.5m`）。
   - 想要完全水平，按 **`M`** 可瞬間把終點高度對齊起點高度。
5. **左鍵點第二下**即建立該段軌道，並**自動從終點接續下一段**讓你一路串下去！
6. 畫完後按 **`Esc`** 結束連續繪製（已建好的軌道都會保留）。

### 步驟 3：建立爬坡輸送帶（Treadmill）
1. 按鍵盤 **`Y`**（或點左側 **`Treadmill [Y]`**）。
2. 同上以左鍵兩點拉出一段往上爬升的輸送帶（起點吸附前段軌道終點、按 `H` 抬高終點後左鍵點擊），按 `Esc` 結束。
3. 按 **`S`** 切換至選取工具並點選剛畫好的輸送帶，在右側 `Context Inspector` 中：
   - 調整 **`Belt Speed`**（正值為起點推向終點，負值反轉，例如 `+4.0`）。
   - 勾選 **`Side Walls [W]`** 加上左右護牆，防止箱子或彈珠爬坡時從兩側滑落。

### 步驟 4：放置彈珠／箱子產生器與殺手
1. 按 **`B`**（球產生器）、**`X`**（箱子產生器）、**`K`**（殺手）、**`R`**（階梯升降機）或 **`V`**（垂直升降機）。
2. 調整 `Build Y (m)`（或按 `H`/`L`）讓放置高度位於軌道起點上方約 `0.8m–1.2m` 處（**建議放在斜坡略靠內側，不要壓在最邊緣以免往後滾落**）。
3. 在 3D 視窗**左鍵點擊**即放置完成。
4. 按 **`Space`** 開始播放，即可看到彈珠落下並沿軌道滾動！

---

## 5. 選取、微調與右側屬性面板（Context Inspector）

### 5.1 選取物件的兩種方式
1. **3D 視窗點選**：按 **`S`**（`Select`），用滑鼠左鍵直接點擊 3D 畫面中的軌道、產生器、殺手或升降機。
2. **清單點選（最精準）**：在右上 **`Context Inspector` → `Scene Objects`** 清單中直接點擊物件名稱（會自動切換至選取模式並高亮該物件）。
- 按 **`D`**（或點 `Deselect`）取消選取。

### 5.2 選取後的快捷微調（不需開選單）
| 按鍵 | 作用 |
| :--- | :--- |
| **`H`** / **`L`** | 將選中物件（或整段軌道起終點）向上 `+0.5m` ／ 向下 `-0.5m` 移動 |
| **`←` `→` `↑` `↓`** | 將選中物件沿 X / Z 軸平移 `±0.5m` |
| **`W`** | 快速開關選中軌道／輸送帶的左右護牆（`Side Walls`） |
| **`C`** | 在原物件正上方 `+1.0m` 處複製一份（`Duplicate Above`） |
| **`Del`** | 刪除目前選中的物件 |
| **`Ctrl+Z`** / **`Ctrl+Y`** | 復原（`Undo`）／ 重做（`Redo`）前一次編輯動作 |

### 5.3 右側 `Context Inspector` 可編輯參數一覽
所有欄位調整皆**即時寫入模擬並自動支援 Undo**：

- **軌道（`Track`）與輸送帶（`Treadmill`）**：
  - `Start Pos` / `Finish Pos`：精準微調起終點 `(X, Y, Z)` 座標
  - `Start Width` / `Finish Width`：設定起點與終點寬度（`0.4m – 4.0m`，可做出漸寬／漸窄漏斗或篩球軌）
  - `Sections`：細分段數（`4`＝折線 Rough，`24–48`＝滑順曲線 Smooth）
  - `Side Walls [W]`：開關左右護牆
  - `Start Horiz` / `End Horiz`：控制起終點端面切線為水平或垂直
  - `Belt Speed`（僅輸送帶）：設定輸送帶表面推進速度（`-15.0` ～ `+15.0 m/s`）
  - `Motor [M]`：勾選後啟用軌道馬達推桿，可調 `Reverse`（反轉）、`Motor Cogs`（推桿數 `1–16`）、`Motor Freq`（循環頻率 `0.1–5.0`）
  - 快捷動作按鈕：`Higher +0.5m [H]`、`Lower -0.5m [L]`、`Match Height [M]`（終點對齊起點高度）、**`Extend [E]`**（自動從終點順向延伸 `4m` 並下降 `1m` 建立下一段相連軌道）
- **球／箱子產生器（`BallGenerator` / `BoxGenerator`）**：
  - `Position`：產生位置 `(X, Y, Z)`
  - `Turned On`：開關產生器
  - `Unlimited` / `Count`：無限產生或指定總數量（`1–500`）
  - `Sec / Item`：每隔幾秒產生一顆（`0.08s – 4.0s`）
  - `Item Size`：半徑／尺寸（`0.12m – 0.90m`，建議一般 `1.2m–1.4m` 軌道配 `0.25m` 彈珠最滑順）
  - `Color Mode`：`Fixed Color`（固定色）、`Random Color`（隨機 7 色）、`Size-Mapped`（依尺寸配對顏色）
  - **7 色色塊按鈕**：一鍵切換 `red`、`orange`、`yellow`、`green`、`blue`、`white`、`purple`
- **階梯／垂直升降機（`StairLifter` / `VerticalLifter`）**：
  - `Position`、`Steps`（階數 `2–16`）、`Step Height`（階高 `0.2–2.0m`）、`Rotation (deg)`（旋轉角度 `-180°` ～ `+180°`）
- **殺手（`Killer`）與機關（`Contraption`）**：
  - `Position`、複製 `[C]`、刪除 `[Del]`

---

## 6. 自訂 2D 軌道截面（Track Profile Canvas）

切換至右下 **`Track Profile Canvas`** 分頁，即可客製化軌道的 2D 橫截面形狀（支援連續與不連續線段）：

### 6.1 使用內建預設截面（`Presets [OTD]`）
下拉選單內建 6 組常用截面（程式底層另含 16 組樣本）：
- **Standard-U (Closed)**：`10,0,4,2,0,2,0,8,0,8,0,10,4`（標準封閉 U 槽，推薦日常使用）
- **Discontinuous Size-Sorter**：`10,0,2,2,0,8,0,10,2`（無底板篩球軌，小球從中央掉出、大球繼續滾動）
- **Wide-U Chute**、**V-Groove**、**Dual-Rail**、**High-Walled-U**

### 6.2 手繪與套用自訂截面
1. 點擊 **`Clear Segments`** 清空畫布（或在現有截面疊加）。
2. 在藍色格網畫布上**左鍵點第一下**定線段起點（出現綠點）、**左鍵點第二下**即畫出一條截面線段；重複點擊可繪製任意連續或不連續折線。
3. 常用操作按鈕：
   - **`Invert [OTI]`**：左右鏡像反轉截面（`x' = G - x`）。
   - **`Capture [OTC]`**：先選取一條既有軌道，按此鈕可將該軌道的截面複製進畫布修改。
   - **`Apply [OTA]`**：將畫布中的截面套用到目前選取的軌道（並設為之後新拉軌道的預設截面）。
   - **`Export Track STL [OTL]`**：將選取的軌道轉成 ASCII STL 複製到系統剪貼簿。

> **截面格式小提醒**：格式為 `網格尺度, x0,y0,x1,y1, x2,y2,x3,y3, ...`。每個線段需要 **4 個數字**，因此封閉 U 型槽（左壁＋底板＋右壁＝3 線段）一定是 **13 個數字**；若只有 9 個數字代表缺少底板，球會從中間掉下去！

---

## 7. 機關腳本編輯器（Contraption DSL Editor）

切換至右下 **`Contraption DSL Editor`** 分頁，可用純文字腳本撰寫自訂運動機關與觸發器：

### 7.1 操作方式
- 在文字框內直接輸入或修改腳本，下方會**即時顯示驗證結果**：
  - 綠字 `DSL valid (vertices=...)`：語法與安全邊界通過，點 **`Spawn / Apply DSL [P]`** 即可生成進場景。
  - 紅字 `DSL errors`：逐行標示行號與錯誤原因（如未寫 `contraption` 開頭、無效顏色、`rekindlecount > 1000` 等）。
- **`Paste Clipboard [OPI]`**：直接從剪貼簿貼上機關腳本並生成。
- **`Copy DSL [OPE]`**：複製目前選取的機關（或編輯框內容）至剪貼簿。

### 7.2 常用語法速查
| 關鍵字 | 用途與範例 |
| :--- | :--- |
| `contraption` | 必須位於第一行 |
| `name` | 零件名稱（同一機關內不可重複），例：`armlifter` |
| `type` | `track`（預設實體）或 `trigger`（無碰撞感測區） |
| `activationmethod` | `autostart`（預設自動執行）或 `trigger`（等待觸發） |
| `shape` | `0,0 to 5,1`（2 點矩形，省略 Z 預設 0）、`p1 to p2 to p3`（3 點三角）、`p1 to p2 to p3 to p4`（4 點四邊形） |
| `triggerthisname` | 觸發後要啟動的目標零件名稱 |
| `triggeredby` | 觸發條件篩選，支援 `ball`、`box`、`contraption` 與 7 色組合（如 `white ball, red box`） |
| `movement` | 依序執行的運動指令：`slide`（`direction>` `speed>` `distance>`）、`rotate`（`origin>` `axis>` `angle>` `rotationspeed>`）、`pause`（`time>`）、`rekindle`（`rekindlecount>`，上限 `1000`） |

### 7.3 可直接複製貼上測試的範例（白色球觸發撥板）
```text
contraption
name
whitebumper
activationmethod
trigger
shape
0,0 to 1,0,1
movement
slide
direction>north
speed>5
distance>1
slide
direction>south
speed>5
distance>1

name
trigger-whitebumper
type
trigger
shape
0.2,0.2,0.5 to 0.8,0.8,0.5
triggerthisname
whitebumper
triggeredby
white ball
```

---

## 8. 內建 15 組範例場景導覽

在頂部 `Top Transport HUD` 的 **`Sample`** 下拉選單可直接切換以下 15 組內建場景／機關：

| 範例名稱 | 展示重點 |
| :--- | :--- |
| `Studio Showcase` | 預設展示：7 色彈珠沿封閉 U 型槽軌與護牆滾動＋後方箱子沿輸送帶爬坡 |
| `Y-full-scene.txt` | 變寬軌道（`1.0m → 2.5m`）搭配曲軌馬達推桿 |
| `MRMscene.txt` | 斜坡軌道銜接爬坡輸送帶與箱子／彈珠連續流 |
| `GT-01_ball-sorter.txt` | 白色球顏色過濾觸發器＋線性滑動分流板 |
| `GT-02_box-flipper.txt` | 紅色箱子觸發器＋翻轉撥片 |
| `GT-03_ferris-wheel.txt` | 旋轉臂＋`rekindle` 自動再生摩天輪 |
| `GT-04_bullet-puncher.txt` | 高速往復推桿（CCD 防穿透） |
| `GT-05_ball-color-sorter.txt` | 緊湊旋轉翻板分色器 |
| `GT-06_rotating-feeder.txt` | 十字旋轉定量供球器（含 `pause` 節奏） |
| `GT-07_paddle-sorter.txt` | 高速彈珠撥板分流器 |
| `GT-08_drop-bottom-sorter.txt` | 抽底板下落分流機關 |
| `GT-09_bucket-chain.txt` | 多段平移＋旋轉路徑＋`rekindle` 連續桶鏈 |
| `GT-10_batch-releaser.txt` | 多觸發器聯動批次釋放機關 |
| `GT-12_nested-lifter.txt` | 巢狀方形多級接力升降機 |
| `GT-14_pinball.txt` | 彈珠台高彈性緩衝器（`0.90` 反彈）與快速擊球柱塞 |

---

## 9. 剪貼簿分享、STL 匯出與 Blender 橋接

### 9.1 透過剪貼簿即時分享場景與機關
切換至右下 **`Graphics Settings`** 分頁（或 `Contraption DSL Editor` / `Track Profile Canvas`）：
- **匯出整個場景（`Export Scene [OSE]`）**：將目前場景編碼為 `beginscene|...|endscene` 純文字存入剪貼簿，可直接貼到筆記本保存或傳給他人。
- **匯入場景（`Import Scene [OSI]`）**：先將場景純文字複製到剪貼簿，按此鈕即可載入。
- **匯出軌道 STL（`Export Track STL [OTL]`）**：選取軌道後點擊，即可將 ASCII STL 存入剪貼簿供 Blender／SketchUp 匯入。

### 9.2 搭配 Blender 建模與渲染
專案內附輕量輔助外掛 `/home/test/MRM/tools/blender_bridge/mrm_blender_bridge.py`（說明見 `tools/blender_bridge/README.md`）：
- **比例對齊**：Blender 中的 **`1 公尺` = MRM `1 格網單位`**。
- **無縫對接秘訣**：在 Blender 建模要與 MRM 軌道銜接的零件時，請將接點做成 **`1m × 1m`** 截面並對齊偶數整數座標。
- 在 Blender 安裝該外掛後，可於側邊欄 `MRM Bridge` 一鍵匯出正確軸向與尺度的 `.stl`，或將 `.mrm` 軌道匯入 Blender 以 Cycles / Eevee 進行高品質離線渲染。

---

## 10. 完整鍵盤快捷鍵總表

> 注意：當滑鼠焦點位於文字輸入框（如 DSL 編輯器或數字輸入）時，單鍵快捷鍵會自動暫停以免干擾打字；點擊 3D 視窗即可恢復。

| 分類 | 按鍵 | 功能 |
| :--- | :---: | :--- |
| **模擬控制** | `Space` | 播放／暫停物理模擬 |
| | `Backspace` | 重置目前場景至初始狀態 |
| | `Del` | 有選取物件時刪除該物件；未選取時清除所有移動中的球／箱 |
| | `Ctrl+Z` / `Ctrl+Y` | 復原（Undo）／ 重做（Redo） |
| **建造與選取工具** | `S` | 選取工具（`Select`） |
| | `D` | 取消選取（`Deselect`） |
| | `T` | 繪製靜止軌道（`Track`） |
| | `Y` | 繪製輸送帶（`Treadmill`） |
| | `B` | 放置球產生器（`Ball Generator`） |
| | `X` | 放置箱子產生器（`Box Generator`） |
| | `K` | 放置殺手（`Killer`） |
| | `R` | 放置階梯升降機（`Stairstep Lifter`） |
| | `V` | 放置垂直升降機（`Vertical Lifter`） |
| **繪軌與物件微調** | `H` / `L` | 升高 `+0.5m` ／ 降低 `-0.5m`（拉軌時調高度；選取時調物件高度） |
| | `M` | 拉軌途中將終點高度對齊起點高度（`Match Height`） |
| | `W` | 切換選中軌道／輸送帶的左右護牆（`Side Walls`） |
| | `C` | 在原物件正上方 `+1.0m` 複製（`Duplicate Above`） |
| | `←` `→` `↑` `↓` | 水平平移選中物件 `±0.5m` |
| | `Esc` | 取消／結束目前的連續軌道繪製 |
| **面板按鈕快捷（對應白底徽章）** | `P` / `OPI` / `OPE` | 機關生成／貼上剪貼簿 DSL／複製 DSL |
| | `OTD` / `OTC` / `OTA` / `OTI` / `OTL` | 截面預設／擷取／套用／鏡像／匯出軌道 STL |
| | `OSE` / `OSI` | 剪貼簿匯出／匯入整個場景 |
| | `OGF` / `OGV` / `OGS` | 全螢幕／VSync／FPS 顯示（不與 `S` 選取衝突） |

---

## 11. 常見問題排解（FAQ）

1. **為什麼按鍵盤快捷鍵（如 `T`、`H`、`Space`）沒有反應？**
   - 請確認游標焦點不在右側文字輸入框（如 `Contraption DSL Editor`）內；在中央 3D 畫面空白處按一下右鍵微轉視角或取消輸入焦點即可恢復熱鍵。
2. **為什麼我拉出來的軌道，球沒有沿軌道滾動而是從底部掉下去？**
   - 請打開右下 `Track Profile Canvas` 確認目前截面不是 `Discontinuous Size-Sorter`（無底板篩球軌）；切回 **`Standard-U (Closed)`**（`10,0,4,2,0,2,0,8,0,8,0,10,4`）並按 **`Apply [OTA]`** 即可。
   - 若球從轉彎處飛出，請選取軌道按 **`W`** 開啟左右護牆（`Side Walls`），或加大 `Start Width` / `Finish Width`、減小產生器的 `Item Size`（推薦 `0.25m`）。
3. **為什麼在終端機執行 `mrm --ui` 沒有彈出視窗？**
   - 請確認該終端機已設定桌面顯示變數：執行 `DISPLAY=:0 XAUTHORITY=/home/test/.Xauthority /home/test/MRM/build/src/app/mrm --ui`，並檢查輸出是否顯示 `UI active: driver=x11 gpu=... gpu_window=true`。
4. **畫面字體太小或太大怎麼辦？**
   - 切到右下 **`Graphics Settings`** 分頁，拖曳 **`UI Scale`** 滑桿（`0.8x` ～ `1.5x`）即可即時縮放整體介面字體。
5. **想自己改程式碼後重新編譯怎麼做？**
   - 執行 `PATH="$HOME/.local/bin:$PATH" cmake --build /home/test/MRM/build -j` 即可快速增量重編，並可用 `ctest --test-dir /home/test/MRM/build --output-on-failure` 跑完全部 7 套自動化回歸測試。
