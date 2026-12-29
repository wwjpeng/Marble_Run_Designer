#include "mrm/ui_render/EditorCore.hpp"
#include "mrm/ui_render/Renderer.hpp"
#include "mrm/ui_render/UiApp.hpp"
#include "mrm/ui_render/VisualTheme.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <locale>
#include <string>
#include <string_view>
#include <vector>

using namespace mrm::ui_render;

namespace {

int failures = 0;

#define CHECK(condition)                                                                        \
    do {                                                                                        \
        if (!(condition)) {                                                                     \
            std::cerr << "FAIL " << __FILE__ << ':' << __LINE__ << ": " #condition << '\n';   \
            ++failures;                                                                         \
        }                                                                                       \
    } while (false)

bool near(float first, float second) { return std::fabs(first - second) < 0.0001F; }

void testHotkeys() {
    HotkeyManager keys;
    CHECK(keys.conflicts().empty());
    CHECK(keys.process(Key::S).action == HotkeyAction::Select);
    CHECK(keys.process(Key::O).action == HotkeyAction::OptionsPrefix);
    CHECK(keys.process(Key::G).waiting_for_chord);
    CHECK(keys.process(Key::S).action == HotkeyAction::ToggleFpsOverlay);
    CHECK(keys.process(Key::S).action == HotkeyAction::Select);

    CHECK(keys.process(Key::O).action == HotkeyAction::OptionsPrefix);
    CHECK(keys.process(Key::T).waiting_for_chord);
    CHECK(keys.process(Key::C).action == HotkeyAction::ProfileCapture);
    CHECK(keys.process(Key::O).action == HotkeyAction::OptionsPrefix);
    CHECK(keys.process(Key::T).waiting_for_chord);
    CHECK(keys.process(Key::N).action == HotkeyAction::ProfileNew);
    CHECK(keys.process(Key::O).action == HotkeyAction::OptionsPrefix);
    CHECK(keys.process(Key::T).waiting_for_chord);
    CHECK(keys.process(Key::A).action == HotkeyAction::ProfileApply);
    CHECK(keys.process(Key::O).action == HotkeyAction::OptionsPrefix);
    CHECK(keys.process(Key::T).waiting_for_chord);
    CHECK(keys.process(Key::D).action == HotkeyAction::ProfileDisplaySamples);
    CHECK(keys.process(Key::O).action == HotkeyAction::OptionsPrefix);
    CHECK(keys.process(Key::T).waiting_for_chord);
    CHECK(keys.process(Key::L).action == HotkeyAction::ProfileExportStl);
    CHECK(keys.process(Key::O).action == HotkeyAction::OptionsPrefix);
    CHECK(keys.process(Key::P).waiting_for_chord);
    CHECK(keys.process(Key::E).action == HotkeyAction::ContraptionExport);
    CHECK(keys.process(Key::O).action == HotkeyAction::OptionsPrefix);
    CHECK(keys.process(Key::P).waiting_for_chord);
    CHECK(keys.process(Key::I).action == HotkeyAction::ContraptionImport);
    CHECK(keys.process(Key::O).action == HotkeyAction::OptionsPrefix);
    CHECK(keys.process(Key::S).waiting_for_chord);
    CHECK(keys.process(Key::E).action == HotkeyAction::SceneExport);
    CHECK(keys.process(Key::O).action == HotkeyAction::OptionsPrefix);
    CHECK(keys.process(Key::S).waiting_for_chord);
    CHECK(keys.process(Key::I).action == HotkeyAction::SceneImport);
    CHECK(keys.process(Key::O).action == HotkeyAction::OptionsPrefix);
    CHECK(keys.process(Key::G).waiting_for_chord);
    CHECK(keys.process(Key::F).action == HotkeyAction::ToggleFullscreen);
    CHECK(keys.process(Key::O).action == HotkeyAction::OptionsPrefix);
    CHECK(keys.process(Key::G).waiting_for_chord);
    CHECK(keys.process(Key::V).action == HotkeyAction::ToggleVsync);
    CHECK(keys.process(Key::G).action == HotkeyAction::GroupPrefix);
    CHECK(keys.process(Key::Num9).action == HotkeyAction::Group9);

    CHECK(keys.process(Key::B, true).suppressed_by_text_input);
    CHECK(keys.process(Key::B).action == HotkeyAction::BallGenerator);
    std::string error;
    CHECK(keys.remap(HotkeyAction::Select, {Key::N}, &error));
    CHECK(keys.process(Key::S).action == HotkeyAction::None);
    CHECK(keys.process(Key::N).action == HotkeyAction::Select);
    CHECK(!keys.remap(HotkeyAction::BoxGenerator, {Key::N}, &error));
    CHECK(!error.empty());
    CHECK(keys.remap(HotkeyAction::Select, {Key::S}));
    CHECK(keys.conflicts().empty());

    // GAP 2: a leaf chord may not steal a prefix owned by a longer chord.
    // This is deliberately a regression check rather than a duplicate-key
    // check; the old implementation only detects exact duplicates.
    CHECK(!keys.remap(HotkeyAction::Select, {Key::O, Key::G}, &error));
    CHECK(!error.empty());

    keys.process(Key::O);
    CHECK(!keys.pendingChord().empty());
    keys.cancelChord();
    CHECK(keys.pendingChord().empty());
}

void testCommandStackAndScene() {
    EditorCore editor;
    const EntityId ball = editor.addEntity(EntityKind::Ball, {1.0F, 0.0F, 0.0F});
    CHECK(editor.entity(ball) != nullptr);
    CHECK(editor.commands().undoDepth() == 1U);
    CHECK(editor.commands().undo());
    CHECK(editor.entity(ball) == nullptr);
    CHECK(editor.commands().redo());
    CHECK(editor.entity(ball) != nullptr);
    CHECK(editor.commands().lastDescription() == "Create entity");

    editor.selectSingle(ball);
    CHECK(editor.assignSelectedToGroup(1));
    editor.deselectAll();
    CHECK(editor.recallGroup(1));
    CHECK(editor.isSelected(ball));
    CHECK(editor.commands().undo());
    CHECK(editor.group(1).empty());
    CHECK(editor.commands().redo());
    CHECK(editor.group(1).count(ball) == 1U);
    for (int group = 1; group <= 9; ++group) {
        editor.selectSingle(ball);
        CHECK(editor.assignSelectedToGroup(group));
        editor.deselectAll();
        CHECK(editor.recallGroup(group) && editor.isSelected(ball));
    }

    const EntityId wallHost = editor.addTrack({0.0F, 0.0F, 0.0F}, {2.0F, 0.0F, 0.0F});
    editor.selectSingle(wallHost);
    const EntityId wall = editor.addWall(wallHost, WallSide::Left);
    CHECK(wall != 0U);
    CHECK(editor.entity(wallHost)->track.wall_ids.size() == 1U);
    editor.selectSingle(wall);
    const auto copies = editor.duplicateSelectedAbove();
    CHECK(copies.size() == 1U);
    CHECK(editor.entity(copies.front())->kind == EntityKind::Wall);
    CHECK(near(editor.entity(copies.front())->position.y, editor.entity(wall)->position.y + 1.0F));
    CHECK(editor.entity(wallHost)->track.wall_ids.size() == 2U);
    CHECK(editor.commands().undo());
    CHECK(editor.entity(wallHost)->track.wall_ids.size() == 1U);
    CHECK(editor.commands().redo());
    CHECK(editor.entity(wallHost)->track.wall_ids.size() == 2U);
    CHECK(editor.deleteWall(copies.front()));
    CHECK(editor.entity(wallHost)->track.wall_ids.size() == 1U);
    CHECK(editor.commands().undo());
    CHECK(editor.entity(wallHost)->track.wall_ids.size() == 2U);
    CHECK(editor.commands().redo());
    CHECK(editor.entity(wallHost)->track.wall_ids.size() == 1U);

    editor.selectSingle(ball);
    const auto ball_copy = editor.duplicateSelectedAbove(3.0F);
    CHECK(ball_copy.size() == 1U);
    CHECK(near(editor.entity(ball_copy.front())->position.y, 3.0F));
    CHECK(editor.commands().undo());
    CHECK(editor.entity(ball_copy.front()) == nullptr);
}

void testSelectionAndCameras() {
    EditorCore editor;
    const EntityId first = editor.addEntity(EntityKind::Ball, {0.0F, 0.0F, 0.0F});
    const EntityId second = editor.addEntity(EntityKind::Box, {1.0F, 1.0F, 0.0F});
    const EntityId third = editor.addEntity(EntityKind::Ball, {4.0F, 4.0F, 0.0F});
    editor.setScreenBounds(first, {0.0F, 0.0F, 2.0F, 2.0F});
    editor.setScreenBounds(second, {1.0F, 1.0F, 3.0F, 3.0F});
    editor.setScreenBounds(third, {5.0F, 5.0F, 6.0F, 6.0F});
    editor.selectSingle(first);
    editor.toggleSelection(second);
    CHECK(editor.selection().size() == 2U);
    editor.selectMarquee({0.5F, 0.5F, 2.5F, 2.5F});
    CHECK(editor.selection().size() == 2U);
    editor.selectByType(EntityKind::Ball);
    CHECK(editor.selection().size() == 2U && editor.isSelected(third));
    editor.deselectAll();
    CHECK(editor.selection().empty());

    CameraState camera{"Orbit", {1.0F, 2.0F, 3.0F}, {0.0F, 0.0F, 0.0F, 1.0F}};
    CHECK(editor.saveCustomCamera(camera));
    CHECK(editor.recallCamera("Orbit").has_value());
    CHECK(editor.recallCamera("MainCamera").has_value());
    CHECK(!editor.saveCustomCamera({"MainCamera", {}, {}}));
    editor.setMainCamera(camera);
    CHECK(editor.mainCamera().name == "MainCamera");
}

void testDrawAndEndcaps() {
    TrackDrawController draw;
    draw.begin({0.0F, 0.0F, 0.0F});
    draw.mouseMove({2.0F, 0.0F, 0.0F});
    draw.key(Key::ArrowUp);
    CHECK(draw.mode() == DrawMode::Keyboard && draw.isDrawing());
    draw.key(Key::H);
    CHECK(near(draw.draft().finish.y, 2.0F));
    draw.cancel();
    CHECK(!draw.isDrawing() && draw.mode() == DrawMode::Cancelled);
    draw.begin({1.0F, 1.0F, 0.0F});
    draw.mouseUp({2.0F, 1.0F, 0.0F});
    CHECK(draw.takeCompleted().has_value());

    EditorCore editor;
    const EntityId first = editor.addTrack({0.0F, 0.0F, 0.0F}, {2.0F, 0.0F, 0.0F}, 2.0F, 3.0F,
                                           TrackOrientation::Horizontal, TrackOrientation::Vertical);
    const EntityId second = editor.addTrack({2.0F, 0.0F, 0.0F}, {2.0F, 3.0F, 0.0F}, 3.0F, 1.0F,
                                            TrackOrientation::Vertical, TrackOrientation::Horizontal);
    const auto snap = editor.previewEndcapSnap({2.02F, 0.0F, 0.0F}, 0.1F);
    CHECK(snap.has_value() && snap->track_id == first && near(snap->endcap.width, 3.0F));
    draw.begin({9.0F, 9.0F, 9.0F});
    draw.applySnap(*snap);
    CHECK(near(draw.draft().start.x, 2.0F) && near(draw.draft().start_width, 3.0F));
    CHECK(editor.autoConnect(first, TrackEnd::Finish, second, TrackEnd::Start));
    CHECK(near(editor.entity(first)->track.finish.position.x, 2.0F));

    editor.setEndcapEditMode(EndcapEditMode::Joint);
    CHECK(editor.editEndcapHeight(first, TrackEnd::Finish, 2.0F));
    CHECK(near(editor.entity(second)->track.start.position.y, 2.0F));
    editor.setEndcapEditMode(EndcapEditMode::Independent);
    CHECK(editor.editEndcapHeight(first, TrackEnd::Finish, 1.0F));
    CHECK(near(editor.entity(first)->track.finish.position.y, 3.0F));
    CHECK(near(editor.entity(second)->track.start.position.y, 2.0F));
    CHECK(editor.editEndcapWidth(first, TrackEnd::Finish, 4.0F));
    CHECK(near(editor.entity(second)->track.start.width, 3.0F));
    editor.setEndcapEditMode(EndcapEditMode::Joint);
    CHECK(editor.processKey(Key::A).action == HotkeyAction::SelectStartEndcap);
    CHECK(editor.endcapEditMode() == EndcapEditMode::Independent);
    CHECK(editor.selectedEndcap() == TrackEnd::Start);
    CHECK(editor.processKey(Key::Z).action == HotkeyAction::SelectFinishEndcap);
    CHECK(editor.selectedEndcap() == TrackEnd::Finish);
}

void testProfiles() {
    std::string error;
    const auto parsed = TrackProfile::parse("10,0,2,2,0,8,0,10,2", &error);
    CHECK(parsed.has_value() && parsed->segments.size() == 2U);
    TrackProfile profile = *parsed;
    profile.invert();
    CHECK(near(profile.segments.front().x0, 10.0F));
    CHECK(profile.sample(2U).size() == 6U);
    CHECK(!TrackProfile::parse("10,0,0,1", &error).has_value());
    CHECK(!TrackProfile::parse("10,nan,0,1,1", &error).has_value());
    const auto samples = EditorCore::builtInProfiles();
    CHECK(samples.size() == 5U);

    EditorCore editor;
    const EntityId track = editor.addTrack({}, {1.0F, 0.0F, 0.0F});
    editor.entity(track)->track.profile = profile;
    CHECK(editor.captureProfile(track));
    const EntityId other = editor.addTrack({}, {2.0F, 0.0F, 0.0F});
    editor.selectSingle(other);
    CHECK(editor.applyProfileToSelected());
    CHECK(editor.entity(other)->track.profile.segments.size() == 2U);
    CHECK(editor.commands().undo());
    CHECK(editor.entity(other)->track.profile.segments.empty());
    CHECK(editor.commands().redo());
}

void testDslValidator() {
    const std::string valid =
        "contraption\nname>sorter\ntype>track\nactivationmethod>trigger\n"
        "shape>0,0 to 5,1 to 5,2\ntriggeredby>red ball\nmovement\n"
        "slide>direction>up speed>2 distance>1.5\npause>time>0.25\nrekindlecount>12\n";
    const auto result = ContraptionDslValidator{}.validate(valid);
    CHECK(result.valid && result.vertices == 3U && result.rekindle_count == 12U);
    CHECK(!ContraptionDslValidator{}.validate("name>x\nunknown>bad\n").valid);
    CHECK(!ContraptionDslValidator{}.validate("shape>0,nan to 1,2\n").valid);
    CHECK(!ContraptionDslValidator{}.validate("shape>0,inf to 1,2\n").valid);

    DslLimits tiny;
    tiny.max_input_bytes = 4U;
    CHECK(!ContraptionDslValidator{tiny}.validate("12345").valid);
    tiny = {};
    tiny.max_rekindle_count = 2U;
    CHECK(!ContraptionDslValidator{tiny}.validate("rekindlecount>3\n").valid);
    tiny = {};
    tiny.max_vertices = 2U;
    CHECK(!ContraptionDslValidator{tiny}.validate("shape>0,0 to 1,1 to 2,2\n").valid);

    EditorCore editor;
    CHECK(editor.editContraptionDsl(valid));
    CHECK(editor.dslValidation().valid);
    CHECK(!editor.editContraptionDsl("name>x\nshape>0,nan to 1,2\n"));
    CHECK(!editor.dslValidation().valid);
    CHECK(editor.commands().undo());
    CHECK(editor.dslValidation().valid);
}

struct PackedInstance64 {
    std::array<std::byte, 64U> bytes{};
};

PackedInstance64 packInstance64(const BallInstance& ball) {
    PackedInstance64 packed{};
    const std::array<float, 16U> values{
        1.0F, 0.0F, 0.0F, ball.position.x,
        0.0F, 1.0F, 0.0F, ball.position.y,
        0.0F, 0.0F, 1.0F, ball.position.z,
        ball.color.r, ball.color.g, ball.color.b, ball.color.a};
    std::memcpy(packed.bytes.data(), values.data(), packed.bytes.size());
    return packed;
}

void testRendererAndInstanceContracts() {
    CHECK(sizeof(PackedInstance64) == 64U);

    const BallInstance ball{{1.0F, 2.0F, 3.0F}, {}, 0.25F,
                            theme::palette::red, 7U};
    const PackedInstance64 packed = packInstance64(ball);
    float x = 0.0F;
    float alpha = 0.0F;
    std::memcpy(&x, packed.bytes.data() + 12U, sizeof(x));
    std::memcpy(&alpha, packed.bytes.data() + 60U, sizeof(alpha));
    CHECK(near(x, 1.0F));
    CHECK(near(alpha, theme::palette::red.a));

    const BatchPlan instanced = Renderer::planBatches(
        InstanceKind::Balls, 5000U, true, 5000U);
    CHECK(instanced.size() == 1U);
    CHECK(instanced.front().instance_count == 5000U);
    CHECK(instanced.front().instanced);
    CHECK(instanced.front().draw_count == 1U);

    const BatchPlan fallback = Renderer::planBatches(
        InstanceKind::Boxes, 5000U, false, 5000U);
    CHECK(fallback.size() == 1U);
    CHECK(fallback.front().instance_count == 5000U);
    CHECK(!fallback.front().instanced);
    CHECK(fallback.front().draw_count == 5000U);

    RenderSceneSnapshot snapshot{};
    snapshot.balls.resize(5000U);
    snapshot.boxes.resize(1U);
    Renderer renderer;
    RendererOptions options{};
    options.headless = true;
    options.backend = RenderBackend::HeadlessNoop;
    options.instancing_available = false;
    CHECK(renderer.initialize(options));
    CHECK(renderer.capabilities().initialized);
    CHECK(renderer.capabilities().headless);
    CHECK(renderer.beginFrame());
    CHECK(renderer.submitScene(snapshot));
    CHECK(renderer.stats().balls_submitted == 5000U);
    CHECK(renderer.stats().boxes_submitted == 1U);
    CHECK(renderer.endFrame());

    // Regression (#60 B1): moving a live Renderer transfers ownership without
    // shutting down bgfx, and multiple live Renderer instances refcount bgfx.
    Renderer moved_renderer(std::move(renderer));
    CHECK(!renderer.isInitialized());
    CHECK(moved_renderer.isInitialized());
    CHECK(moved_renderer.beginFrame());
    CHECK(moved_renderer.submitScene(snapshot));
    CHECK(moved_renderer.endFrame());

    Renderer second_renderer;
    CHECK(second_renderer.initialize(options));
    second_renderer.shutdown(); // first moved_renderer is still alive!
    CHECK(moved_renderer.beginFrame());
    CHECK(moved_renderer.submitScene(snapshot));
    CHECK(moved_renderer.endFrame());

    Renderer assigned_renderer;
    assigned_renderer = std::move(moved_renderer);
    CHECK(!moved_renderer.isInitialized());
    CHECK(assigned_renderer.isInitialized());
    CHECK(assigned_renderer.beginFrame());
    CHECK(assigned_renderer.submitScene(snapshot));
    CHECK(assigned_renderer.endFrame());
    assigned_renderer.shutdown();
}

void testThemeAndUiFrame() {
    const std::array<ColorRgba, 7U> palette{
        theme::palette::red, theme::palette::orange, theme::palette::yellow,
        theme::palette::green, theme::palette::blue, theme::palette::white,
        theme::palette::purple};
    CHECK(palette.size() == 7U);
    CHECK(near(palette.front().r, 230.0F / 255.0F));
    CHECK(near(palette.back().b, 246.0F / 255.0F));
    CHECK(theme::material(theme::MaterialKind::Marbles).metallic > 0.0F);
    CHECK(theme::material(theme::MaterialKind::Boxes).roughness >
          theme::material(theme::MaterialKind::Marbles).roughness);
    CHECK(theme::material(theme::MaterialKind::ConveyorChevrons).emissive > 0.0F);

    UiApp app(UiAppConfig{true, false, 1.0F});
    CHECK(app.initialize());
    CHECK(app.headless());
    RenderSceneSnapshot snapshot{};
    snapshot.balls.resize(5000U);
    snapshot.boxes.resize(1U);
    snapshot.fps = 60.0F;
    const UiFrameResult result = app.run_frame(
        1U, 1.0F / 60.0F,
        [&snapshot](float) { return snapshot; },
        [](const RenderSceneSnapshot& current) {
            return RenderSubmissionStats{current.balls.size(), current.boxes.size(),
                                         current.static_meshes.size(), current.debug_lines.size(),
                                         current.balls.size() + current.boxes.size(), true};
        });
    CHECK(result.frame.layout_built);
    CHECK(result.frame.panels.size() == 7U);
    CHECK(result.frame.button_count() == result.frame.white_badge_count());
    CHECK(result.frame.layout_state.instance_count == 5001U);
    CHECK(result.submission.instance_count == 5001U);
#if defined(MRM_UI_RENDER_REAL_DEPS)
    CHECK(result.frame.real_imgui_frame);
    CHECK(result.frame.imgui_draw_lists > 0U);
    CHECK(result.frame.imgui_vertices > 0U);
    CHECK(result.frame.imgui_commands > 0U);
#endif

    bool saw_transport = false;
    for (const auto& panel : result.frame.panels) {
        if (panel.name != "Top Transport HUD") {
            continue;
        }
        saw_transport = true;
        for (const auto& button : panel.buttons) {
            CHECK(!button.hotkey_badge.empty());
            if (button.label == "Reset") {
                CHECK(button.hotkey_badge != "[R]");
            }
            if (button.label == "Clear Moving Balls / Boxes") {
                CHECK(button.hotkey_badge != "[D]");
            }
        }
    }
    CHECK(saw_transport);

    // Regression (#60 B1): two concurrent UiApp instances maintain isolated
    // SDL windows & Dear ImGui contexts without tearing down each other.
    {
        UiApp second_app(UiAppConfig{true, false, 1.0F});
        CHECK(second_app.initialize());
        const UiFrameResult second_res = second_app.run_frame(
            1U, 1.0F / 60.0F, [&snapshot](float) { return snapshot; }, {});
        CHECK(second_res.frame.layout_built);
        second_app.shutdown();
    }
    const UiFrameResult after_second = app.run_frame(
        2U, 1.0F / 60.0F, [&snapshot](float) { return snapshot; }, {});
    CHECK(after_second.frame.layout_built);
#if defined(MRM_UI_RENDER_REAL_DEPS)
    CHECK(after_second.frame.real_imgui_frame);
    CHECK(after_second.frame.imgui_vertices > 0U);
#endif
    app.shutdown();
}

void testHeadlessImGuiAdapterContract() {
    ImGuiBackendAdapter adapter;
    ImGuiBackendConfig config{};
    config.headless = true;
    config.enable_external_backend = false;
    CHECK(adapter.initialize(config));
    CHECK(adapter.isInitialized());
    CHECK(adapter.isNoOp());
    CHECK(adapter.beginFrame(1.0F / 60.0F));
    CHECK(adapter.render());
    CHECK(!adapter.beginFrame(-1.0F));
    adapter.shutdown();
    CHECK(!adapter.isInitialized());

    // A null-window adapter intentionally remains a real-context no-op; the
    // UiApp test above exercises the SDL dummy/offscreen platform path.
#if defined(MRM_UI_RENDER_REAL_DEPS)
    CHECK(UiApp::native_backend_compiled());
#else
    CHECK(!UiApp::native_backend_compiled());
#endif
}

void testContextUndoAndCancelContracts() {
    EditorCore editor;
    const EntityId track = editor.addTrack({0.0F, 0.0F, 0.0F}, {2.0F, 1.0F, 0.0F},
                                           2.0F, 3.0F);
    editor.selectSingle(track);
    const float before = editor.entity(track)->track.finish.position.y;
    CHECK(editor.editEndcapHeight(track, TrackEnd::Finish, 1.0F));
    CHECK(near(editor.entity(track)->track.finish.position.y, before + 1.0F));
    CHECK(editor.commands().undo());
    CHECK(near(editor.entity(track)->track.finish.position.y, before));
    CHECK(editor.commands().redo());
    CHECK(near(editor.entity(track)->track.finish.position.y, before + 1.0F));

    CHECK(editor.processKey(Key::M).action == HotkeyAction::MatchHeight);
    CHECK(editor.processKey(Key::F).action == HotkeyAction::FlipOrientation);
    CHECK(editor.processKey(Key::E).action == HotkeyAction::ExtendTrack);
    CHECK(editor.processKey(Key::W).action == HotkeyAction::ToggleWalls);
    CHECK(editor.processKey(Key::H).action == HotkeyAction::Higher);
    CHECK(editor.processKey(Key::L).action == HotkeyAction::Lower);

    TrackDrawController draw;
    draw.begin({0.0F, 0.0F, 0.0F});
    draw.key(Key::ArrowRight);
    CHECK(draw.isDrawing());
    draw.cancel();
    CHECK(!draw.isDrawing());
    CHECK(draw.mode() == DrawMode::Cancelled);
}

void testStrictDslRegressionCases() {
    const std::string official =
        "contraption\n"
        "name:sorter\n"
        "type:TRACK\n"
        "activationmethod:TRIGGER\n"
        "shape:0,0 to 5,1 to 5,2\n"
        "triggeredby:red ball\n"
        "slide direction:up speed:2 distance:1.5\n"
        "pause time:0.25\n"
        "rekindlecount:12\n";
    CHECK(ContraptionDslValidator{}.validate(official).valid);

    const std::array<std::string, 8U> invalid{
        "name:x\n", // missing contraption header
        "contraption^name:x^name:x\n", // duplicate part name
        "contraption\nname:x\ntriggerthisname:missing\n", // bad reference
        "contraption\nname:x\ntriggeredby:pink ball\n", // unknown palette selector
        "contraption\nname:x\nslide speed:0 direction:up\n", // speed > 0
        "contraption\nname:x\nrotate axis:0,0,0 rotationspeed:1\n", // non-zero axis
        "contraption\nname:x\nrekindlecount:1.5\n", // integer only
        "contraption\nname:x\nshape:0,0 to 1,1 to 2,2 to 3,3 to 4,4\n"};
    for (const auto& input : invalid) {
        CHECK(!ContraptionDslValidator{}.validate(input).valid);
    }

    std::string error;
    CHECK(TrackProfile::parse("10,0,2,2,0,8,0,10,2", &error).has_value());
    CHECK(!TrackProfile::parse("10,0,nan,2,0,8,0,10,2", &error).has_value());

    // Regression (#60 Major): early cap on >16MB input & >kMaxProfileSegments.
    std::string huge_segments = "10";
    huge_segments.reserve(10U + (TrackProfile::kMaxProfileSegments + 2U) * 8U);
    for (std::size_t i = 0U; i < TrackProfile::kMaxProfileSegments + 2U; ++i) {
        huge_segments += ",0,0,1,1";
    }
    CHECK(!TrackProfile::parse(huge_segments, &error).has_value());
    std::string over_16mb(16U * 1024U * 1024U + 8U, ' ');
    CHECK(!TrackProfile::parse(over_16mb, &error).has_value());

    const auto profiles = EditorCore::builtInProfiles();
    CHECK(profiles.at("U-track").segments.size() == 3U);
    CHECK(profiles.at("size-sorter-gap").segments.size() == 2U);
}

void testInteractiveRayAndPickingContracts() {
    UiApp app(UiAppConfig{true, false, 1.0F});
    CHECK(app.initialize());
    const Ray3 ray = app.screen_to_ray(640.0F, 360.0F, 1280.0F, 720.0F);
    Vec3 hit{};
    CHECK(UiApp::intersect_horizontal_plane(ray, 0.0F, hit));
    CHECK(std::isfinite(hit.x) && std::isfinite(hit.z));
    RenderSceneSnapshot snapshot{};
    snapshot.editor_objects.push_back(SceneObjectSummary{"pick", "Pick Me", EntityKind::Ball,
                                                         Vec3{0.0F, 0.0F, 0.0F}, Vec3{2.0F, 2.0F, 2.0F}});
    CHECK(UiApp::pick_scene_object(snapshot, Ray3{Vec3{0.0F, 0.0F, 8.0F}, Vec3{0.0F, 0.0F, -1.0F}}) == "pick");
    app.set_active_tool(EditorTool::Track);
    app.set_active_build_y(2.0F);
    CHECK(app.active_tool() == EditorTool::Track && near(app.active_build_y(), 2.0F));
    app.shutdown();
}

} // namespace

int main() {
    testHotkeys();
    testCommandStackAndScene();
    testSelectionAndCameras();
    testDrawAndEndcaps();
    testProfiles();
    testDslValidator();
    testRendererAndInstanceContracts();
    testThemeAndUiFrame();
    testHeadlessImGuiAdapterContract();
    testContextUndoAndCancelContracts();
    testStrictDslRegressionCases();
    testInteractiveRayAndPickingContracts();
    if (failures != 0) {
        std::cerr << failures << " UI test assertion(s) failed\n";
        return 1;
    }
    std::cout << "mrm_ui_tests: all assertions passed\n";
    return 0;
}
