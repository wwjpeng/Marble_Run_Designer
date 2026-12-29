#include "mrm/app/SceneSession.hpp"
#include "mrm/app/PreviewRenderer.hpp"
#include "mrm/ir_io/legacy_parser.hpp"

#ifdef MRM_HAS_UI_RENDER
#include "mrm/ui_render/UiApp.hpp"
#endif

#include <cctype>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

int main(int argc, char** argv) {
    std::string load_path;
    std::string export_mrm_path;
    std::string export_stl_path;
    std::string screenshot_path;
    uint32_t ticks = 60;
    uint32_t frames = 0; // 0 = continuous until window close in --ui mode
    bool frames_explicit = false;
    bool verify_determinism = false;
    bool ui_mode = false;
    bool headless = false;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--load" && i + 1 < argc) load_path = argv[++i];
        else if (arg == "--export-mrm" && i + 1 < argc) export_mrm_path = argv[++i];
        else if (arg == "--export-stl" && i + 1 < argc) export_stl_path = argv[++i];
        else if (arg == "--screenshot" && i + 1 < argc) screenshot_path = argv[++i];
        else if (arg == "--ui") ui_mode = true;
        else if (arg == "--headless") headless = true;
        else if (arg == "--frames" && i + 1 < argc) {
            frames_explicit = true;
            std::string_view sv(argv[++i]);
            auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), frames);
            if (ec != std::errc{} || ptr != sv.data() + sv.size()) {
                std::cerr << "Invalid --frames value: " << sv << "\n";
                return 1;
            }
        }
        else if (arg == "--ticks" && i + 1 < argc) {
            std::string_view sv(argv[++i]);
            auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), ticks);
            if (ec != std::errc{} || ptr != sv.data() + sv.size()) {
                std::cerr << "Invalid --ticks value: " << sv << "\n";
                return 1;
            }
        }
        else if (arg == "--verify-determinism") verify_determinism = true;
    }

    mrm::app::SceneSession session;
    std::string err;

    if (!load_path.empty()) {
        std::filesystem::path p(load_path);
        if (p.extension() == ".mrm") {
            if (!session.load_mrm(p, &err)) { std::cerr << "Error: " << err << "\n"; return 1; }
        } else if (p.extension() == ".mrmb") {
            if (!session.load_mrmb(p, &err)) { std::cerr << "Error: " << err << "\n"; return 1; }
        } else {
            std::ifstream ifs(p, std::ios::binary | std::ios::ate);
            if (!ifs) { std::cerr << "Failed to open " << load_path << "\n"; return 1; }
            auto sz = ifs.tellg();
            if (sz < 0 || static_cast<std::size_t>(sz) > mrm::ir_io::kMaxInputBytes) {
                std::cerr << "File exceeds 16MB limit (INV-06)\n";
                return 1;
            }
            ifs.seekg(0);
            std::string content(static_cast<std::size_t>(sz), '\0');
            if (!ifs.read(content.data(), sz)) { std::cerr << "Failed to read " << load_path << "\n"; return 1; }
            if (!session.import_legacy_scene(content, &err)) { std::cerr << "Error: " << err << "\n"; return 1; }
        }
    } else if (ui_mode) {
        // Default vibrant 7-color Studio Showcase scene for immediate live rolling marbles on launch
        std::filesystem::path samples_dir(MRM_SAMPLES_DIR);
        if (!std::filesystem::exists(samples_dir)) samples_dir = "assets/samples";
        std::filesystem::path sc_path = samples_dir / "showcase_official.txt";
        bool loaded_sc = false;
        if (std::filesystem::exists(sc_path)) {
            std::ifstream ifs(sc_path, std::ios::binary | std::ios::ate);
            if (ifs) {
                auto sz = ifs.tellg();
                if (sz > 0 && static_cast<std::size_t>(sz) <= mrm::ir_io::kMaxInputBytes) {
                    ifs.seekg(0);
                    std::string content(static_cast<std::size_t>(sz), '\0');
                    if (ifs.read(content.data(), sz)) loaded_sc = session.import_legacy_scene(content, &err);
                }
            }
        }
        if (!loaded_sc) {
            const std::string fallback =
                "beginscene|object:ball;position:-1.5,5.0,0;secondsperitem:0.7;size:0.25;color:red|"
                "object:track;startpos:-3,4.2,0;finishpos:10,1.0,0;startwidth:1.4;finishwidth:1.4;sections:24;profile:10,0,4,2,0,2,0,8,0,8,0,10,4;walls:both|endscene";
            if (!session.import_legacy_scene(fallback, &err)) {
                std::cerr << "Showcase init error: " << err << "\n";
                return 1;
            }
        }
    } else {
        if (!session.load_scene(mrm::ir_io::SceneIR{}, &err)) {
            std::cerr << "Init error: " << err << "\n";
            return 1;
        }
    }

    session.step(ticks);
    uint64_t h1 = session.state_hash();
    std::cout << "Tick=" << session.tick() << " ActiveDynamic=" << session.active_dynamic_count()
              << " StateHash=" << h1 << "\n";

    if (verify_determinism) {
        if (!session.reset(&err)) { std::cerr << "Reset error: " << err << "\n"; return 1; }
        session.step(ticks);
        uint64_t h2 = session.state_hash();
        if (h1 != h2) {
            std::cerr << "Determinism mismatch: " << h1 << " vs " << h2 << "\n";
            return 1;
        }
        std::cout << "Determinism verified: " << h1 << "\n";
    }

    if (!export_mrm_path.empty()) {
        if (!session.save_mrm(export_mrm_path, &err)) { std::cerr << "Save error: " << err << "\n"; return 1; }
    }
    if (!export_stl_path.empty()) {
        std::vector<std::string> uuids;
        for (const auto& o : session.scene().objects) uuids.push_back(o.uuid);
        std::ofstream ofs(export_stl_path);
        ofs << session.export_selected_tracks_stl(uuids);
        if (!ofs.good()) {
            std::cerr << "Failed to write STL: " << export_stl_path << "\n";
            return 1;
        }
    }

#ifdef MRM_HAS_UI_RENDER
    if (ui_mode) {
        mrm::ui_render::UiAppConfig ucfg;
        ucfg.headless = headless;
        ucfg.prefer_native_backend = true;
        ucfg.ui_scale = 1.0f;
        ucfg.enable_opengl = !headless;
        mrm::ui_render::UiApp ui_app(ucfg);
        if (!ui_app.initialize()) {
            std::cerr << "Failed to initialize UiApp\n";
            return 1;
        }

        std::string selected_uuid;
        std::string active_sample_name = "Studio Showcase";
        std::filesystem::path samples_dir(MRM_SAMPLES_DIR);
        if (!std::filesystem::exists(samples_dir)) samples_dir = "assets/samples";
        uint64_t spawn_counter = 1;
        mrm::ui_render::UiCallbacks cbs;
        cbs.play_pause = [&]() {
            if (session.is_playing()) session.pause();
            else session.play();
        };
        cbs.reset = [&]() {
            std::string rerr;
            (void)session.reset(&rerr);
        };
        cbs.clear_dynamic = [&]() { session.clear_dynamic_bodies(); };
        cbs.spawn_tool = [&](std::string_view tool) {
            session.push_undo();
            mrm::ir_io::SceneObject obj;
            obj.uuid = "ui_spawn_" + std::to_string(spawn_counter++);
            obj.position = {0.0f, 6.0f, 0.0f};
            if (tool.find("Box") != std::string_view::npos || tool == "[X]") {
                obj.type = mrm::ir_io::SceneObjectType::BoxGenerator;
            } else if (tool.find("Track") != std::string_view::npos || tool == "[T]") {
                obj.type = mrm::ir_io::SceneObjectType::Track;
                obj.track.start_pos = {-2.0f, 3.0f, 0.0f};
                obj.track.finish_pos = {6.0f, 1.0f, 0.0f};
            } else {
                obj.type = mrm::ir_io::SceneObjectType::BallGenerator;
            }
            (void)session.add_object(obj);
        };
        cbs.load_sample = [&](std::string_view sample_name) {
            std::filesystem::path sp = samples_dir /
                                       (sample_name == "Studio Showcase" ? "showcase_official.txt" : std::string(sample_name));
            if (!std::filesystem::exists(sp)) return;
            std::ifstream ifs(sp, std::ios::binary | std::ios::ate);
            if (!ifs) return;
            auto sz = ifs.tellg();
            if (sz <= 0 || static_cast<std::size_t>(sz) > mrm::ir_io::kMaxInputBytes) return;
            ifs.seekg(0);
            std::string content(static_cast<std::size_t>(sz), '\0');
            if (!ifs.read(content.data(), sz)) return;
            std::string serr;
            if (content.rfind("contraption", 0) == 0) {
                session.push_undo();
                const std::string base_drop =
                    "beginscene|object:ball;position:0.5,4.0,-0.5;secondsperitem:0.5;size:0.25;color:white|endscene";
                if (session.import_legacy_scene(base_drop, &serr)) {
                    (void)session.import_contraption_dsl(content, {0.0f, 0.0f, 0.0f}, &serr);
                    active_sample_name = std::string(sample_name);
                }
            } else if (session.import_legacy_scene(content, &serr)) {
                active_sample_name = std::string(sample_name);
            }
        };
        cbs.apply_dsl = [&](std::string_view dsl) {
            session.push_undo();
            (void)session.import_contraption_dsl(dsl, {0.0f, 2.0f, 0.0f});
        };
        cbs.on_create_track = [&](const mrm::ui_render::UiCallbacks::TrackCreateRequest& req) {
            session.push_undo();
            mrm::ir_io::SceneObject obj;
            obj.uuid = "ui_track_" + std::to_string(spawn_counter++);
            obj.type = req.treadmill ? mrm::ir_io::SceneObjectType::Treadmill : mrm::ir_io::SceneObjectType::Track;
            obj.track.kind = req.treadmill ? mrm::ir_io::TrackKind::Treadmill : mrm::ir_io::TrackKind::Track;
            obj.track.start_pos = {req.start.x, req.start.y, req.start.z};
            obj.track.finish_pos = {req.finish.x, req.finish.y, req.finish.z};
            obj.track.start_width = req.width;
            obj.track.finish_width = req.width;
            obj.track.start_orientation = req.start_horizontal ? mrm::ir_io::TrackOrientation::Horizontal : mrm::ir_io::TrackOrientation::Vertical;
            obj.track.finish_orientation = req.finish_horizontal ? mrm::ir_io::TrackOrientation::Horizontal : mrm::ir_io::TrackOrientation::Vertical;
            if (auto prof = mrm::ir_io::TrackProfile2D::parse(req.profile_str)) obj.track.cross_section = *prof;
            (void)session.add_object(obj);
            selected_uuid = obj.uuid;
        };
        cbs.on_spawn_at = [&](mrm::ui_render::EntityKind kind, mrm::ui_render::Vec3 pos) {
            session.push_undo();
            mrm::ir_io::SceneObject obj;
            obj.uuid = "ui_obj_" + std::to_string(spawn_counter++);
            obj.position = {pos.x, pos.y, pos.z};
            switch (kind) {
                case mrm::ui_render::EntityKind::BoxGenerator: obj.type = mrm::ir_io::SceneObjectType::BoxGenerator; break;
                case mrm::ui_render::EntityKind::Killer: obj.type = mrm::ir_io::SceneObjectType::Killer; break;
                case mrm::ui_render::EntityKind::StairLifter: obj.type = mrm::ir_io::SceneObjectType::StairstepLifter; break;
                case mrm::ui_render::EntityKind::VerticalLifter: obj.type = mrm::ir_io::SceneObjectType::VerticalLifter; break;
                default: obj.type = mrm::ir_io::SceneObjectType::BallGenerator; break;
            }
            (void)session.add_object(obj);
            selected_uuid = obj.uuid;
        };
        cbs.on_select_object = [&](std::string_view uuid) { selected_uuid = std::string(uuid); };
        cbs.on_update_object = [&](std::string_view uuid, const mrm::ui_render::SceneObjectSummary& ed) {
            for (const auto& cur : session.scene().objects) {
                if (cur.uuid != uuid) continue;
                session.push_undo();
                mrm::ir_io::SceneObject upd = cur;
                upd.position = {ed.position.x, ed.position.y, ed.position.z};
                upd.track.start_pos = {ed.track_start.x, ed.track_start.y, ed.track_start.z};
                upd.track.finish_pos = {ed.track_finish.x, ed.track_finish.y, ed.track_finish.z};
                upd.track.start_width = ed.track_width;
                upd.track.finish_width = ed.track_finish_width;
                upd.track.conveyor_speed = ed.track_speed;
                upd.track.sections = ed.track_sections;
                upd.track.has_left_wall = ed.side_walls;
                upd.track.has_right_wall = ed.side_walls;
                upd.track.start_orientation = ed.start_endcap ? mrm::ir_io::TrackOrientation::Horizontal : mrm::ir_io::TrackOrientation::Vertical;
                upd.track.finish_orientation = ed.finish_endcap ? mrm::ir_io::TrackOrientation::Horizontal : mrm::ir_io::TrackOrientation::Vertical;
                upd.track.motor.enabled = ed.motor_enabled;
                upd.track.motor.reversed = ed.motor_reversed;
                upd.track.motor.cogs = ed.motor_cogs;
                upd.track.motor.frequency = ed.motor_frequency;
                if (auto prof = mrm::ir_io::TrackProfile2D::parse(ed.profile_str)) upd.track.cross_section = *prof;
                upd.generator.turned_on = ed.generator_on;
                upd.generator.unlimited = ed.generator_unlimited;
                upd.generator.count = ed.generator_count;
                upd.generator.seconds_per_item = ed.seconds_per_item;
                upd.generator.size = ed.item_size;
                upd.generator.color_mode = static_cast<mrm::ir_io::ColorMode>(ed.color_mode);
                upd.generator.fixed_color = static_cast<mrm::ir_io::ColorId>(ed.fixed_color);
                upd.lifter.step_height = ed.lifter_height;
                upd.lifter.rotation_deg = ed.lifter_angle;
                upd.lifter.steps = ed.lifter_steps;
                (void)session.update_object(std::string(uuid), upd);
                break;
            }
        };
        cbs.on_apply_profile = [&](std::string_view profile_str) {
            if (selected_uuid.empty()) return;
            auto prof = mrm::ir_io::TrackProfile2D::parse(profile_str);
            if (!prof) return;
            for (const auto& cur : session.scene().objects) {
                if (cur.uuid != selected_uuid) continue;
                session.push_undo();
                mrm::ir_io::SceneObject upd = cur;
                upd.track.cross_section = *prof;
                (void)session.update_object(selected_uuid, upd);
                break;
            }
        };
        cbs.on_undo = [&]() { (void)session.undo(); };
        cbs.on_redo = [&]() { (void)session.redo(); };
        cbs.on_delete_object = [&](std::string_view uuid) {
            session.push_undo();
            (void)session.remove_object(std::string(uuid));
            if (selected_uuid == uuid) selected_uuid.clear();
        };
        cbs.on_duplicate_object = [&](std::string_view uuid) {
            session.push_undo();
            if (auto dup = session.duplicate_above(std::string(uuid), 1.0f)) selected_uuid = *dup;
        };
        cbs.on_export_scene_text = [&]() { return session.export_legacy_scene(); };
        cbs.on_import_scene_text = [&](std::string_view txt) {
            std::string serr;
            (void)session.import_legacy_scene(txt, &serr);
        };
        cbs.on_export_contraption_text = [&]() {
            if (!selected_uuid.empty()) {
                if (auto dsl = session.export_contraption_dsl(selected_uuid)) return *dsl;
            }
            return std::string{};
        };
        cbs.on_export_stl_text = [&](std::string_view uuid) {
            return session.export_selected_tracks_stl({std::string(uuid)});
        };
        ui_app.set_callbacks(std::move(cbs));

        mrm::ui_render::RendererOptions ropts{};
        ropts.headless = ui_app.headless();
        ropts.prefer_instancing = true;
        ropts.instancing_available = !ui_app.headless();
        ropts.backend = ui_app.headless() ? mrm::ui_render::RenderBackend::HeadlessNoop
                                          : mrm::ui_render::RenderBackend::Auto;
        mrm::ui_render::Renderer renderer;
        if (!renderer.initialize(ropts)) {
            std::cerr << "Failed to initialize Renderer\n";
            return 1;
        }
        std::cout << "UI active: driver=" << ui_app.video_driver_name()
                  << " gpu=" << renderer.gpu_renderer_name()
                  << " gpu_window=" << (ui_app.is_gpu_window_active() ? "true" : "false") << "\n";

        if (!screenshot_path.empty() && ui_app.is_gpu_window_active()) {
            ui_app.request_screenshot_on_frame(screenshot_path, frames > 0 ? frames - 1 : 2);
        }

        uint32_t f = 0;
        while (!ui_app.should_close()) {
            if (frames_explicit && f >= frames) break;
            if (session.is_playing()) session.step(1);
            auto snap = mrm::app::build_render_snapshot(session);
            snap.active_sample_name = active_sample_name;
            (void)ui_app.run_frame(
                f, 1.0f / 60.0f,
                [&](float) { return snap; },
                [&](const mrm::ui_render::RenderSceneSnapshot& s) {
                    renderer.set_camera(ui_app.camera_state());
                    (void)renderer.beginFrame(1.0f / 60.0f);
                    renderer.clearDebugPrimitives();
                    (void)renderer.submitScene(s);
                    renderer.submitDebugGrid(mrm::ui_render::GridOptions{25.0f, 1.0f, 2u, 10u});
                    renderer.submitDebugAxes(5.0f);
                    renderer.endFrame();
                    mrm::ui_render::RenderSubmissionStats st;
                    st.instance_count = s.balls.size() + s.boxes.size();
                    return st;
                });
            ++f;
        }

        if (!screenshot_path.empty() && !ui_app.is_gpu_window_active()) {
            if (!mrm::app::render_preview_png(screenshot_path, session, 1280, 720)) {
                std::cerr << "Failed to write screenshot: " << screenshot_path << "\n";
                return 1;
            }
            std::cout << "Screenshot written (software): " << screenshot_path << "\n";
        }
        renderer.shutdown();
        ui_app.shutdown();
        return 0;
    }
#else
    (void)ui_mode;
    (void)headless;
    (void)frames;
    (void)frames_explicit;
#endif

    if (!screenshot_path.empty()) {
        if (!mrm::app::render_preview_png(screenshot_path, session, 1280, 720)) {
            std::cerr << "Failed to write screenshot: " << screenshot_path << "\n";
            return 1;
        }
        std::cout << "Screenshot written: " << screenshot_path << "\n";
    }
    return 0;
}
