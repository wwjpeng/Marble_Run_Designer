# Marble Run Maker (MRM)

Cross-platform C++20 standalone 3D physics & track builder powered by **Jolt Physics**, **SDL3**, **bgfx**, and **Dear ImGui**.

## Architecture Overview
- `src/ir_io/` (`mrm::ir_io`): Normalized Y-up `.mrm` JSON Scene IR, `.mrmb` binary cache, `TrackProfile2D`, strict bounded Legacy `MRMscene` (`beginscene|...|endscene`) & `Contraption DSL` parsers (`INV-06`, `INV-07`), ASCII/Binary STL & GLB mesh I/O.
- `src/physics_sim/` (`mrm::physics_sim`): Unified 6-DOF Jolt Physics (`CROSS_PLATFORM_DETERMINISTIC=ON`), `GeometryCompiler` (spline sweep, thickened `MeshShape`, V-HACD `StaticCompoundShape`), `DeferredEventQueue` (`INV-02`), `ContraptionVM`, `ItemGenerator`, `TrackMotor`, `StairstepLifter`, `VerticalLifter`.
- `src/ui_render/` (`mrm::ui_render`): `SDL3 + bgfx + Dear ImGui` instanced renderer (5,000+ bodies), `EditorCore` (undo/redo, selection, groups `1..9`, endcap snap, conflict-free hotkey/chord engine).
- `src/app/` (`mrm::app_core`, `mrm`): Unified `SceneSession` runtime, CLI (`--load`, `--ticks`, `--ui`, `--headless`, `--frames`, `--screenshot`, `--verify-determinism`, `--export-mrm`, `--export-stl`).

## Build (Linux / Windows / macOS)
Requires C++20 compiler, CMake >= 3.20, and Ninja.
```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

## CLI Usage
```bash
./build/src/app/mrm --load assets/samples/Y-full-scene.txt --ticks 120 --verify-determinism
./build/src/app/mrm --load assets/samples/Y-full-scene.txt --ui --headless --frames 10 --screenshot preview.png
```

## Conflict-Free Hotkeys & Chords
- **Top-Level Build/Edit**: `B` Ball Gen, `X` Box Gen, `K` Killer, `T` Track, `Y` Treadmill, `R` Stairstep Lifter, `V` Vertical Lifter, `P` Contraption DSL, `C` Copy above, `S` Select, `D` Deselect, `G` Group (`1`–`9`), `O` Options Prefix.
- **Track/Selection Context**: `H` Higher, `L` Lower, `M` Match height, `F` Flip orientation, `W` Side Walls, `A` Start Endcap, `Z` Finish Endcap, `E` Extend Track.
- **Chords (`O*`)**:
  - `OT*` (Track Profiles): `OTN` New/Edit, `OTC` Capture, `OTA` Apply, `OTD` Built-in Samples, `OTL` Export STL to Clipboard.
  - `OP*` (Contraption): `OPE` Export, `OPI` Import.
  - `OS*` (Scene): `OSE` Export, `OSI` Import.
  - `OG*` (Graphics): `OGF` Fullscreen, `OGV` VSync, `OGS` Show/Hide FPS.

## Blender Companion Bridge
See `tools/blender_bridge/README.md` (`1.0 m == 1.0 MRM grid unit`, `1m x 1m` even-integer connection ports, `(x, z, -y)` Z-up <-> Y-up conversion).
