#include "mrm/ir_io/json_ir.hpp"
#include "mrm/ir_io/legacy_parser.hpp"
#include "mrm/ir_io/limits.hpp"
#include "mrm/ir_io/mesh_io.hpp"
#include "mrm/ir_io/types.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace mrm::ir_io;

#define CHECK(cond)                                                                 \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::cerr << "CHECK FAILED at " << __FILE__ << ":" << __LINE__          \
                      << ": " << #cond << "\n";                                     \
            std::exit(1);                                                           \
        }                                                                           \
    } while (0)

static void test_track_profile() {
    auto prof = TrackProfile2D::parse("10,0,2,2,0,8,0,10,2");
    CHECK(prof.has_value());
    CHECK(prof->grid_size == 10.0f);
    CHECK(prof->segments.size() == 2);
    prof->invert();
    CHECK(prof->segments[0].x0 == 10.0f);
    CHECK(prof->segments[0].x1 == 8.0f);

    auto samples = TrackProfile2D::builtin_samples();
    CHECK(samples.size() >= 16);
    for (auto& [name, s] : samples) {
        CHECK(!s.segments.empty());
        s.invert();
    }
    std::cout << "[PASS] test_track_profile (16+ builtin profiles)\n";
}

static void test_z_up_to_y_up_inv07() {
    Vec3 dsl{1.0f, 2.0f, 3.0f};
    Vec3 world = dsl_to_world(dsl);
    CHECK(world.x == 1.0f);
    CHECK(world.y == 3.0f);
    CHECK(world.z == -2.0f);
    Vec3 back = world_to_dsl(world);
    CHECK(back == dsl);
    std::cout << "[PASS] test_z_up_to_y_up_inv07\n";
}

static void test_contraption_dsl_and_gt_archetypes() {
    const std::vector<std::string> gt_dsls = {
        "contraption\nname: s1\ntype: trigger\ntriggerthisname: d1\ntriggeredby: white ball\nshape: 0,0,0 to 1,1,1\nname: d1\nactivationmethod: trigger\nshape: 0,0,0 to 2,1,0\nslide: direction>east speed>10 distance>2\n",
        "contraption\nname: bf\ntype: trigger\ntriggerthisname: fl\ntriggeredby: red box\nshape: 0,0,0 to 1,1,1\nname: fl\nactivationmethod: trigger\nshape: 0,0,0 to 2,1,0\nrotate: origin>0,0,0 axis>0,1,0 angle>90 rotationspeed>180\n",
        "contraption\nname: fw\nshape: 4,0,0 to 5,1,0\nrotate: origin>0,0,0 axis>0,1,0 angle>10 rotationspeed>30\nrekindle: rekindlecount>34\nrotate: origin>0,0,0 axis>0,1,0 angle>350 rotationspeed>30\n",
        "contraption\nname: bp\nshape: 0,0,0 to 1,1,1\nslide: direction>north speed>40 distance>3\n",
        "contraption\nname: bcs\nshape: 0,0,0 to 1,1,1\nrotate: origin>0,0,0 axis>0,0,1 angle>45 rotationspeed>90\n",
        "contraption\nname: rf\nshape: 0,0,0 to 2,0.5,0\nrotate: origin>0,0,0 axis>0,1,0 angle>90 rotationspeed>60\npause: time>0.5\n",
        "contraption\nname: ps\nshape: 0,0,0 to 1.5,0.2,0\nrotate: origin>0,0,0 axis>0,1,0 angle>60 rotationspeed>240\n",
        "contraption\nname: dbs\nshape: 0,0,0 to 2,2,0\nslide: direction>south speed>15 distance>2\n",
        "contraption\nname: bc\nshape: 0,0,0 to 1,1,0\nslide: direction>up speed>5 distance>5\nrekindle: rekindlecount>10\n",
        "contraption\nname: br\ntype: trigger\ntriggerthisname: tilter\nshape: 0,0,0 to 1,1,1\nname: tilter\nactivationmethod: trigger\nshape: 0,0,0 to 3,1,0\nrotate: origin>0,0,0 axis>1,0,0 angle>30 rotationspeed>60\n",
        "contraption\nname: pbc\nshape: 0,0,0 to 2,1,0\nslide: direction>up speed>4 distance>3\n",
        "contraption\nname: nl\nshape: 0,0,0 to 2,2,0\nslide: direction>up speed>3 distance>4\n"
    };

    for (std::size_t i = 0; i < gt_dsls.size(); ++i) {
        std::string err;
        auto parsed = parse_contraption_dsl(gt_dsls[i], &err);
        CHECK(parsed.has_value());
        std::string exported = export_contraption_dsl(*parsed);
        auto reparsed = parse_contraption_dsl(exported, &err);
        CHECK(reparsed.has_value());
        CHECK(reparsed->parts.size() == parsed->parts.size());
        CHECK(reparsed->parts[0].name == parsed->parts[0].name);
    }
    std::cout << "[PASS] test_contraption_dsl_and_gt_archetypes (GT-01..GT-12)\n";
}

static void test_legacy_scene_and_ir_roundtrip() {
    const std::string legacy =
        "beginscene|object:ball;position:1234.5678,10,0|object:track;startpos:0,8,0;finishpos:10,4,0|"
        "object:contraption;position:15,6,0;buildstring:contraption^name:armlifter^shape:0,0,0 to 2,1,0^slide:direction>up speed>5 distance>4|"
        "object:maincamera;position:5,12,20|endscene";

    std::string err;
    auto scene = parse_legacy_scene(legacy, &err);
    CHECK(scene.has_value());
    CHECK(scene->objects.size() == 3);
    CHECK(scene->cameras.size() == 1);
    scene->metadata.world_seed = 9007199254740993ULL; // > 2^53

    // JSON round-trip (including float precision & u64 seed & track finish_pos & contraption parts)
    std::string json = serialize_scene_json(*scene);
    auto from_json = deserialize_scene_json(json, &err);
    CHECK(from_json.has_value());
    CHECK(*from_json == *scene);

    // Binary .mrmb round-trip
    auto bin = serialize_scene_binary(*scene);
    auto from_bin = deserialize_scene_binary(bin.data(), bin.size(), &err);
    CHECK(from_bin.has_value());
    CHECK(*from_bin == *scene);

    // Fully populated SceneIR deep-equality test (B2)
    SceneIR full;
    full.metadata.name = "FullTest";
    full.metadata.author = "code_1";
    full.metadata.created_at = "2026-12-13T21:00:00Z";
    full.metadata.world_seed = 9007199254740993ULL;
    full.metadata.high_precision_physics = true;
    SceneObject lifter_obj;
    lifter_obj.uuid = "lifter_1";
    lifter_obj.type = SceneObjectType::VerticalLifter;
    lifter_obj.lifter.kind = LifterKind::Vertical;
    lifter_obj.lifter.steps = 12;
    lifter_obj.lifter.width = 2.5f;
    lifter_obj.lifter.dump_direction = {0, 0, 1};
    full.objects.push_back(lifter_obj);
    full.groups[0].push_back("lifter_1");
    full.assets["mesh_1"] = "assets/spiral.stl";

    auto full_json = deserialize_scene_json(serialize_scene_json(full), &err);
    CHECK(full_json.has_value());
    CHECK(*full_json == full);
    auto full_bin_bytes = serialize_scene_binary(full);
    auto full_bin = deserialize_scene_binary(full_bin_bytes.data(), full_bin_bytes.size(), &err);
    CHECK(full_bin.has_value());
    CHECK(*full_bin == full);

    // M8: export_legacy_scene skips non-legacy types with warning
    std::vector<std::string> warnings;
    std::string leg_exp = export_legacy_scene(full, &warnings);
    CHECK(warnings.size() == 1);
    CHECK(leg_exp == "beginscene|endscene");

    // Test Y-full-scene.txt with leading # and profile: lines
    std::string y_scene = "# Discontinuous 2D profile sample\nprofile: 10,0,2,2,0,8,0,10,2\nbeginscene|object:ball;position:0,12,0|endscene\n";
    auto y_parsed = parse_legacy_scene(y_scene, &err);
    CHECK(y_parsed.has_value());
    CHECK(y_parsed->objects.size() == 1);

    std::cout << "[PASS] test_legacy_scene_and_ir_roundtrip\n";
}

static void test_stl_roundtrip() {
    MeshData mesh;
    mesh.positions = {{0, 0, 0}, {1234.5678f, 0, 0}, {0, 1, 0}};
    mesh.normals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
    mesh.indices = {0, 1, 2};

    std::string ascii = write_stl_ascii(mesh, "tri");
    auto from_ascii = read_stl(reinterpret_cast<const uint8_t*>(ascii.data()), ascii.size());
    CHECK(from_ascii.has_value());
    CHECK(from_ascii->positions.size() == 3);
    CHECK(from_ascii->positions[1].x == 1234.5678f);

    auto bin = write_stl_binary(mesh, "tri_bin");
    auto from_bin = read_stl(bin.data(), bin.size());
    CHECK(from_bin.has_value());
    CHECK(from_bin->positions.size() == 3);

    std::cout << "[PASS] test_stl_roundtrip\n";
}

static void test_inv06_adversarial_rejection() {
    std::string err;

    // 1. rekindlecount > 1000 & integer overflow bypass (4294967297)
    CHECK(!parse_contraption_dsl("contraption\nname: bad\nshape: 0,0,0 to 1,1,0\nrekindle: rekindlecount>1001\n", &err).has_value());
    CHECK(!parse_contraption_dsl("contraption\nname: bad2\nshape: 0,0,0 to 1,1,0\nrekindle: rekindlecount>4294967297\n", &err).has_value());

    // 2. NaN / Inf in profile & DSL
    CHECK(!TrackProfile2D::parse("10,0,NaN,2,0").has_value());
    CHECK(!parse_contraption_dsl("contraption\nname: nan\nshape: 0,inf,0 to 1,1,0\n", &err).has_value());

    // 3. Oversized input (> 16MB)
    std::string huge(kMaxInputBytes + 1, 'a');
    CHECK(!deserialize_scene_json(huge, &err).has_value());

    // 4. Truncated binary STL & bad ASCII STL facet normal
    uint8_t tiny[10] = {0};
    CHECK(!read_stl(tiny, sizeof(tiny), &err).has_value());
    std::string bad_ascii = "solid s\n  facet normal GARBAGE 0 1\n    outer loop\n      vertex 0 0 0\n      vertex 1 0 0\n      vertex 0 1 0\n    endloop\n  endfacet\nendsolid s\n";
    CHECK(!read_stl(reinterpret_cast<const uint8_t*>(bad_ascii.data()), bad_ascii.size(), &err).has_value());

    // 5. glTF/GLB valid extraction & error on invalid
    CHECK(!read_gltf_file("nonexistent.glb", &err).has_value());
    {
        std::string j = R"({"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}],"bufferViews":[{"byteOffset":0,"byteLength":36},{"byteOffset":36,"byteLength":6}]})";
        while (j.size() % 4 != 0) j.push_back(' ');
        std::vector<float> verts = {0,0,0, 1,0,0, 0,1,0};
        std::vector<uint16_t> idxs = {0, 1, 2};
        uint32_t jlen = static_cast<uint32_t>(j.size());
        uint32_t blen = static_cast<uint32_t>(verts.size() * 4 + idxs.size() * 2);
        uint32_t total = 12 + 8 + jlen + 8 + blen;
        std::vector<uint8_t> glb(total, 0);
        uint32_t magic = 0x46546C67, ver = 2, jtype = 0x4E4F534A, btype = 0x004E4942;
        std::memcpy(glb.data(), &magic, 4);
        std::memcpy(glb.data() + 4, &ver, 4);
        std::memcpy(glb.data() + 8, &total, 4);
        std::memcpy(glb.data() + 12, &jlen, 4);
        std::memcpy(glb.data() + 16, &jtype, 4);
        std::memcpy(glb.data() + 20, j.data(), jlen);
        std::memcpy(glb.data() + 20 + jlen, &blen, 4);
        std::memcpy(glb.data() + 24 + jlen, &btype, 4);
        std::memcpy(glb.data() + 28 + jlen, verts.data(), verts.size() * 4);
        std::memcpy(glb.data() + 28 + jlen + verts.size() * 4, idxs.data(), idxs.size() * 2);
        auto glb_mesh = read_glb(glb.data(), glb.size(), &err);
        CHECK(glb_mesh.has_value());
        CHECK(glb_mesh->positions.size() == 3);
        CHECK(glb_mesh->indices.size() == 3);
    }

    // 6. Unknown direction & pink ball
    CHECK(!parse_contraption_dsl("contraption\nname: d\nshape: 0,0,0 to 1,1,0\nslide: direction>sideways speed>1 distance>1\n", &err).has_value());
    CHECK(!parse_contraption_dsl("contraption\nname: t\ntype: trigger\ntriggeredby: pink ball\nshape: 0,0,0 to 1,1,0\n", &err).has_value());

    // 7. B3-rest & M7: JSON UB / range / type / profile validation
    CHECK(!deserialize_scene_json(R"({"objects":[{"type":"track","track":{"sections":1e300}}]})", &err).has_value());
    CHECK(!deserialize_scene_json(R"({"objects":[{"type":"ball_generator","generator":{"count":-1e20}}]})", &err).has_value());
    CHECK(!deserialize_scene_json(R"({"objects":[{"type":7}]})", &err).has_value());
    CHECK(!deserialize_scene_json(R"({"objects":[{"type":"track","track":{"profile":"bad"}}]})", &err).has_value());

    // 8. Load GT-01..GT-14 fixtures using MRM_SAMPLES_DIR (portable)
    const std::filesystem::path samples_dir(MRM_SAMPLES_DIR);
    const char* gt_dsl_files[] = {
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
        "GT-11_paddle-box-chain.txt",
        "GT-12_nested-lifter.txt",
        "GT-14_pinball.txt",
    };
    for (const char* fname : gt_dsl_files) {
        std::ifstream ifs(samples_dir / fname);
        CHECK(ifs.good());
        std::ostringstream oss;
        oss << ifs.rdbuf();
        CHECK(parse_contraption_dsl(oss.str(), &err).has_value());
    }
    {
        std::ifstream ifs(samples_dir / "MRMscene.txt");
        CHECK(ifs.good());
        std::ostringstream oss;
        oss << ifs.rdbuf();
        auto sc = parse_legacy_scene(oss.str(), &err);
        CHECK(sc.has_value());
        CHECK(sc->objects.size() >= 3);
    }
    {
        std::ifstream ifs(samples_dir / "Y-full-scene.txt");
        CHECK(ifs.good());
        std::ostringstream oss;
        oss << ifs.rdbuf();
        auto ysc = parse_legacy_scene(oss.str(), &err);
        CHECK(ysc.has_value());
        CHECK(ysc->objects.size() == 2);
        CHECK(ysc->objects[1].track.finish_width == 2.5f);
        CHECK(ysc->objects[1].track.motor.enabled == true);
    }
    auto spiral = read_stl_file(samples_dir / "GT-14_spiral-lifter.stl", &err);
    CHECK(spiral.has_value());
    CHECK(spiral->positions.size() == 48);

    // 9. Legacy scene strict validation
    CHECK(!parse_legacy_scene("beginscene|object:track;startwidth:NaN|endscene", &err).has_value());
    CHECK(!parse_legacy_scene("beginscene|object:track;sections:-5|endscene", &err).has_value());
    CHECK(!parse_legacy_scene("beginscene|object:ball;secondsperitem:0|endscene", &err).has_value());

    std::cout << "[PASS] test_inv06_adversarial_rejection\n";
}

int main() {
    test_track_profile();
    test_z_up_to_y_up_inv07();
    test_contraption_dsl_and_gt_archetypes();
    test_legacy_scene_and_ir_roundtrip();
    test_stl_roundtrip();
    test_inv06_adversarial_rejection();
    std::cout << "All mrm_ir_io_tests passed!\n";
    return 0;
}
