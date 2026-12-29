#pragma once

#include "mrm/ir_io/types.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mrm::ir_io {

// Contraption DSL (OPI / OPE)
std::optional<ContraptionDef> parse_contraption_dsl(std::string_view text, std::string* out_error = nullptr);
std::string export_contraption_dsl(const ContraptionDef& def);

// Legacy MRMscene (OSI / OSE): beginscene|object:...|endscene
std::optional<SceneIR> parse_legacy_scene(std::string_view text, std::string* out_error = nullptr);
std::string export_legacy_scene(const SceneIR& scene, std::vector<std::string>* out_warnings = nullptr);

} // namespace mrm::ir_io
