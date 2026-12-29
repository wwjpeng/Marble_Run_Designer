#include "mrm/ui_render/EditorCore.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cmath>
#include <limits>
#include <system_error>
#include <utility>

namespace mrm::ui_render {
namespace {

constexpr float kEpsilon = 0.0001F;

bool same(float a, float b) { return std::fabs(a - b) <= kEpsilon; }

bool same(const Vec3& a, const Vec3& b) {
    return same(a.x, b.x) && same(a.y, b.y) && same(a.z, b.z);
}

float distanceSquared(const Vec3& a, const Vec3& b) {
    const Vec3 d{a.x - b.x, a.y - b.y, a.z - b.z};
    return d.x * d.x + d.y * d.y + d.z * d.z;
}

std::string trim(std::string value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1U);
}

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

bool startsWith(const Chord& value, const Chord& prefix) {
    return prefix.size() <= value.size() &&
           std::equal(prefix.begin(), prefix.end(), value.begin());
}

bool isChordPrefixAction(HotkeyAction action) {
    return action == HotkeyAction::OptionsPrefix || action == HotkeyAction::GroupPrefix;
}

std::array<Key, 9> groupKeys() {
    return {Key::Num1, Key::Num2, Key::Num3, Key::Num4, Key::Num5,
            Key::Num6, Key::Num7, Key::Num8, Key::Num9};
}

std::array<HotkeyAction, 9> groupActions() {
    return {HotkeyAction::Group1, HotkeyAction::Group2, HotkeyAction::Group3,
            HotkeyAction::Group4, HotkeyAction::Group5, HotkeyAction::Group6,
            HotkeyAction::Group7, HotkeyAction::Group8, HotkeyAction::Group9};
}

class LambdaCommand final : public Command {
public:
    LambdaCommand(std::function<void()> execute, std::function<void()> undo,
                  std::string description)
        : execute_(std::move(execute)), undo_(std::move(undo)),
          description_(std::move(description)) {}

    void execute() override { execute_(); }
    void undo() override { undo_(); }
    std::string description() const override { return description_; }

private:
    std::function<void()> execute_;
    std::function<void()> undo_;
    std::string description_;
};

void setEndcap(EditorEntity& entity, TrackEnd end, const TrackEndcapData& data) {
    if (end == TrackEnd::Start) {
        entity.track.start = data;
    } else {
        entity.track.finish = data;
    }
}

const TrackEndcapData& getEndcap(const EditorEntity& entity, TrackEnd end) {
    return end == TrackEnd::Start ? entity.track.start : entity.track.finish;
}

template <typename T>
bool parseInteger(std::string_view token, T& result) {
    if (token.empty()) return false;
    const auto first = token.data();
    const auto last = first + token.size();
    const auto parsed = std::from_chars(first, last, result, 10);
    return parsed.ec == std::errc{} && parsed.ptr == last;
}

bool parseFinite(std::string_view token, float& result) {
    if (token.empty()) return false;
    const auto first = token.data();
    const auto last = first + token.size();
    const auto parsed = std::from_chars(first, last, result, std::chars_format::general);
    return parsed.ec == std::errc{} && parsed.ptr == last && std::isfinite(result);
}

std::vector<std::string> splitWhitespace(std::string_view value) {
    std::vector<std::string> result;
    std::size_t offset = 0U;
    while (offset < value.size()) {
        while (offset < value.size() && std::isspace(static_cast<unsigned char>(value[offset])) != 0) {
            ++offset;
        }
        const std::size_t begin = offset;
        while (offset < value.size() && std::isspace(static_cast<unsigned char>(value[offset])) == 0) {
            ++offset;
        }
        if (begin != offset) result.emplace_back(value.substr(begin, offset - begin));
    }
    return result;
}

struct DslField {
    std::string key;
    std::string value;
};

std::optional<DslField> parseDslHead(std::string_view line) {
    const std::string text = trim(std::string(line));
    if (text.empty()) return std::nullopt;
    const auto delimiter = text.find_first_of(":>");
    const auto space = text.find_first_of(" \t");
    if (delimiter == std::string::npos || (space != std::string::npos && space < delimiter)) {
        const auto end = space == std::string::npos ? text.size() : space;
        return DslField{lower(text.substr(0U, end)),
                        space == std::string::npos ? std::string{} : trim(text.substr(space + 1U))};
    }
    return DslField{lower(text.substr(0U, delimiter)), trim(text.substr(delimiter + 1U))};
}

std::vector<DslField> parseNestedFields(const DslField& head) {
    std::vector<DslField> fields;
    if (!head.value.empty()) {
        for (const std::string& token : splitWhitespace(head.value)) {
            const auto delimiter = token.find_first_of(":>");
            if (delimiter == std::string::npos) continue;
            fields.push_back({lower(token.substr(0U, delimiter)), trim(token.substr(delimiter + 1U))});
        }
    }
    return fields;
}

bool isAllowedDirection(std::string_view value) {
    const std::string direction = lower(std::string(value));
    return direction == "up" || direction == "down" || direction == "north" ||
           direction == "south" || direction == "east" || direction == "west";
}

bool parseVector(std::string_view value, std::size_t expected, bool& non_zero) {
    const auto parts = splitWhitespace(value);
    std::string compact;
    for (const auto& part : parts) compact += part;
    std::vector<float> values;
    std::size_t begin = 0U;
    while (begin <= compact.size()) {
        const auto end = compact.find(',', begin);
        const auto length = end == std::string::npos ? compact.size() - begin : end - begin;
        float number = 0.0F;
        if (!parseFinite(std::string_view(compact).substr(begin, length), number)) return false;
        values.push_back(number);
        if (end == std::string::npos) break;
        begin = end + 1U;
    }
    non_zero = values.size() == expected;
    if (!non_zero) return false;
    for (const float value_part : values) if (value_part != 0.0F) non_zero = true;
    if (std::all_of(values.begin(), values.end(), [](float value_part) { return value_part == 0.0F; })) {
        non_zero = false;
    }
    return true;
}

bool parseShape(std::string_view value, std::size_t& vertices) {
    vertices = 0U;
    std::size_t begin = 0U;
    while (begin <= value.size()) {
        const auto end = value.find(" to ", begin);
        const auto point = trim(std::string(value.substr(begin, end == std::string::npos
                                                               ? value.size() - begin
                                                               : end - begin)));
        const auto comma = point.find(',');
        if (comma == std::string::npos) return false;
        const auto comma2 = point.find(',', comma + 1U);
        if (comma2 != std::string::npos && point.find(',', comma2 + 1U) != std::string::npos) return false;
        float coordinate = 0.0F;
        if (!parseFinite(trim(point.substr(0U, comma)), coordinate) ||
            !parseFinite(trim(point.substr(comma + 1U, comma2 == std::string::npos
                                                        ? point.size() - comma - 1U
                                                        : comma2 - comma - 1U)), coordinate)) {
            return false;
        }
        if (comma2 != std::string::npos &&
            !parseFinite(trim(point.substr(comma2 + 1U)), coordinate)) return false;
        ++vertices;
        if (end == std::string::npos) break;
        begin = end + 4U;
    }
    return vertices >= 2U && vertices <= 4U;
}

void addDiagnostic(DslValidationResult& result, std::size_t line, std::string message,
                   std::size_t column = 1U) {
    result.diagnostics.push_back({line, column, std::move(message)});
}

} // namespace

const char* toString(Key key) noexcept {
    switch (key) {
    case Key::B: return "B"; case Key::X: return "X"; case Key::K: return "K";
    case Key::T: return "T"; case Key::Y: return "Y"; case Key::R: return "R";
    case Key::V: return "V"; case Key::P: return "P"; case Key::C: return "C";
    case Key::S: return "S"; case Key::D: return "D"; case Key::G: return "G";
    case Key::O: return "O"; case Key::H: return "H"; case Key::L: return "L";
    case Key::M: return "M"; case Key::F: return "F"; case Key::W: return "W";
    case Key::A: return "A"; case Key::Z: return "Z"; case Key::E: return "E";
    case Key::N: return "N"; case Key::I: return "I";
    case Key::ArrowUp: return "ArrowUp"; case Key::ArrowDown: return "ArrowDown";
    case Key::ArrowLeft: return "ArrowLeft"; case Key::ArrowRight: return "ArrowRight";
    case Key::Num1: return "1"; case Key::Num2: return "2"; case Key::Num3: return "3";
    case Key::Num4: return "4"; case Key::Num5: return "5"; case Key::Num6: return "6";
    case Key::Num7: return "7"; case Key::Num8: return "8"; case Key::Num9: return "9";
    case Key::Escape: return "Escape";
    case Key::Unknown: break;
    }
    return "Unknown";
}

const char* toString(HotkeyAction action) noexcept {
    switch (action) {
    case HotkeyAction::BallGenerator: return "BallGenerator";
    case HotkeyAction::BoxGenerator: return "BoxGenerator";
    case HotkeyAction::Killer: return "Killer";
    case HotkeyAction::Track: return "Track";
    case HotkeyAction::Treadmill: return "Treadmill";
    case HotkeyAction::StairLifter: return "StairLifter";
    case HotkeyAction::VerticalLifter: return "VerticalLifter";
    case HotkeyAction::PasteContraption: return "PasteContraption";
    case HotkeyAction::DuplicateAbove: return "DuplicateAbove";
    case HotkeyAction::Select: return "Select";
    case HotkeyAction::Deselect: return "Deselect";
    case HotkeyAction::GroupPrefix: return "GroupPrefix";
    case HotkeyAction::OptionsPrefix: return "OptionsPrefix";
    case HotkeyAction::Higher: return "Higher";
    case HotkeyAction::Lower: return "Lower";
    case HotkeyAction::MatchHeight: return "MatchHeight";
    case HotkeyAction::FlipOrientation: return "FlipOrientation";
    case HotkeyAction::ToggleWalls: return "ToggleWalls";
    case HotkeyAction::SelectStartEndcap: return "SelectStartEndcap";
    case HotkeyAction::SelectFinishEndcap: return "SelectFinishEndcap";
    case HotkeyAction::ExtendTrack: return "ExtendTrack";
    case HotkeyAction::ProfileNew: return "ProfileNew";
    case HotkeyAction::ProfileCapture: return "ProfileCapture";
    case HotkeyAction::ProfileApply: return "ProfileApply";
    case HotkeyAction::ProfileDisplaySamples: return "ProfileDisplaySamples";
    case HotkeyAction::ProfileExportStl: return "ProfileExportStl";
    case HotkeyAction::ContraptionExport: return "ContraptionExport";
    case HotkeyAction::ContraptionImport: return "ContraptionImport";
    case HotkeyAction::SceneExport: return "SceneExport";
    case HotkeyAction::SceneImport: return "SceneImport";
    case HotkeyAction::ToggleFullscreen: return "ToggleFullscreen";
    case HotkeyAction::ToggleVsync: return "ToggleVsync";
    case HotkeyAction::ToggleFpsOverlay: return "ToggleFpsOverlay";
    case HotkeyAction::Group1: return "Group1"; case HotkeyAction::Group2: return "Group2";
    case HotkeyAction::Group3: return "Group3"; case HotkeyAction::Group4: return "Group4";
    case HotkeyAction::Group5: return "Group5"; case HotkeyAction::Group6: return "Group6";
    case HotkeyAction::Group7: return "Group7"; case HotkeyAction::Group8: return "Group8";
    case HotkeyAction::Group9: return "Group9";
    case HotkeyAction::None: break;
    }
    return "None";
}

HotkeyManager::HotkeyManager() { resetToDefaults(); }

void HotkeyManager::resetToDefaults() {
    bindings_.clear();
    pending_.clear();
    const auto one = [&](HotkeyAction action, Key key) { bindings_[action] = {key}; };
    one(HotkeyAction::BallGenerator, Key::B); one(HotkeyAction::BoxGenerator, Key::X);
    one(HotkeyAction::Killer, Key::K); one(HotkeyAction::Track, Key::T);
    one(HotkeyAction::Treadmill, Key::Y); one(HotkeyAction::StairLifter, Key::R);
    one(HotkeyAction::VerticalLifter, Key::V); one(HotkeyAction::PasteContraption, Key::P);
    one(HotkeyAction::DuplicateAbove, Key::C); one(HotkeyAction::Select, Key::S);
    one(HotkeyAction::Deselect, Key::D); one(HotkeyAction::GroupPrefix, Key::G);
    one(HotkeyAction::OptionsPrefix, Key::O); one(HotkeyAction::Higher, Key::H);
    one(HotkeyAction::Lower, Key::L); one(HotkeyAction::MatchHeight, Key::M);
    one(HotkeyAction::FlipOrientation, Key::F); one(HotkeyAction::ToggleWalls, Key::W);
    one(HotkeyAction::SelectStartEndcap, Key::A);
    one(HotkeyAction::SelectFinishEndcap, Key::Z); one(HotkeyAction::ExtendTrack, Key::E);
    const auto keys = groupKeys();
    const auto actions = groupActions();
    for (std::size_t i = 0; i < keys.size(); ++i) {
        bindings_[actions[i]] = {Key::G, keys[i]};
    }
    bindings_[HotkeyAction::ProfileNew] = {Key::O, Key::T, Key::N};
    bindings_[HotkeyAction::ProfileCapture] = {Key::O, Key::T, Key::C};
    bindings_[HotkeyAction::ProfileApply] = {Key::O, Key::T, Key::A};
    bindings_[HotkeyAction::ProfileDisplaySamples] = {Key::O, Key::T, Key::D};
    bindings_[HotkeyAction::ProfileExportStl] = {Key::O, Key::T, Key::L};
    bindings_[HotkeyAction::ContraptionExport] = {Key::O, Key::P, Key::E};
    bindings_[HotkeyAction::ContraptionImport] = {Key::O, Key::P, Key::I};
    bindings_[HotkeyAction::SceneExport] = {Key::O, Key::S, Key::E};
    bindings_[HotkeyAction::SceneImport] = {Key::O, Key::S, Key::I};
    bindings_[HotkeyAction::ToggleFullscreen] = {Key::O, Key::G, Key::F};
    bindings_[HotkeyAction::ToggleVsync] = {Key::O, Key::G, Key::V};
    bindings_[HotkeyAction::ToggleFpsOverlay] = {Key::O, Key::G, Key::S};
}

bool HotkeyManager::remap(HotkeyAction action, Chord chord, std::string* error) {
    if (action == HotkeyAction::None || chord.empty() ||
        std::find(chord.begin(), chord.end(), Key::Unknown) != chord.end()) {
        if (error != nullptr) *error = "an action requires a non-empty known chord";
        return false;
    }
    const auto previous_it = bindings_.find(action);
    const bool had_previous = previous_it != bindings_.end();
    const Chord previous = had_previous ? previous_it->second : Chord{};
    bindings_[action] = chord;
    const auto found = conflicts();
    if (!found.empty()) {
        if (had_previous) {
            bindings_[action] = previous;
        } else {
            bindings_.erase(action);
        }
        if (error != nullptr) {
            *error = "chord conflicts with " + std::string(toString(found.front().first));
        }
        return false;
    }
    pending_.clear();
    return true;
}

std::vector<HotkeyConflict> HotkeyManager::conflicts() const {
    std::vector<HotkeyConflict> result;
    for (auto first = bindings_.begin(); first != bindings_.end(); ++first) {
        auto second = first;
        ++second;
        for (; second != bindings_.end(); ++second) {
            const bool equal = first->second == second->second;
            const bool first_prefix = startsWith(second->second, first->second) &&
                                      first->second.size() < second->second.size();
            const bool second_prefix = startsWith(first->second, second->second) &&
                                       second->second.size() < first->second.size();
            if (equal || (first_prefix && !isChordPrefixAction(first->first)) ||
                (second_prefix && !isChordPrefixAction(second->first))) {
                result.push_back({first->first, second->first,
                                  equal || first_prefix ? first->second : second->second});
            }
        }
    }
    return result;
}

HotkeyResult HotkeyManager::process(Key key, bool text_input_active) {
    if (text_input_active) {
        pending_.clear();
        return {HotkeyAction::None, true, false, true};
    }
    if (key == Key::Escape) {
        pending_.clear();
        return {HotkeyAction::None, true, false, false};
    }
    if (key == Key::Unknown) {
        pending_.clear();
        return {};
    }
    pending_.push_back(key);
    const auto exact = std::find_if(bindings_.begin(), bindings_.end(),
                                    [&](const auto& item) { return item.second == pending_; });
    const bool longer = std::any_of(bindings_.begin(), bindings_.end(),
                                    [&](const auto& item) {
                                        return item.second.size() > pending_.size() &&
                                               startsWith(item.second, pending_);
                                    });
    const bool prefix = longer || exact != bindings_.end();
    if (!prefix) {
        pending_.clear();
        return {HotkeyAction::None, false, false, false};
    }
    HotkeyResult result{HotkeyAction::None, true, longer, false};
    if (exact != bindings_.end()) {
        result.action = exact->first;
    }
    if (!longer) {
        pending_.clear();
    }
    return result;
}

void CommandStack::execute(std::unique_ptr<Command> command) {
    if (command == nullptr) return;
    command->execute();
    last_description_ = command->description();
    undo_.push_back(std::move(command));
    redo_.clear();
}

bool CommandStack::undo() {
    if (undo_.empty()) return false;
    auto command = std::move(undo_.back());
    undo_.pop_back();
    last_description_ = command->description();
    command->undo();
    redo_.push_back(std::move(command));
    return true;
}

bool CommandStack::redo() {
    if (redo_.empty()) return false;
    auto command = std::move(redo_.back());
    redo_.pop_back();
    last_description_ = command->description();
    command->execute();
    undo_.push_back(std::move(command));
    return true;
}

void CommandStack::clear() {
    undo_.clear(); redo_.clear(); last_description_.clear();
}

std::optional<TrackProfile> TrackProfile::parse(std::string_view text, std::string* error) {
    constexpr std::size_t kMaxProfileInputBytes = 16U * 1024U * 1024U;
    constexpr std::size_t kMaxProfileValues = 1U + TrackProfile::kMaxProfileSegments * 4U;
    if (text.size() > kMaxProfileInputBytes) {
        if (error != nullptr) *error = "profile text exceeds max_input_bytes";
        return std::nullopt;
    }
    std::vector<float> values;
    std::size_t begin = 0U;
    while (begin < text.size()) {
        while (begin < text.size() &&
               (text[begin] == ',' || std::isspace(static_cast<unsigned char>(text[begin])) != 0)) {
            ++begin;
        }
        if (begin == text.size()) break;
        std::size_t end = begin;
        while (end < text.size() && text[end] != ',' &&
               std::isspace(static_cast<unsigned char>(text[end])) == 0) {
            ++end;
        }
        if (values.size() >= kMaxProfileValues) {
            if (error != nullptr) *error = "profile exceeds kMaxProfileSegments";
            return std::nullopt;
        }
        float value = 0.0F;
        if (!parseFinite(text.substr(begin, end - begin), value)) {
            if (error != nullptr) *error = "profile contains a non-finite or invalid number";
            return std::nullopt;
        }
        values.push_back(value);
        begin = end;
    }
    if (values.size() < 5U || values.size() % 4U != 1U || values.front() <= 0.0F ||
        (values.size() - 1U) / 4U > TrackProfile::kMaxProfileSegments) {
        if (error != nullptr) *error = "profile requires G followed by groups of four coordinates";
        return std::nullopt;
    }
    TrackProfile result;
    result.grid = values.front();
    result.segments.reserve((values.size() - 1U) / 4U);
    for (std::size_t i = 1U; i < values.size(); i += 4U) {
        result.segments.push_back({values[i], values[i + 1U], values[i + 2U], values[i + 3U]});
    }
    return result;
}

void TrackProfile::invert() {
    for (auto& segment : segments) {
        segment.x0 = grid - segment.x0;
        segment.x1 = grid - segment.x1;
    }
}

std::vector<Vec3> TrackProfile::sample(std::size_t samples_per_segment) const {
    std::vector<Vec3> result;
    const std::size_t count = std::max<std::size_t>(1U, samples_per_segment);
    result.reserve(segments.size() * (count + 1U));
    for (const auto& segment : segments) {
        for (std::size_t i = 0; i <= count; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(count);
            result.push_back({segment.x0 + (segment.x1 - segment.x0) * t,
                              segment.y0 + (segment.y1 - segment.y0) * t, 0.0F});
        }
    }
    return result;
}

void TrackDrawController::begin(Vec3 start) {
    draft_ = {};
    draft_.start = start; draft_.finish = start;
    mode_ = DrawMode::Mouse; completed_available_ = false;
}

void TrackDrawController::mouseMove(Vec3 position) {
    if (isDrawing() && mode_ == DrawMode::Mouse) draft_.finish = position;
}

void TrackDrawController::mouseUp(Vec3 position) {
    if (!isDrawing()) return;
    draft_.finish = position; mode_ = DrawMode::Completed; completed_available_ = true;
}

void TrackDrawController::key(Key key) {
    if (!isDrawing()) return;
    if (key == Key::Escape) {
        cancel();
        return;
    }
    if (key == Key::Unknown) return;
    if (key == Key::ArrowUp || key == Key::ArrowDown || key == Key::ArrowLeft ||
        key == Key::ArrowRight || key == Key::H || key == Key::L) {
        mode_ = DrawMode::Keyboard;
        if (key == Key::ArrowUp || key == Key::H) draft_.finish.y += 1.0F;
        if (key == Key::ArrowDown || key == Key::L) draft_.finish.y -= 1.0F;
        if (key == Key::ArrowLeft) draft_.finish.x -= 1.0F;
        if (key == Key::ArrowRight) draft_.finish.x += 1.0F;
    } else if (key == Key::E) {
        mode_ = DrawMode::Completed; completed_available_ = true;
    } else if (key == Key::Unknown) {
        return;
    }
}

void TrackDrawController::cancel() {
    draft_ = {}; mode_ = DrawMode::Cancelled; completed_available_ = false;
}

void TrackDrawController::reset() {
    draft_ = {}; mode_ = DrawMode::Idle; completed_available_ = false;
}

bool TrackDrawController::isDrawing() const noexcept {
    return mode_ == DrawMode::Mouse || mode_ == DrawMode::Keyboard;
}

std::optional<TrackDraft> TrackDrawController::takeCompleted() {
    if (!completed_available_) return std::nullopt;
    completed_available_ = false;
    const TrackDraft result = draft_;
    mode_ = DrawMode::Idle;
    return result;
}

void TrackDrawController::applySnap(const SnapPreview& preview) {
    if (isDrawing() && preview.snapped) {
        draft_.start = preview.endcap.position;
        draft_.start_width = preview.endcap.width;
        draft_.start_orientation = preview.endcap.orientation;
    }
}

DslValidationResult ContraptionDslValidator::validate(std::string_view input) const {
    DslValidationResult result;
    result.input_bytes = input.size();
    if (input.size() > limits_.max_input_bytes) {
        addDiagnostic(result, 1U, "input exceeds max_input_bytes");
        return result;
    }

    const std::set<std::string> allowed = {
        "contraption", "name", "type", "activationmethod", "shape", "triggerthisname",
        "triggeredby", "movement", "slide", "rotate", "pause", "rekindle", "rekindlecount",
        "direction", "speed", "distance", "origin", "axis", "angle", "rotationspeed", "time",
        "onetime", "loop_continuous", "reset_to_origin", "one_time_hold", "destroy_on_end"};
    const std::set<std::string> colors = {"red", "orange", "yellow", "green", "blue", "white", "purple"};
    std::set<std::string> names;
    std::vector<std::pair<std::size_t, std::string>> references;
    std::size_t parts = 0U;
    bool saw_header = false;
    std::size_t line_number = 0U;
    std::size_t offset = 0U;
    while (offset <= input.size()) {
        const auto newline = input.find('\n', offset);
        const std::size_t line_end = newline == std::string::npos ? input.size() : newline;
        std::string physical(input.substr(offset, line_end - offset));
        const auto comment = physical.find('#');
        if (comment != std::string::npos) physical.erase(comment);
        std::size_t caret_begin = 0U;
        while (caret_begin <= physical.size()) {
            const auto caret_end = physical.find('^', caret_begin);
            const std::string line = trim(physical.substr(caret_begin, caret_end == std::string::npos
                                                                    ? physical.size() - caret_begin
                                                                    : caret_end - caret_begin));
            ++line_number;
            if (!line.empty()) {
                const auto head = parseDslHead(line);
                if (!head.has_value()) {
                    addDiagnostic(result, line_number, "empty DSL token");
                } else {
                    const std::string word = head->key;
                    if (!saw_header) {
                        if (word != "contraption") addDiagnostic(result, line_number, "first token must be contraption");
                        else {
                            if (!head->value.empty()) addDiagnostic(result, line_number, "contraption header cannot have a value");
                            saw_header = true;
                        }
                    } else if (word == "contraption") {
                        addDiagnostic(result, line_number, "contraption header may appear only once");
                    }
                    if (allowed.find(word) == allowed.end()) {
                        addDiagnostic(result, line_number, "unsupported DSL field: " + word);
                    } else if (word != "contraption") {
                        if (word == "name") {
                            if (head->value.empty()) addDiagnostic(result, line_number, "name must not be empty");
                            else if (!names.insert(head->value).second) addDiagnostic(result, line_number, "duplicate part name: " + head->value);
                            else if (++parts > limits_.max_parts) addDiagnostic(result, line_number, "part count exceeds max_parts");
                        } else if (word == "triggerthisname") {
                            if (head->value.empty()) addDiagnostic(result, line_number, "triggerthisname must not be empty");
                            else references.emplace_back(line_number, head->value);
                        } else if (word == "type" && lower(head->value) != "track" && lower(head->value) != "trigger") {
                            addDiagnostic(result, line_number, "type must be track or trigger");
                        } else if (word == "activationmethod" && lower(head->value) != "autostart" && lower(head->value) != "trigger") {
                            addDiagnostic(result, line_number, "activationmethod must be autostart or trigger");
                        } else if (word == "shape") {
                            std::size_t vertices = 0U;
                            if (!parseShape(head->value, vertices)) addDiagnostic(result, line_number, "shape requires 2, 3, or 4 finite points");
                            else if (vertices > limits_.max_vertices || result.vertices > limits_.max_vertices - vertices) addDiagnostic(result, line_number, "vertex count exceeds max_vertices");
                            else result.vertices += vertices;
                        } else if (word == "triggeredby") {
                            std::size_t start = 0U;
                            while (start <= head->value.size()) {
                                const auto comma = head->value.find(',', start);
                                const auto selector = lower(trim(head->value.substr(start, comma == std::string::npos ? head->value.size() - start : comma - start)));
                                const auto words = splitWhitespace(selector);
                                const bool simple = words.size() == 1U && (words[0] == "ball" || words[0] == "box" || words[0] == "contraption");
                                const bool colored = words.size() == 2U && colors.count(words[0]) != 0U && (words[1] == "ball" || words[1] == "box");
                                if (!simple && !colored) addDiagnostic(result, line_number, "invalid triggeredby selector");
                                if (comma == std::string::npos) break;
                                start = comma + 1U;
                            }
                        } else if (word == "rekindlecount") {
                            std::uint64_t count = 0U;
                            if (!parseInteger(std::string_view(head->value), count) || count > limits_.max_rekindle_count) addDiagnostic(result, line_number, "rekindlecount must be an integer within range");
                            else result.rekindle_count = std::max(result.rekindle_count, static_cast<std::size_t>(count));
                        } else if (word == "speed" || word == "distance" || word == "rotationspeed" || word == "time" || word == "angle") {
                            float value = 0.0F;
                            if (!parseFinite(head->value, value) || ((word == "speed" || word == "rotationspeed") && value <= 0.0F) || ((word == "distance" || word == "time") && value < 0.0F)) addDiagnostic(result, line_number, "movement parameter is outside its valid range");
                        } else if (word == "axis") {
                            bool non_zero = false;
                            if (!parseVector(head->value, 3U, non_zero) || !non_zero) addDiagnostic(result, line_number, "rotate axis must be a non-zero 3D vector");
                        } else if (word == "direction") {
                            bool non_zero = false;
                            if (!isAllowedDirection(head->value) && (!parseVector(head->value, 3U, non_zero) || !non_zero)) addDiagnostic(result, line_number, "slide direction is invalid");
                        }
                    }
                    for (const DslField& nested : parseNestedFields(*head)) {
                        if (allowed.find(nested.key) == allowed.end()) addDiagnostic(result, line_number, "unsupported DSL field: " + nested.key);
                        else if (nested.key == "triggerthisname") {
                            if (nested.value.empty()) addDiagnostic(result, line_number, "triggerthisname must not be empty");
                            else references.emplace_back(line_number, nested.value);
                        }
                        else if (nested.key == "speed" || nested.key == "distance" || nested.key == "rotationspeed" || nested.key == "time" || nested.key == "angle") {
                            float value = 0.0F;
                            if (!parseFinite(nested.value, value) || ((nested.key == "speed" || nested.key == "rotationspeed") && value <= 0.0F) || ((nested.key == "distance" || nested.key == "time") && value < 0.0F)) addDiagnostic(result, line_number, "movement parameter is outside its valid range");
                        } else if (nested.key == "rekindlecount") {
                            std::uint64_t count = 0U;
                            if (!parseInteger(std::string_view(nested.value), count) || count > limits_.max_rekindle_count) addDiagnostic(result, line_number, "rekindlecount must be an integer within range");
                            else result.rekindle_count = std::max(result.rekindle_count, static_cast<std::size_t>(count));
                        } else if (nested.key == "axis") {
                            bool non_zero = false;
                            if (!parseVector(nested.value, 3U, non_zero) || !non_zero) addDiagnostic(result, line_number, "rotate axis must be a non-zero 3D vector");
                        } else if (nested.key == "direction") {
                            bool non_zero = false;
                            if (!isAllowedDirection(nested.value) && (!parseVector(nested.value, 3U, non_zero) || !non_zero)) addDiagnostic(result, line_number, "slide direction is invalid");
                        }
                    }
                }
            }
            if (caret_end == std::string::npos) break;
            caret_begin = caret_end + 1U;
        }
        if (newline == std::string::npos) break;
        offset = newline + 1U;
    }
    if (!saw_header) addDiagnostic(result, 1U, "missing contraption header");
    for (const auto& reference : references) if (names.find(reference.second) == names.end()) addDiagnostic(result, reference.first, "triggerthisname target does not exist: " + reference.second);
    result.valid = result.diagnostics.empty();
    return result;
}

EditorCore::EditorCore() {
    main_camera_.name = "MainCamera";
}

HotkeyResult EditorCore::processKey(Key key, bool text_input_active) {
    if (key == Key::Escape) draw_.key(key);
    const HotkeyResult result = hotkeys_.process(key, text_input_active);
    if (result.action == HotkeyAction::Deselect) {
        deselectAll();
    } else if (result.action == HotkeyAction::SelectStartEndcap) {
        selectEndcap(TrackEnd::Start);
    } else if (result.action == HotkeyAction::SelectFinishEndcap) {
        selectEndcap(TrackEnd::Finish);
    } else if (result.action == HotkeyAction::Higher) {
        higher();
    } else if (result.action == HotkeyAction::Lower) {
        lower();
    } else if (result.action == HotkeyAction::MatchHeight) {
        matchHeight();
    } else if (result.action == HotkeyAction::FlipOrientation) {
        flipOrientation();
    } else if (result.action == HotkeyAction::ExtendTrack) {
        extendTrack();
    } else if (result.action == HotkeyAction::ToggleWalls) {
        toggleWalls();
    }
    return result;
}

EditorEntity* EditorCore::rawEntity(EntityId id) {
    const auto found = entities_.find(id);
    return found == entities_.end() ? nullptr : &found->second;
}

const EditorEntity* EditorCore::rawEntity(EntityId id) const {
    const auto found = entities_.find(id);
    return found == entities_.end() ? nullptr : &found->second;
}

void EditorCore::restoreEntity(EditorEntity entity) {
    entities_[entity.id] = std::move(entity);
    next_id_ = std::max(next_id_, entities_.rbegin()->first + 1U);
}

void EditorCore::removeEntityRaw(EntityId id) {
    const auto found = entities_.find(id);
    if (found == entities_.end()) return;
    if (found->second.kind == EntityKind::Wall && found->second.parent_id != 0) {
        if (auto* parent = rawEntity(found->second.parent_id); parent != nullptr) {
            auto& walls = parent->track.wall_ids;
            walls.erase(std::remove(walls.begin(), walls.end(), id), walls.end());
        }
    }
    entities_.erase(found);
    selection_.erase(id);
    for (auto& group : groups_) group.erase(id);
}

void EditorCore::setSelectionRaw(std::set<EntityId> selection) {
    selection_ = std::move(selection);
}

bool EditorCore::validGroup(int group) const noexcept { return group >= 1 && group <= 9; }

EntityId EditorCore::addEntity(EntityKind kind, Vec3 position, Vec3 half_extents) {
    const EntityId id = next_id_++;
    EditorEntity entity{id, kind, position, half_extents};
    if (half_extents.x == 0.0F && half_extents.y == 0.0F && half_extents.z == 0.0F) {
        entity.half_extents = {0.5F, 0.5F, 0.5F};
    }
    commands_.execute(std::make_unique<LambdaCommand>(
        [this, entity]() { restoreEntity(entity); }, [this, id]() { removeEntityRaw(id); },
        "Create entity"));
    return id;
}

EntityId EditorCore::addTrack(Vec3 start, Vec3 finish, float start_width, float finish_width,
                              TrackOrientation start_orientation,
                              TrackOrientation finish_orientation, EntityKind kind) {
    const EntityId id = next_id_++;
    EditorEntity entity;
    entity.id = id; entity.kind = kind; entity.position = {(start.x + finish.x) * 0.5F,
                                                           (start.y + finish.y) * 0.5F,
                                                           (start.z + finish.z) * 0.5F};
    entity.track.start = {start, start_width, start_orientation};
    entity.track.finish = {finish, finish_width, finish_orientation};
    commands_.execute(std::make_unique<LambdaCommand>(
        [this, entity]() { restoreEntity(entity); }, [this, id]() { removeEntityRaw(id); },
        "Create track"));
    return id;
}

bool EditorCore::deleteEntity(EntityId id) {
    const auto found = entities_.find(id);
    if (found == entities_.end()) return false;
    const EditorEntity old = found->second;
    const auto old_selection = selection_;
    const auto old_groups = groups_;
    commands_.execute(std::make_unique<LambdaCommand>(
        [this, id]() { removeEntityRaw(id); },
        [this, old, old_selection, old_groups]() {
            restoreEntity(old); selection_ = old_selection; groups_ = old_groups;
        }, "Delete entity"));
    return true;
}

const EditorEntity* EditorCore::entity(EntityId id) const { return rawEntity(id); }
EditorEntity* EditorCore::entity(EntityId id) { return rawEntity(id); }

std::vector<EntityId> EditorCore::entityIds() const {
    std::vector<EntityId> result;
    for (const auto& item : entities_) result.push_back(item.first);
    return result;
}

void EditorCore::setScreenBounds(EntityId id, Rect2 bounds) {
    if (auto* item = rawEntity(id); item != nullptr) item->screen_bounds = bounds;
}

void EditorCore::selectSingle(EntityId id) {
    selection_.clear(); if (rawEntity(id) != nullptr) selection_.insert(id);
}

void EditorCore::toggleSelection(EntityId id) {
    if (rawEntity(id) == nullptr) return;
    if (!selection_.insert(id).second) selection_.erase(id);
}

void EditorCore::addToSelection(EntityId id) { if (rawEntity(id) != nullptr) selection_.insert(id); }
void EditorCore::deselectAll() { selection_.clear(); }

void EditorCore::selectMarquee(Rect2 marquee) {
    if (marquee.min_x > marquee.max_x) std::swap(marquee.min_x, marquee.max_x);
    if (marquee.min_y > marquee.max_y) std::swap(marquee.min_y, marquee.max_y);
    selection_.clear();
    for (const auto& [id, item] : entities_) {
        const bool intersects = item.screen_bounds.max_x >= marquee.min_x &&
                                item.screen_bounds.min_x <= marquee.max_x &&
                                item.screen_bounds.max_y >= marquee.min_y &&
                                item.screen_bounds.min_y <= marquee.max_y;
        if (intersects) selection_.insert(id);
    }
}

void EditorCore::selectByType(EntityKind kind) {
    selection_.clear();
    for (const auto& [id, item] : entities_) if (item.kind == kind) selection_.insert(id);
}

bool EditorCore::isSelected(EntityId id) const { return selection_.find(id) != selection_.end(); }

bool EditorCore::assignSelectedToGroup(int group) {
    if (!validGroup(group)) return false;
    auto& destination = groups_[static_cast<std::size_t>(group - 1)];
    const auto old = destination;
    const auto selected = selection_;
    commands_.execute(std::make_unique<LambdaCommand>(
        [this, group, selected]() { groups_[static_cast<std::size_t>(group - 1)] = selected; },
        [this, group, old]() { groups_[static_cast<std::size_t>(group - 1)] = old; },
        "Assign group"));
    return true;
}

bool EditorCore::recallGroup(int group) {
    if (!validGroup(group)) return false;
    selection_ = groups_[static_cast<std::size_t>(group - 1)];
    return true;
}

const std::set<EntityId>& EditorCore::group(int group) const {
    static const std::set<EntityId> empty;
    return validGroup(group) ? groups_[static_cast<std::size_t>(group - 1)] : empty;
}

std::vector<EntityId> EditorCore::duplicateSelectedAbove(float vertical_offset) {
    const std::vector<EntityId> source(selection_.begin(), selection_.end());
    std::map<EntityId, EntityId> remap;
    for (EntityId id : source) remap[id] = next_id_++;
    std::vector<EditorEntity> clones;
    for (EntityId id : source) {
        const auto* original = rawEntity(id);
        if (original == nullptr) continue;
        EditorEntity clone = *original;
        clone.id = remap[id];
        clone.position.y += vertical_offset;
        if (clone.kind == EntityKind::Track || clone.kind == EntityKind::Treadmill) {
            clone.track.start.position.y += vertical_offset;
            clone.track.finish.position.y += vertical_offset;
            clone.track.wall_ids.clear();
            for (const EntityId wall_id : original->track.wall_ids) {
                const auto wall = remap.find(wall_id);
                if (wall != remap.end()) clone.track.wall_ids.push_back(wall->second);
            }
        }
        if (clone.parent_id != 0) {
            const auto parent = remap.find(clone.parent_id);
            if (parent == remap.end()) {
                if (clone.kind == EntityKind::Wall) {
                    if (const auto* existing_parent = rawEntity(clone.parent_id); existing_parent != nullptr) {
                        clone.wall_stack_index = static_cast<int>(existing_parent->track.wall_ids.size());
                    }
                }
            } else {
                clone.parent_id = parent->second;
                if (clone.kind == EntityKind::Wall) {
                    const auto* cloned_parent = rawEntity(parent->second);
                    clone.wall_stack_index = cloned_parent == nullptr
                                                 ? 0
                                                 : static_cast<int>(cloned_parent->track.wall_ids.size());
                }
            }
        }
        clones.push_back(std::move(clone));
    }
    std::vector<EntityId> created;
    for (const auto& clone : clones) created.push_back(clone.id);
    commands_.execute(std::make_unique<LambdaCommand>(
        [this, clones]() {
            for (const auto& clone : clones) restoreEntity(clone);
            for (const auto& clone : clones) {
                if (clone.kind != EntityKind::Wall) continue;
                if (auto* parent = rawEntity(clone.parent_id); parent != nullptr) {
                    auto& walls = parent->track.wall_ids;
                    if (std::find(walls.begin(), walls.end(), clone.id) == walls.end()) {
                        walls.push_back(clone.id);
                        parent->track.walls_enabled = true;
                    }
                }
            }
        },
        [this, clones]() {
            for (auto item = clones.rbegin(); item != clones.rend(); ++item) removeEntityRaw(item->id);
        }, "Duplicate above"));
    selection_.clear();
    selection_.insert(created.begin(), created.end());
    return created;
}

EntityId EditorCore::addWall(EntityId track_id, WallSide side) {
    auto* track = rawEntity(track_id);
    if (track == nullptr || (track->kind != EntityKind::Track && track->kind != EntityKind::Treadmill)) {
        return 0;
    }
    const EntityId id = next_id_++;
    EditorEntity wall;
    wall.id = id; wall.kind = EntityKind::Wall; wall.parent_id = track_id; wall.wall_side = side;
    wall.position = track->position; wall.position.y += static_cast<float>(track->track.wall_ids.size());
    wall.wall_stack_index = static_cast<int>(track->track.wall_ids.size());
    const EditorEntity old_track = *track;
    EditorEntity new_track = old_track;
    new_track.track.walls_enabled = true; new_track.track.wall_ids.push_back(id);
    commands_.execute(std::make_unique<LambdaCommand>(
        [this, wall, new_track]() { restoreEntity(wall); restoreEntity(new_track); },
        [this, id, old_track]() { removeEntityRaw(id); restoreEntity(old_track); }, "Add wall"));
    return id;
}

bool EditorCore::deleteWall(EntityId wall_id) {
    const auto* wall = rawEntity(wall_id);
    if (wall == nullptr || wall->kind != EntityKind::Wall) return false;
    const EditorEntity old_wall = *wall;
    const auto* track = rawEntity(wall->parent_id);
    if (track == nullptr) return false;
    const EditorEntity old_track = *track;
    commands_.execute(std::make_unique<LambdaCommand>(
        [this, wall_id]() { removeEntityRaw(wall_id); },
        [this, old_wall, old_track]() { restoreEntity(old_track); restoreEntity(old_wall); },
        "Delete wall"));
    return true;
}

void EditorCore::setMainCamera(const CameraState& camera) { main_camera_ = camera; main_camera_.name = "MainCamera"; }

bool EditorCore::saveCustomCamera(const CameraState& camera) {
    if (camera.name.empty() || camera.name == "MainCamera") return false;
    cameras_[camera.name] = camera;
    return true;
}

std::optional<CameraState> EditorCore::recallCamera(std::string_view name) const {
    if (name == "MainCamera" || name == "main") return main_camera_;
    const auto found = cameras_.find(std::string(name));
    return found == cameras_.end() ? std::nullopt : std::optional<CameraState>(found->second);
}

std::optional<SnapPreview> EditorCore::previewEndcapSnap(Vec3 cursor, float radius) const {
    if (radius < 0.0F) return std::nullopt;
    std::optional<SnapPreview> best;
    const float max_distance = radius * radius;
    for (const auto& [id, item] : entities_) {
        if (item.kind != EntityKind::Track && item.kind != EntityKind::Treadmill) continue;
        for (const auto end : {TrackEnd::Start, TrackEnd::Finish}) {
            const auto& data = getEndcap(item, end);
            const float distance = distanceSquared(cursor, data.position);
            if (distance <= max_distance && (!best.has_value() || distance < best->distance)) {
                best = SnapPreview{true, id, end, data, distance};
            }
        }
    }
    if (best.has_value()) best->distance = std::sqrt(best->distance);
    return best;
}

bool EditorCore::autoConnect(EntityId track_id, TrackEnd end, EntityId target_track_id,
                             TrackEnd target_end) {
    auto* source = rawEntity(track_id);
    const auto* target = rawEntity(target_track_id);
    if (source == nullptr || target == nullptr || source->kind == EntityKind::Wall ||
        target->kind == EntityKind::Wall) return false;
    const EditorEntity old = *source;
    EditorEntity updated = old;
    setEndcap(updated, end, getEndcap(*target, target_end));
    commands_.execute(std::make_unique<LambdaCommand>(
        [this, updated]() { restoreEntity(updated); }, [this, old]() { restoreEntity(old); },
        "Connect track endcap"));
    return true;
}

bool EditorCore::editEndcapHeight(EntityId track_id, TrackEnd end, float delta_y) {
    auto* source = rawEntity(track_id);
    if (source == nullptr || (source->kind != EntityKind::Track && source->kind != EntityKind::Treadmill) ||
        !std::isfinite(delta_y)) return false;
    std::map<EntityId, EditorEntity> old;
    std::map<EntityId, EditorEntity> updated;
    old[track_id] = *source; updated[track_id] = *source;
    auto& source_end = end == TrackEnd::Start ? updated[track_id].track.start : updated[track_id].track.finish;
    source_end.position.y += delta_y;
    if (endcap_mode_ == EndcapEditMode::Joint) {
        for (const auto& [id, item] : entities_) {
            if (id == track_id || (item.kind != EntityKind::Track && item.kind != EntityKind::Treadmill)) continue;
            for (const auto other_end : {TrackEnd::Start, TrackEnd::Finish}) {
                if (same(getEndcap(item, other_end).position, getEndcap(*source, end).position)) {
                    old[id] = item; updated[id] = item;
                    auto& other = other_end == TrackEnd::Start ? updated[id].track.start : updated[id].track.finish;
                    other.position.y += delta_y;
                }
            }
        }
    }
    commands_.execute(std::make_unique<LambdaCommand>(
        [this, updated]() { for (const auto& [id, item] : updated) restoreEntity(item); },
        [this, old]() { for (const auto& [id, item] : old) restoreEntity(item); },
        "Edit endcap height"));
    return true;
}

bool EditorCore::editEndcapWidth(EntityId track_id, TrackEnd end, float width) {
    auto* source = rawEntity(track_id);
    if (source == nullptr || !std::isfinite(width) || width <= 0.0F) return false;
    std::map<EntityId, EditorEntity> old{{track_id, *source}};
    std::map<EntityId, EditorEntity> updated{{track_id, *source}};
    auto& primary = end == TrackEnd::Start ? updated[track_id].track.start : updated[track_id].track.finish;
    primary.width = width;
    if (endcap_mode_ == EndcapEditMode::Joint) {
        for (const auto& [id, item] : entities_) {
            if (id == track_id || (item.kind != EntityKind::Track && item.kind != EntityKind::Treadmill)) continue;
            for (const auto other_end : {TrackEnd::Start, TrackEnd::Finish}) {
                if (same(getEndcap(item, other_end).position, getEndcap(*source, end).position)) {
                    old[id] = item; updated[id] = item;
                    auto& other = other_end == TrackEnd::Start ? updated[id].track.start : updated[id].track.finish;
                    other.width = width;
                }
            }
        }
    }
    commands_.execute(std::make_unique<LambdaCommand>(
        [this, updated]() { for (const auto& [id, item] : updated) restoreEntity(item); },
        [this, old]() { for (const auto& [id, item] : old) restoreEntity(item); },
        "Edit endcap width"));
    return true;
}

bool EditorCore::matchHeight() {
    EntityId selected = 0U;
    for (const EntityId id : selection_) {
        const auto* item = rawEntity(id);
        if (item != nullptr && (item->kind == EntityKind::Track || item->kind == EntityKind::Treadmill)) {
            selected = id;
            break;
        }
    }
    const auto* source = rawEntity(selected);
    if (source == nullptr) return false;
    const auto& source_end = getEndcap(*source, selected_end_);
    const EditorEntity* reference = nullptr;
    TrackEnd reference_end = TrackEnd::Start;
    float best = std::numeric_limits<float>::max();
    for (const auto& [id, item] : entities_) {
        if (id == selected || (item.kind != EntityKind::Track && item.kind != EntityKind::Treadmill)) continue;
        for (const auto end : {TrackEnd::Start, TrackEnd::Finish}) {
            const auto& candidate = getEndcap(item, end);
            const float dx = candidate.position.x - source_end.position.x;
            const float dz = candidate.position.z - source_end.position.z;
            const float distance = dx * dx + dz * dz;
            if (distance <= kEpsilon * kEpsilon && distance < best) {
                best = distance;
                reference = &item;
                reference_end = end;
            }
        }
    }
    if (reference == nullptr) return false;
    const EditorEntity old = *source;
    EditorEntity updated = old;
    auto& destination = selected_end_ == TrackEnd::Start ? updated.track.start : updated.track.finish;
    destination.position.y = getEndcap(*reference, reference_end).position.y;
    commands_.execute(std::make_unique<LambdaCommand>(
        [this, updated]() { restoreEntity(updated); }, [this, old]() { restoreEntity(old); },
        "Match track height"));
    return true;
}

bool EditorCore::flipOrientation() {
    for (const EntityId id : selection_) {
        const auto* source = rawEntity(id);
        if (source == nullptr || (source->kind != EntityKind::Track && source->kind != EntityKind::Treadmill)) continue;
        const EditorEntity old = *source;
        EditorEntity updated = old;
        auto& endcap = selected_end_ == TrackEnd::Start ? updated.track.start : updated.track.finish;
        endcap.orientation = endcap.orientation == TrackOrientation::Horizontal
                                  ? TrackOrientation::Vertical : TrackOrientation::Horizontal;
        commands_.execute(std::make_unique<LambdaCommand>(
            [this, updated]() { restoreEntity(updated); }, [this, old]() { restoreEntity(old); },
            "Flip track orientation"));
        return true;
    }
    return false;
}

bool EditorCore::higher() {
    for (const EntityId id : selection_) {
        const auto* item = rawEntity(id);
        if (item != nullptr && (item->kind == EntityKind::Track || item->kind == EntityKind::Treadmill)) {
            return editEndcapHeight(id, selected_end_, 1.0F);
        }
    }
    return false;
}

bool EditorCore::lower() {
    for (const EntityId id : selection_) {
        const auto* item = rawEntity(id);
        if (item != nullptr && (item->kind == EntityKind::Track || item->kind == EntityKind::Treadmill)) {
            return editEndcapHeight(id, selected_end_, -1.0F);
        }
    }
    return false;
}

bool EditorCore::extendTrack() {
    EntityId source_id = 0U;
    for (const EntityId id : selection_) {
        const auto* item = rawEntity(id);
        if (item != nullptr && (item->kind == EntityKind::Track || item->kind == EntityKind::Treadmill)) {
            source_id = id;
            break;
        }
    }
    const auto* source = rawEntity(source_id);
    if (source == nullptr) return false;
    const TrackEndcapData finish = source->track.finish;
    const float length = std::max(finish.width, 1.0F);
    Vec3 next = finish.position;
    if (finish.orientation == TrackOrientation::Horizontal) next.x += length;
    else next.y += length;
    const EntityId id = next_id_++;
    EditorEntity extension;
    extension.id = id;
    extension.kind = source->kind;
    extension.position = {(finish.position.x + next.x) * 0.5F, (finish.position.y + next.y) * 0.5F,
                          (finish.position.z + next.z) * 0.5F};
    extension.track.start = finish;
    extension.track.finish = {next, finish.width, finish.orientation};
    extension.track.profile = source->track.profile;
    const auto old_selection = selection_;
    commands_.execute(std::make_unique<LambdaCommand>(
        [this, extension, id]() { restoreEntity(extension); selection_ = {id}; },
        [this, id, old_selection]() { entities_.erase(id); selection_ = old_selection; },
        "Extend track"));
    return true;
}

bool EditorCore::toggleWalls() {
    EntityId track_id = 0U;
    for (const EntityId id : selection_) {
        const auto* item = rawEntity(id);
        if (item != nullptr && (item->kind == EntityKind::Track || item->kind == EntityKind::Treadmill)) {
            track_id = id;
            break;
        }
    }
    const auto* source = rawEntity(track_id);
    if (source == nullptr) return false;
    const EditorEntity old_track = *source;
    std::vector<EditorEntity> old_walls;
    for (const EntityId wall_id : old_track.track.wall_ids) {
        if (const auto* wall = rawEntity(wall_id); wall != nullptr) old_walls.push_back(*wall);
    }
    EditorEntity updated = old_track;
    std::vector<EditorEntity> new_walls;
    const bool enable = !old_track.track.walls_enabled;
    updated.track.walls_enabled = enable;
    updated.track.wall_ids.clear();
    if (enable) {
        for (const WallSide side : {WallSide::Left, WallSide::Right}) {
            EditorEntity wall;
            wall.id = next_id_++;
            wall.kind = EntityKind::Wall;
            wall.parent_id = track_id;
            wall.wall_side = side;
            wall.position = old_track.position;
            wall.wall_stack_index = static_cast<int>(new_walls.size());
            updated.track.wall_ids.push_back(wall.id);
            new_walls.push_back(wall);
        }
    }
    const auto eraseWalls = [this](const std::vector<EditorEntity>& walls) {
        for (const auto& wall : walls) entities_.erase(wall.id);
    };
    commands_.execute(std::make_unique<LambdaCommand>(
        [this, updated, new_walls, old_walls, eraseWalls]() {
            eraseWalls(old_walls);
            restoreEntity(updated);
            for (const auto& wall : new_walls) restoreEntity(wall);
        },
        [this, old_track, old_walls, new_walls, eraseWalls]() {
            eraseWalls(new_walls);
            restoreEntity(old_track);
            for (const auto& wall : old_walls) restoreEntity(wall);
        }, "Toggle track walls"));
    return true;
}

bool EditorCore::captureProfile(EntityId track_id) {
    const auto* item = rawEntity(track_id);
    if (item == nullptr || (item->kind != EntityKind::Track && item->kind != EntityKind::Treadmill)) return false;
    profile_clipboard_ = item->track.profile;
    return true;
}

bool EditorCore::applyProfileToSelected() {
    std::map<EntityId, TrackProfile> old;
    for (EntityId id : selection_) {
        const auto* item = rawEntity(id);
        if (item != nullptr && (item->kind == EntityKind::Track || item->kind == EntityKind::Treadmill)) {
            old[id] = item->track.profile;
        }
    }
    if (old.empty()) return false;
    const TrackProfile profile = profile_clipboard_;
    commands_.execute(std::make_unique<LambdaCommand>(
        [this, old, profile]() {
            for (const auto& item : old) if (auto* entity = rawEntity(item.first)) entity->track.profile = profile;
        },
        [this, old]() { for (const auto& [id, value] : old) if (auto* item = rawEntity(id)) item->track.profile = value; },
        "Apply track profile"));
    return true;
}

std::map<std::string, TrackProfile> EditorCore::builtInProfiles() {
    std::map<std::string, TrackProfile> result;
    const std::array<std::pair<const char*, const char*>, 5> samples = {{
        {"U-track", "10,0,4,2,0,2,0,8,0,8,0,10,4"},
        {"V-track", "10,0,0,5,10,10,5,5,0"},
        {"size-sorter-gap", "10,0,2,2,0,8,0,10,2"},
        {"rails", "10,1,0,1,8,9,0,9,8"},
        {"high-walled-chute", "10,0,0,10,0,10,0,10,10"}}};
    for (const auto& sample : samples) {
        if (const auto parsed = TrackProfile::parse(sample.second); parsed.has_value()) {
            result.emplace(sample.first, *parsed);
        }
    }
    return result;
}

bool EditorCore::editContraptionDsl(std::string text) {
    const DslValidationResult validation = ContraptionDslValidator{}.validate(text);
    const std::string old_text = contraption_dsl_;
    const DslValidationResult old_validation = dsl_validation_;
    commands_.execute(std::make_unique<LambdaCommand>(
        [this, text = std::move(text), validation]() { contraption_dsl_ = text; dsl_validation_ = validation; },
        [this, old_text, old_validation]() { contraption_dsl_ = old_text; dsl_validation_ = old_validation; },
        "Edit contraption DSL"));
    return validation.valid;
}

} // namespace mrm::ui_render
