#include "mrm/ui_render/UiApp.hpp"
#include "png_writer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <utility>

#if defined(MRM_UI_RENDER_REAL_DEPS)
#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>
#endif

namespace mrm::ui_render {
namespace {

UiButton button(std::string_view label, std::string_view badge, bool enabled = true)
{
    return UiButton{std::string(label), std::string(badge), true, enabled};
}

void add_tool_buttons(UiPanel& panel)
{
    panel.buttons = {
        button("Ball Generator", "[B]"), button("Box Generator", "[X]"),
        button("Killer", "[K]"), button("Track", "[T]"), button("Treadmill", "[Y]"),
        button("Stairstep Lifter", "[R]"), button("Vertical Lifter", "[V]"),
        button("Paste / Contraption DSL", "[P]"), button("Duplicate Above", "[C]"),
        button("Select", "[S]"), button("Deselect", "[D]"), button("Group", "[G]"),
        button("Options", "[O]")};
}

void add_group_buttons(UiPanel& panel)
{
    for (int group = 1; group <= 9; ++group) {
        const char digit = static_cast<char>('0' + group);
        panel.buttons.push_back(button("Group " + std::to_string(group),
                                       std::string("[") + digit + "]"));
    }
}

void add_camera_buttons(UiPanel& panel)
{
    panel.buttons = {button("Main Camera", "[Main]"), button("Custom Camera 1", "[1]"),
                     button("Custom Camera 2", "[2]"), button("Custom Camera 3", "[3]")};
}

void add_transport_buttons(UiPanel& panel)
{
    panel.buttons = {button("Play / Pause", "[Space]"), button("Reset", "[Bksp]"),
                     button("Clear Moving Balls / Boxes", "[Del]"),
                     button("Undo", "[Ctrl+Z]"), button("Redo", "[Ctrl+Y]")};
}

void add_inspector_buttons(UiPanel& panel)
{
    panel.buttons = {button("Higher", "[H]"), button("Lower", "[L]"),
                     button("Match Height", "[M]"), button("Flip Orientation", "[F]"),
                     button("Side Walls", "[W]"), button("Start Endcap", "[A]"),
                     button("Finish Endcap", "[Z]"), button("Extend Track", "[E]"),
                     button("Track Profile: New / Edit", "[OTN]"),
                     button("Track Profile: Capture", "[OTC]"),
                     button("Track Profile: Apply", "[OTA]"),
                     button("Track Profile: Samples", "[OTD]"),
                     button("Track Profile: Export STL", "[OTL]"),
                     button("Contraption: Export", "[OPE]"),
                     button("Contraption: Import", "[OPI]"), button("Scene: Export", "[OSE]"),
                     button("Scene: Import", "[OSI]")};
}

void add_graphics_buttons(UiPanel& panel)
{
    panel.buttons = {button("Fullscreen", "[OGF]"), button("VSync", "[OGV]"),
                     button("FPS Overlay", "[OGS]"), button("Graphics Settings", "[OG*]")};
}

const char* tool_name(EditorTool tool) noexcept
{
    switch (tool) {
    case EditorTool::Select: return "Select [S]";
    case EditorTool::Track: return "Track [T]";
    case EditorTool::Treadmill: return "Treadmill [Y]";
    case EditorTool::Ball: return "Ball Gen [B]";
    case EditorTool::Box: return "Box Gen [X]";
    case EditorTool::Killer: return "Killer [K]";
    case EditorTool::StairLifter: return "Stairstep Lifter [R]";
    case EditorTool::Lifter: return "Vertical Lifter [V]";
    }
    return "Select [S]";
}

const char* entity_kind_label(EntityKind kind) noexcept
{
    switch (kind) {
    case EntityKind::BallGenerator: return "Ball Generator";
    case EntityKind::BoxGenerator: return "Box Generator";
    case EntityKind::Killer: return "Killer";
    case EntityKind::Track: return "Track";
    case EntityKind::Treadmill: return "Treadmill (Conveyor)";
    case EntityKind::StairLifter: return "Stairstep Lifter";
    case EntityKind::VerticalLifter: return "Vertical Lifter";
    case EntityKind::Contraption: return "Contraption";
    case EntityKind::Ball: return "Ball";
    case EntityKind::Box: return "Box";
    case EntityKind::Wall: return "Wall";
    }
    return "Object";
}

bool snap_to_existing_endcap(const std::vector<SceneObjectSummary>& objects,
                             const Vec3& candidate,
                             Vec3& snapped_out,
                             float max_dist = 0.85F) noexcept
{
    float best_d2 = max_dist * max_dist;
    bool found = false;
    for (const auto& obj : objects) {
        if (obj.kind != EntityKind::Track && obj.kind != EntityKind::Treadmill) continue;
        for (const Vec3& ep : {obj.track_start, obj.track_finish}) {
            const float dx = ep.x - candidate.x;
            const float dz = ep.z - candidate.z;
            const float d2 = dx * dx + dz * dz;
            if (d2 <= best_d2) {
                best_d2 = d2;
                snapped_out = ep;
                found = true;
            }
        }
    }
    return found;
}

#if defined(MRM_UI_RENDER_REAL_DEPS)
std::size_t g_sdl_video_refcount = 0U;
std::array<char, 4096> g_dsl_text{
    'c', 'o', 'n', 't', 'r', 'a', 'p', 't', 'i', 'o', 'n', '\n',
    'n', 'a', 'm', 'e', ':', 'd', 'e', 'm', 'o', '\n',
    's', 'h', 'a', 'p', 'e', ':', '0', ',', '0', ' ', 't', 'o', ' ', '2', ',', '1', '\n', '\0'};

bool ImGuiButtonWithWhiteBadge(const char* label, const char* badge, bool highlighted = false)
{
    const ImVec2 label_sz = ImGui::CalcTextSize(label);
    const ImVec2 badge_sz = ImGui::CalcTextSize(badge);
    const float pad_x = ImGui::GetStyle().FramePadding.x;
    const float pad_y = ImGui::GetStyle().FramePadding.y;
    const float badge_w = badge_sz.x + 10.0F;
    const float min_w = label_sz.x + pad_x * 2.0F + badge_w + 14.0F;
    const float btn_h = std::max(label_sz.y, badge_sz.y) + pad_y * 2.0F + 2.0F;

    if (highlighted) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14F, 0.44F, 0.72F, 1.0F));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20F, 0.52F, 0.84F, 1.0F));
    }
    ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0F, 0.5F));
    const bool pressed = ImGui::Button(label, ImVec2(min_w, btn_h));
    ImGui::PopStyleVar();
    if (highlighted) {
        ImGui::PopStyleColor(2);
    }

    const ImVec2 max = ImGui::GetItemRectMax();
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 badge_min(max.x - badge_w - 4.0F, min.y + (btn_h - (badge_sz.y + 4.0F)) * 0.5F);
    const ImVec2 badge_max(max.x - 4.0F, badge_min.y + badge_sz.y + 4.0F);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(badge_min, badge_max, IM_COL32(248, 250, 252, 255), 3.0F);
    draw->AddText(ImVec2(badge_min.x + 5.0F, badge_min.y + 2.0F),
                  IM_COL32(15, 23, 42, 255), badge);
    return pressed;
}

void set_clipboard_text(std::string_view text)
{
    const std::string value(text);
    (void)SDL_SetClipboardText(value.c_str());
}

std::string clipboard_text()
{
    char* text = SDL_GetClipboardText();
    if (text == nullptr) return {};
    std::string result(text);
    SDL_free(text);
    return result;
}

std::string serialize_profile_str(const TrackProfile& prof)
{
    char buf[128]{};
    std::snprintf(buf, sizeof(buf), "%.4g", static_cast<double>(prof.grid > 0.0F ? prof.grid : 10.0F));
    std::string out(buf);
    for (const auto& s : prof.segments) {
        std::snprintf(buf, sizeof(buf), ",%.4g,%.4g,%.4g,%.4g",
                      static_cast<double>(s.x0), static_cast<double>(s.y0),
                      static_cast<double>(s.x1), static_cast<double>(s.y1));
        out += buf;
    }
    return out;
}

void draw_profile_canvas(std::string& active_profile_str,
                         SceneObjectSummary* selected,
                         const UiCallbacks& callbacks)
{
    static TrackProfile current_prof =
        TrackProfile::parse("10,0,4,2,0,2,0,8,0,8,0,10,4").value_or(TrackProfile{10.0F, {}});
    static bool initialized_prof = false;
    static bool has_pending_pt = false;
    static float pending_x = 0.0F;
    static float pending_y = 0.0F;
    if (!initialized_prof) {
        if (auto p = TrackProfile::parse(active_profile_str); p.has_value()) current_prof = *p;
        initialized_prof = true;
    }

    ImGui::Text("Active 2D Profile: %s", active_profile_str.c_str());
    const char* presets[] = {
        "Standard-U (Closed)",
        "Discontinuous Size-Sorter",
        "Wide-U Chute",
        "V-Groove",
        "Dual-Rail",
        "High-Walled-U"
    };
    const char* preset_strs[] = {
        "10,0,4,2,0,2,0,8,0,8,0,10,4",
        "10,0,2,2,0,8,0,10,2",
        "10,0,3,1,0,1,0,9,0,9,0,10,3",
        "10,0,5,5,0,5,0,10,5",
        "10,2,0,2,3,8,0,8,3",
        "10,0,7,2,0,2,0,8,0,8,0,10,7"
    };
    static int preset_idx = 0;
    if (ImGui::Combo("Presets [OTD]", &preset_idx, presets, 6)) {
        active_profile_str = preset_strs[preset_idx];
        if (auto p = TrackProfile::parse(active_profile_str); p.has_value()) current_prof = *p;
        has_pending_pt = false;
    }

    const float avail_w = std::clamp(ImGui::GetContentRegionAvail().x - 8.0F, 160.0F, 320.0F);
    const ImVec2 canvas_size(avail_w, 170.0F);
    const ImVec2 canvas_min = ImGui::GetCursorScreenPos();
    const ImVec2 canvas_max(canvas_min.x + canvas_size.x, canvas_min.y + canvas_size.y);
    ImGui::InvisibleButton("##profile_canvas", canvas_size);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(canvas_min, canvas_max, IM_COL32(20, 26, 34, 255), 4.0F);
    const float g = current_prof.grid > 0.0F ? current_prof.grid : 10.0F;
    const int grid_steps = std::clamp(static_cast<int>(std::round(g)), 4, 20);
    for (int i = 0; i <= grid_steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(grid_steps);
        const float x = canvas_min.x + canvas_size.x * t;
        const float y = canvas_min.y + canvas_size.y * t;
        draw->AddLine(ImVec2(x, canvas_min.y), ImVec2(x, canvas_max.y), IM_COL32(48, 58, 72, 255));
        draw->AddLine(ImVec2(canvas_min.x, y), ImVec2(canvas_max.x, y), IM_COL32(48, 58, 72, 255));
    }
    auto to_screen = [&](float px, float py) {
        return ImVec2(canvas_min.x + (px / g) * canvas_size.x,
                      canvas_max.y - (py / g) * canvas_size.y);
    };
    for (const auto& seg : current_prof.segments) {
        draw->AddLine(to_screen(seg.x0, seg.y0), to_screen(seg.x1, seg.y1),
                      IM_COL32(56, 189, 248, 255), 2.5F);
    }
    if (has_pending_pt) {
        draw->AddCircleFilled(to_screen(pending_x, pending_y), 4.5F, IM_COL32(74, 222, 128, 255));
    }
    if (ImGui::IsItemClicked()) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const float gx = std::round(std::clamp((mouse.x - canvas_min.x) / canvas_size.x, 0.0F, 1.0F) * g);
        const float gy = std::round(std::clamp((canvas_max.y - mouse.y) / canvas_size.y, 0.0F, 1.0F) * g);
        if (!has_pending_pt) {
            pending_x = gx;
            pending_y = gy;
            has_pending_pt = true;
        } else {
            if (std::fabs(gx - pending_x) > 1e-3F || std::fabs(gy - pending_y) > 1e-3F) {
                current_prof.segments.push_back(ProfileSegment{pending_x, pending_y, gx, gy});
                active_profile_str = serialize_profile_str(current_prof);
            }
            has_pending_pt = false;
        }
    }

    if (ImGuiButtonWithWhiteBadge("Invert", "[OTI]")) {
        current_prof.invert();
        active_profile_str = serialize_profile_str(current_prof);
    }
    ImGui::SameLine();
    if (ImGuiButtonWithWhiteBadge("Capture", "[OTC]") && selected != nullptr && !selected->profile_str.empty()) {
        if (auto p = TrackProfile::parse(selected->profile_str); p.has_value()) {
            current_prof = *p;
            active_profile_str = selected->profile_str;
        }
    }
    if (ImGuiButtonWithWhiteBadge("Apply", "[OTA]")) {
        active_profile_str = serialize_profile_str(current_prof);
        if (selected != nullptr && (selected->kind == EntityKind::Track || selected->kind == EntityKind::Treadmill)) {
            selected->profile_str = active_profile_str;
            if (callbacks.on_update_object) callbacks.on_update_object(selected->uuid, *selected);
        }
        if (callbacks.on_apply_profile) callbacks.on_apply_profile(active_profile_str);
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear Segments")) {
        current_prof.segments.clear();
        has_pending_pt = false;
    }
}

void draw_real_ui(const UiFrame& frame, const UiCallbacks& callbacks,
                  std::vector<SceneObjectSummary>& objects, std::string& selected_uuid,
                  EditorTool& active_tool, float& build_y, bool& dock_layout_built,
                  std::string& active_profile_str, const std::string& active_sample_name,
                  OrbitCameraState& camera, bool drawing_track)
{
    const ImGuiDockNodeFlags dock_flags = frame.backend == UiBackend::OptionalNative
                                               ? ImGuiDockNodeFlags_PassthruCentralNode
                                               : ImGuiDockNodeFlags_None;
    const ImGuiID dock_id = ImGui::GetID("MRMViewportDock");
    if (!dock_layout_built) {
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::DockBuilderRemoveNode(dock_id);
        ImGui::DockBuilderAddNode(dock_id, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dock_id, viewport->WorkSize);
        ImGuiID top = 0U, center = dock_id, left = 0U, left_bottom = 0U, right = 0U, right_bottom = 0U;
        ImGui::DockBuilderSplitNode(center, ImGuiDir_Up, 0.12F, &top, &center);
        ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.19F, &left, &center);
        ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.27F, &right, &center);
        ImGui::DockBuilderSplitNode(left, ImGuiDir_Down, 0.38F, &left_bottom, &left);
        ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, 0.44F, &right_bottom, &right);
        ImGui::DockBuilderDockWindow("Top Transport HUD", top);
        ImGui::DockBuilderDockWindow("Tool Palette", left);
        ImGui::DockBuilderDockWindow("Groups and Saved Cameras", left_bottom);
        ImGui::DockBuilderDockWindow("Context Inspector", right);
        ImGui::DockBuilderDockWindow("Track Profile Canvas", right_bottom);
        ImGui::DockBuilderDockWindow("Contraption DSL Editor", right_bottom);
        ImGui::DockBuilderDockWindow("Graphics Settings", right_bottom);
        ImGui::DockBuilderFinish(dock_id);
        dock_layout_built = true;
    }
    ImGui::DockSpaceOverViewport(dock_id, ImGui::GetMainViewport(), dock_flags);

    // 1. Top Transport HUD + Sample Scene Switcher + Quick Controls Guide
    ImGui::Begin("Top Transport HUD", nullptr, ImGuiWindowFlags_NoScrollbar);
    if (ImGuiButtonWithWhiteBadge(frame.layout_state.simulation_running ? "Pause" : "Play", "[Space]") && callbacks.play_pause) {
        callbacks.play_pause();
    }
    ImGui::SameLine();
    if (ImGuiButtonWithWhiteBadge("Reset", "[Bksp]") && callbacks.reset) callbacks.reset();
    ImGui::SameLine();
    if (ImGuiButtonWithWhiteBadge("Clear Balls/Boxes", "[Del]") && callbacks.clear_dynamic) callbacks.clear_dynamic();
    ImGui::SameLine();
    if (ImGuiButtonWithWhiteBadge("Undo", "[Ctrl+Z]") && callbacks.on_undo) callbacks.on_undo();
    ImGui::SameLine();
    if (ImGuiButtonWithWhiteBadge("Redo", "[Ctrl+Y]") && callbacks.on_redo) callbacks.on_redo();
    ImGui::SameLine();

    static constexpr const char* kSamples[] = {
        "Studio Showcase",
        "Y-full-scene.txt",
        "MRMscene.txt",
        "GT-01_ball-sorter.txt",
        "GT-02_box-flipper.txt",
        "GT-03_ferris-wheel.txt",
        "GT-04_bullet-puncher.txt",
        "GT-05_ball-color-sorter.txt",
        "GT-06_rotating-feeder.txt",
        "GT-07_paddle-sorter.txt",
        "GT-08_drop-bottom-sorter.txt",
        "GT-09_bucket-chain.txt",
        "GT-10_batch-releaser.txt",
        "GT-12_nested-lifter.txt",
        "GT-14_pinball.txt"
    };
    int current_sample_idx = 0;
    for (int i = 0; i < 15; ++i) {
        if (active_sample_name == kSamples[i]) {
            current_sample_idx = i;
            break;
        }
    }
    ImGui::SetNextItemWidth(195.0F);
    if (ImGui::Combo("Sample", &current_sample_idx, kSamples, 15) && callbacks.load_sample) {
        callbacks.load_sample(kSamples[current_sample_idx]);
    }
    ImGui::SameLine();
    ImGui::Text("FPS %.0f | Bodies %zu | Tool: %s%s",
                frame.layout_state.fps,
                frame.layout_state.instance_count,
                tool_name(active_tool),
                drawing_track ? " (Click Finish / H,L height / Esc stop)" : "");
    ImGui::TextColored(ImVec4(0.68F, 0.85F, 0.98F, 1.0F),
                       "Controls: Right-Drag Orbit | Shift+Right/Mid-Drag Pan | Wheel Zoom | [T]/[Y] Click Start->Finish Track | [B]/[X]/[K] Click Spawn | [S] Click Object to Edit");
    ImGui::End();

    // 2. Left Dock: Tool Palette
    ImGui::Begin("Tool Palette");
    for (const auto& item : frame.panels[1].buttons) {
        const bool is_active =
            (item.label == "Select" && active_tool == EditorTool::Select) ||
            (item.label == "Track" && active_tool == EditorTool::Track) ||
            (item.label == "Treadmill" && active_tool == EditorTool::Treadmill) ||
            (item.label == "Ball Generator" && active_tool == EditorTool::Ball) ||
            (item.label == "Box Generator" && active_tool == EditorTool::Box) ||
            (item.label == "Killer" && active_tool == EditorTool::Killer) ||
            (item.label == "Stairstep Lifter" && active_tool == EditorTool::StairLifter) ||
            (item.label == "Vertical Lifter" && active_tool == EditorTool::Lifter);

        if (ImGuiButtonWithWhiteBadge(item.label.c_str(), item.hotkey_badge.c_str(), is_active)) {
            if (item.label == "Track") active_tool = EditorTool::Track;
            else if (item.label == "Treadmill") active_tool = EditorTool::Treadmill;
            else if (item.label == "Ball Generator") active_tool = EditorTool::Ball;
            else if (item.label == "Box Generator") active_tool = EditorTool::Box;
            else if (item.label == "Killer") active_tool = EditorTool::Killer;
            else if (item.label == "Stairstep Lifter") active_tool = EditorTool::StairLifter;
            else if (item.label == "Vertical Lifter") active_tool = EditorTool::Lifter;
            else if (item.label == "Select") active_tool = EditorTool::Select;
            else if (item.label == "Deselect") selected_uuid.clear();
            else if (item.label == "Duplicate Above" && !selected_uuid.empty() && callbacks.on_duplicate_object) {
                callbacks.on_duplicate_object(selected_uuid);
            } else if (callbacks.spawn_tool) {
                callbacks.spawn_tool(item.label);
            }
        }
    }
    ImGui::SeparatorText("3D Placement Height");
    ImGui::SetNextItemWidth(110.0F);
    ImGui::DragFloat("Build Y (m)", &build_y, 0.25F, -20.0F, 60.0F, "%.2f");
    ImGui::End();

    // 3. Left-Bottom Dock: Groups & Saved Cameras
    ImGui::Begin("Groups and Saved Cameras");
    static std::array<OrbitCameraState, 3> saved_cams{camera, camera, camera};
    if (ImGuiButtonWithWhiteBadge("Main Camera", "[Main]")) {
        camera = OrbitCameraState{{4.0F, 2.0F, 0.0F}, {}, 0.72F, 0.52F, 22.0F};
    }
    for (std::size_t c = 0; c < 3; ++c) {
        const std::string lbl = "Camera " + std::to_string(c + 1U);
        const std::string bdg = "[" + std::to_string(c + 1U) + "]";
        if (ImGuiButtonWithWhiteBadge(lbl.c_str(), bdg.c_str())) camera = saved_cams[c];
        ImGui::SameLine();
        const std::string save_lbl = "Save##cam" + std::to_string(c);
        if (ImGui::SmallButton(save_lbl.c_str())) saved_cams[c] = camera;
    }
    ImGui::SeparatorText("Groups 1-9");
    for (int group = 1; group <= 9; ++group) {
        const std::string label = "G" + std::to_string(group);
        ImGuiButtonWithWhiteBadge(label.c_str(), ("[" + std::to_string(group) + "]").c_str());
        if (group % 3 != 0) ImGui::SameLine();
    }
    ImGui::End();

    // 4. Right Dock: Scene Objects + Live Context Inspector
    ImGui::Begin("Context Inspector");
    ImGui::SeparatorText("Scene Objects (Click to Select)");
    ImGui::BeginChild("##scene_obj_list", ImVec2(0.0F, 110.0F), ImGuiChildFlags_Borders);
    for (const auto& object : objects) {
        const bool active = object.uuid == selected_uuid;
        const std::string row = (object.name.empty() ? object.uuid : object.name) +
                                " [" + entity_kind_label(object.kind) + "]##" + object.uuid;
        if (ImGui::Selectable(row.c_str(), active)) {
            selected_uuid = object.uuid;
            active_tool = EditorTool::Select;
            if (callbacks.on_select_object) callbacks.on_select_object(selected_uuid);
        }
    }
    ImGui::EndChild();

    SceneObjectSummary* selected = nullptr;
    for (auto& object : objects) {
        if (object.uuid == selected_uuid) {
            selected = &object;
            break;
        }
    }

    if (selected == nullptr) {
        ImGui::TextDisabled("No object selected.\nClick an object in 3D ([S]) or above list,\nor pick [T] Track / [B] Ball Gen and click in 3D!");
    } else {
        ImGui::SeparatorText(entity_kind_label(selected->kind));
        ImGui::Text("ID: %s", selected->uuid.c_str());
        if (ImGuiButtonWithWhiteBadge("Duplicate Above", "[C]") && callbacks.on_duplicate_object) {
            callbacks.on_duplicate_object(selected_uuid);
        }
        ImGui::SameLine();
        if (ImGuiButtonWithWhiteBadge("Delete Object", "[Del]")) {
            const std::string to_del = selected_uuid;
            selected_uuid.clear();
            if (callbacks.on_delete_object) callbacks.on_delete_object(to_del);
            selected = nullptr;
        }
    }

    if (selected != nullptr) {
        bool changed = false;
        if (selected->kind == EntityKind::Track || selected->kind == EntityKind::Treadmill) {
            float s_pos[3]{selected->track_start.x, selected->track_start.y, selected->track_start.z};
            float f_pos[3]{selected->track_finish.x, selected->track_finish.y, selected->track_finish.z};
            if (ImGui::DragFloat3("Start Pos", s_pos, 0.1F)) {
                selected->track_start = {s_pos[0], s_pos[1], s_pos[2]};
                changed = true;
            }
            if (ImGui::DragFloat3("Finish Pos", f_pos, 0.1F)) {
                selected->track_finish = {f_pos[0], f_pos[1], f_pos[2]};
                changed = true;
            }
            changed |= ImGui::SliderFloat("Start Width", &selected->track_width, 0.4F, 4.0F);
            changed |= ImGui::SliderFloat("Finish Width", &selected->track_finish_width, 0.4F, 4.0F);
            changed |= ImGui::SliderInt("Sections", &selected->track_sections, 4, 48);
            changed |= ImGui::Checkbox("Side Walls [W]", &selected->side_walls);
            ImGui::SameLine();
            changed |= ImGui::Checkbox("Start Horiz", &selected->start_endcap);
            ImGui::SameLine();
            changed |= ImGui::Checkbox("End Horiz", &selected->finish_endcap);
            if (selected->kind == EntityKind::Treadmill) {
                changed |= ImGui::SliderFloat("Belt Speed", &selected->track_speed, -15.0F, 15.0F);
            }
            changed |= ImGui::Checkbox("Motor [M]", &selected->motor_enabled);
            if (selected->motor_enabled) {
                ImGui::SameLine();
                changed |= ImGui::Checkbox("Reverse", &selected->motor_reversed);
                changed |= ImGui::SliderInt("Motor Cogs", &selected->motor_cogs, 1, 16);
                changed |= ImGui::SliderFloat("Motor Freq", &selected->motor_frequency, 0.1F, 5.0F);
            }
            if (ImGuiButtonWithWhiteBadge("Higher +0.5m", "[H]")) {
                selected->track_start.y += 0.5F;
                selected->track_finish.y += 0.5F;
                changed = true;
            }
            ImGui::SameLine();
            if (ImGuiButtonWithWhiteBadge("Lower -0.5m", "[L]")) {
                selected->track_start.y -= 0.5F;
                selected->track_finish.y -= 0.5F;
                changed = true;
            }
            if (ImGuiButtonWithWhiteBadge("Match Height", "[M]")) {
                selected->track_finish.y = selected->track_start.y;
                changed = true;
            }
            ImGui::SameLine();
            if (ImGuiButtonWithWhiteBadge("Extend", "[E]")) {
                const Vec3 dir{selected->track_finish.x - selected->track_start.x,
                               selected->track_finish.y - selected->track_start.y,
                               selected->track_finish.z - selected->track_start.z};
                const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
                const Vec3 step = len > 0.1F ? Vec3{dir.x / len * 4.0F, -1.0F, dir.z / len * 4.0F}
                                             : Vec3{4.0F, -1.0F, 0.0F};
                if (callbacks.on_create_track) {
                    callbacks.on_create_track(UiCallbacks::TrackCreateRequest{
                        selected->track_finish,
                        Vec3{selected->track_finish.x + step.x, selected->track_finish.y + step.y, selected->track_finish.z + step.z},
                        selected->track_finish_width,
                        selected->kind == EntityKind::Treadmill,
                        selected->finish_endcap,
                        true,
                        selected->profile_str});
                }
            }
        } else if (selected->kind == EntityKind::BallGenerator || selected->kind == EntityKind::BoxGenerator) {
            float pos[3]{selected->position.x, selected->position.y, selected->position.z};
            if (ImGui::DragFloat3("Position", pos, 0.1F)) {
                selected->position = {pos[0], pos[1], pos[2]};
                changed = true;
            }
            changed |= ImGui::Checkbox("Turned On", &selected->generator_on);
            ImGui::SameLine();
            changed |= ImGui::Checkbox("Unlimited", &selected->generator_unlimited);
            if (!selected->generator_unlimited) {
                changed |= ImGui::SliderInt("Count", &selected->generator_count, 1, 500);
            }
            changed |= ImGui::SliderFloat("Sec / Item", &selected->seconds_per_item, 0.08F, 4.0F);
            changed |= ImGui::SliderFloat("Item Size", &selected->item_size, 0.12F, 0.90F);
            const char* cmodes[] = {"Fixed Color", "Random Color", "Size-Mapped"};
            int cm = static_cast<int>(selected->color_mode);
            if (ImGui::Combo("Color Mode", &cm, cmodes, 3)) {
                selected->color_mode = static_cast<std::uint8_t>(cm);
                changed = true;
            }
            static constexpr const char* kColorNames[7] = {"red", "orange", "yellow", "green", "blue", "white", "purple"};
            for (std::size_t ci = 0; ci < 7; ++ci) {
                const ColorRgba pc = theme::kPalette[ci];
                if (ImGui::ColorButton(kColorNames[ci], ImVec4(pc.r, pc.g, pc.b, 1.0F))) {
                    selected->fixed_color = static_cast<std::uint8_t>(ci);
                    selected->color_mode = 0U;
                    changed = true;
                }
                if (ci + 1 < 7) ImGui::SameLine();
            }
        } else {
            float pos[3]{selected->position.x, selected->position.y, selected->position.z};
            if (ImGui::DragFloat3("Position", pos, 0.1F)) {
                selected->position = {pos[0], pos[1], pos[2]};
                changed = true;
            }
            if (selected->kind == EntityKind::StairLifter || selected->kind == EntityKind::VerticalLifter) {
                changed |= ImGui::SliderInt("Steps", &selected->lifter_steps, 2, 16);
                changed |= ImGui::SliderFloat("Step Height", &selected->lifter_height, 0.2F, 2.0F);
                changed |= ImGui::SliderFloat("Rotation (deg)", &selected->lifter_angle, -180.0F, 180.0F);
            }
        }
        if (changed && callbacks.on_update_object) {
            callbacks.on_update_object(selected->uuid, *selected);
        }
    }
    ImGui::End();

    // 5. Right-Bottom Tabbed Panels: Track Profile Canvas, Contraption DSL, Graphics & Clipboard
    ImGui::Begin("Track Profile Canvas");
    draw_profile_canvas(active_profile_str, selected, callbacks);
    if (ImGuiButtonWithWhiteBadge("Export Track STL", "[OTL]")) {
        if (callbacks.on_export_stl_text) {
            const std::string stl = callbacks.on_export_stl_text(selected_uuid);
            if (!stl.empty()) set_clipboard_text(stl);
        }
    }
    ImGui::End();

    ImGui::Begin("Contraption DSL Editor");
    ImGui::InputTextMultiline("##dsl", g_dsl_text.data(), g_dsl_text.size(), ImVec2(-1.0F, 140.0F));
    const DslValidationResult diagnostics = ContraptionDslValidator{}.validate(
        std::string_view(g_dsl_text.data()));
    if (diagnostics.valid) {
        ImGui::TextColored(ImVec4(0.35F, 0.9F, 0.45F, 1.0F),
                           "DSL valid (vertices=%zu)", diagnostics.vertices);
    } else {
        ImGui::TextColored(ImVec4(1.0F, 0.35F, 0.25F, 1.0F), "DSL errors: %zu",
                           diagnostics.diagnostics.size());
        for (const DslDiagnostic& diagnostic : diagnostics.diagnostics) {
            ImGui::Text("L%zu: %s", diagnostic.line, diagnostic.message.c_str());
        }
    }
    if (ImGuiButtonWithWhiteBadge("Spawn / Apply DSL", "[P]") && diagnostics.valid && callbacks.apply_dsl) {
        callbacks.apply_dsl(std::string_view(g_dsl_text.data()));
    }
    if (ImGuiButtonWithWhiteBadge("Paste Clipboard", "[OPI]")) {
        const std::string pasted = clipboard_text();
        if (!pasted.empty()) {
            const std::size_t count = std::min(pasted.size(), g_dsl_text.size() - 1U);
            std::copy_n(pasted.begin(), count, g_dsl_text.begin());
            g_dsl_text[count] = '\0';
        }
        if (callbacks.apply_dsl) callbacks.apply_dsl(std::string_view(g_dsl_text.data()));
    }
    ImGui::SameLine();
    if (ImGuiButtonWithWhiteBadge("Copy DSL", "[OPE]")) {
        if (callbacks.on_export_contraption_text) {
            const std::string dsl = callbacks.on_export_contraption_text();
            set_clipboard_text(dsl.empty() ? std::string_view(g_dsl_text.data()) : std::string_view(dsl));
        } else {
            set_clipboard_text(std::string_view(g_dsl_text.data()));
        }
    }
    ImGui::End();

    ImGui::Begin("Graphics Settings");
    ImGuiButtonWithWhiteBadge("Fullscreen", "[OGF]");
    ImGui::SameLine();
    ImGuiButtonWithWhiteBadge("VSync", "[OGV]");
    ImGuiButtonWithWhiteBadge("FPS Overlay", "[OGS]");
    static bool dark_studio = true;
    static float ui_scale = 1.0F;
    ImGui::Checkbox("Dark Studio", &dark_studio);
    if (ImGui::SliderFloat("UI Scale", &ui_scale, 0.8F, 1.5F)) {
        ImGui::GetIO().FontGlobalScale = ui_scale;
    }
    ImGui::SeparatorText("Scene Clipboard");
    if (ImGuiButtonWithWhiteBadge("Export Scene", "[OSE]") && callbacks.on_export_scene_text) {
        const std::string txt = callbacks.on_export_scene_text();
        if (!txt.empty()) set_clipboard_text(txt);
    }
    ImGui::SameLine();
    if (ImGuiButtonWithWhiteBadge("Import Scene", "[OSI]") && callbacks.on_import_scene_text) {
        const std::string pasted = clipboard_text();
        if (!pasted.empty()) callbacks.on_import_scene_text(pasted);
    }
    ImGui::End();
}
#endif

} // namespace

std::size_t UiFrame::button_count() const noexcept
{
    std::size_t count = 0;
    for (const UiPanel& panel : panels) count += panel.buttons.size();
    return count;
}

std::size_t UiFrame::white_badge_count() const noexcept
{
    std::size_t count = 0;
    for (const UiPanel& panel : panels) {
        count += static_cast<std::size_t>(std::count_if(
            panel.buttons.begin(), panel.buttons.end(),
            [](const UiButton& item) { return item.white_hotkey_badge && !item.hotkey_badge.empty(); }));
    }
    return count;
}

UiApp::UiApp(UiAppConfig config) : config_(config)
{
    if (!std::isfinite(config_.ui_scale) || config_.ui_scale <= 0.0F) config_.ui_scale = 1.0F;
    camera_.target = Vec3{4.5F, 2.0F, 0.0F};
    camera_.yaw = 0.85F;
    camera_.pitch = 0.48F;
    camera_.distance = 22.0F;
}

UiApp::~UiApp() { shutdown(); }

bool UiApp::native_backend_compiled() noexcept
{
#if defined(MRM_UI_RENDER_REAL_DEPS)
    return true;
#else
    return false;
#endif
}

bool UiApp::initialize()
{
    if (initialized_) return true;
#if defined(MRM_UI_RENDER_REAL_DEPS)
    if (g_sdl_video_refcount == 0U) {
        if (config_.headless) {
            SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
        }
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            if (!config_.headless) {
                SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
                if (!SDL_Init(SDL_INIT_VIDEO)) return false;
            } else {
                return false;
            }
        }
    }
    ++g_sdl_video_refcount;

    bool use_gpu = !config_.headless && config_.enable_opengl;
    if (use_gpu) {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
        SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    }
    SDL_WindowFlags window_flags = config_.headless ? SDL_WINDOW_HIDDEN : SDL_WINDOW_RESIZABLE;
    if (use_gpu) window_flags = static_cast<SDL_WindowFlags>(window_flags | SDL_WINDOW_OPENGL);
    SDL_Window* window = SDL_CreateWindow("Marble Run Maker (MRM)", 1280, 720, window_flags);
    SDL_GLContext gl_context = nullptr;
    if (window != nullptr && use_gpu) {
        gl_context = SDL_GL_CreateContext(window);
        if (gl_context == nullptr) use_gpu = false;
    }
    if (window == nullptr || !imgui_backend_.initialize(
            ImGuiBackendConfig{window, gl_context, !use_gpu, true, use_gpu})) {
        if (window != nullptr) SDL_DestroyWindow(window);
        --g_sdl_video_refcount;
        if (g_sdl_video_refcount == 0U) {
            SDL_Quit();
        }
        return false;
    }
    sdl_window_ = window;
    real_ui_active_ = true;
    gpu_window_active_ = use_gpu;
#endif
    backend_ = (gpu_window_active_ && !config_.headless && config_.prefer_native_backend && native_backend_compiled())
                   ? UiBackend::OptionalNative : UiBackend::Headless;
    initialized_ = true;
    return true;
}

void UiApp::shutdown() noexcept
{
#if defined(MRM_UI_RENDER_REAL_DEPS)
    if (real_ui_active_) {
        imgui_backend_.shutdown();
        real_ui_active_ = false;
    }
    if (sdl_window_ != nullptr) {
        if (gpu_window_active_) {
            SDL_GL_DestroyContext(SDL_GL_GetCurrentContext());
        }
        SDL_DestroyWindow(static_cast<SDL_Window*>(sdl_window_));
        sdl_window_ = nullptr;
    }
    if (initialized_ && g_sdl_video_refcount > 0U) {
        --g_sdl_video_refcount;
        if (g_sdl_video_refcount == 0U) {
            SDL_Quit();
        }
    }
#endif
    initialized_ = false;
    backend_ = UiBackend::Headless;
    gpu_window_active_ = false;
    quit_requested_ = false;
}

std::string_view UiApp::video_driver_name() const noexcept
{
#if defined(MRM_UI_RENDER_REAL_DEPS)
    const char* name = SDL_GetCurrentVideoDriver();
    return name == nullptr ? std::string_view{} : std::string_view(name);
#else
    return {};
#endif
}

bool UiApp::capture_framebuffer_png(const std::string_view path) const noexcept
{
#if defined(MRM_UI_RENDER_REAL_DEPS)
    return gpu_window_active_ && detail::write_current_framebuffer_png(sdl_window_, path, true);
#else
    (void)path;
    return false;
#endif
}

Ray3 UiApp::screen_to_ray(float screen_x, float screen_y, float width, float height) const noexcept
{
    const Vec3 target{camera_.target.x + camera_.pan.x, camera_.target.y + camera_.pan.y,
                      camera_.target.z + camera_.pan.z};
    const float cp = std::cos(camera_.pitch), sp = std::sin(camera_.pitch);
    const Vec3 eye{target.x + camera_.distance * cp * std::cos(camera_.yaw),
                   target.y + camera_.distance * sp,
                   target.z + camera_.distance * cp * std::sin(camera_.yaw)};
    const auto normalize = [](Vec3 v) {
        const float length = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        return length > 1.0e-6F ? Vec3{v.x / length, v.y / length, v.z / length} : Vec3{0.0F, 0.0F, -1.0F};
    };
    const auto cross = [](Vec3 a, Vec3 b) {
        return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    };
    const Vec3 forward = normalize(Vec3{target.x - eye.x, target.y - eye.y, target.z - eye.z});
    const Vec3 right = normalize(cross(forward, Vec3{0.0F, 1.0F, 0.0F}));
    const Vec3 up = cross(right, forward);
    const float safe_width = std::max(width, 1.0F), safe_height = std::max(height, 1.0F);
    const float aspect = safe_width / safe_height, tangent = std::tan(0.5235987756F);
    const float nx = (2.0F * screen_x / safe_width - 1.0F) * aspect * tangent;
    const float ny = (1.0F - 2.0F * screen_y / safe_height) * tangent;
    return Ray3{eye, normalize(Vec3{forward.x + right.x * nx + up.x * ny,
                                    forward.y + right.y * nx + up.y * ny,
                                    forward.z + right.z * nx + up.z * ny})};
}

bool UiApp::intersect_horizontal_plane(const Ray3& ray, float y, Vec3& hit) noexcept
{
    if (std::abs(ray.direction.y) < 1.0e-5F) return false;
    const float t = (y - ray.origin.y) / ray.direction.y;
    if (!std::isfinite(t) || t < 0.0F || t > 400.0F) return false;
    hit = Vec3{ray.origin.x + ray.direction.x * t, y, ray.origin.z + ray.direction.z * t};
    return std::isfinite(hit.x) && std::isfinite(hit.z);
}

std::string_view UiApp::pick_scene_object(const RenderSceneSnapshot& snapshot, const Ray3& ray) noexcept
{
    const auto axis = [](float origin, float direction, float lo, float hi, float& near_t, float& far_t) {
        if (std::abs(direction) < 1.0e-7F) return origin >= lo && origin <= hi;
        float a = (lo - origin) / direction, b = (hi - origin) / direction;
        if (a > b) std::swap(a, b);
        near_t = std::max(near_t, a);
        far_t = std::min(far_t, b);
        return near_t <= far_t;
    };
    float best = std::numeric_limits<float>::max();
    std::string_view result{};
    for (const auto& object : snapshot.editor_objects) {
        if (object.kind == EntityKind::Track || object.kind == EntityKind::Treadmill) {
            // Multi-box sampling along the track spline/segment for accurate picking
            constexpr int kSamples = 10;
            const float r = std::max(0.65F, object.track_width * 0.65F);
            for (int s = 0; s <= kSamples; ++s) {
                const float t = static_cast<float>(s) / static_cast<float>(kSamples);
                const Vec3 c{object.track_start.x + (object.track_finish.x - object.track_start.x) * t,
                             object.track_start.y + (object.track_finish.y - object.track_start.y) * t,
                             object.track_start.z + (object.track_finish.z - object.track_start.z) * t};
                float near_t = 0.0F, far_t = std::numeric_limits<float>::max();
                if (axis(ray.origin.x, ray.direction.x, c.x - r, c.x + r, near_t, far_t) &&
                    axis(ray.origin.y, ray.direction.y, c.y - 0.6F, c.y + 0.6F, near_t, far_t) &&
                    axis(ray.origin.z, ray.direction.z, c.z - r, c.z + r, near_t, far_t) &&
                    near_t < best) {
                    best = near_t;
                    result = object.uuid;
                }
            }
        } else {
            const Vec3 c = object.position;
            const Vec3 e{std::max(0.45F, object.half_extents.x + 0.2F),
                         std::max(0.45F, object.half_extents.y + 0.2F),
                         std::max(0.45F, object.half_extents.z + 0.2F)};
            float near_t = 0.0F, far_t = std::numeric_limits<float>::max();
            if (axis(ray.origin.x, ray.direction.x, c.x - e.x, c.x + e.x, near_t, far_t) &&
                axis(ray.origin.y, ray.direction.y, c.y - e.y, c.y + e.y, near_t, far_t) &&
                axis(ray.origin.z, ray.direction.z, c.z - e.z, c.z + e.z, near_t, far_t) &&
                near_t < best) {
                best = near_t;
                result = object.uuid;
            }
        }
    }
    return result;
}

void UiApp::handle_event(const void* raw_event) noexcept
{
#if defined(MRM_UI_RENDER_REAL_DEPS)
    if (raw_event == nullptr) return;
    const auto& event = *static_cast<const SDL_Event*>(raw_event);
    if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
        quit_requested_ = true;
        return;
    }

    const bool imgui_has_ctx = !imgui_backend_.isNoOp() && ImGui::GetCurrentContext() != nullptr;
    const bool want_mouse = imgui_has_ctx && ImGui::GetIO().WantCaptureMouse;
    const bool want_text = imgui_has_ctx && ImGui::GetIO().WantTextInput;

    if (event.type == SDL_EVENT_KEY_DOWN && !want_text) {
        const SDL_Keymod mod = SDL_GetModState();
        const bool ctrl = (mod & SDL_KMOD_CTRL) != 0U;
        switch (event.key.key) {
        case SDLK_ESCAPE:
            drawing_track_ = false;
            break;
        case SDLK_SPACE:
            if (callbacks_.play_pause) callbacks_.play_pause();
            break;
        case SDLK_BACKSPACE:
            if (callbacks_.reset) callbacks_.reset();
            break;
        case SDLK_DELETE:
            if (!selected_object_.empty() && active_tool_ == EditorTool::Select) {
                const std::string id = selected_object_;
                selected_object_.clear();
                if (callbacks_.on_delete_object) callbacks_.on_delete_object(id);
            } else if (callbacks_.clear_dynamic) {
                callbacks_.clear_dynamic();
            }
            break;
        case SDLK_Z:
            if (ctrl && callbacks_.on_undo) callbacks_.on_undo();
            break;
        case SDLK_Y:
            if (ctrl && callbacks_.on_redo) callbacks_.on_redo();
            else { active_tool_ = EditorTool::Treadmill; drawing_track_ = false; }
            break;
        case SDLK_S: active_tool_ = EditorTool::Select; drawing_track_ = false; break;
        case SDLK_T: active_tool_ = EditorTool::Track; drawing_track_ = false; break;
        case SDLK_B: active_tool_ = EditorTool::Ball; drawing_track_ = false; break;
        case SDLK_X: active_tool_ = EditorTool::Box; drawing_track_ = false; break;
        case SDLK_K: active_tool_ = EditorTool::Killer; drawing_track_ = false; break;
        case SDLK_R: active_tool_ = EditorTool::StairLifter; drawing_track_ = false; break;
        case SDLK_V: active_tool_ = EditorTool::Lifter; drawing_track_ = false; break;
        case SDLK_D: selected_object_.clear(); drawing_track_ = false; break;
        case SDLK_C:
            if (!selected_object_.empty() && callbacks_.on_duplicate_object) {
                callbacks_.on_duplicate_object(selected_object_);
            }
            break;
        case SDLK_H:
        case SDLK_L: {
            const float dy = (event.key.key == SDLK_H) ? 0.5F : -0.5F;
            if (drawing_track_) {
                active_build_y_ += dy;
                track_finish_.y = active_build_y_;
            } else if (!selected_object_.empty()) {
                for (auto& obj : editor_objects_) {
                    if (obj.uuid == selected_object_) {
                        if (obj.kind == EntityKind::Track || obj.kind == EntityKind::Treadmill) {
                            obj.track_start.y += dy;
                            obj.track_finish.y += dy;
                        } else {
                            obj.position.y += dy;
                        }
                        if (callbacks_.on_update_object) callbacks_.on_update_object(obj.uuid, obj);
                        break;
                    }
                }
            } else {
                active_build_y_ += dy;
            }
            break;
        }
        case SDLK_M:
            if (drawing_track_) {
                active_build_y_ = track_start_.y;
                track_finish_.y = track_start_.y;
            }
            break;
        case SDLK_W:
            if (!selected_object_.empty()) {
                for (auto& obj : editor_objects_) {
                    if (obj.uuid == selected_object_ &&
                        (obj.kind == EntityKind::Track || obj.kind == EntityKind::Treadmill)) {
                        obj.side_walls = !obj.side_walls;
                        if (callbacks_.on_update_object) callbacks_.on_update_object(obj.uuid, obj);
                        break;
                    }
                }
            }
            break;
        case SDLK_LEFT:
        case SDLK_RIGHT:
        case SDLK_UP:
        case SDLK_DOWN:
            if (!selected_object_.empty()) {
                const float dx = (event.key.key == SDLK_RIGHT) ? 0.5F : (event.key.key == SDLK_LEFT ? -0.5F : 0.0F);
                const float dz = (event.key.key == SDLK_DOWN) ? 0.5F : (event.key.key == SDLK_UP ? -0.5F : 0.0F);
                for (auto& obj : editor_objects_) {
                    if (obj.uuid == selected_object_) {
                        if (obj.kind == EntityKind::Track || obj.kind == EntityKind::Treadmill) {
                            obj.track_start.x += dx; obj.track_start.z += dz;
                            obj.track_finish.x += dx; obj.track_finish.z += dz;
                        } else {
                            obj.position.x += dx; obj.position.z += dz;
                        }
                        if (callbacks_.on_update_object) callbacks_.on_update_object(obj.uuid, obj);
                        break;
                    }
                }
            }
            break;
        default: break;
        }
    } else if (event.type == SDL_EVENT_MOUSE_MOTION && !want_mouse) {
        if ((event.motion.state & SDL_BUTTON_RMASK) != 0U && (SDL_GetModState() & SDL_KMOD_SHIFT) == 0U) {
            camera_.yaw += event.motion.xrel * 0.008F;
            camera_.pitch = std::clamp(camera_.pitch + event.motion.yrel * 0.008F, -1.45F, 1.45F);
        } else if ((event.motion.state & SDL_BUTTON_MMASK) != 0U ||
                   ((event.motion.state & SDL_BUTTON_RMASK) != 0U && (SDL_GetModState() & SDL_KMOD_SHIFT) != 0U)) {
            const float cy = std::cos(camera_.yaw), sy = std::sin(camera_.yaw);
            const Vec3 right{-sy, 0.0F, cy};
            const Vec3 fwd{-cy, 0.0F, -sy};
            const float scale = camera_.distance * 0.0015F;
            camera_.pan.x += (-right.x * event.motion.xrel + fwd.x * event.motion.yrel) * scale;
            camera_.pan.z += (-right.z * event.motion.xrel + fwd.z * event.motion.yrel) * scale;
        } else {
            int width = 1280, height = 720;
            if (sdl_window_ != nullptr) SDL_GetWindowSize(static_cast<SDL_Window*>(sdl_window_), &width, &height);
            const Ray3 ray = screen_to_ray(event.motion.x, event.motion.y, static_cast<float>(width), static_cast<float>(height));
            Vec3 hit{};
            if (intersect_horizontal_plane(ray, active_build_y_, hit)) {
                Vec3 snapped{};
                if ((active_tool_ == EditorTool::Track || active_tool_ == EditorTool::Treadmill) &&
                    snap_to_existing_endcap(editor_objects_, hit, snapped)) {
                    hover_cursor_ = snapped;
                    hover_snapped_ = true;
                } else {
                    hover_cursor_ = hit;
                    hover_snapped_ = false;
                }
                if (drawing_track_) {
                    track_finish_ = hover_cursor_;
                }
            }
        }
    } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT && !want_mouse) {
        int width = 1280, height = 720;
        if (sdl_window_ != nullptr) SDL_GetWindowSize(static_cast<SDL_Window*>(sdl_window_), &width, &height);
        const Ray3 ray = screen_to_ray(event.button.x, event.button.y, static_cast<float>(width), static_cast<float>(height));
        RenderSceneSnapshot current{};
        current.editor_objects = editor_objects_;
        const std::string_view picked = pick_scene_object(current, ray);
        if (active_tool_ == EditorTool::Select) {
            selected_object_ = std::string(picked);
            if (callbacks_.on_select_object) callbacks_.on_select_object(selected_object_);
        } else {
            Vec3 hit{};
            if (intersect_horizontal_plane(ray, active_build_y_, hit)) {
                Vec3 target_pt = hit;
                if ((active_tool_ == EditorTool::Track || active_tool_ == EditorTool::Treadmill) &&
                    snap_to_existing_endcap(editor_objects_, hit, target_pt)) {
                    hover_snapped_ = true;
                }
                if (active_tool_ == EditorTool::Track || active_tool_ == EditorTool::Treadmill) {
                    if (!drawing_track_) {
                        track_start_ = target_pt;
                        active_build_y_ = target_pt.y;
                        track_finish_ = target_pt;
                        drawing_track_ = true;
                    } else {
                        track_finish_ = target_pt;
                        const float dx = track_finish_.x - track_start_.x;
                        const float dy = track_finish_.y - track_start_.y;
                        const float dz = track_finish_.z - track_start_.z;
                        if (dx * dx + dy * dy + dz * dz > 0.09F) {
                            if (callbacks_.on_create_track) {
                                callbacks_.on_create_track(UiCallbacks::TrackCreateRequest{
                                    track_start_,
                                    track_finish_,
                                    1.2F,
                                    active_tool_ == EditorTool::Treadmill,
                                    true,
                                    true,
                                    active_profile_str_});
                            }
                            // Chain seamlessly into the next segment (Esc exits chain)
                            track_start_ = track_finish_;
                            active_build_y_ = track_finish_.y;
                        }
                    }
                } else if (callbacks_.on_spawn_at) {
                    EntityKind kind = EntityKind::BallGenerator;
                    if (active_tool_ == EditorTool::Ball) kind = EntityKind::BallGenerator;
                    else if (active_tool_ == EditorTool::Box) kind = EntityKind::BoxGenerator;
                    else if (active_tool_ == EditorTool::Killer) kind = EntityKind::Killer;
                    else if (active_tool_ == EditorTool::StairLifter) kind = EntityKind::StairLifter;
                    else kind = EntityKind::VerticalLifter;
                    callbacks_.on_spawn_at(kind, target_pt);
                }
            }
        }
    } else if (event.type == SDL_EVENT_MOUSE_WHEEL && !want_mouse) {
        camera_.distance = std::clamp(camera_.distance * std::exp(-event.wheel.y * 0.1F), 1.5F, 500.0F);
    }
#else
    (void)raw_event;
#endif
}

UiFrame UiApp::begin_frame(std::size_t frame_number, float delta_seconds,
                           const RenderSceneSnapshot& snapshot) const
{
    UiFrame frame{};
    frame.frame_number = frame_number;
    frame.delta_seconds = std::isfinite(delta_seconds) && delta_seconds >= 0.0F ? delta_seconds : 0.0F;
    frame.backend = backend_;
    frame.layout_state.simulation_running = snapshot.simulation_running;
    frame.layout_state.show_fps_overlay = true;
    frame.layout_state.instance_count = snapshot.balls.size() + snapshot.boxes.size();
    frame.layout_state.fps = std::isfinite(snapshot.fps) ? snapshot.fps : 0.0F;
    return frame;
}

void UiApp::build_layout(UiFrame& frame, const UiLayoutState& state) const
{
    frame.layout_state = state;
    frame.panels.clear();
    frame.panels.reserve(7);
    UiPanel transport{"Top Transport HUD", "top-center", {}}; add_transport_buttons(transport);
    frame.panels.push_back(std::move(transport));
    UiPanel tools{"Tools", "left", {}}; add_tool_buttons(tools); frame.panels.push_back(std::move(tools));
    UiPanel groups{"Groups 1-9", "left", {}}; add_group_buttons(groups); frame.panels.push_back(std::move(groups));
    UiPanel cameras{"Saved Cameras", "left", {}}; add_camera_buttons(cameras); frame.panels.push_back(std::move(cameras));
    UiPanel inspector{"Context Inspector", "right", {}}; add_inspector_buttons(inspector); frame.panels.push_back(std::move(inspector));
    UiPanel profile{"Track Profile / Contraption DSL", "right", {}};
    profile.buttons = {button("G x G Profile Canvas", "[OTN]"), button("Invert Profile", "[OTI]"),
                       button("Validate DSL", "[P]"), button("Import / Export Clipboard", "[OPI/OPE]")};
    frame.panels.push_back(std::move(profile));
    UiPanel graphics{"Graphics Settings", "modal", {}}; add_graphics_buttons(graphics);
    frame.panels.push_back(std::move(graphics));
    frame.layout_built = true;
}

void UiApp::end_frame(UiFrame& frame) const noexcept
{
#if defined(MRM_UI_RENDER_REAL_DEPS)
    if (gpu_window_active_ && sdl_window_ != nullptr) {
        if (!screenshot_path_.empty() && frame.frame_number >= screenshot_target_frame_) {
            using Finish = void (*)();
            const auto finish = reinterpret_cast<Finish>(SDL_GL_GetProcAddress("glFinish"));
            if (finish != nullptr) finish();
            (void)detail::write_current_framebuffer_png(sdl_window_, screenshot_path_, false);
            screenshot_path_.clear();
        }
        SDL_GL_SwapWindow(static_cast<SDL_Window*>(sdl_window_));
    }
#else
    (void)frame;
#endif
}

UiFrameResult UiApp::run_frame(std::size_t frame_number, float delta_seconds,
                               const EditorUpdate& editor_update,
                               const RendererSubmit& renderer_submit)
{
    RenderSceneSnapshot snapshot{};
    if (editor_update) snapshot = editor_update(delta_seconds);
    editor_objects_ = snapshot.editor_objects;
#if defined(MRM_UI_RENDER_REAL_DEPS)
    if (real_ui_active_) {
        SDL_Event event{};
        while (SDL_PollEvent(&event)) {
            (void)imgui_backend_.processEvent(&event);
            handle_event(&event);
        }
    }
    if (real_ui_active_ && !imgui_backend_.beginFrame(delta_seconds)) real_ui_active_ = false;
#endif
    UiFrameResult result{};
    result.frame = begin_frame(frame_number, delta_seconds, snapshot);
    build_layout(result.frame, result.frame.layout_state);
#if defined(MRM_UI_RENDER_REAL_DEPS)
    if (real_ui_active_) {
        draw_real_ui(result.frame, callbacks_, editor_objects_, selected_object_, active_tool_,
                     active_build_y_, dock_layout_built_, active_profile_str_,
                     snapshot.active_sample_name, camera_, drawing_track_);
    }
#endif
    snapshot.editor_objects = editor_objects_;

    // Emit 3D viewport visual gizmos: selection box (#38BDF8), snap ring (#4ADE80), and ghost track ribbon
    auto emit_ring = [&](Vec3 center, float radius, ColorRgba col) {
        constexpr int kSeg = 20;
        for (int s = 0; s < kSeg; ++s) {
            const float a0 = 6.2831853F * static_cast<float>(s) / static_cast<float>(kSeg);
            const float a1 = 6.2831853F * static_cast<float>(s + 1) / static_cast<float>(kSeg);
            snapshot.debug_lines.push_back(DebugLine{
                Vec3{center.x + std::cos(a0) * radius, center.y + 0.05F, center.z + std::sin(a0) * radius},
                Vec3{center.x + std::cos(a1) * radius, center.y + 0.05F, center.z + std::sin(a1) * radius},
                col, 2.5F});
        }
    };

    if (!selected_object_.empty()) {
        for (const auto& obj : editor_objects_) {
            if (obj.uuid == selected_object_) {
                if (obj.kind == EntityKind::Track || obj.kind == EntityKind::Treadmill) {
                    emit_ring(obj.track_start, obj.track_width * 0.6F, theme::gizmo::start_marker);
                    emit_ring(obj.track_finish, obj.track_finish_width * 0.6F, theme::gizmo::finish_marker);
                    snapshot.debug_lines.push_back(DebugLine{
                        Vec3{obj.track_start.x, obj.track_start.y + 0.45F, obj.track_start.z},
                        Vec3{obj.track_finish.x, obj.track_finish.y + 0.45F, obj.track_finish.z},
                        theme::gizmo::selected, 3.0F});
                } else {
                    emit_ring(obj.position, std::max(0.65F, obj.half_extents.x + 0.2F), theme::gizmo::selected);
                }
                break;
            }
        }
    }

    if (active_tool_ != EditorTool::Select) {
        emit_ring(hover_cursor_, 0.55F, hover_snapped_ ? theme::gizmo::snap_ring : theme::gizmo::selected);
    }

    if (drawing_track_) {
        const Vec3 d{track_finish_.x - track_start_.x, track_finish_.y - track_start_.y, track_finish_.z - track_start_.z};
        const float horiz = std::sqrt(d.x * d.x + d.z * d.z);
        const Vec3 side = horiz > 1e-4F ? Vec3{-d.z / horiz * 0.6F, 0.0F, d.x / horiz * 0.6F} : Vec3{0.0F, 0.0F, 0.6F};
        const ColorRgba ghost_col = hover_snapped_ ? theme::gizmo::snap_ring : ColorRgba{0.22F, 0.88F, 0.98F, 0.95F};
        snapshot.debug_lines.push_back(DebugLine{
            Vec3{track_start_.x - side.x, track_start_.y, track_start_.z - side.z},
            Vec3{track_finish_.x - side.x, track_finish_.y, track_finish_.z - side.z}, ghost_col, 2.5F});
        snapshot.debug_lines.push_back(DebugLine{
            Vec3{track_start_.x + side.x, track_start_.y, track_start_.z + side.z},
            Vec3{track_finish_.x + side.x, track_finish_.y, track_finish_.z + side.z}, ghost_col, 2.5F});
        for (int tie = 0; tie <= 8; ++tie) {
            const float t = static_cast<float>(tie) / 8.0F;
            const Vec3 m{track_start_.x + d.x * t, track_start_.y + d.y * t, track_start_.z + d.z * t};
            snapshot.debug_lines.push_back(DebugLine{
                Vec3{m.x - side.x, m.y, m.z - side.z}, Vec3{m.x + side.x, m.y, m.z + side.z}, ghost_col, 1.5F});
        }
        emit_ring(track_start_, 0.5F, theme::gizmo::start_marker);
    }

    if (renderer_submit) result.submission = renderer_submit(snapshot);
    else {
        result.submission.balls = snapshot.balls.size();
        result.submission.boxes = snapshot.boxes.size();
        result.submission.static_meshes = snapshot.static_meshes.size();
        result.submission.debug_lines = snapshot.debug_lines.size();
        result.submission.instance_count = result.submission.balls + result.submission.boxes;
        result.submission.headless_noop = headless();
    }
#if defined(MRM_UI_RENDER_REAL_DEPS)
    if (real_ui_active_) {
        const bool rendered = imgui_backend_.render();
        if (rendered) {
            result.frame.real_imgui_frame = true;
            result.frame.imgui_draw_lists = imgui_backend_.lastDrawListCount();
            result.frame.imgui_vertices = imgui_backend_.lastVertexCount();
            result.frame.imgui_commands = imgui_backend_.lastCommandCount();
        }
    }
#endif
    end_frame(result.frame);
    return result;
}

std::string_view ui_backend_name(UiBackend backend) noexcept
{
    switch (backend) {
    case UiBackend::Headless: return "headless";
    case UiBackend::OptionalNative: return "optional-native";
    }
    return "unknown";
}

} // namespace mrm::ui_render
