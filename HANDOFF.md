# Marble Run Maker（MRM）跨平台 C++20 重構專案 — 完整開發歷程與交接文件

> **交接日期**：2026-12-29  
> **專案路徑**：`/home/test/MRM`  
> **目前狀態**：**Phase 0–4 + Wave 5（真實硬體 OpenGL 3.3 桌面視窗）+ Wave 6（物理滾動對齊與完整 3D 互動編輯器）全數完成並通過全體專家門檻簽核**  
> **建置與測試基準**：統一 Release 建置 `/home/test/MRM/build` **0 編譯警告**、**CTest 7/7 全數通過（24.93s）**、本機硬體 GPU（`NV106` / `x11` / `OpenGL 3.3 Core`）實機開窗驗證通過。

---

## 1. 專案背景與核心規格文件

本專案目標為完整重新建構 `https://marblerunmaker.com/` 所展示的 **Marble Run Maker（MRM）** 全套功能：一款支援即時千球 3D 物理模擬、自訂 2D 軌道截面、輸送帶、馬達、階梯／垂直升降機、機關腳本語言（Contraption DSL）、`rekindle` 動態再生、顏色／物件類型觸發器、雙向 STL／Blender 互通與高速熱鍵互動編輯的跨平台桌面應用程式。

專案根目錄既有三份前置規格書（唯讀基準，切勿隨意覆寫）：
- `/home/test/MRM/01_development_roadmap.md`：開發路線圖、ADR 決策紀實、風險登錄與階段門檻（人類閱讀版）
- `/home/test/MRM/02_technical_specification.md`：完整技術規格書、架構圖、物理契約、DSL 語法與 GT-01..GT-14 矩陣（人類閱讀版）
- `/home/test/MRM/03_ai_context.yaml`：嚴格 YAML 結構化規格（AI 交換專用，內含 `ADR-001..004`、`INV-01..08`、`M01..M07`、`GT-01..GT-14` 與交接協議）
- `/home/test/MRM/README.md`：跨平台建置與操作使用手冊
- `/home/test/MRM/THIRD_PARTY_NOTICES.md`：第三方開源元件授權清單

*(註：`/home/test/maeble_run_maker` 為本專案啟動前的空 C++20/CMake 參考骨架，所有正式程式碼與建置皆位於 `/home/test/MRM`。)*

---

## 2. 關鍵架構決策（ADR）與硬性不變量（INV）

### 2.1 架構決策紀錄
| ADR | 狀態 | 最終決策與關鍵理由 |
| :--- | :---: | :--- |
| **ADR-001** | 已採納 | **C++20 獨立應用程式 + Blender 外部橋接（STL/glTF）**。捨棄以 Blender Add-on 為核心，因 Blender 剛體世界採有限影格快取，無法支撐無限即時沙盒、動態增刪／`rekindle`、逐步碰撞回呼、`1500+` 球互動、專用熱鍵 UX 與非 GPL 商業／獨立分發。 |
| **ADR-002** | 已採納 | **Jolt Physics 統一 6-DOF 剛體模擬 + 三層輔助**（幾何編譯層、執行緒安全延遲事件佇列、Kinematic Sensor/CCD 政策）。放棄「軌道導向 + 剛體」雙 solver 切換，避免狀態跳變 bug，完整保留衝出彎道、篩球縫隙與箱子翻滾等真實物理行為。 |
| **ADR-003** | 已採納 | **雙層資料格式**：以版本化 `.mrm`（JSON Scene IR）+ `.mrmb`（二進位快取）為權威內部格式；另設嚴格驗證的舊版 `beginscene\|...\|endscene` 與 Contraption DSL 匯入／剪貼簿分享層。 |
| **ADR-004** | 已採納 | **SDL3 + bgfx + Dear ImGui（跨平台工具棧）**：採 MIT / zlib / BSD-2-Clause 寬鬆授權。 |
| **ADR-005** *(Wave 5 演進)* | 已採納 | **桌面實機渲染採 SDL3 OpenGL 3.3 Core + `imgui_impl_sdl3` / `imgui_impl_opengl3`，同時保留 bgfx `Noop` / SDL `dummy` Headless 路徑**：避免 Linux/xrdp 環境離線編譯 `shaderc` 二進位著色器的維護成本，讓 Windows/Linux/macOS 直接以執行期 GLSL 330 繪製真實 3D 場景與 Dear ImGui 介面，同時保持 CI 與 `mrm_stress_benchmarks` 無頭相容。 |

### 2.2 八項硬性工程不變量（不可破壞）
- **INV-01**：模擬期間 Jolt Physics 為唯一權威 6-DOF 狀態來源。
- **INV-02**：絕不在多執行緒 `ContactListener` 回呼中修改剛體或場景；一律寫入 thread-safe `DeferredEventQueue`，於 `PhysicsSystem::Update()` 結束後由主執行緒依確定順序排空。
- **INV-03**：移動中的複雜凹面機關／STL 禁用原始動態 `MeshShape`，必須經 V-HACD 確定性凸分解（`m_asyncACD = false`）編譯為 `StaticCompoundShape`，且分離 `RenderMesh` 與 `CollisionProxy`。
- **INV-04**：0 厚度軌道截面與 2 點平面在碰撞編譯時強制加厚（軌道 `±0.02m` 水密索引網格；2 點矩形 `>= 0.06m`；平面 Trigger `>= 0.08m`）。
- **INV-05**：Trigger 採 Kinematic Sensor（`mAllowSleeping = false`；支援 `contraption` 時啟用 `mCollideKinematicVsNonDynamic = true`），並在刪體／瞬移／喚醒時以 `ActivateBodiesInAABox` 喚醒周邊睡眠物體。
- **INV-06**：所有 Parser（Legacy、`DSL`、`.mrm`、`.mrmb`、`STL`、`GLB`、Profile）強制套用安全上限（`16 MB`、`50,000` 物件／零件、`1,000` `rekindlecount`、`500,000` 頂點、`std::isfinite`、防 `.mrmb` 預分配 OOM）且絕不執行任意外部碼。
- **INV-07**：匯入邊界統一座標系：舊版 Contraption DSL（Z-up）經 `Rx(-90°)` `p_world = (x_dsl, z_dsl, -y_dsl)` 映射至內部右手系 Y-up 世界座標。
- **INV-08**：跨平台確定性重播：Jolt 編譯 `CROSS_PLATFORM_DETERMINISTIC=ON`、全域 `-ffp-contract=off`（GCC/Clang）或 `/fp:precise`（MSVC）、禁用 `-ffast-math`、每產生器獨立 `std::mt19937_64`（FNV-1a 64-bit 確定性種子）、固定 timestep 與事件佇列確定排序。

---

## 3. Swarm 團隊架構與協作機制

本專案以 Antigravity `/swarm` 協作模式加上 Herdr（pane `wA:p1` 隔壁 Codex）完成開發，實行嚴格的**互斥目錄所有權**與**獨立建置目錄**（`build_c1`/`build_c2`/`build_c3`/`build_app`/`build_golden`/`build_bench`/`build`）以及 **`wA:p1` 單一租約調度**：

| 成員 | 原始指派模型 | 實際執行／配額備註 | 負責範疇 |
| :--- | :--- | :--- | :--- |
| `coordinator` | Gemini Neon (High) | 全程協調與使用者溝通 | 統籌交接、配額切換、彙報里程碑 |
| `leader` | Gemini Carbon (High) | Wave 1–4 統籌（`#14`, `#28`, `#50`, `#72`, `#92`） | 只讀規格、架構分工、排程 `wA:p1`（不寫程式） |
| `physics` | Gemini Hydrogen (XHigh) | 全程物理把關（`#13`, `#20`, `#32`, `#37`, `#44`, `#46`, `#54`, `#58`, `#62`, `#64`, `#89`, `#122`, `#124`, `#126`, `#136`, `#139`, `#146`） | 制定 Jolt 契約、逐項驗證物理與軌跡探針 |
| `art` | Gemini Neon (Low) | 視覺規格與截圖簽核（`#12`, `#75`, `#78`, `#82`, `#117`, `#133`） | 7 色高對比調色盤、PBR 材質、燈光與格網審查 |
| `ui` | Gemini Hydrogen (Low) | UI/UX 規格與介面簽核（`#11`, `#74`, `#116`, `#132`） | Dear ImGui 對接佈局、白色熱鍵徽章、無衝突 `O*` 鍵位 |
| `code_1` | Gemini Hydrogen (Low) | Wave 1–6 主力（Wave 6 末於 `#141`–`#143` 停滯後由 `code_2` 接手收尾） | 工具鏈、根 `CMakeLists.txt`、`src/ir_io/`、`src/app/`、`assets/samples/`、`tools/blender_bridge/`、`README.md` |
| `code_2` | Gemini Hydrogen (Low) | Wave 1–3, Wave 6（並於 `#144`–`#145` 協助收尾 Wave 6 樣本與 `PreviewRenderer`） | `src/physics_sim/`、`tests/golden/`、Phase 0 Spike |
| `code_3` | Gemini Carbon (Low) | Wave 1, 3, 5, 6 指揮 `wA:p1` Codex（`#30`, `#49`, `#59`, `#66`, `#98`–`#113`, `#128`–`#129`） | `src/ui_render/`、`shaders/`、`.local_sysroot` |
| `test` | Claude Opus 5.5 (High) | 初期為 Claude Opus 5.5（`#16`, `#19`）；因 Claude 第三方每週配額耗盡，改由 Gemini Neon (High) 接續（`#21`–`#147`） | 全模組 C++20 審查、ASan/UBSan、對抗探針、跨平台檢查（不寫程式） |
| `benchmark` | Claude Sonnet 5.5 (Low) | 因 Claude 每週配額限制，依使用者指示切換至 Gemini Carbon (High) 指揮 `wA:p1` Codex（`#85`, `#87`, `#90`） | `benchmarks/` 7 大極限壓測、模糊測試與跨執行緒確定性報告 |
| `monitor` | Gemini Neon (High) | 全程停滯偵測（成功多次救回卡關與配額異常） | 監控留言板停滯並通知接手 |

---

## 4. 完整開發歷程時間軸

### Phase A：前期調研、雙 AI 辯論與規格定案（2026-12-13 19:34–20:00）
1. **全站靜態爬讀**：完整抓取 `https://marblerunmaker.com/` 全站 **59 個 HTML 頁面**與 **41 個連結資源檔**，並實讀 `MRMscene.txt`、`Y-full-scene.txt`、`ferris-wheel-contraption.txt`、`batch-releaser-contraption.txt`、`bucket-chain-contraption.txt`、`ball-sorter-contraption.txt`、`nested-lifter-contraption.txt` 等原站檔案，釐清真實資料模型與原站已知缺口（如 `S` 鍵衝突）。
2. **雙 AI 架構辯論（Antigravity × Codex `wA:p1`）**：
   - 雙方先各自完成 C++ 獨立軟體 vs Blender Add-on 評估，一致否決 Blender-first 核心。
   - 針對三項分歧收斂：物理由「雙求解器混合」收斂為「Jolt 統一 6-DOF + 三層輔助」；格式收斂為「`.mrm` IR + 舊版相容匯入雙層策略」；圖形層收斂為「SDL3 + bgfx + Dear ImGui」。
3. **產出三份基準規格書**：於 `/home/test/MRM` 建立 `01_development_roadmap.md`、`02_technical_specification.md` 與 `03_ai_context.yaml`（通過 YAML 語法驗證）。

### Wave 1：專家規格鎖定、工具鏈建置與 Phase 0/1 核心實作（2026-12-13 20:36–21:12）
- **規格鎖定**：`ui`（#11 無衝突鍵位與 Dear ImGui 佈局）、`art`（#12 7 色調色盤與 PBR 材質）、`physics`（#13 詳盡 Jolt 參數、碰撞矩陣、輸送帶公式、V-HACD 參數與 7 項 Phase 0 Exit Gates）一次到位；`leader`（#14）下達互斥目錄與獨立建置目錄分工。
- **工具鏈安裝（`code_1`）**：透過 `uv` 安裝 `cmake 4.5.1` 與 `ninja 1.13.2` 至 `~/.local/bin`，建立根 `CMakeLists.txt` 與 `.gitignore`。
- **`mrm::ir_io`（`code_1` → `test` 3 輪審查 → `#27` APPROVED）**：
  - `test` 以 ASan/UBSan + `float-cast-overflow` 對抗探針攔截了 15+ 項缺陷（`parse_int` 縮窄繞過 `rekindlecount`、`.mrm`/`.mrmb` 欄位遺失、`double` 轉 `int` UB、浮點 6 位精度、`.mrmb` 預分配 OOM、`bool` struct memcpy UB 等），`code_1` 全數根治後獲 `#27` 核准。
- **`mrm::physics_sim` 與 Phase 0 Spike（`code_2` → `physics` + `test` 4 輪審查 → `#46`/`#47` APPROVED）**：
  - 接入 `JoltPhysics v5.2.0` 與 `V-HACD v4.1.0`（`m_asyncACD = false`）。
  - `physics` 與 `test` 連續揪出並徹底修復多項深層問題（詳見第 6 節）：曲軌輸送帶硬編碼首段切線、零法線上踢、假凸分解、Kinematic 停頓漂移與回繞 `-600 m/s` 鬼速度、`EnsureJoltInit` 競爭與 `ShapeRefC` 析構 UAF、以及 `CompileBoxRect` 丟失包圍盒中心導致螺旋升降機擋板錯位。
  - 最終 **Phase 0 全部 7 項 Exit Gates 真實通過**（1,500 球平均 `1.45 ms` / p99 `2.85 ms`；5,000 球圍牆槽 0 NaN；30 m/s 薄軌 0 穿透；V-HACD 純旋轉螺旋舉升 `4/5`；90° 真彎道輸送帶與 25° 爬坡通過；0.08m 感測器紅藍過濾＋機關互觸＋喚醒通過；1 vs 4 執行緒確定雜湊一致）。

### Wave 2：資料層完備與外部互通（2026-12-13 21:11–21:25）
- `code_1` 補齊全部舊版 `MRMscene` 欄位解析／匯出、16 組內建 2D 軌道截面（`TrackProfile2D::builtin_samples()`）、`.glb` `accessors`/`bufferViews` 網格解析器、全套 `GT-01..GT-14` 樣本檔、`tools/blender_bridge/mrm_blender_bridge.py` 與 `THIRD_PARTY_NOTICES.md`。
- 經 `test` 兩輪審查修正硬編碼 Linux 路徑（改用 `MRM_SAMPLES_DIR`）與嚴格欄位範圍檢查後獲 `#38` APPROVED。

### Wave 3：統一執行期 `src/app/`、Golden Tests 與 `mrm::ui_render`（2026-12-13 21:56–2026-12-14 06:48）
- **`mrm::ui_render`（`code_3` 指揮 `wA:p1` Codex → `#59`–`#67` APPROVED）**：
  - 導入真實 `SDL3 3.2.8` + `bgfx`/`bx`/`bimg` + `Dear ImGui` docking（釘選 commit SHA），完成 `EditorCore`（無衝突熱鍵／複合鍵、Undo/Redo、群組 1–9、多相機、混合繪軌）、5,000 實例 GPU Instancing 批次與 7 面板 56 白色熱鍵徽章。
  - 修正 `test` 抓出的 `Renderer` 移動建構子提前關閉全域 `bgfx` 缺陷及 `TrackProfile::parse` 16MB 預分配上限，通過 ASan/UBSan 0 洩漏審查（`#67`），釋放 `wA:p1`。
- **`tests/golden/`（`code_2` → `#51`–`#68` → `physics` `#62` & `test` `#71` APPROVED）**：
  - 補上 `EntityKind::Bumper`（`0.90` 反彈）、`GeometryCompiler::CompileCompoundShape`、`VHACD.h` `SHA256` 校驗與防 0-byte 污染，並將 `GT-01..GT-14` 全數改為載入真實檔案＋驗證真實物理結果與 `.mrm` 重載確定性。
- **`src/app/`（`code_1` → `#52`–`#69` → `physics` `#64` & `test` `#71` APPROVED）**：
  - 完成 `SceneSession`（雙階段 ContraptionVM + Trigger 接線、TrackMotor、Lifter、Walls、FNV-1a 確定性種子、正確析構順序與 `16 MB` 讀取邊界）與 `mrm` CLI 主程式。

### Wave 4：統一 Release 建置、視覺預覽與極限壓力基準測試（2026-12-14 06:49–12:33）
- **統一 Release 建置 `/home/test/MRM/build`（`code_1` → `ui` `#74`, `art` `#78`/`#82`, `test` `#83` APPROVED）**：
  - 預設 `CMAKE_BUILD_TYPE=Release`、新增 `install()` 規則、編寫 `README.md`、實作零外部依賴 1280×720 PNG 預覽器並接通 `SceneSession ↔ UiApp + Renderer`，`6/6` CTest 全數通過。
- **極限壓測與模糊測試 `benchmarks/`（`benchmark` 指揮 `wA:p1` Codex → `#87`–`#91` `physics` `#89` & `test` `#91` APPROVED）**：
  - 完成 7 大壓測套件（詳見第 7 節），並補齊 `_WIN32` / `__APPLE__` / `__linux__` 跨平台記憶體查詢與 MSVC `/fp:precise` CMake 條件，達到統一建置 **7/7 CTest 全數通過**。
- `leader` 於 `#92` 宣告 Phase 0–4 全階段正式收官。

### Wave 5：實機桌面硬體 GPU（OpenGL 3.3 Core + X11 + Dear ImGui）互動視窗（2026-12-14 21:25–2026-12-20 16:48）
- **觸發原因**：使用者要求「實機執行」時發現本機無免密碼 `sudo` 導致 `SDL_X11=OFF` 且渲染層僅走 `bgfx::RendererType::Noop` 離屏管線，無法在桌面彈出實體 3D 互動視窗。
- **突破實作（`code_3` + `wA:p1` Codex `#98`–`#113`；`code_1` `#115`；`art` `#117`；`test` `#118` APPROVED）**：
  - 免 root 透過 `apt-get download` + `dpkg-deb -x` 在 `/home/test/MRM/.local_sysroot` 建置完整 X11／OpenGL 開發標頭與連結庫，`src/ui_render/CMakeLists.txt` 自動偵測並啟用 `SDL_X11=ON`、`SDL_OPENGL=ON`。
  - 實作 `gl_renderer.{hpp,cpp}`（OpenGL 3.3 Core 著色器與 GPU Instancing）、`imgui_impl_sdl3` + `imgui_impl_opengl3`、`png_writer.cpp`（`glReadPixels` 擷取）與連續互動事件迴圈。
  - 於本機 `DISPLAY=:0` 硬體 GPU **`NV106`** 成功開窗並產出實機截圖 `live_desktop_capture.png`（`UI active: driver=x11 gpu=NV106 gpu_window=true`），7/7 CTest 保持全數通過。

### Wave 6：軌道滾動物理修復與完整 3D 互動編輯器接線（2026-12-20 17:44–21:24）
- **觸發原因**：使用者親自於桌面開啟 `mrm --ui` 試玩後回報兩項真實體驗問題：(1) 範例中的球未沿軌道合理下滑；(2) 自行編輯操作未完全接通。
- **全面根治（`physics` `#122`/`#124`/`#126`/`#136`/`#139`/`#146`、`code_2` `#121`/`#123`/`#125`/`#145`、`code_3` `#128`/`#129`、`code_1` `#131`/`#137`、`ui` `#132`、`art` `#133`、`test` `#135`/`#138`/`#147`）**：
  - **物理與樣本修復**：`BodySnapshot` 輸出精確 `radius` / `half_extents` / `local_center`；`TrackMotor` 支援曲軌 Hermite 樣條線與橫向推桿；`gl_renderer` 補齊 `BoxInstance` 四元數旋轉 `T*R*S` 與專用 `line_vao`（1m/2m/10m 格網＋RGB 座標軸）；將所有範例（`showcase_official.txt`、`MRMscene.txt`、`Y-full-scene.txt`）由 9 數字無底板截面修正為 13 數字 3 線段封閉 U 槽 `10,0,4,2,0,2,0,8,0,8,0,10,4` 並調整斜坡落點與曲軌馬達頻率；`PreviewRenderer` 改以 `(&session, session.revision())` 快取靜態軌道＋護牆網格並直接以真實物理尺寸渲染 `Trigger`/`Killer`/`Motor`/`Lifter`/`Contraption`。
  - **完整互動編輯器**：3D 滑鼠射線拾取（`screen_to_ray` + `pick_scene_object`）、`T`/`Y` 兩點連續拉軌（綠色端點吸附環＋3D 預覽）、`B`/`X`/`K`/`R`/`V` 左鍵點擊放置、`S` 選取＋`H`/`L`/方向鍵/`W`/`C`/`Del` 編輯、右側 `Context Inspector` 即時屬性修改、2D 截面畫布 `Apply [OTA]`、`Undo`/`Redo` 堆疊、範例下拉選單（支援 Legacy Scene 與 Contraption DSL `.txt`）、SDL 剪貼簿 `OSE`/`OSI`/`OPE`/`OTL`、以及畫面頂部操作提示列與 `GL_BACK` 翻頁前截圖。
  - **實機終審（`#146`, `#147`）**：三套場景實測 `below_y0 = 0` 穩健滾動與爬坡、7/7 CTest 通過（`24.93s`）、`NV106` `DISPLAY=:0` 180 幀截圖確認 7 色彈珠沿 U 槽滾動＋箱子爬輸送帶＋完整 ImGui HUD 清晰可見。

---

## 5. 專案檔案結構完整清冊

### 5.1 原始碼模組（`/home/test/MRM/src/`）
- **根建置與設定**：
  - `CMakeLists.txt`：C++20、預設 `Release`、確定性浮點旗標、`mrm_warnings` INTERFACE、條件掛載 5 子模組、`install()` 規則。
  - `.gitignore`：排除 `build*/`、`.local_sysroot/` 等。
- **`src/ir_io/`（靜態庫 `mrm::ir_io` + `mrm_ir_io_tests`）**：
  - `include/mrm/ir_io/{limits.hpp, types.hpp, json_ir.hpp, legacy_parser.hpp, mesh_io.hpp}`
  - `src/{types.cpp, json_ir.cpp, legacy_parser.cpp, mesh_io.cpp}`
  - `tests/ir_io_tests.cpp`
- **`src/physics_sim/`（靜態庫 `mrm::physics_sim` + `mrm_physics_tests` + `mrm_phase0_spike`）**：
  - `include/mrm/physics/{Types.hpp, GeometryCompiler.hpp, PhysicsWorld.hpp, ContraptionVM.hpp, GeneratorsAndLifters.hpp}`
  - `src/{GeometryCompiler.cpp, PhysicsWorld.cpp, ContraptionVM.cpp, GeneratorsAndLifters.cpp}`
  - `tests/{physics_tests.cpp, phase0_spike.cpp}`
- **`src/ui_render/`（靜態庫 `mrm::ui_render` + `mrm_viewer` + `mrm_ui_tests`）**：
  - `include/mrm/ui_render/{SceneTypes.hpp, VisualTheme.hpp, EditorCore.hpp, Renderer.hpp, UiApp.hpp}`
  - `src/{editor_core.cpp, renderer.cpp, gl_renderer.hpp, gl_renderer.cpp, imgui_backend.cpp, png_writer.hpp, png_writer.cpp, ui_app.cpp, viewer_main.cpp}`
  - `tests/mrm_ui_tests.cpp`
- **`src/app/`（`mrm::app_core` + 統一執行檔 `mrm` + `mrm_app_tests`）**：
  - `include/mrm/app/{SceneSession.hpp, PreviewRenderer.hpp}`
  - `src/{SceneSession.cpp, PreviewRenderer.cpp, main.cpp}`
  - `tests/app_tests.cpp`

### 5.2 測試、壓測、著色器、樣本與工具
- **`tests/golden/`**：`CMakeLists.txt`、`golden_tests.cpp`（`mrm_golden_tests`，涵蓋 `GT-01..GT-14`）。
- **`benchmarks/`**：`CMakeLists.txt`、`bench_common.hpp`、`main.cpp`、`suite1_throughput_pile.cpp` .. `suite7_determinism.cpp`（`mrm_stress_benchmarks`）。
- **`shaders/`**：`mrm_gl33_instance.{vert,frag}`、`mrm_gl33_sky.{vert,frag}`、`mrm_pbr_lite.{vert,frag}.glsl`、`mrm_debug.glsl`、`mrm_fallback_shader.txt`。
- **`assets/samples/`**：`showcase_official.txt`、`Y-full-scene.txt`、`MRMscene.txt`、`GT-01_ball-sorter.txt` .. `GT-12_nested-lifter.txt`、`GT-14_pinball.txt`、`GT-14_spiral-lifter.stl`、`README.md`。
- **`tools/blender_bridge/`**：`mrm_blender_bridge.py`、`README.md`。

### 5.3 建置與本機快取目錄說明
- **`/home/test/MRM/build`**（**正式統一 Release 建置**）：包含主程式 `build/src/app/mrm`、全部 7 個 CTest 目標與最新實機截圖 `build/live_desktop_capture.png`。
- **`/home/test/MRM/.local_sysroot`**：免 root 擷取的 Linux X11／OpenGL 開發標頭與 `.so` 符號連結（**重編 Linux GUI 時必要，請勿刪除**，除非系統已安裝 `libx11-dev` / `libgl1-mesa-dev`）。
- **歷史隔離建置與快取目錄**（保留供離線 `FetchContent` 重用）：
  - `build_c2_root/_deps/joltphysics-src`：JoltPhysics v5.2.0 原始碼快取
  - `build_c3/vendor/{sdl3,bx,bimg,bgfx,bgfx_cmake,imgui}`：SDL3 / bgfx / Dear ImGui 原始碼快取
  - `build_golden/src/physics_sim/vhacd_inc/VHACD.h`：已驗證 SHA256 之 `VHACD.h` 快取
  - `build_bench/stress_benchmark_report.{md,json}`：完整 7 套件壓測報告
  - `build_c1`、`build_c2`、`build_app`：早期平行開發暫存目錄（確認不需要離線快取時可清理）

---

## 6. 關鍵 Bug 排查與工程教訓（Lessons Learned）

接手維護或擴充功能時，務必留意以下曾實際發生並已根治的陷阱：

1. **9 數字 vs 13 數字軌道截面（`#136`）**：`TrackProfile2D::parse` 以「1 個網格大小 + 每線段 4 數字」解析。`10,0,4,2,0,8,0,10,4` 只有 9 數字（2 面牆、沒有底板），會讓所有球從中央直墜；封閉 U 槽必須寫滿 3 線段 13 數字 `10,0,4,2,0,2,0,8,0,8,0,10,4`。
2. **`CompileBoxRect` / `CompilePlanarTrigger` 丟失中心偏移（`#44`）**：直接建 Jolt `BoxShape` 會把形狀置於原點 `(0,0,0)`，導致非對稱矩形（如擋板、圍牆槽、DSL `shape`）全部偏移錯位。必須在 `center.LengthSq() > 1e-12f` 時以 `JPH::RotatedTranslatedShapeSettings` 包裝，並在 `BodySnapshot::local_center` 回傳給渲染層做 `pos + rotate(rot, local_center)`。
3. **Jolt `EnsureJoltShutdown` 與 `JPH::ShapeRefC` 析構順序（`#21`）**：若區域變數 `JPH::ShapeRefC` 或 `ContraptionVM` 活到 `world.Shutdown()` 之後才析構，會存取已銷毀的 `JPH::Factory::sInstance` 造成 UAF。因此 `SceneSession` 與測試必須確保所有持有 `ShapeRefC` 的成員先於 `world_` 銷毀。
4. **Kinematic 速度殘留與回繞突波（`#20`）**：Jolt 的 `MoveKinematic` 會鎖存線／角速度。進入 `Pause`、`OneTimeHold Finished` 或 `TrackMotor` 停用時必須送出零位移 `MoveKinematic` 歸零速度；`TrackMotor` / `VerticalLifter` 跨 `t: 0.99 -> 0.01` 回繞時必須改用 `TeleportBody`，否則會產生數百 m/s 鬼速度彈飛球體。
5. **曲軌輸送帶法線與 `Normalized()` 零向量上踢（`#20`）**：必須開啟 `MeshShapeSettings::mPerTriangleUserData = true` 逐三角面查詢 `section_idx` 對應切線；投影後若 `LengthSq() <= 1e-8f` 須回傳 `{0,0,0}`（不可退回 `{0,1,0}`）。
6. **`TrackMotor` 推桿軸向（`#124`）**：`EvalMotorPose` 將 `+X` 對齊軌道前進方向，因此推桿寬度須沿局部 `Z`（`±0.4 * width`）橫跨軌道，而非沿 `X`。
7. **OpenGL 3.3 Core 的 `VAO 0` 與 `GL_BACK` 截圖時機（`#129`）**：Core Profile 禁止無綁定 VAO 畫線（需專用 `line_vao`）；`glReadPixels` 須於 `ImGui_ImplOpenGL3_RenderDrawData` 之後、`SDL_GL_SwapWindow` 之前呼叫 `glFinish()` 並指定 `GL_BACK`（且等到第 2 幀以上待 `DockBuilder` 佈局穩定）才能擷取完整 3D + ImGui 畫面。
8. **`VHACD.h` 離線 0-byte 污染（`#53`, `#68`）**：CMake `file(DOWNLOAD)` 失敗時會殘留 0-byte 檔導致下次設定誤判存在，已加入 `EXPECTED_HASH SHA256`、`file(SIZE > 10000)` 與失敗清除機制。
9. **解析器安全邊界（`#16`, `#24`, `#60`）**：所有數字解析採 locale-independent `std::from_chars` / `std::to_chars`，`.mrmb` 逐欄位讀寫並先查 `remaining()` 防止惡意計數觸發數 GB OOM 預分配。

---

## 7. 驗證與極限壓測量化基準

### 7.1 統一 Release 建置 CTest（`/home/test/MRM/build`，`7/7 PASS`，`24.93s`）
| 測試套件 | 時間 | 涵蓋範圍 |
| :--- | :---: | :--- |
| `mrm_ir_io_tests` | `0.01s` | `.mrm`/`.mrmb` 無損深比較、16 組 2D 截面、Legacy/DSL、STL/GLB、GT-01..14 載入、`INV-06` 模糊拒絕 |
| `mrm_physics_tests` | `0.08s` | 幾何編譯偏移與加厚、斜軌滾動與精確半徑、`ContraptionVM`、`TrackMotor`/`VerticalLifter` 零突波與傾倒方向 |
| `mrm_phase0_spike` | `13.07s` | Phase 0 全 7 項 Exit Gates（1,500/5,000 球、30 m/s CCD、V-HACD 螺旋、90° 彎輸送帶、0.08m 感測器、1v4 確定性） |
| `mrm_ui_tests` | `0.02s` | `EditorCore` 熱鍵／複合鍵、Undo/Redo、3D 射線拾取、兩點拉軌、Live Inspector、SDL 剪貼簿、無頭 ImGui |
| `mrm_app_tests` | `0.04s` | `SceneSession ↔ UiApp + Renderer` 端到端整合、實例數對齊、即時編輯與儲存重載確定性 |
| `mrm_stress_benchmarks` | `10.49s` | 7 大極限壓測與跨執行緒確定性套件 |
| `mrm_golden_tests` | `1.20s` | 官方 `GT-01..GT-14` 物理結果與 `.mrm` 重載確定性驗證 |

### 7.2 極限壓測指標摘錄（`/home/test/MRM/build_bench/stress_benchmark_report.md`）
- **吞吐與高密堆疊（單執行緒基線）**：1,500 活躍球平均 **`6.93 ms`（`144.4 FPS`）**、`p99 = 10.12 ms`；5,000 自由落體與 **5,500 顆 15 層堆疊** `0` NaN、無緩衝池溢位。
- **極限 CCD 矩陣**：`10–95 m/s` 撞擊 `0.04m` 薄彎軌、不連續篩球軌（小球 100% 過縫）與 `0.90` 緩衝器（`89.97%` 反彈保持）皆 **`0 / 200` 穿透**；`120 Hz` 推桿 `10–95 m/s` **`0 / 150` 穿透**。
- **V-HACD 螺旋升降機**：2,196 頂點水密 U 槽（96 凸包）跨 `1.5–6.0 rad/s` 累計舉升 `285` 顆球、`0` 穿透。
- **事件風暴與 Rekindle 上限**：14 組感測器排空 **`80,277` 筆延遲事件（`37.9k/s`）**、`0` 過濾誤漏；惡意 `rekindlecount=5000` 嚴格限制在 `1,001` 個實例（平均 `4.73 ms`）。
- **對抗解析器模糊測試**：`1,980` 筆惡意輸入橫跨 8 個入口（`224.8k cases/s`），`0` 當機、`0` 未捕獲例外、`0` 非有限浮點數。
- **5,000 實例 UI/渲染提交**：300 幀 × 5,000 實例＋7 面板 ImGui 平均 **`0.126 ms`（`p99 = 0.167 ms`）**。
- **跨執行緒確定性**：**`48 / 48` 次執行**於 `1 / 2 / 4` 執行緒與 `.mrm`/`.mrmb` 重載（含 1,520 物件混沌場景）雜湊值 **100% 位元一致**。

---

## 8. 常用建置與執行指令（Runbook）

### 8.1 直接執行互動桌面視窗
```bash
# 預設載入 7 色展示場景（assets/samples/showcase_official.txt）
/home/test/MRM/build/src/app/mrm --ui

# 指定載入場景（如 Y-full-scene.txt 或 MRMscene.txt）
/home/test/MRM/build/src/app/mrm --load /home/test/MRM/assets/samples/Y-full-scene.txt --ui

# 若從無 DISPLAY 的遠端終端啟動至本機桌面
DISPLAY=:0 XAUTHORITY=/home/test/.Xauthority /home/test/MRM/build/src/app/mrm --ui

# 離屏確定性驗證與截圖（不需桌面）
/home/test/MRM/build/src/app/mrm --load /home/test/MRM/assets/samples/Y-full-scene.txt --ticks 120 --verify-determinism
```

### 8.2 重新建置與執行全部 7 項 CTest
```bash
export PATH="$HOME/.local/bin:$PATH"

# 增量重編統一 Release 建置
cmake --build /home/test/MRM/build -j

# 執行全部 7 套測試
ctest --test-dir /home/test/MRM/build --output-on-failure
```

若要從零開新目錄**完全離線**重建，可帶入本機快取路徑（避免重複網路下載）：
```bash
mkdir -p /home/test/MRM/build_new/src/physics_sim/vhacd_inc
cp /home/test/MRM/build_golden/src/physics_sim/vhacd_inc/VHACD.h /home/test/MRM/build_new/src/physics_sim/vhacd_inc/VHACD.h

cmake -S /home/test/MRM -B /home/test/MRM/build_new -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DFETCHCONTENT_SOURCE_DIR_JOLTPHYSICS=/home/test/MRM/build_c2_root/_deps/joltphysics-src \
  -DFETCHCONTENT_SOURCE_DIR_MRM_SDL3=/home/test/MRM/build_c3/vendor/sdl3 \
  -DFETCHCONTENT_SOURCE_DIR_BX=/home/test/MRM/build_c3/vendor/bx \
  -DFETCHCONTENT_SOURCE_DIR_BIMG=/home/test/MRM/build_c3/vendor/bimg \
  -DFETCHCONTENT_SOURCE_DIR_BGFX=/home/test/MRM/build_c3/vendor/bgfx \
  -DFETCHCONTENT_SOURCE_DIR_MRM_BGFX_CMAKE=/home/test/MRM/build_c3/vendor/bgfx_cmake \
  -DFETCHCONTENT_SOURCE_DIR_MRM_IMGUI=/home/test/MRM/build_c3/vendor/imgui
cmake --build /home/test/MRM/build_new -j
```

---

## 9. 已知可改善項目與後續接手建議（Next Steps）

專案目前所有核心與互動功能已達可交付與可遊玩狀態；後續若要推向正式發行（v1.0），建議依序處理：

1. **Git 版本控制初始化與清理臨時建置目錄**：
   - `/home/test/MRM` 目前尚未建立獨立 `.git` 倉庫；建議執行 `git init` 並首次提交原始碼、規格書與樣本（`.gitignore` 已排除 `build*/` 與 `.local_sysroot/`）。
   - 確認離線快取策略後，可將需要的 vendor 整理至統一目錄並移除早期重複的 `build_c1`、`build_c2`、`build_app` 以節省磁碟空間。
2. **補齊原站真實官方 `.txt` 樣本**：
   - 目前 `assets/samples/GT-01..GT-14` 為依規格建立的合成回歸樣本（見 `assets/samples/README.md`），可選擇將 `marblerunmaker.com` 下載的原始 `.txt` 場景／機關檔放入 `assets/samples/official/` 做進一步實戰相容測試。
3. **進階 glTF 2.0 多網格載入**：
   - 目前 `src/ir_io/src/mesh_io.cpp` 已支援標準 `.glb` 單主網格提取；若未來需匯入多節點階層／多材質 `.gltf`/`.glb` 場景，可換入 `cgltf.h`（MIT，已列於 `THIRD_PARTY_NOTICES.md`）。
4. **Windows / macOS 實機 CI 編譯與打包**：
   - 程式碼與 CMake 均已針對 `_WIN32` / `__APPLE__` / `__linux__` 與 MSVC `/fp:precise` 做好跨平台防護，尚未在真實 Windows 與 macOS 主機上執行過 CI 實編與安裝包（CPack / MSI / DMG / AppImage）驗證。
5. **進階編輯器與視覺打磨**：
   - 可進一步加入 3D 畫面中直接拖曳端點 Gizmo（`A`/`Z` 視覺標記實時拖拉）、軌道平滑預覽曲線、陰影貼圖（Shadow Map）與滾動／碰撞音效（SDL3 Audio）。
