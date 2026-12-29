# Marble Run Maker（MRM）重構專案：技術規格與系統架構文件

> **文件性質**：人類閱讀版 — 系統架構、核心子系統設計、資料格式、DSL 語法、物理契約與驗收標準  
> **建立日期**：2026-12-13  
> **架構定案**：C++20 獨立應用程式（Jolt Physics + SDL3 + bgfx + Dear ImGui）+ Blender 外部橋接

---

## 1. 系統總覽與架構分層

### 1.1 核心設計原則
1. **單一權威物理狀態**：所有球、箱子、軌道、輸送帶與機關皆由 Jolt Physics 維護 6-DOF 權威狀態，不混用第二套軌道物理求解器。
2. **表現層與模擬層解耦**：Render Mesh（高細節）與 Collision Mesh（編譯後之 `MeshShape` / `CompoundShape`）分離；UI 與渲染僅讀取模擬快照。
3. **確定性與安全隔離**：固定物理步長、延遲語意事件佇列、安全受限的純資料 Parser。
4. **雙層資料模型**：內部與正式存檔採用版本化 `.mrm` Scene IR；舊版純文字格式與 Contraption DSL 經由獨立轉換層匯入，不污染內部資料結構。

### 1.2 系統分層架構圖

```mermaid
flowchart TD
    UI["編輯器與介面層 (SDL3 + Dear ImGui)"]
    RND["即時渲染層 (bgfx + GPU Instancing)"]
    CMD["編輯命令與 Undo/Redo 層"]
    IR["正規化場景模型 (Normalized Scene IR / .mrm)"]
    IO["相容匯入與資產橋接 (Legacy MRM / DSL / Clipboard / STL / glTF)"]
    GEO["幾何編譯層 (Spline Sweep + Convex Decomposition)"]
    PHY["統一物理模擬核心 (Jolt Physics 6-DOF)"]
    EVT["執行緒安全延遲語意事件佇列 (Trigger / Killer / Rekindle)"]
    VM["機關運動狀態機 (Contraption Movement VM)"]

    UI --> CMD
    IO --> IR
    CMD --> IR
    IR --> GEO
    IR --> RND
    GEO --> RND
    GEO --> PHY
    PHY --> EVT
    EVT --> VM
    VM --> PHY
    VM --> IR
    PHY --> RND
```

### 1.3 推薦技術堆疊與授權

| 層級 | 選用元件 | 用途 | 授權 |
| :--- | :--- | :--- | :--- |
| 語言與建置 | **C++20 / CMake ≥ 3.20** | 核心系統與跨平台建置 | — |
| 物理模擬 | **Jolt Physics** | 多執行緒 6-DOF 剛體、CCD、Sensor、輸送帶接觸速度 | MIT |
| 視窗與輸入 | **SDL3** | 視窗管理、滑鼠鍵盤輸入、剪貼簿、跨平台事件 | zlib |
| 渲染抽象 | **bgfx** | 跨平台繪圖後端（OpenGL / Vulkan / Metal / D3D） | BSD-2-Clause |
| 工具介面 | **Dear ImGui** | 屬性面板、腳本編輯器、熱鍵提示、效能監控 | MIT |
| 凸分解 | **V-HACD 或 CoACD** | 將匯入之複雜凹面 STL 轉為 `CompoundShape` | BSD / MIT |
| 3D 資產交換 | **自訂 STL + cgltf / tinygltf** | STL 匯入／剪貼簿匯出、glTF 外部模型載入 | MIT |

---

## 2. 功能模組技術規格

### 2.1 球與箱子產生器（Generators）
- **共同參數**：世界座標 `position`、開關 `turned_on`、模式 `unlimited` 或固定上限 `generate_count`、產生週期 `seconds_per_item`、物件半徑／邊長 `size`、顏色策略（固定色、隨機色、依尺寸對應色）。
- **箱子規格**：預設支援 5 種尺寸與 7 種顏色（紅、橙、黃、綠、藍、白、紫等，需與 Trigger 顏色名稱一致）。
- **語意標籤（UserData）**：每個動態剛體附帶輕量 metadata（`entity_id`、`kind: ball|box`、`color_id`、`size_class`），供 `ContactListener` 以 O(1) 查詢。

### 2.2 軌道與輸送帶（Tracks & Conveyors）
- **資料結構**：
  - `start_pos`、`finish_pos`（3D 座標）
  - `start_width`、`finish_width`（寬度可沿路徑線性或平滑插值）
  - `start_orientation`、`finish_orientation`（`horizontal` / `vertical` 切線約束）
  - `sections`（路徑細分段數：數值小呈現 Rough 剛硬折線，數值大呈現 Smooth 曲線；支援水平與垂直方向平滑控制）
  - `cross_section`（2D 截面定義）
  - `kind`：`track`（靜止低摩擦）或 `treadmill`（輸送帶，含切線速度與方向）
  - `walls`：獨立附掛之左右護牆實體（可單獨刪除、複製堆疊加高）
  - `motor`：選用附掛馬達（`enabled`、`reversed`、`cogs` 並列數、`frequency` 頻率）
- **端點拓撲與操作**：
  - 每段軌道維護 `start_endcap` 與 `finish_endcap`；游標移至既有端點時自動吸附其位置、高度、寬度與朝向（Endcap auto-connect）。
  - 選取接合端點時，調整高度（`H`/`L`）或寬度會同步更新相連的兩段軌道；選取軌道後按 `A`（起點）或 `Z`（終點）則僅獨立修改單側端點。

### 2.3 自訂 2D 軌道截面幾何規範（Track Profiles）
- **語法格式**：`G, x0,y0, x1,y1, x2,y2, x3,y3, ...`
  - 第一個數值 `G` 為 2D 網格基準尺度（例如 `10` 代表 `10×10` 網格，允許任意正數以達高精度或特殊縮放效果）。
  - 後續每 4 個數值 `(x_a, y_a, x_b, y_b)` 定義一條 2D 線段，天然支援**不連續截面**（例如去底板篩球軌道 `10,0,2,2,0,8,0,10,2`）。
- **3D 掃掠演算法（Spline Sweep）**：
  1. 由起終點位置與朝向建構 3D 三次 Hermite／Bezier 曲線，依 `sections` 取樣產生 `sections + 1` 個局部標架（Parallel Transport / Up-aligned Frenet frame，避免垂直急彎翻轉）。
  2. 在每一取樣點依 `t ∈ [0, 1]` 插值 `width(t)`，將 2D 截面線段正規化至 `[-0.5, 0.5] × [0, 1]` 後依 `width(t)` 縮放並映射至世界座標。
  3. 連線相鄰截面形成四邊形／三角形帶（Quad/Triangle strips）。
  4. **碰撞厚度化**：針對物理碰撞網格，將 0 厚度線段沿法線擠出微小厚度（如 `0.03–0.05` 單位）或使用雙面網格，防止高速球卡入或穿透。
- **截面管理操作**：擷取選取軌道截面（Capture）、套用至選取軌道（Apply）、鏡像反轉（Invert：`x' = G - x`）、顯示數十組內建範例截面。

### 2.4 馬達、階梯升降機與垂直升降機
- **軌道馬達（Motors）**：依軌道中心線曲線參數 `t` 週期性驅動多排推桿（`cogs`）沿切線移動並循環回繞，屬 Kinematic 剛體，可直接抬升或減速控制球與箱子。
- **Stairstep Lifter**：參數化 `width`、`steps`、`step_height`、`rotation`，由交替上下往復運動的階梯板（Kinematic）將大批彈珠逐階抬升。
- **Vertical Lifter**：參數化 `width`、`steps`、`step_spacing`、`frequency`、`dump_direction`，以垂直循環承板抬升並於頂端指定方向傾倒。

---

## 3. 統一物理模擬引擎設計（Jolt Physics）

### 3.1 剛體分類與 Object Layer 配置

| 物件類別 | Jolt Body 類型 | 碰撞形狀（Shape） | 備註 |
| :--- | :--- | :--- | :--- |
| 球（Marble） | `Dynamic` | `SphereShape` | 啟用 `LinearCast` CCD |
| 箱子（Box） | `Dynamic` | `BoxShape` | 視速度啟用 CCD |
| 靜態軌道／護牆／靜止機關 | `Static` | `MeshShape`（薄壁加厚） | 高精度靜態碰撞 |
| 輸送帶（Conveyor） | `Static` 或 `Kinematic` | `MeshShape` | 透過 `ContactSettings.mRelativeLinearSurfaceVelocity` 提供切線推進力 |
| 移動機關／馬達／升降機 | `Kinematic` | 簡單矩形用 `BoxShape`；複雜凹面 STL 經凸分解為 `CompoundShape` | 以 `MoveKinematic(pos, rot, dt)` 驅動，保留正確線／角速度傳遞 |
| 觸發器（Trigger） | `Kinematic`（`mIsSensor = true`） | `BoxShape` / `ConvexHullShape` | 使用 Kinematic Sensor 確保可偵測含休眠狀態之動態物體 |
| 殺手（Killer） | `Static` / `Kinematic`（`mIsSensor = true`） | `BoxShape` / `MeshShape` | 命中後寫入延遲刪除事件 |

### 3.2 執行緒安全延遲語意事件管線
因 Jolt 的 `ContactListener::OnContactAdded` / `OnContactPersisted` 會在多執行緒物理步進期間執行且鎖定 Body，**嚴禁在回呼中直接增刪剛體或改寫場景**。規定執行流如下：

1. **物理步進期間（Multi-threaded）**：
   - 若接觸面為輸送帶，於 `OnContactAdded` / `OnContactPersisted` 計算局部切線方向並寫入 `ioSettings.mRelativeLinearSurfaceVelocity`。
   - 若任一方為 Sensor（Trigger / Killer），檢查另一方 UserData 是否符合 `triggeredby`（支援 `ball`、`box`、指定顏色、`contraption`），符合則將不可變事件 `{tick, sensor_id, other_id, event_type}` 推入 Lock-free／Mutex 保護的 `DeferredEventQueue`。
2. **步進結束後（Main Simulation Thread）**：
   - 將事件佇列依 `(sensor_id, other_id, event_type)` 進行確定性排序並去重。
   - 依序分派：Killer 事件移除動態剛體並歸還物件池；Trigger 事件啟動對應名稱之 Contraption 運動狀態機；超過世界邊界（如 `y < world_kill_y`）之動態物件統一回收。

### 3.3 幾何編譯層（Geometry Compiler）
- **雙網格分離**：每個外部 STL 物件或機關同時保存 `RenderMesh` 與 `CollisionProxy`。
- **靜態 vs 動態分流**：靜態無運動機關可編譯為 `MeshShape`；凡帶有 `movement` 的複雜多面體（如螺旋升降機、彈珠緩衝器）必須執行凸分解（Convex Decomposition）產出多個凸包組合成 `CompoundShape`，避免 Jolt 動態 `MeshShape` 缺乏內外部體積感與無法正確 mesh-to-mesh 碰撞的限制。

### 3.4 確定性與效能目標
- **固定時間步長**：預設 `dt = 1/60s`（或 `1/120s` 搭配 2–4 collision steps 以提升高速機構精準度）。
- **確定性條件**：編譯 Jolt 時啟用 `CROSS_PLATFORM_DETERMINISTIC`，嚴格維持固定的 Body 建立順序、事件排序與隨機產生器（PRNG）seed。
- **效能基準**：1,500 顆活躍球為日常順暢目標（≥ 60 FPS）；5,000 顆球（含堆疊與高密度接觸）為壓力測試門檻。

---

## 4. Contraption DSL 與運動狀態機規格

### 4.1 原站 DSL 核心語法對照
機關由一個或多個具名零件（Part）組成，首行固定為 `contraption`（註：原站機關本地座標為 **Z 軸向上**，而場景世界座標為 **Y 軸向上**，匯入器須執行一致的座標軸映射轉換）：

| 關鍵字 | 語法範例 | 說明 |
| :--- | :--- | :--- |
| `name` | `armlifter` | 零件識別名，供 `triggerthisname` 參照 |
| `type` | `track`（預設）/ `trigger` | 實體碰撞件或無質量感測區 |
| `activationmethod` | `autostart`（預設）/ `trigger` | 自動執行或等待觸發 |
| `shape` | `0,0 to 5,1`（2 點矩形）<br>`p1 to p2 to p3`（3 點三角，STL）<br>`p1 to p2 to p3 to p4`（4 點四邊形） | 省略 Z 座標時預設 `z = 0`；可多行疊加 |
| `triggerthisname` | `armlifter` | 觸發目標零件名稱 |
| `triggeredby` | `red ball, yellow ball, orange box, contraption` | 預設 `ball, box`（任意顏色） |
| `movement` | 依序排列指令清單 | 驅動零件之序列狀態機 |
| `slide` | `direction>up`（或 `down`/`north`/`south`/`east`/`west` 或向量 `0,0,1`）<br>`speed>25`、`distance>1.5` | 等速線性平移 |
| `rotate` | `origin>5,0,0`、`axis>0,1,0`、`angle>-360`、`rotationspeed>2` | 繞指定原點與軸向量旋轉 |
| `pause` | `time>0.25` | 暫停指定秒數 |
| `rekindle` | `rekindlecount>34` | 執行到此節點時，在初始狀態複製一個新實例加入模擬（最多再生 N 次） |
| 進階旗標 | 一次性動作（onetime）、結尾歸位／銷毀／原地延續 | 支援如彈珠台固定傾斜 20° 或循環重製 |

### 4.2 運動狀態機執行語意
- 每個具 `movement` 的零件實例持有 `{pc (指令索引), elapsed/progress, state (IDLE|RUNNING|PAUSED|FINISHED), rekindled_so_far}`。
- `activationmethod: trigger` 之零件初始為 `IDLE`，收到觸發事件後轉為 `RUNNING`（執行中重複觸發預設忽略或依選項排隊），跑完指令序列後回到 `IDLE` 等待下次觸發。
- `rekindle` 節點在該實例首次通過時，若整個來源群組尚未達到 `rekindlecount`，於下一模擬步生成一個全新複製實例（位於初始姿態、從指令 0 啟動），原實例繼續執行後續指令（如摩天輪先轉 10° → rekindle 34 次 → 轉完剩餘 350°）。

---

## 5. 雙層場景格式與安全性規範

### 5.1 正規化正式格式（`.mrm`）
- 採版本化 JSON（`.mrm.json` / `.mrm`）為人類可讀與版控主格式，並支援同結構二進位快取（`.mrmb`）供大型 STL 場景秒開：
  - `format_version`（語意版本號）
  - `metadata`（名稱、作者、建立時間、世界參數、PRNG seed）
  - `objects[]`（UUID、type、transform、geometry/profile、physics material、generator/motor/lifter/trigger/contraption AST）
  - `groups`（`1`–`9` 對應 UUID 清單）
  - `cameras`（`maincamera` + 多組 `customcamera`）
  - `assets`（內嵌或外部參照之 STL/glTF 網格與雜湊）

### 5.2 舊版格式與剪貼簿相容層
- **轉換管線**：`Legacy Text / Contraption DSL` → `Parser + Strict Validator` → `Normalized Scene IR (.mrm)` → `Geometry Compiler & Jolt`。
- 完整支援解析原站 `beginscene|object:track;...|object:contraption;buildstring:...^...;...|endscene` 與剪貼簿即時貼上／匯出。
- **Parser 安全防護邊界**：
  - 單次匯入文字大小上限（如 16 MB）。
  - 物件總數上限（如 50,000）、單一機關頂點數上限、`rekindlecount` 上限（如 1,000）。
  - 所有數值嚴格驗證 `std::isfinite`（拒絕 `NaN`/`Infinity`）與合法範圍。
  - 純資料解析，絕不呼叫任何外部程式、系統指令或動態腳本直譯器。

---

## 6. 外部 3D 軟體橋接（Blender / SketchUp）

- **比例與座標對齊**：維持原站約定 **1 公尺（Blender/SketchUp）= 1 格網單位（MRM）**；若要與 MRM 軌道無縫對接，外部模型接點建議採用 `1m × 1m` 截面並落在偶數整數座標。
- **STL 匯入與匯出**：
  - 匯入：讀取 ASCII/Binary STL，自動正規化法線與尺度，經幾何編譯層產生碰撞代理，並可直接在 UI 附加 `movement` 與 `trigger`。
  - 匯出：支援將選取軌道／輸送帶轉為 ASCII STL 寫入剪貼簿（對應原站 `OTL`）或匯出 `.stl` 檔案。
- **Blender 輕量伴隨外掛（非核心依賴）**：提供一鍵匯出選取物件（自動套用縮放與軸向轉換為 `.stl`/`.gltf`），以及將 `.mrm` 軌道匯入 Blender 進行 Cycles/Eevee 離線渲染之輔助腳本。

---

## 7. 快捷鍵衝突修正與驗收測試矩陣

### 7.1 快捷鍵衝突修正
原站 Help 文件中 `S` 同時指派給主選單 `Select...` 與 Graphics Options 的 `Show/Hide FPS`。重建時明確採用「階層情境前綴鍵（Chord）」與唯一鍵位設計：
- 頂層建造／編輯：`B`、`X`、`K`、`T`、`Y`、`R`、`V`、`P`、`C`、`S`（選取）、`D`（取消選取）、`G`（群組）、`O`（選項前綴）。
- 圖形選項置於 `OG*` 子層（如 `OGF` 全螢幕、`OGV` VSync、`OGS` 顯示 FPS），徹底消除與頂層 `S` 的衝突，並提供鍵位自訂。

### 7.2 自動化 Golden Tests 驗收清單
將官網 12 類 Database 機關與代表性場景納入無頭自動化回歸測試（Headless Simulation Tests），每項須通過「解析成功、拓撲正確、無穿模／卡死、觸發準確、固定 seed 可重播、存檔重載一致」：

| 編號 | 官方範例 | 核心驗證能力 |
| :---: | :--- | :--- |
| GT-01 | `ball-sorter` | 白色球顏色過濾 Trigger + 線性滑動撥板 |
| GT-02 | `box-flipper` | 箱子顏色過濾 Trigger + 翻轉撥片 |
| GT-03 | `ferris-wheel` | 旋轉 + `rekindlecount` 週期再生完整圓周 |
| GT-04 | `bullet-puncher` | 高速往復推桿 + CCD 防穿透 |
| GT-05 | `ball-color-sorter` | 旋轉翻板分色 + 緊湊空間碰撞 |
| GT-06 | `rotating-feeder` | 十字旋轉 + `pause` 定時定量供球 |
| GT-07 | `paddle-sorter` | 高速球觸發反應延遲與撥板命中率 |
| GT-08 | `drop-bottom-sorter` | 抽底板掉落分流機制 |
| GT-09 | `bucket-chain` | 多段平移＋旋轉路徑 + `rekindle` 連續桶鏈 |
| GT-10 | `batch-releaser` | 多觸發器聯動（`tilter` + `thelowerblocker`）批次釋放 |
| GT-11 | `paddle-box-chain` | 箱子觸發串接（`MRMscene.txt` 連鎖臂式升降機） |
| GT-12 | `nested-lifter` | 巢狀方形升降機多級接力傳球 |
| GT-13 | `Y-full-scene` | 不連續自訂 2D 截面、變寬軌道與曲線軌道馬達 |
| GT-14 | `spiral-lifter` + `pinball` | STL 匯入、Convex Decomposition、1,500 球壓測與高速彈珠碰撞 |
