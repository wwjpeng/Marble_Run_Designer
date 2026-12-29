#include "mrm/app/SceneSession.hpp"
#include "mrm/app/PreviewRenderer.hpp"
#include "mrm/ir_io/mesh_io.hpp"

#ifdef MRM_HAS_UI_RENDER
#include "mrm/ui_render/UiApp.hpp"
#endif

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>

#define CHECK(cond)                                                                 \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::cerr << "CHECK FAILED at " << __FILE__ << ":" << __LINE__          \
                      << ": " << #cond << "\n";                                     \
            std::exit(1);                                                           \
        }                                                                           \
    } while (0)

int main() {
    mrm::app::SceneSession session;
    std::string err;

    // 1. Legacy import -> PhysicsWorld -> .mrm save/reload -> identical deterministic hash
    const std::string legacy =
        "beginscene|object:ball;position:0,6,0;secondsperitem:0.2;color:red|"
        "object:track;startpos:0,4,0;finishpos:10,2,0;startwidth:1.5;finishwidth:1.5;sections:12|"
        "object:maincamera;position:0,8,15|endscene";
    CHECK(session.import_legacy_scene(legacy, &err));
    session.step(120);
    uint64_t hash1 = session.state_hash();
    CHECK(session.active_dynamic_count() > 0);

    const auto tmp_mrm = std::filesystem::temp_directory_path() / "mrm_app_test_scene.mrm";
    CHECK(session.save_mrm(tmp_mrm, &err));

    mrm::app::SceneSession reloaded;
    CHECK(reloaded.load_mrm(tmp_mrm, &err));
    reloaded.step(120);
    CHECK(reloaded.state_hash() == hash1);
    std::filesystem::remove(tmp_mrm);

    // 2. Live-edit mutations: duplicate_above, endcap_snap_pos, adjust_track_endcap, clear_dynamic_bodies
    auto dup_uuid = session.duplicate_above("legacy_2", 3.0f);
    CHECK(dup_uuid.has_value());
    auto snap = session.endcap_snap_pos({10.1f, 2.0f, 0.0f}, 0.5f);
    CHECK(snap.has_value());
    CHECK(session.adjust_track_endcap("legacy_2", false, {12.0f, 1.0f, 0.0f}, true));
    session.clear_dynamic_bodies();
    CHECK(session.active_dynamic_count() == 0);

    // 3. OTL ASCII STL export
    std::string stl = session.export_selected_tracks_stl({"legacy_2"});
    auto parsed_stl = mrm::ir_io::read_stl(reinterpret_cast<const uint8_t*>(stl.data()), stl.size(), &err);
    CHECK(parsed_stl.has_value());
    CHECK(!parsed_stl->positions.empty());

    // 4. OPI / OPE Contraption DSL
    auto cid = session.import_contraption_dsl(
        "contraption\nname: gate\nshape: 0,0,0 to 2,1,0\nslide: direction>up speed>5 distance>2\n",
        {0, 0, 0}, &err);
    CHECK(cid.has_value());
    auto exported_dsl = session.export_contraption_dsl(*cid);
    CHECK(exported_dsl.has_value());

#ifdef MRM_HAS_UI_RENDER
    // 5. End-to-end SceneSession + UiApp + Renderer
    mrm::ui_render::UiAppConfig ucfg;
    ucfg.headless = true;
    mrm::ui_render::UiApp ui_app(ucfg);
    CHECK(ui_app.initialize());
    mrm::ui_render::RendererOptions ropts;
    ropts.headless = true;
    mrm::ui_render::Renderer renderer;
    CHECK(renderer.initialize(ropts));
    session.step(5);
    auto rsnap = mrm::app::build_render_snapshot(session);
    auto frame = ui_app.run_frame(
        0, 1.0f / 60.0f,
        [&](float) { return rsnap; },
        [&](const mrm::ui_render::RenderSceneSnapshot& s) {
            (void)renderer.beginFrame();
            (void)renderer.submitScene(s);
            renderer.endFrame();
            mrm::ui_render::RenderSubmissionStats st;
            st.instance_count = s.balls.size() + s.boxes.size();
            return st;
        });
    CHECK(frame.frame.layout_built);
    CHECK(frame.frame.real_imgui_frame);
    CHECK(frame.submission.instance_count == rsnap.balls.size() + rsnap.boxes.size());
    renderer.shutdown();
    ui_app.shutdown();
#endif

    std::cout << "All mrm_app_tests passed!\n";
    return 0;
}
