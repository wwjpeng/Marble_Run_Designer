#pragma once

#include "mrm/ir_io/limits.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mrm::ir_io {

struct MeshData {
    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<uint32_t> indices;
};

// STL Reader / Writer (ASCII & Binary)
std::optional<MeshData> read_stl(const uint8_t* data, std::size_t size, std::string* out_error = nullptr);
std::optional<MeshData> read_stl_file(const std::filesystem::path& path, std::string* out_error = nullptr);

std::string write_stl_ascii(const MeshData& mesh, std::string_view solid_name = "mrm_track");
std::vector<uint8_t> write_stl_binary(const MeshData& mesh, std::string_view header = "MRM Binary STL");

// glTF 2.0 (.glb / .gltf) Reader
std::optional<MeshData> read_glb(const uint8_t* data, std::size_t size, std::string* out_error = nullptr);
std::optional<MeshData> read_gltf_file(const std::filesystem::path& path, std::string* out_error = nullptr);

} // namespace mrm::ir_io
