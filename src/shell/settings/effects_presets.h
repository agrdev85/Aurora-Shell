#pragma once

#include "config/config_service.h"
#include "config/config_types.h"

#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace settings::effects {

  struct EffectPreset {
    std::string id;
    std::string name;
    bool builtin = false;
    std::map<std::string, ConfigOverrideValue> values;
  };

  inline constexpr std::string_view kEffectsStateOwner = "effects";
  inline constexpr std::string_view kEffectPresetsStateKey = "presets";
  inline constexpr std::string_view kAuroraPresetId = "aurora-nebula";
  inline constexpr std::string_view kCustomPresetId = "custom";

  std::vector<std::string> managedEffectPaths();
  std::string activePresetId(const Config& config);
  bool isBuiltinPresetId(std::string_view id);
  bool isCustomPresetId(std::string_view id);
  std::string effectivePresetId(const ConfigService& config);
  std::vector<EffectPreset> builtinEffectPresets();
  std::vector<EffectPreset> loadEffectPresets(const ConfigService& config);
  std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>> presetOverrides(const EffectPreset& preset);
  bool applyEffectPreset(ConfigService& config, std::string_view id);
  bool resetEffects(ConfigService& config);
  bool saveEffectPreset(ConfigService& config, std::string name, const Config& current);
  bool renameEffectPreset(ConfigService& config, std::string_view oldName, std::string newName);
  bool deleteEffectPreset(ConfigService& config, std::string_view name);

} // namespace settings::effects
