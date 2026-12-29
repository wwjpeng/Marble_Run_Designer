#include "mrm/ir_io/mesh_io.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstring>
#include <fstream>
#include <locale>
#include <sstream>

namespace mrm::ir_io {

static_assert(std::endian::native == std::endian::little, "Binary STL requires little-endian host or byte-swap");

namespace {

std::string fmt_float(float v) {
    char buf[64];
    auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), v);
    return std::string(buf, ptr);
}

std::optional<std::vector<uint8_t>> read_file_bytes(const std::filesystem::path& path, std::string* out_error) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        if (out_error) {
            auto u8 = path.u8string();
            *out_error = "Failed to open file: " + std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
        }
        return std::nullopt;
    }
    auto sz = ifs.tellg();
    if (sz < 0 || static_cast<std::size_t>(sz) > kMaxInputBytes) {
        if (out_error) *out_error = "File size exceeds 16MB limit (INV-06)";
        return std::nullopt;
    }
    std::vector<uint8_t> buf(static_cast<std::size_t>(sz));
    ifs.seekg(0);
    if (!ifs.read(reinterpret_cast<char*>(buf.data()), sz)) {
        if (out_error) {
            auto u8 = path.u8string();
            *out_error = "Failed to read file: " + std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
        }
        return std::nullopt;
    }
    return buf;
}

bool is_ascii_stl(const uint8_t* data, std::size_t size) {
    if (size < 6) return false;
    if (std::memcmp(data, "solid", 5) != 0) return false;
    if (size >= 84) {
        uint32_t tri_count = 0;
        std::memcpy(&tri_count, data + 80, 4);
        if (84ULL + static_cast<std::size_t>(tri_count) * 50ULL == size) {
            return false;
        }
    }
    return true;
}

std::optional<MeshData> parse_ascii_stl(std::string_view text, std::string* out_error) {
    MeshData mesh;
    Vec3 current_normal{0.0f, 1.0f, 0.0f};
    std::istringstream iss{std::string(text)};
    iss.imbue(std::locale::classic());
    std::string word;
    while (iss >> word) {
        if (word == "facet") {
            std::string normal_kw;
            if (!(iss >> normal_kw >> current_normal.x >> current_normal.y >> current_normal.z) ||
                normal_kw != "normal" || !is_finite(current_normal)) {
                if (out_error) *out_error = "Invalid or non-finite normal in ASCII STL";
                return std::nullopt;
            }
        } else if (word == "vertex") {
            Vec3 v{};
            if (!(iss >> v.x >> v.y >> v.z) || !is_finite(v)) {
                if (out_error) *out_error = "Invalid or non-finite vertex in ASCII STL";
                return std::nullopt;
            }
            if (mesh.positions.size() >= kMaxVerticesPerMesh) {
                if (out_error) *out_error = "Vertex count exceeds 500k limit (INV-06)";
                return std::nullopt;
            }
            mesh.indices.push_back(static_cast<uint32_t>(mesh.positions.size()));
            mesh.positions.push_back(v);
            mesh.normals.push_back(current_normal);
        }
    }
    if (mesh.positions.empty() || mesh.positions.size() % 3 != 0) {
        if (out_error) *out_error = "Invalid triangle count in ASCII STL";
        return std::nullopt;
    }
    return mesh;
}

std::optional<MeshData> parse_binary_stl(const uint8_t* data, std::size_t size, std::string* out_error) {
    if (size < 84) {
        if (out_error) *out_error = "Binary STL too small";
        return std::nullopt;
    }
    uint32_t tri_count = 0;
    std::memcpy(&tri_count, data + 80, 4);
    if (tri_count == 0) {
        if (out_error) *out_error = "Binary STL has 0 triangles";
        return std::nullopt;
    }
    if (static_cast<std::size_t>(tri_count) * 3ULL > kMaxVerticesPerMesh) {
        if (out_error) *out_error = "Binary STL vertex count exceeds 500k limit (INV-06)";
        return std::nullopt;
    }
    if (84ULL + static_cast<std::size_t>(tri_count) * 50ULL > size) {
        if (out_error) *out_error = "Truncated binary STL";
        return std::nullopt;
    }

    MeshData mesh;
    mesh.positions.reserve(tri_count * 3);
    mesh.normals.reserve(tri_count * 3);
    mesh.indices.reserve(tri_count * 3);

    for (uint32_t i = 0; i < tri_count; ++i) {
        const uint8_t* rec = data + 84 + static_cast<std::size_t>(i) * 50;
        Vec3 n{}, v0{}, v1{}, v2{};
        std::memcpy(&n, rec, 12);
        std::memcpy(&v0, rec + 12, 12);
        std::memcpy(&v1, rec + 24, 12);
        std::memcpy(&v2, rec + 36, 12);
        if (!is_finite(n) || !is_finite(v0) || !is_finite(v1) || !is_finite(v2)) {
            if (out_error) *out_error = "Non-finite float in binary STL";
            return std::nullopt;
        }
        uint32_t base = static_cast<uint32_t>(mesh.positions.size());
        mesh.positions.push_back(v0);
        mesh.positions.push_back(v1);
        mesh.positions.push_back(v2);
        mesh.normals.push_back(n);
        mesh.normals.push_back(n);
        mesh.normals.push_back(n);
        mesh.indices.push_back(base);
        mesh.indices.push_back(base + 1);
        mesh.indices.push_back(base + 2);
    }
    return mesh;
}

} // namespace

std::optional<MeshData> read_stl(const uint8_t* data, std::size_t size, std::string* out_error) {
    if (!data || size == 0 || size > kMaxInputBytes) {
        if (out_error) *out_error = "Invalid STL buffer size";
        return std::nullopt;
    }
    if (is_ascii_stl(data, size)) {
        return parse_ascii_stl(std::string_view(reinterpret_cast<const char*>(data), size), out_error);
    }
    return parse_binary_stl(data, size, out_error);
}

std::optional<MeshData> read_stl_file(const std::filesystem::path& path, std::string* out_error) {
    auto bytes = read_file_bytes(path, out_error);
    if (!bytes) return std::nullopt;
    return read_stl(bytes->data(), bytes->size(), out_error);
}

std::string write_stl_ascii(const MeshData& mesh, std::string_view solid_name) {
    std::string out = "solid ";
    out.append(solid_name);
    out += "\n";
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        uint32_t i0 = mesh.indices[i];
        uint32_t i1 = mesh.indices[i + 1];
        uint32_t i2 = mesh.indices[i + 2];
        if (i0 >= mesh.positions.size() || i1 >= mesh.positions.size() || i2 >= mesh.positions.size()) continue;
        Vec3 n = (i0 < mesh.normals.size()) ? mesh.normals[i0] : Vec3{0.0f, 1.0f, 0.0f};
        const Vec3& v0 = mesh.positions[i0];
        const Vec3& v1 = mesh.positions[i1];
        const Vec3& v2 = mesh.positions[i2];
        out += "  facet normal " + fmt_float(n.x) + " " + fmt_float(n.y) + " " + fmt_float(n.z) + "\n";
        out += "    outer loop\n";
        out += "      vertex " + fmt_float(v0.x) + " " + fmt_float(v0.y) + " " + fmt_float(v0.z) + "\n";
        out += "      vertex " + fmt_float(v1.x) + " " + fmt_float(v1.y) + " " + fmt_float(v1.z) + "\n";
        out += "      vertex " + fmt_float(v2.x) + " " + fmt_float(v2.y) + " " + fmt_float(v2.z) + "\n";
        out += "    endloop\n";
        out += "  endfacet\n";
    }
    out += "endsolid ";
    out.append(solid_name);
    out += "\n";
    return out;
}

std::vector<uint8_t> write_stl_binary(const MeshData& mesh, std::string_view header) {
    uint32_t tri_count = static_cast<uint32_t>(mesh.indices.size() / 3);
    std::vector<uint8_t> out(84 + static_cast<std::size_t>(tri_count) * 50, 0);
    std::size_t copy_len = std::min<std::size_t>(header.size(), 80);
    std::memcpy(out.data(), header.data(), copy_len);
    std::memcpy(out.data() + 80, &tri_count, 4);

    for (uint32_t i = 0; i < tri_count; ++i) {
        uint32_t i0 = mesh.indices[i * 3];
        uint32_t i1 = mesh.indices[i * 3 + 1];
        uint32_t i2 = mesh.indices[i * 3 + 2];
        if (i0 >= mesh.positions.size() || i1 >= mesh.positions.size() || i2 >= mesh.positions.size()) continue;
        Vec3 n = (i0 < mesh.normals.size()) ? mesh.normals[i0] : Vec3{0.0f, 1.0f, 0.0f};
        uint8_t* rec = out.data() + 84 + static_cast<std::size_t>(i) * 50;
        std::memcpy(rec, &n, 12);
        std::memcpy(rec + 12, &mesh.positions[i0], 12);
        std::memcpy(rec + 24, &mesh.positions[i1], 12);
        std::memcpy(rec + 36, &mesh.positions[i2], 12);
    }
    return out;
}

std::optional<MeshData> read_glb(const uint8_t* data, std::size_t size, std::string* out_error) {
    if (!data || size < 12 || size > kMaxInputBytes) {
        if (out_error) *out_error = "Invalid GLB size";
        return std::nullopt;
    }
    uint32_t magic = 0, version = 0, length = 0;
    std::memcpy(&magic, data, 4);
    std::memcpy(&version, data + 4, 4);
    std::memcpy(&length, data + 8, 4);
    if (magic != 0x46546C67 || version != 2 || length > size || length < 12) {
        if (out_error) *out_error = "Invalid GLB header";
        return std::nullopt;
    }

    std::size_t offset = 12;
    std::string_view json_chunk;
    const uint8_t* bin_data = nullptr;
    std::size_t bin_size = 0;

    while (offset + 8 <= length) {
        uint32_t chunk_len = 0, chunk_type = 0;
        std::memcpy(&chunk_len, data + offset, 4);
        std::memcpy(&chunk_type, data + offset + 4, 4);
        offset += 8;
        if (chunk_len > length - offset) {
            if (out_error) *out_error = "Truncated GLB chunk";
            return std::nullopt;
        }
        if (chunk_type == 0x4E4F534A) { // "JSON"
            json_chunk = std::string_view(reinterpret_cast<const char*>(data + offset), chunk_len);
        } else if (chunk_type == 0x004E4942) { // "BIN\0"
            bin_data = data + offset;
            bin_size = chunk_len;
        }
        offset += chunk_len;
    }

    if (json_chunk.empty() || !bin_data || bin_size == 0) {
        if (out_error) *out_error = "GLB missing JSON or BIN chunk";
        return std::nullopt;
    }

    // Parse meshes[0].primitives[0].attributes.POSITION, optional NORMAL, optional indices
    auto extract_accessor_id = [&](std::string_view key, int& out_id) -> bool {
        auto pos = json_chunk.find(key);
        if (pos == std::string_view::npos) return false;
        pos += key.size();
        while (pos < json_chunk.size() && (json_chunk[pos] == ':' || json_chunk[pos] == ' ')) ++pos;
        auto [ptr, ec] = std::from_chars(json_chunk.data() + pos, json_chunk.data() + json_chunk.size(), out_id);
        return ec == std::errc{} && out_id >= 0;
    };

    // Locate "accessors":[...] and "bufferViews":[...]
    auto find_array_elem = [&](std::string_view arr_key, int idx) -> std::string_view {
        auto ap = json_chunk.find(arr_key);
        if (ap == std::string_view::npos) return {};
        auto lb = json_chunk.find('[', ap);
        if (lb == std::string_view::npos) return {};
        int cur = 0;
        std::size_t p = lb + 1;
        while (p < json_chunk.size() && json_chunk[p] != ']') {
            if (json_chunk[p] == '{') {
                int depth = 1;
                std::size_t start = p++;
                while (p < json_chunk.size() && depth > 0) {
                    if (json_chunk[p] == '{') ++depth;
                    else if (json_chunk[p] == '}') --depth;
                    ++p;
                }
                if (cur == idx) return json_chunk.substr(start, p - start);
                ++cur;
            } else {
                ++p;
            }
        }
        return {};
    };

    auto get_int_field = [&](std::string_view obj, std::string_view key, int def_val) -> int {
        auto pos = obj.find(key);
        if (pos == std::string_view::npos) return def_val;
        pos += key.size();
        while (pos < obj.size() && (obj[pos] == ':' || obj[pos] == ' ')) ++pos;
        int val = def_val;
        std::from_chars(obj.data() + pos, obj.data() + obj.size(), val);
        return val;
    };

    int pos_acc_id = -1;
    if (!extract_accessor_id("\"POSITION\"", pos_acc_id)) {
        if (out_error) *out_error = "GLB missing POSITION accessor";
        return std::nullopt;
    }
    auto pos_acc = find_array_elem("\"accessors\"", pos_acc_id);
    if (pos_acc.empty()) {
        if (out_error) *out_error = "GLB POSITION accessor out of range";
        return std::nullopt;
    }
    int pos_bv_id = get_int_field(pos_acc, "\"bufferView\"", -1);
    int pos_comp = get_int_field(pos_acc, "\"componentType\"", 0);
    int pos_count = get_int_field(pos_acc, "\"count\"", 0);
    int pos_acc_off = get_int_field(pos_acc, "\"byteOffset\"", 0);
    if (pos_bv_id < 0 || pos_comp != 5126 || pos_count <= 0 ||
        static_cast<std::size_t>(pos_count) > kMaxVerticesPerMesh || pos_acc_off < 0) {
        if (out_error) *out_error = "Invalid GLB POSITION accessor (must be FLOAT VEC3)";
        return std::nullopt;
    }
    auto pos_bv = find_array_elem("\"bufferViews\"", pos_bv_id);
    if (pos_bv.empty()) {
        if (out_error) *out_error = "GLB POSITION bufferView out of range";
        return std::nullopt;
    }
    int bv_off = get_int_field(pos_bv, "\"byteOffset\"", 0);
    int bv_stride = get_int_field(pos_bv, "\"byteStride\"", 12);
    if (bv_off < 0 || bv_stride < 12) {
        if (out_error) *out_error = "Invalid GLB POSITION bufferView";
        return std::nullopt;
    }
    std::size_t start_off = static_cast<std::size_t>(bv_off) + static_cast<std::size_t>(pos_acc_off);
    std::size_t needed = start_off + static_cast<std::size_t>(pos_count - 1) * static_cast<std::size_t>(bv_stride) + 12ULL;
    if (needed > bin_size) {
        if (out_error) *out_error = "GLB POSITION buffer exceeds BIN chunk";
        return std::nullopt;
    }

    MeshData mesh;
    mesh.positions.resize(static_cast<std::size_t>(pos_count));
    for (int i = 0; i < pos_count; ++i) {
        std::memcpy(&mesh.positions[static_cast<std::size_t>(i)],
                    bin_data + start_off + static_cast<std::size_t>(i) * static_cast<std::size_t>(bv_stride), 12);
        if (!is_finite(mesh.positions[static_cast<std::size_t>(i)])) {
            if (out_error) *out_error = "Non-finite vertex in GLB";
            return std::nullopt;
        }
    }
    mesh.normals.assign(mesh.positions.size(), Vec3{0.0f, 1.0f, 0.0f});

    int idx_acc_id = -1;
    if (extract_accessor_id("\"indices\"", idx_acc_id)) {
        auto idx_acc = find_array_elem("\"accessors\"", idx_acc_id);
        int idx_bv_id = get_int_field(idx_acc, "\"bufferView\"", -1);
        int idx_comp = get_int_field(idx_acc, "\"componentType\"", 0);
        int idx_count = get_int_field(idx_acc, "\"count\"", 0);
        int idx_off = get_int_field(idx_acc, "\"byteOffset\"", 0);
        auto idx_bv = find_array_elem("\"bufferViews\"", idx_bv_id);
        if (idx_bv_id < 0 || idx_bv.empty()) {
            if (out_error) *out_error = "GLB indices bufferView out of range";
            return std::nullopt;
        }
        int ibv_off = get_int_field(idx_bv, "\"byteOffset\"", 0);
        std::size_t elem_sz = (idx_comp == 5123) ? 2 : (idx_comp == 5125 ? 4 : 0);
        if (elem_sz == 0 || idx_count <= 0 || idx_off < 0 || ibv_off < 0) {
            if (out_error) *out_error = "Invalid GLB indices accessor";
            return std::nullopt;
        }
        std::size_t istart = static_cast<std::size_t>(ibv_off) + static_cast<std::size_t>(idx_off);
        if (istart + static_cast<std::size_t>(idx_count) * elem_sz > bin_size) {
            if (out_error) *out_error = "GLB indices buffer exceeds BIN chunk";
            return std::nullopt;
        }
        mesh.indices.resize(static_cast<std::size_t>(idx_count));
        for (int i = 0; i < idx_count; ++i) {
            uint32_t v = 0;
            if (elem_sz == 2) {
                uint16_t u16 = 0;
                std::memcpy(&u16, bin_data + istart + static_cast<std::size_t>(i) * 2, 2);
                v = u16;
            } else {
                std::memcpy(&v, bin_data + istart + static_cast<std::size_t>(i) * 4, 4);
            }
            if (v >= static_cast<uint32_t>(pos_count)) {
                if (out_error) *out_error = "GLB index out of bounds";
                return std::nullopt;
            }
            mesh.indices[static_cast<std::size_t>(i)] = v;
        }
    } else {
        for (uint32_t i = 0; i < static_cast<uint32_t>(pos_count); ++i) mesh.indices.push_back(i);
    }
    return mesh;
}

std::optional<MeshData> read_gltf_file(const std::filesystem::path& path, std::string* out_error) {
    auto bytes = read_file_bytes(path, out_error);
    if (!bytes) return std::nullopt;
    return read_glb(bytes->data(), bytes->size(), out_error);
}

} // namespace mrm::ir_io
