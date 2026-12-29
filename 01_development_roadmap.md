# Marble Run Maker（MRM）重構專案：開發歷程與執行路線圖

> **文件性質**：人類閱讀版 — 專案背景、調研紀錄、架構決策歷程（ADR）、分期開發路線與風險控管  
> **建立日期**：2026-12-13  
> **參與評審**：Antigravity（主架構與網站全量調研）× Codex（獨立審查與交叉技術評議）  
> **目標參照**：`https://marblerunmaker.com/` 全站所示之完整產品功能

---

## 1. 專案緣起與前期調研紀錄

### 1.1 專案背景
本專案目標為從零重新建構 `https://marblerunmaker.com/` 所展示的 **Marble Run Maker（MRM）** 全部與完整功能。在正式投入實作前（工作區目前已有一個最小 C++20/CMake 啟動骨架 `~/maeble_run_maker`），團隊先針對目標網站進行全量資料盤點，並評估最核心的路線抉擇：**以 C++ 打造獨立應用程式，或建構在 Blender 之上**。

### 1.2 全站資料盤點摘要（2026-12-13）
我們對 `https://marblerunmaker.com/` 執行完整爬讀與原始範例檔解析，涵蓋：
- **59 個網站頁面**：首頁總覽、Ball、Box、Track（繪製、對齊、加牆、端點吸附與聯動調整、截面建立／修改／反轉／範例、3D 匯出）、Killer、Motor、Smooth/Rough、Stairstep Lifter、Vertical Lifter、Copy、Contraption（Scripting、Rekindle、Spiral Lifter、Pinball Bumper、Loop-de-loop、Database）、Camera、Help、Options、Samples。
- **41 個站內資源檔**：包含實際的場景檔（`MRMscene.txt`、`Y-full-scene.txt`）與多份官方機關腳本（`ferris-wheel-contraption.txt`、`batch-releaser-contraption.txt`、`bucket-chain-contraption.txt`、`ball-sorter-contraption.txt`、`nested-lifter-contraption.txt` 等）。

**關鍵盤點發現**：
1. 網站本身是文件與範例展示庫，並非線上編輯器；真正要重建的是其背後即時互動的 3D 物理彈珠沙盒軟體。
2. 網站部分頁面並不完整（如 Killer 頁面僅有標題、Graphics Help 殘留 `Text here.` 佔位文字、主選單與 Graphics Help 的 `S` 快捷鍵互相衝突），因此規格必須同時從範例場景檔與腳本檔反推補齊。
3. 官方螺旋升降機範例明確展現 **60 個產生器同時運作、場景內達 1,500+ 顆動態球** 的實戰負載，確認效能門檻絕非玩具等級。

---

## 2. 雙 AI 架構辯論與重大決策紀錄（ADR）

Antigravity 與 Codex 先各自完成獨立分析，接著針對三個核心分歧點進行第二輪技術討論並收斂成最終共識：

### ADR-001：核心平台選型 — 採用 C++20 獨立軟體，Blender 作為外部橋接
- **背景**：需決定核心系統要寫成獨立 C++ 程式，還是作為 Blender Add-on。
- **爭議點**：Blender 現成具備 3D Viewport、Geometry Nodes、Undo/Redo、Cycles/Eevee 渲染與 STL 流程，初期原型只要 1–2 個月；C++ 獨立開發初期成本明顯較高。
- **決策**：**採用 C++20 獨立應用程式**，將 Blender 定位為**外部複雜幾何建模與離線渲染夥伴（透過 STL/glTF 互通）**。
- **關鍵理由**：
  1. Blender 剛體系統以「有限影格快取／烘焙」為設計前提，無法穩定支撐無限運行的即時物理沙盒、執行期動態生成／銷毀上千顆球與 `rekindle` 動態複製機關。
  2. `bpy` 缺乏原生 Bullet 逐步接觸事件回呼，難以高頻精準實作顏色／物件類型／機關觸發器（`triggeredby`）。
  3. Marble Run Maker 核心魅力之一是左手單鍵高速建造 UX，在 Blender 龐大 UI 與鍵位中必然衝突，且對非 Blender 使用者門檻過高。
  4. 發布調用 `bpy` 的 Add-on 須面對 GPL 相容授權限制與 Blender 大版本 API 變動風險。
- **例外切換條件**：僅當未來產品定位轉為「給 Blender 藝術家使用、以離線渲染為主、不需要千球即時互動與獨立分發」時，才改走 Blender-first。

### ADR-002：物理模擬架構 — 由「混合雙求解器」收斂為「Jolt 統一 6-DOF 剛體＋三層輔助」
- **初期分歧**：
  - Codex 初版提出「混合模型」（球在軌道上走軌道導向 1D/曲線求解器，脫軌後切換到一般剛體求解器）。
  - Antigravity 指出原版玩法高度依賴全程 6-DOF 剛體互動（高速球衝出未傾斜彎道、無底板不連續截面純靠幾何篩球、箱子在軌道與輸送帶翻滾堆疊、螺旋升降機與高速彈珠緩衝器碰撞），雙求解器狀態切換會帶來大量跳變與邊界 bug。
- **最終共識**：
  - **取消雙求解器狀態切換**，全面以 **Jolt Physics** 維護唯一的 6-DOF 權威物理狀態。
  - 同時採納 Codex 提出的關鍵工程補強，建立三層外圍機制：
    1. **幾何編譯層**：靜態軌道用 `MeshShape`；移動中的複雜凹面機關經 Convex Decomposition 編譯為 `CompoundShape`，並分離 Render Mesh 與 Collision Mesh。
    2. **執行緒安全延遲事件佇列**：`ContactListener` 只在多執行緒步進中紀錄事件，待 `PhysicsSystem::Update()` 結束後由主模擬執行緒依確定順序執行 Trigger、Killer 與 Rekindle。
    3. **Sensor 與 CCD 邊界保護**：Trigger 採用 Kinematic Sensor 避免漏測睡眠物件；高速球啟用 `LinearCast` CCD，高速旋轉長桿搭配較高 collision steps 與 convex proxy。

### ADR-003：場景與腳本格式 — 採「新版版本化 `.mrm` IR + 舊版相容匯入」雙層策略
- **初期分歧**：Codex 建議捨棄原站脆弱的 `|` 與 `^` 分隔字串改用版本化格式；Antigravity 強調原站 12 類官方機關與剪貼簿即時分享體驗是極佳的驗收資產與產品特色。
- **最終共識**：
  - 內部與正式存檔採用**版本化結構格式 `.mrm`**（JSON 可讀版 + 選用二進位快取）。
  - 同步建置**安全受限的舊版 `MRMscene`／Contraption DSL 匯入器與剪貼簿分享層**，使官網 12 類機關與範例場景直接成為自動化 Golden Tests。

### ADR-004：圖形與介面技術棧收斂
- **最終共識**：定案為 **C++20 + CMake + Jolt Physics + SDL3 + bgfx + Dear ImGui + STL/glTF I/O**，避免同時維護 OpenGL 與 bgfx 雙抽象層；初期可在 Windows/Linux 以 bgfx 的 OpenGL/Vulkan 後端開發，並天然保留 macOS Metal 支援路徑。

---

## 3. 分階段開發路線圖（Roadmap）

> **人力假設**：1–2 位熟悉 C++、3D 幾何與物理模擬的工程師（不含專業美術、音效與商業營運）。

### Phase 0：高風險技術驗證（Spike）— 預估 2–4 週
在投入任何正式編輯器 UI 前，先以最小無頭／簡易視窗程式驗證 8 項關鍵風險：
1. **千球壓力測試**：1,500 顆（常態）與 5,000 顆（堆疊與高速流動壓測）球在 Jolt 下的幀率與 CPU 佔用。
2. **薄軌道 CCD 測試**：高速彈珠撞擊薄壁軌道與不連續截面的防穿透表現。
3. **移動凹面機構測試**：Convex-decomposed 螺旋升降機旋轉抬升大量球體的穩定度。
4. **輸送帶接觸測試**：透過 `ContactSettings.mRelativeLinearSurfaceVelocity` 驅動球與箱子平穩前進／爬坡。
5. **Sensor 邊界測試**：Kinematic Sensor 對高速物體與睡眠物體的觸發可靠度。
6. **多執行緒事件佇列**：驗證 `ContactListener` 寫入佇列後於主執行緒套用刪球與 Rekindle 無 deadlock。
7. **舊版腳本解析原型**：成功解析官網 12 個官方 Database contraption 腳本為 Scene IR。
8. **跨平台確定性重播**：驗證固定 seed 與 `CROSS_PLATFORM_DETERMINISTIC` 下的可重播一致性。

- **階段門檻（Exit Gate）**：上述 8 項全部達成基準數據，方可進入 Phase 1。

### Phase 1：資料模型與模擬核心 — 預估 2–3 個月（累計 3–5 個月）
- 建立版本化 `.mrm` Scene IR 與序列化／反序列化模組。
- 完成舊版 `beginscene|...|endscene` 與 Contraption DSL 安全解析器。
- 整合 Jolt Physics 固定 timestep 迴圈、球／箱子產生器、基礎直線／曲線軌道、輸送帶、殺手與世界邊界。
- 建立 SDL3 + bgfx + Dear ImGui 基礎 3D 檢視器與 GPU Instancing 繪製。
- **里程碑**：能載入並即時模擬基礎場景與上千顆球。

### Phase 2：參數化軌道編輯與機關引擎 — 預估 3–5 個月（累計 6–10 個月）
- 實作完整 2D 自訂軌道截面系統（含不連續截面、擷取／套用／反轉／內建範例庫）。
- 實作軌道 Smooth/Rough 細分、起終點變寬、獨立加牆、端點自動吸附與單／雙端聯動調整。
- 實作滑鼠與鍵盤方向鍵無縫切換建造模式。
- 實作完整 Contraption 運動狀態機（`slide`、`rotate`、`pause`、單次／循環／歸位／銷毀）、顏色與類型 Trigger 事件系統，以及 `rekindle` 動態再生機制。
- **里程碑**：能互動建造複雜軌道，並跑通大部分官方機關腳本。

### Phase 3：內建機構與完整編輯器體驗 — 預估 3–5 個月（累計 9–15 個月，可用 MVP）
- 實作軌道馬達（直／曲軌多排推桿與頻率／反轉控制）、階梯升降機與垂直升降機。
- 實作選取／框選／取消選取、群組 `1–9`、複製（`C`）、多組相機存取、完整 Undo/Redo 命令堆疊。
- 實作無衝突的單鍵與多鍵快捷系統、剪貼簿即時匯出入（場景／機關）、畫質／VSync／FPS／UI 縮放設定。
- **里程碑**：達成可日常順暢創作的完整功能 MVP。

### Phase 4：外部軟體橋接、自動化驗收與發行 — 預估 6–12 個月（接近完整產品 18–30 人月）
- 實作 STL 雙向匯入／剪貼簿匯出（`OTL`）＋ Convex Decomposition 匯入管線，以及 glTF 資產支援與 Blender 輔助橋接外掛。
- 建立以官網 **12 類 Database 機關**與主要範例場景為核心的自動化 Golden Test 回歸套件。
- 視覺品質打磨（材質、光影、相機平滑運鏡）、跨平台（Windows/Linux/macOS）安裝包、第三方授權 NOTICE 文件與使用說明書。

---

## 4. 主要風險登錄與緩解策略

| 風險項目 | 影響程度 | 緩解策略 |
| :--- | :---: | :--- |
| **高速旋轉長物件或薄壁穿透** | 高 | Phase 0 即以 Bullet Puncher、Pinball Bumper 與薄壁彎道做 CCD 壓測；必要時增加 collision steps、薄板加厚與 shape cast。 |
| **5,000 球高密度堆疊或事件風暴效能下降** | 高 | 對 `ContactListener` 做事件去重／過濾、善用 Jolt Object Layer 遮罩與休眠機制、渲染全面採用 GPU Instancing。 |
| **動態凹面 STL 卡球或無法 mesh-to-mesh 碰撞** | 高 | 匯入階段強制透過幾何編譯層做 Convex Decomposition 產生 `CompoundShape`，並允許使用者檢視／微調碰撞代理（collision proxy）。 |
| **剪貼簿匯入惡意或畸形文字導致當機／OOM** | 中 | Parser 嚴格限制檔案大小、行數、物件總數、`rekindlecount` 與頂點數上限，採純資料 AST 解析，絕不執行任意腳本碼。 |
| **原站快捷鍵衝突與操作學習曲線** | 中 | 解決 `S` 鍵等衝突，提供可視化鍵位提示（如原版按鈕白字熱鍵）與可自訂鍵位設定。 |
| **跨平台確定性漂移** | 中 | 啟用 Jolt `CROSS_PLATFORM_DETERMINISTIC`、固定 timestep、事件佇列依穩定 ID 排序，並於 CI 跑跨平台重播比對。 |
