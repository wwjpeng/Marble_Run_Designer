#pragma once

#include "mrm/ir_io/types.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mrm::ir_io {

// .mrm v1 JSON Scene IR
std::string serialize_scene_json(const SceneIR& scene);
std::optional<SceneIR> deserialize_scene_json(std::string_view json_text, std::string* out_error = nullptr);

// .mrmb binary cache (fast load/save)
std::vector<uint8_t> serialize_scene_binary(const SceneIR& scene);
std::optional<SceneIR> deserialize_scene_binary(const uint8_t* data, std::size_t size, std::string* out_error = nullptr);

} // namespace mrm::ir_io
