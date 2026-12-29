#pragma once

#include "mrm/ui_render/SceneTypes.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace mrm::ui_render {

enum class Key : std::uint8_t {
    Unknown,
    B, X, K, T, Y, R, V, P, C, S, D, G, O,
    H, L, M, F, W, A, Z, E,
    N, I,
    ArrowUp, ArrowDown, ArrowLeft, ArrowRight,
    Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
    Escape,
};

using Chord = std::vector<Key>;

enum class HotkeyAction : std::uint16_t {
    None,
    BallGenerator,
    BoxGenerator,
    Killer,
    Track,
    Treadmill,
    StairLifter,
    VerticalLifter,
    PasteContraption,
    DuplicateAbove,
    Select,
    Deselect,
    GroupPrefix,
    OptionsPrefix,
    Higher,
    Lower,
    MatchHeight,
    FlipOrientation,
    ToggleWalls,
    SelectStartEndcap,
    SelectFinishEndcap,
    ExtendTrack,
    ProfileNew,
    ProfileCapture,
    ProfileApply,
    ProfileDisplaySamples,
    ProfileExportStl,
    ContraptionExport,
    ContraptionImport,
    SceneExport,
    SceneImport,
    ToggleFullscreen,
    ToggleVsync,
    ToggleFpsOverlay,
    Group1,
    Group2,
    Group3,
    Group4,
    Group5,
    Group6,
    Group7,
    Group8,
    Group9,
};

struct HotkeyConflict {
    HotkeyAction first{HotkeyAction::None};
    HotkeyAction second{HotkeyAction::None};
    Chord chord{};
};

struct HotkeyResult {
    HotkeyAction action{HotkeyAction::None};
    bool consumed{false};
    bool waiting_for_chord{false};
    bool suppressed_by_text_input{false};
};

class HotkeyManager {
public:
    HotkeyManager();

    void resetToDefaults();
    bool remap(HotkeyAction action, Chord chord, std::string* error = nullptr);
    std::vector<HotkeyConflict> conflicts() const;
    const std::map<HotkeyAction, Chord>& bindings() const noexcept { return bindings_; }

    HotkeyResult process(Key key, bool text_input_active = false);
    void cancelChord() noexcept { pending_.clear(); }
    const Chord& pendingChord() const noexcept { return pending_; }

private:
    std::map<HotkeyAction, Chord> bindings_{};
    Chord pending_{};
};

class Command {
public:
    virtual ~Command() = default;
    virtual void execute() = 0;
    virtual void undo() = 0;
    virtual std::string description() const = 0;
};

class CommandStack {
public:
    void execute(std::unique_ptr<Command> command);
    bool undo();
    bool redo();
    void clear();
    bool canUndo() const noexcept { return !undo_.empty(); }
    bool canRedo() const noexcept { return !redo_.empty(); }
    std::size_t undoDepth() const noexcept { return undo_.size(); }
    std::size_t redoDepth() const noexcept { return redo_.size(); }
    const std::string& lastDescription() const noexcept { return last_description_; }

private:
    std::vector<std::unique_ptr<Command>> undo_{};
    std::vector<std::unique_ptr<Command>> redo_{};
    std::string last_description_{};
};

struct Rect2 {
    float min_x{0.0F};
    float min_y{0.0F};
    float max_x{0.0F};
    float max_y{0.0F};
};

enum class TrackOrientation : std::uint8_t { Horizontal, Vertical };
enum class TrackEnd : std::uint8_t { Start, Finish };
enum class WallSide : std::uint8_t { Left, Right };
enum class EndcapEditMode : std::uint8_t { Joint, Independent };

struct ProfileSegment {
    float x0{0.0F};
    float y0{0.0F};
    float x1{0.0F};
    float y1{0.0F};
};

struct TrackProfile {
    static constexpr std::size_t kMaxProfileSegments{125000U};

    float grid{0.0F};
    std::vector<ProfileSegment> segments{};

    static std::optional<TrackProfile> parse(std::string_view text,
                                             std::string* error = nullptr);
    void invert();
    std::vector<Vec3> sample(std::size_t samples_per_segment) const;
};

struct TrackEndcapData {
    Vec3 position{};
    float width{1.0F};
    TrackOrientation orientation{TrackOrientation::Horizontal};
};

struct TrackData {
    TrackEndcapData start{};
    TrackEndcapData finish{};
    TrackProfile profile{};
    bool walls_enabled{false};
    std::vector<EntityId> wall_ids{};
};

struct EditorEntity {
    EntityId id{0};
    EntityKind kind{EntityKind::Track};
    Vec3 position{};
    Vec3 half_extents{0.5F, 0.5F, 0.5F};
    Rect2 screen_bounds{};
    TrackData track{};
    EntityId parent_id{0};
    WallSide wall_side{WallSide::Left};
    int wall_stack_index{0};
};

struct SnapPreview {
    bool snapped{false};
    EntityId track_id{0};
    TrackEnd end{TrackEnd::Start};
    TrackEndcapData endcap{};
    float distance{0.0F};
};

enum class DrawMode : std::uint8_t { Idle, Mouse, Keyboard, Completed, Cancelled };

struct TrackDraft {
    Vec3 start{};
    Vec3 finish{};
    float start_width{1.0F};
    float finish_width{1.0F};
    TrackOrientation start_orientation{TrackOrientation::Horizontal};
    TrackOrientation finish_orientation{TrackOrientation::Horizontal};
};

class TrackDrawController {
public:
    void begin(Vec3 start);
    void mouseMove(Vec3 position);
    void mouseUp(Vec3 position);
    void key(Key key);
    void cancel();
    void reset();
    bool isDrawing() const noexcept;
    DrawMode mode() const noexcept { return mode_; }
    const TrackDraft& draft() const noexcept { return draft_; }
    std::optional<TrackDraft> takeCompleted();
    void applySnap(const SnapPreview& preview);

private:
    DrawMode mode_{DrawMode::Idle};
    TrackDraft draft_{};
    bool completed_available_{false};
};

struct DslLimits {
    std::size_t max_input_bytes{16U * 1024U * 1024U};
    std::size_t max_parts{50000U};
    std::size_t max_rekindle_count{1000U};
    std::size_t max_vertices{500000U};
};

struct DslDiagnostic {
    std::size_t line{0};
    std::size_t column{0};
    std::string message{};
};

struct DslValidationResult {
    bool valid{false};
    std::size_t input_bytes{0};
    std::size_t rekindle_count{0};
    std::size_t vertices{0};
    std::vector<DslDiagnostic> diagnostics{};
};

class ContraptionDslValidator {
public:
    explicit ContraptionDslValidator(DslLimits limits = {}) : limits_(limits) {}
    DslValidationResult validate(std::string_view input) const;

private:
    DslLimits limits_{};
};

class EditorCore {
public:
    EditorCore();

    HotkeyManager& hotkeys() noexcept { return hotkeys_; }
    const HotkeyManager& hotkeys() const noexcept { return hotkeys_; }
    HotkeyResult processKey(Key key, bool text_input_active = false);
    CommandStack& commands() noexcept { return commands_; }
    const CommandStack& commands() const noexcept { return commands_; }
    TrackDrawController& trackDraw() noexcept { return draw_; }
    const TrackDrawController& trackDraw() const noexcept { return draw_; }

    EntityId addEntity(EntityKind kind, Vec3 position = {}, Vec3 half_extents = {});
    EntityId addTrack(Vec3 start, Vec3 finish, float start_width = 1.0F,
                      float finish_width = 1.0F,
                      TrackOrientation start_orientation = TrackOrientation::Horizontal,
                      TrackOrientation finish_orientation = TrackOrientation::Horizontal,
                      EntityKind kind = EntityKind::Track);
    bool deleteEntity(EntityId id);
    const EditorEntity* entity(EntityId id) const;
    EditorEntity* entity(EntityId id);
    std::vector<EntityId> entityIds() const;

    void setScreenBounds(EntityId id, Rect2 bounds);
    void selectSingle(EntityId id);
    void toggleSelection(EntityId id);
    void addToSelection(EntityId id);
    void deselectAll();
    void selectMarquee(Rect2 marquee);
    void selectByType(EntityKind kind);
    bool isSelected(EntityId id) const;
    const std::set<EntityId>& selection() const noexcept { return selection_; }

    bool assignSelectedToGroup(int group);
    bool recallGroup(int group);
    const std::set<EntityId>& group(int group) const;
    std::vector<EntityId> duplicateSelectedAbove(float vertical_offset = 1.0F);

    EntityId addWall(EntityId track_id, WallSide side);
    bool deleteWall(EntityId wall_id);

    void setMainCamera(const CameraState& camera);
    bool saveCustomCamera(const CameraState& camera);
    std::optional<CameraState> recallCamera(std::string_view name) const;
    const CameraState& mainCamera() const noexcept { return main_camera_; }
    const std::map<std::string, CameraState>& customCameras() const noexcept { return cameras_; }

    std::optional<SnapPreview> previewEndcapSnap(Vec3 cursor, float radius = 0.25F) const;
    bool autoConnect(EntityId track_id, TrackEnd end, EntityId target_track_id,
                     TrackEnd target_end);
    void setEndcapEditMode(EndcapEditMode mode) noexcept { endcap_mode_ = mode; }
    EndcapEditMode endcapEditMode() const noexcept { return endcap_mode_; }
    void selectEndcap(TrackEnd end) noexcept {
        selected_end_ = end;
        endcap_mode_ = EndcapEditMode::Independent;
    }
    TrackEnd selectedEndcap() const noexcept { return selected_end_; }
    bool editEndcapHeight(EntityId track_id, TrackEnd end, float delta_y);
    bool editEndcapWidth(EntityId track_id, TrackEnd end, float width);
    bool matchHeight();
    bool flipOrientation();
    bool higher();
    bool lower();
    bool extendTrack();
    bool toggleWalls();

    bool captureProfile(EntityId track_id);
    bool applyProfileToSelected();
    const TrackProfile& clipboardProfile() const noexcept { return profile_clipboard_; }
    static std::map<std::string, TrackProfile> builtInProfiles();

    bool editContraptionDsl(std::string text);
    const std::string& contraptionDsl() const noexcept { return contraption_dsl_; }
    const DslValidationResult& dslValidation() const noexcept { return dsl_validation_; }

private:
    friend class EditorCoreCommand;
    EditorEntity* rawEntity(EntityId id);
    const EditorEntity* rawEntity(EntityId id) const;
    bool validGroup(int group) const noexcept;
    void restoreEntity(EditorEntity entity);
    void removeEntityRaw(EntityId id);
    void setSelectionRaw(std::set<EntityId> selection);
    std::map<EntityId, EditorEntity> entities_{};
    EntityId next_id_{1};
    std::set<EntityId> selection_{};
    std::array<std::set<EntityId>, 9> groups_{};
    HotkeyManager hotkeys_{};
    CommandStack commands_{};
    TrackDrawController draw_{};
    CameraState main_camera_{"MainCamera", {}, {}};
    std::map<std::string, CameraState> cameras_{};
    EndcapEditMode endcap_mode_{EndcapEditMode::Joint};
    TrackEnd selected_end_{TrackEnd::Finish};
    TrackProfile profile_clipboard_{};
    std::string contraption_dsl_{};
    DslValidationResult dsl_validation_{};
};

const char* toString(HotkeyAction action) noexcept;
const char* toString(Key key) noexcept;

} // namespace mrm::ui_render
