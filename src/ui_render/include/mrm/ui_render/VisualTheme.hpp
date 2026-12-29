#pragma once

#include "mrm/ui_render/SceneTypes.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace mrm::ui_render::theme {

// Colors in this file are authored as sRGB values from the visual contract.
// Keeping the conversion here avoids repeating rounded decimal constants in
// render code and shader source generators.
constexpr ColorRgba srgb8(const std::uint8_t red,
                          const std::uint8_t green,
                          const std::uint8_t blue,
                          const float alpha = 1.0F) noexcept {
    return ColorRgba{static_cast<float>(red) / 255.0F,
                     static_cast<float>(green) / 255.0F,
                     static_cast<float>(blue) / 255.0F,
                     alpha};
}

enum class PaletteColor : std::uint8_t {
    Red,
    Orange,
    Yellow,
    Green,
    Blue,
    White,
    Purple,
};

namespace palette {
inline constexpr ColorRgba red = srgb8(0xE6U, 0x39U, 0x46U);
inline constexpr ColorRgba orange = srgb8(0xF7U, 0x7FU, 0x00U);
inline constexpr ColorRgba yellow = srgb8(0xFFU, 0xD1U, 0x66U);
inline constexpr ColorRgba green = srgb8(0x2AU, 0x9DU, 0x8FU);
inline constexpr ColorRgba blue = srgb8(0x25U, 0x63U, 0xEBU);
inline constexpr ColorRgba white = srgb8(0xF1U, 0xF5U, 0xF9U);
inline constexpr ColorRgba purple = srgb8(0x8BU, 0x5CU, 0xF6U);
} // namespace palette

inline constexpr ColorRgba kRed = palette::red;
inline constexpr ColorRgba kOrange = palette::orange;
inline constexpr ColorRgba kYellow = palette::yellow;
inline constexpr ColorRgba kGreen = palette::green;
inline constexpr ColorRgba kBlue = palette::blue;
inline constexpr ColorRgba kWhite = palette::white;
inline constexpr ColorRgba kPurple = palette::purple;

inline constexpr std::array<ColorRgba, 7U> kPalette{
    palette::red, palette::orange, palette::yellow, palette::green,
    palette::blue, palette::white, palette::purple};

constexpr ColorRgba color(PaletteColor value) noexcept {
    return kPalette[static_cast<std::size_t>(value)];
}

constexpr ColorRgba desaturate5(const ColorRgba value) noexcept {
    const float luminance = 0.2126F * value.r + 0.7152F * value.g + 0.0722F * value.b;
    return ColorRgba{value.r * 0.95F + luminance * 0.05F,
                     value.g * 0.95F + luminance * 0.05F,
                     value.b * 0.95F + luminance * 0.05F,
                     value.a};
}

struct MaterialConstants {
    ColorRgba albedo{};
    float metallic{0.0F};
    float roughness{0.5F};
    float emissive{0.0F};
    float alpha{1.0F};
    float fresnel_rim{0.0F};
    ColorRgba edge_highlight{};
    ColorRgba emissive_color{};
    float uv_scroll_emissive{0.0F};
    float pulse_duration_seconds{0.0F};
};

enum class MaterialKind : std::uint8_t {
    Marbles,
    Boxes,
    StaticTracks,
    TrackWalls,
    ConveyorBelt,
    ConveyorChevrons,
    MachinedSteel,
    Triggers,
    Killers,
    GeneratorHousing,
};

inline constexpr ColorRgba kStaticTrackColor = srgb8(0x2BU, 0x30U, 0x3AU);
inline constexpr ColorRgba kTrackWallColor = srgb8(0x52U, 0x5BU, 0x6BU);
inline constexpr ColorRgba kTrackWallHighlight = srgb8(0x7AU, 0x86U, 0x9AU);
inline constexpr ColorRgba kConveyorBeltColor = srgb8(0x1EU, 0x22U, 0x29U);
inline constexpr ColorRgba kConveyorChevronColor = srgb8(0x64U, 0x74U, 0x8BU);
inline constexpr ColorRgba kMachinedSteelColor = srgb8(0x8DU, 0x99U, 0xAEU);
inline constexpr ColorRgba kSafetyAmberColor = srgb8(0xF5U, 0x9EU, 0x0BU);
inline constexpr ColorRgba kTriggerColor = srgb8(0x22U, 0xD3U, 0xEEU);
inline constexpr ColorRgba kKillerColor = srgb8(0xEFU, 0x44U, 0x44U);
inline constexpr ColorRgba kHazardBlack = srgb8(0x18U, 0x18U, 0x1BU);
inline constexpr ColorRgba kGeneratorHousingColor = srgb8(0x33U, 0x41U, 0x55U);

inline constexpr MaterialConstants kMarbleMaterial{
    palette::white, 0.15F, 0.12F, 0.0F, 1.0F, 0.25F, ColorRgba{}, ColorRgba{}, 0.0F, 0.0F};
inline constexpr MaterialConstants kBoxMaterial{
    desaturate5(palette::white), 0.0F, 0.58F, 0.0F, 1.0F, 0.0F,
    ColorRgba{}, ColorRgba{}, 0.0F, 0.0F};
inline constexpr MaterialConstants kStaticTrackMaterial{
    kStaticTrackColor, 0.35F, 0.48F, 0.0F, 1.0F, 0.0F,
    ColorRgba{}, ColorRgba{}, 0.0F, 0.0F};
inline constexpr MaterialConstants kTrackWallMaterial{
    kTrackWallColor, 0.50F, 0.42F, 0.0F, 1.0F, 0.0F,
    kTrackWallHighlight, ColorRgba{}, 0.0F, 0.0F};
inline constexpr MaterialConstants kConveyorBeltMaterial{
    kConveyorBeltColor, 0.0F, 0.85F, 0.0F, 1.0F, 0.0F,
    ColorRgba{}, ColorRgba{}, 0.0F, 0.0F};
inline constexpr MaterialConstants kConveyorChevronMaterial{
    kConveyorChevronColor, 0.0F, 0.85F, 0.15F, 1.0F, 0.0F,
    ColorRgba{}, kConveyorChevronColor, 0.15F, 0.0F};
inline constexpr MaterialConstants kMachinedSteelMaterial{
    kMachinedSteelColor, 0.70F, 0.32F, 0.0F, 1.0F, 0.0F,
    kSafetyAmberColor, ColorRgba{}, 0.0F, 0.0F};
inline constexpr MaterialConstants kTriggerMaterial{
    kTriggerColor, 0.0F, 0.35F, 0.0F, 0.22F, 0.0F,
    kTriggerColor, kTriggerColor, 0.0F, 0.2F};
inline constexpr MaterialConstants kKillerMaterial{
    kKillerColor, 0.0F, 0.35F, 0.0F, 0.25F, 0.0F,
    kHazardBlack, kKillerColor, 0.0F, 0.0F};
inline constexpr MaterialConstants kGeneratorHousingMaterial{
    kGeneratorHousingColor, 0.35F, 0.52F, 0.0F, 1.0F, 0.0F,
    kGeneratorHousingColor, ColorRgba{}, 0.0F, 0.0F};

constexpr MaterialConstants material(MaterialKind value) noexcept {
    switch (value) {
    case MaterialKind::Marbles: return kMarbleMaterial;
    case MaterialKind::Boxes: return kBoxMaterial;
    case MaterialKind::StaticTracks: return kStaticTrackMaterial;
    case MaterialKind::TrackWalls: return kTrackWallMaterial;
    case MaterialKind::ConveyorBelt: return kConveyorBeltMaterial;
    case MaterialKind::ConveyorChevrons: return kConveyorChevronMaterial;
    case MaterialKind::MachinedSteel: return kMachinedSteelMaterial;
    case MaterialKind::Triggers: return kTriggerMaterial;
    case MaterialKind::Killers: return kKillerMaterial;
    case MaterialKind::GeneratorHousing: return kGeneratorHousingMaterial;
    }
    return kStaticTrackMaterial;
}

namespace studio {
inline constexpr ColorRgba zenith = srgb8(0xCBU, 0xD5U, 0xE1U);
inline constexpr ColorRgba horizon = srgb8(0xE2U, 0xE8U, 0xF0U);
inline constexpr ColorRgba ground = srgb8(0xDDU, 0xE3U, 0xEAU);
inline constexpr ColorRgba dark_zenith = srgb8(0x11U, 0x18U, 0x27U);
inline constexpr ColorRgba dark_horizon = srgb8(0x1EU, 0x29U, 0x3BU);
inline constexpr ColorRgba dark_ground = srgb8(0x16U, 0x1BU, 0x22U);
inline constexpr ColorRgba key_light = srgb8(0xFFU, 0xFDU, 0xF7U);
inline constexpr ColorRgba hemisphere_sky = srgb8(0xDBU, 0xEAU, 0xFEU);
inline constexpr ColorRgba hemisphere_ground = srgb8(0x94U, 0xA3U, 0xB8U);
inline constexpr float hemisphere_intensity = 0.35F;
} // namespace studio

namespace gizmo {
inline constexpr ColorRgba selected = srgb8(0x38U, 0xBDU, 0xF8U);
inline constexpr ColorRgba snap_ring = srgb8(0x4AU, 0xDEU, 0x80U);
inline constexpr ColorRgba start_marker = srgb8(0x2AU, 0xD4U, 0xBFU);
inline constexpr ColorRgba finish_marker = srgb8(0xF5U, 0x9EU, 0x0BU);
inline constexpr ColorRgba axis_x = srgb8(0xEFU, 0x44U, 0x44U);
inline constexpr ColorRgba axis_y = srgb8(0x22U, 0xC5U, 0x5EU);
inline constexpr ColorRgba axis_z = srgb8(0x3BU, 0x82U, 0xF6U);
} // namespace gizmo

} // namespace mrm::ui_render::theme
