#include "shell/settings/effects_presets.h"

#include "config/color_spec.h"
#include "i18n/i18n.h"
#include "util/string_utils.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace settings::effects {

  namespace {

    constexpr std::array<std::string_view, 7> kSurfaceNames{
        "control_center", "settings", "bar", "dock", "notifications", "osd", "window"
    };

    std::vector<std::string> splitPath(std::string_view dotted) {
      std::vector<std::string> parts;
      std::size_t start = 0;
      while (start <= dotted.size()) {
        const std::size_t dot = dotted.find('.', start);
        parts.emplace_back(dotted.substr(start, dot == std::string_view::npos ? std::string_view::npos : dot - start));
        if (dot == std::string_view::npos) {
          break;
        }
        start = dot + 1;
      }
      return parts;
    }

    void setBool(std::map<std::string, ConfigOverrideValue>& values, std::string_view path, bool value) {
      values[std::string(path)] = value;
    }

    void setDouble(std::map<std::string, ConfigOverrideValue>& values, std::string_view path, double value) {
      values[std::string(path)] = value;
    }

    void setString(std::map<std::string, ConfigOverrideValue>& values, std::string_view path, std::string value) {
      values[std::string(path)] = std::move(value);
    }

    std::string colorString(const std::optional<ColorSpec>& color) {
      return color.has_value() ? colorSpecToConfigString(*color) : std::string{};
    }

    std::map<std::string, ConfigOverrideValue> auroraValues() {
      std::map<std::string, ConfigOverrideValue> values;
      setBool(values, "shell.effects.enabled", true);
      setString(values, "shell.effects.active_preset", std::string(kAuroraPresetId));
      setDouble(values, "shell.effects.master_intensity", 1.0);
      setDouble(values, "shell.effects.glow_intensity", 1.0);
      setDouble(values, "shell.effects.glow_size", 1.0);
      setString(values, "shell.effects.glow_color", std::string{});
      setDouble(values, "shell.effects.wash_intensity", 1.0);
      setDouble(values, "shell.effects.wash_size", 1.0);
      setString(values, "shell.effects.wash_color", std::string{});
      setBool(values, "shell.effects.text_glow_enabled", true);
      setDouble(values, "shell.effects.text_glow_intensity", 1.0);
      setBool(values, "shell.effects.nav_glow_enabled", true);
      setDouble(values, "shell.effects.glass_intensity", 1.0);
      setDouble(values, "shell.effects.glass_opacity", 1.0);
      setDouble(values, "shell.effects.border_alpha", 1.0);
      setDouble(values, "shell.effects.border_width", 1.0);
      setDouble(values, "shell.effects.radius_scale", 1.0);
      setDouble(values, "shell.effects.softness", 1.0);
      setDouble(values, "shell.effects.hue_shift", 0.0);
      setDouble(values, "shell.effects.saturation", 1.0);
      setDouble(values, "shell.effects.lightness", 0.0);
      for (const std::string_view surface : kSurfaceNames) {
        const std::string prefix = "shell.effects." + std::string(surface) + ".";
        setBool(values, prefix + "enabled", true);
        setDouble(values, prefix + "intensity", 1.0);
        setDouble(values, prefix + "opacity", 1.0);
        setDouble(values, prefix + "border_alpha", 1.0);
        setDouble(values, prefix + "radius_scale", 1.0);
      }
      return values;
    }

    EffectPreset makePreset(
        std::string id, std::string name, const std::function<void(std::map<std::string, ConfigOverrideValue>&)>& tweak
    ) {
      EffectPreset preset;
      preset.id = std::move(id);
      preset.name = std::move(name);
      preset.builtin = true;
      preset.values = auroraValues();
      setString(preset.values, "shell.effects.active_preset", preset.id);
      tweak(preset.values);
      return preset;
    }

    nlohmann::json overrideToJson(const ConfigOverrideValue& value) {
      if (const auto* boolean = std::get_if<bool>(&value)) {
        return nlohmann::json{{"type", "bool"}, {"value", *boolean}};
      }
      if (const auto* number = std::get_if<double>(&value)) {
        return nlohmann::json{{"type", "double"}, {"value", *number}};
      }
      if (const auto* text = std::get_if<std::string>(&value)) {
        return nlohmann::json{{"type", "string"}, {"value", *text}};
      }
      return nlohmann::json{{"type", "string"}, {"value", ""}};
    }

    std::optional<ConfigOverrideValue> overrideFromJson(const nlohmann::json& entry) {
      if (!entry.is_object()) {
        return std::nullopt;
      }
      const auto type = entry.value("type", std::string{});
      if (type == "bool" && entry.contains("value") && entry["value"].is_boolean()) {
        return ConfigOverrideValue{entry["value"].get<bool>()};
      }
      if (type == "double" && entry.contains("value") && entry["value"].is_number()) {
        return ConfigOverrideValue{entry["value"].get<double>()};
      }
      if (type == "string" && entry.contains("value") && entry["value"].is_string()) {
        return ConfigOverrideValue{entry["value"].get<std::string>()};
      }
      return std::nullopt;
    }

    std::string serializePreset(const EffectPreset& preset) {
      nlohmann::json values = nlohmann::json::array();
      for (const auto& [path, value] : preset.values) {
        nlohmann::json entry = overrideToJson(value);
        entry["path"] = path;
        values.push_back(std::move(entry));
      }
      return nlohmann::json{{"id", preset.id}, {"name", preset.name}, {"builtin", false}, {"values", std::move(values)}}
          .dump();
    }

    std::optional<EffectPreset> decodePreset(const std::string& raw) {
      const auto parsed = nlohmann::json::parse(raw, nullptr, false);
      if (parsed.is_discarded() || !parsed.is_object()) {
        return std::nullopt;
      }
      EffectPreset preset;
      preset.id = parsed.value("id", std::string{});
      preset.name = parsed.value("name", preset.id);
      preset.builtin = false;
      if (preset.id.empty() || preset.name.empty() || !parsed.contains("values") || !parsed["values"].is_array()) {
        return std::nullopt;
      }
      for (const auto& entry : parsed["values"]) {
        const auto path = entry.value("path", std::string{});
        auto value = overrideFromJson(entry);
        if (!path.empty() && value.has_value()) {
          preset.values[path] = std::move(*value);
        }
      }
      return preset;
    }

    std::vector<std::string> storedPresetStrings(const ConfigService& config) {
      const auto stored = config.stateStringArray(kEffectsStateOwner, kEffectPresetsStateKey);
      return stored.value_or(std::vector<std::string>{});
    }

    std::vector<EffectPreset> customPresets(const ConfigService& config) {
      std::vector<EffectPreset> presets;
      for (const auto& raw : storedPresetStrings(config)) {
        if (auto preset = decodePreset(raw)) {
          presets.push_back(std::move(*preset));
        }
      }
      return presets;
    }

    bool nameExists(const std::vector<EffectPreset>& presets, std::string_view name) {
      return std::any_of(presets.begin(), presets.end(), [name](const EffectPreset& preset) {
        return preset.name == name || preset.id == name;
      });
    }

    std::map<std::string, ConfigOverrideValue> captureValues(const Config& config) {
      std::map<std::string, ConfigOverrideValue> values = auroraValues();
      const auto& effects = config.shell.effects;
      setBool(values, "shell.effects.enabled", effects.enabled);
      setDouble(values, "shell.effects.master_intensity", effects.masterIntensity);
      setDouble(values, "shell.effects.glow_intensity", effects.glowIntensity);
      setDouble(values, "shell.effects.glow_size", effects.glowSize);
      setString(values, "shell.effects.glow_color", colorString(effects.glowColor));
      setDouble(values, "shell.effects.wash_intensity", effects.washIntensity);
      setDouble(values, "shell.effects.wash_size", effects.washSize);
      setString(values, "shell.effects.wash_color", colorString(effects.washColor));
      setBool(values, "shell.effects.text_glow_enabled", effects.textGlowEnabled);
      setDouble(values, "shell.effects.text_glow_intensity", effects.textGlowIntensity);
      setBool(values, "shell.effects.nav_glow_enabled", effects.navGlowEnabled);
      setDouble(values, "shell.effects.glass_intensity", effects.glassIntensity);
      setDouble(values, "shell.effects.glass_opacity", effects.glassOpacity);
      setDouble(values, "shell.effects.border_alpha", effects.borderAlpha);
      setDouble(values, "shell.effects.border_width", effects.borderWidth);
      setDouble(values, "shell.effects.radius_scale", effects.radiusScale);
      setDouble(values, "shell.effects.softness", effects.softness);
      setDouble(values, "shell.effects.hue_shift", effects.hueShift);
      setDouble(values, "shell.effects.saturation", effects.saturation);
      setDouble(values, "shell.effects.lightness", effects.lightness);

      const std::array<const ShellConfig::SurfaceEffectsConfig*, 7> surfaces{
          &effects.controlCenter, &effects.settings, &effects.bar, &effects.dock,
          &effects.notifications, &effects.osd, &effects.window
      };
      for (std::size_t i = 0; i < surfaces.size(); ++i) {
        const std::string prefix = "shell.effects." + std::string(kSurfaceNames[i]) + ".";
        setBool(values, prefix + "enabled", surfaces[i]->enabled);
        setDouble(values, prefix + "intensity", surfaces[i]->intensity);
        setDouble(values, prefix + "opacity", surfaces[i]->opacity);
        setDouble(values, prefix + "border_alpha", surfaces[i]->borderAlpha);
        setDouble(values, prefix + "radius_scale", surfaces[i]->radiusScale);
      }
      return values;
    }

    bool sameOverrideValue(const ConfigOverrideValue& lhs, const ConfigOverrideValue& rhs) {
      if (const auto* leftBool = std::get_if<bool>(&lhs)) {
        const auto* rightBool = std::get_if<bool>(&rhs);
        return rightBool != nullptr && *leftBool == *rightBool;
      }
      if (const auto* leftNumber = std::get_if<double>(&lhs)) {
        const auto* rightNumber = std::get_if<double>(&rhs);
        return rightNumber != nullptr && std::fabs(*leftNumber - *rightNumber) <= 1e-6;
      }
      if (const auto* leftText = std::get_if<std::string>(&lhs)) {
        const auto* rightText = std::get_if<std::string>(&rhs);
        return rightText != nullptr && *leftText == *rightText;
      }
      return lhs.index() == rhs.index();
    }

    bool presetMatchesConfig(const Config& config, const EffectPreset& preset) {
      const auto current = captureValues(config);
      for (const auto& path : managedEffectPaths()) {
        if (path == "shell.effects.active_preset") {
          continue;
        }
        const auto expected = preset.values.find(path);
        const auto actual = current.find(path);
        if (expected == preset.values.end() || actual == current.end()
            || !sameOverrideValue(expected->second, actual->second)) {
          return false;
        }
      }
      return true;
    }

    std::optional<EffectPreset> presetById(const ConfigService& config, std::string_view id) {
      for (const auto& preset : loadEffectPresets(config)) {
        if (preset.id == id) {
          return preset;
        }
      }
      return std::nullopt;
    }

  } // namespace

  std::vector<std::string> managedEffectPaths() {
    std::vector<std::string> paths{
        "shell.effects.enabled",
        "shell.effects.active_preset",
        "shell.effects.master_intensity",
        "shell.effects.glow_intensity",
        "shell.effects.glow_size",
        "shell.effects.glow_color",
        "shell.effects.wash_intensity",
        "shell.effects.wash_size",
        "shell.effects.wash_color",
        "shell.effects.text_glow_enabled",
        "shell.effects.text_glow_intensity",
        "shell.effects.nav_glow_enabled",
        "shell.effects.glass_intensity",
        "shell.effects.glass_opacity",
        "shell.effects.border_alpha",
        "shell.effects.border_width",
        "shell.effects.radius_scale",
        "shell.effects.softness",
        "shell.effects.hue_shift",
        "shell.effects.saturation",
        "shell.effects.lightness",
    };
    for (const std::string_view surface : kSurfaceNames) {
      const std::string prefix = "shell.effects." + std::string(surface) + ".";
      paths.push_back(prefix + "enabled");
      paths.push_back(prefix + "intensity");
      paths.push_back(prefix + "opacity");
      paths.push_back(prefix + "border_alpha");
      paths.push_back(prefix + "radius_scale");
    }
    return paths;
  }

  std::string activePresetId(const Config& config) {
    const auto& id = config.shell.effects.activePreset;
    if (id.empty()) {
      return std::string(kAuroraPresetId);
    }
    return id;
  }

  bool isBuiltinPresetId(std::string_view id) {
    return id == kAuroraPresetId || id == "neon-intense" || id == "soft-glass" || id == "minimal";
  }

  bool isCustomPresetId(std::string_view id) { return id == kCustomPresetId; }

  std::string effectivePresetId(const ConfigService& config) {
    const std::string id = activePresetId(config.config());
    const auto preset = presetById(config, id);
    if (preset.has_value() && presetMatchesConfig(config.config(), *preset)) {
      return id;
    }
    return std::string(kCustomPresetId);
  }

  std::vector<EffectPreset> builtinEffectPresets() {
    std::vector<EffectPreset> presets;
    presets.push_back(makePreset(
        std::string(kAuroraPresetId), i18n::tr("settings.effects.presets.aurora.name"), [](auto&) {}
    ));
    presets.push_back(makePreset(
        "neon-intense", i18n::tr("settings.effects.presets.neon.name"), [](auto& values) {
          setDouble(values, "shell.effects.glow_intensity", 1.8);
          setDouble(values, "shell.effects.glow_size", 1.35);
          setDouble(values, "shell.effects.wash_intensity", 1.35);
          setDouble(values, "shell.effects.wash_size", 1.2);
          setDouble(values, "shell.effects.text_glow_intensity", 1.6);
          setDouble(values, "shell.effects.glass_intensity", 1.25);
          setDouble(values, "shell.effects.glass_opacity", 1.15);
          setDouble(values, "shell.effects.border_alpha", 1.6);
          setDouble(values, "shell.effects.border_width", 1.5);
          setDouble(values, "shell.effects.saturation", 1.18);
        }
    ));
    presets.push_back(makePreset(
        "soft-glass", i18n::tr("settings.effects.presets.glass.name"), [](auto& values) {
          setDouble(values, "shell.effects.glow_intensity", 0.55);
          setDouble(values, "shell.effects.wash_intensity", 0.45);
          setDouble(values, "shell.effects.glass_intensity", 1.25);
          setDouble(values, "shell.effects.glass_opacity", 1.15);
          setDouble(values, "shell.effects.border_alpha", 0.8);
          setDouble(values, "shell.effects.border_width", 0.85);
          setDouble(values, "shell.effects.softness", 1.25);
          setDouble(values, "shell.effects.saturation", 0.95);
          setDouble(values, "shell.effects.lightness", 0.03);
        }
    ));
    presets.push_back(makePreset(
        "minimal", i18n::tr("settings.effects.presets.minimal.name"), [](auto& values) {
          setDouble(values, "shell.effects.master_intensity", 0.45);
          setDouble(values, "shell.effects.glow_intensity", 0.25);
          setDouble(values, "shell.effects.wash_intensity", 0.15);
          setBool(values, "shell.effects.text_glow_enabled", false);
          setBool(values, "shell.effects.nav_glow_enabled", false);
          setDouble(values, "shell.effects.glass_intensity", 0.7);
          setDouble(values, "shell.effects.glass_opacity", 0.85);
          setDouble(values, "shell.effects.border_alpha", 0.5);
          setDouble(values, "shell.effects.border_width", 0.7);
          setDouble(values, "shell.effects.saturation", 0.9);
        }
    ));
    return presets;
  }

  std::vector<EffectPreset> loadEffectPresets(const ConfigService& config) {
    auto presets = builtinEffectPresets();
    for (const auto& preset : customPresets(config)) {
      presets.push_back(preset);
    }
    return presets;
  }

  std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>> presetOverrides(const EffectPreset& preset) {
    std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>> overrides;
    overrides.reserve(preset.values.size());
    for (const auto& [path, value] : preset.values) {
      overrides.emplace_back(splitPath(path), value);
    }
    return overrides;
  }

  bool applyEffectPreset(ConfigService& config, std::string_view id) {
    for (const auto& preset : loadEffectPresets(config)) {
      if (preset.id == id) {
        std::vector<std::vector<std::string>> clears;
        for (const auto& path : managedEffectPaths()) {
          clears.push_back(splitPath(path));
        }
        bool changed = false;
        return config.mutateOverrides(presetOverrides(preset), clears, &changed);
      }
    }
    return false;
  }

  bool resetEffects(ConfigService& config) { return applyEffectPreset(config, kAuroraPresetId); }

  bool saveEffectPreset(ConfigService& config, std::string name, const Config& current) {
    name = StringUtils::trim(name);
    if (name.empty() || nameExists(loadEffectPresets(config), name)) {
      return false;
    }
    EffectPreset preset;
    preset.id = name;
    preset.name = name;
    preset.builtin = false;
    preset.values = captureValues(current);
    setString(preset.values, "shell.effects.active_preset", name);

    auto stored = storedPresetStrings(config);
    stored.push_back(serializePreset(preset));
    if (!config.setStateStringArray(kEffectsStateOwner, kEffectPresetsStateKey, stored)) {
      return false;
    }
    return applyEffectPreset(config, name);
  }

  bool renameEffectPreset(ConfigService& config, std::string_view oldName, std::string newName) {
    newName = StringUtils::trim(newName);
    if (newName.empty() || isBuiltinPresetId(oldName)) {
      return false;
    }
    auto stored = storedPresetStrings(config);
    std::vector<EffectPreset> parsed;
    parsed.reserve(stored.size());
    for (const auto& raw : stored) {
      auto preset = decodePreset(raw);
      if (preset.has_value()) {
        parsed.push_back(std::move(*preset));
      }
    }
    if (nameExists(builtinEffectPresets(), newName)) {
      return false;
    }
    const bool duplicate = std::any_of(parsed.begin(), parsed.end(), [&](const EffectPreset& preset) {
      return preset.id == newName && preset.id != oldName;
    });
    if (duplicate) {
      return false;
    }
    bool found = false;
    for (auto& preset : parsed) {
      if (preset.id == oldName) {
        preset.id = newName;
        preset.name = newName;
        setString(preset.values, "shell.effects.active_preset", newName);
        found = true;
      }
    }
    if (!found) {
      return false;
    }
    std::vector<std::string> next;
    next.reserve(parsed.size());
    for (const auto& preset : parsed) {
      next.push_back(serializePreset(preset));
    }
    if (!config.setStateStringArray(kEffectsStateOwner, kEffectPresetsStateKey, next)) {
      return false;
    }
    if (activePresetId(config.config()) == oldName) {
      return applyEffectPreset(config, newName);
    }
    return true;
  }

  bool deleteEffectPreset(ConfigService& config, std::string_view name) {
    if (isBuiltinPresetId(name)) {
      return false;
    }
    auto stored = storedPresetStrings(config);
    std::vector<std::string> next;
    next.reserve(stored.size());
    bool found = false;
    for (const auto& raw : stored) {
      const auto preset = decodePreset(raw);
      if (preset.has_value() && preset->id == name) {
        found = true;
        continue;
      }
      next.push_back(raw);
    }
    if (!found || !config.setStateStringArray(kEffectsStateOwner, kEffectPresetsStateKey, next)) {
      return false;
    }
    if (activePresetId(config.config()) == name) {
      return resetEffects(config);
    }
    return true;
  }

} // namespace settings::effects
