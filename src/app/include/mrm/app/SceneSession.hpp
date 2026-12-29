#pragma once

#include "mrm/ir_io/types.hpp"
#include "mrm/ir_io/mesh_io.hpp"
#include "mrm/physics/PhysicsWorld.hpp"
#include "mrm/physics/ContraptionVM.hpp"
#include "mrm/physics/GeneratorsAndLifters.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace mrm::app {

class SceneSession {
public:
    SceneSession();
    ~SceneSession();

    bool load_scene(const ir_io::SceneIR& scene, std::string* out_error = nullptr);
    bool rebuild_physics(std::string* out_error = nullptr);

    // Simulation transport
    void play() noexcept { playing_ = true; }
    void pause() noexcept { playing_ = false; }
    bool is_playing() const noexcept { return playing_; }
    void step(uint32_t ticks = 1);
    bool reset(std::string* out_error = nullptr);
    void clear_dynamic_bodies();

    // Live-edit operations
    bool add_object(const ir_io::SceneObject& obj, std::string* out_error = nullptr);
    bool update_object(const std::string& uuid, const ir_io::SceneObject& updated, std::string* out_error = nullptr);
    bool remove_object(const std::string& uuid);
    std::optional<std::string> duplicate_above(const std::string& uuid, float dy = 2.0f);
    std::optional<ir_io::Vec3> endcap_snap_pos(const ir_io::Vec3& query, float radius = 0.5f) const;
    bool adjust_track_endcap(const std::string& uuid, bool is_start, const ir_io::Vec3& new_pos, bool joint_mode);

    // Undo / Redo
    void push_undo();
    bool undo(std::string* out_error = nullptr);
    bool redo(std::string* out_error = nullptr);

    // Persistence & Interop (OSE/OSI, OPE/OPI, OTL, .mrm/.mrmb)
    bool save_mrm(const std::filesystem::path& path, std::string* out_error = nullptr) const;
    bool load_mrm(const std::filesystem::path& path, std::string* out_error = nullptr);
    bool save_mrmb(const std::filesystem::path& path, std::string* out_error = nullptr) const;
    bool load_mrmb(const std::filesystem::path& path, std::string* out_error = nullptr);

    bool import_legacy_scene(std::string_view text, std::string* out_error = nullptr);
    std::string export_legacy_scene(std::vector<std::string>* out_warnings = nullptr) const;

    std::optional<std::string> import_contraption_dsl(std::string_view text, const ir_io::Vec3& pos = {}, std::string* out_error = nullptr);
    std::optional<std::string> export_contraption_dsl(const std::string& uuid) const;

    std::string export_selected_tracks_stl(const std::vector<std::string>& uuids) const;

    // Queries
    const ir_io::SceneIR& scene() const noexcept { return scene_; }
    uint64_t revision() const noexcept { return revision_; }
    bool has_world() const noexcept { return world_ != nullptr; }
    const physics::PhysicsWorld& physics_world() const noexcept { return *world_; }
    uint64_t state_hash() const { return world_ ? world_->ComputeCanonicalStateHash() : 0; }
    uint64_t tick() const { return world_ ? world_->GetTick() : 0; }
    std::size_t active_dynamic_count() const { return world_ ? world_->GetActiveDynamicCount() : 0; }

private:
    bool compile_object_into_world(const ir_io::SceneObject& obj, std::string* out_error);

    ir_io::SceneIR scene_;
    std::unique_ptr<physics::PhysicsWorld> world_;
    std::unique_ptr<physics::ContraptionVM> contraption_vm_;
    std::vector<std::unique_ptr<physics::ItemGenerator>> generators_;
    std::vector<std::unique_ptr<physics::TrackMotor>> motors_;
    std::vector<std::unique_ptr<physics::StairstepLifter>> stairstep_lifters_;
    std::vector<std::unique_ptr<physics::VerticalLifter>> vertical_lifters_;
    std::unordered_map<std::string, std::vector<physics::EntityId>> uuid_to_entities_;
    bool playing_ = true;
    uint64_t next_id_ = 1;
    uint64_t revision_ = 1;
    std::vector<ir_io::SceneIR> undo_stack_;
    std::vector<ir_io::SceneIR> redo_stack_;
};

} // namespace mrm::app
