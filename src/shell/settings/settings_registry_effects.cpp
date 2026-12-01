#include "shell/settings/settings_registry_common.h"

#include "config/schema/ranges.h"
#include "i18n/i18n.h"
#include "shell/settings/effects_presets.h"

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace settings::registry {

  namespace {

    using aurora::config::schema::kEffectsHueShiftRange;
    using aurora::config::schema::kEffectsIntensityRange;
    using aurora::config::schema::kEffectsLightnessRange;
    using aurora::config::schema::kEffectsSaturationRange;
    using aurora::config::schema::kEffectsSizeRange;
    using aurora::config::schema::kUnitRange;

    std::string label(std::string_view leaf) { return i18n::tr("settings.effects." + std::string(leaf)); }

    void addToggle(
        std::vector<SettingEntry>& entries, std::string_view group, std::string_view leaf, std::string_view path,
        bool value, bool advanced = false
    ) {
      entries.push_back(makeEntry(
          SettingsSection::Effects, std::string(group), label(std::string(leaf) + ".title"),
          label(std::string(leaf) + ".description"), {"shell", "effects", std::string(path)}, ToggleSetting{value},
          "effect glow neon glass", advanced
      ));
    }

    void addSlider(
        std::vector<SettingEntry>& entries, std::string_view group, std::string_view leaf, std::string_view path,
        double value, const aurora::config::schema::Range<float>& range, bool advanced = false
    ) {
      entries.push_back(makeEntry(
          SettingsSection::Effects, std::string(group), label(std::string(leaf) + ".title"),
          label(std::string(leaf) + ".description"), {"shell", "effects", std::string(path)},
          sliderFor(value, range, false), "effect glow neon glass intensity", advanced
      ));
    }

    void addColor(
        std::vector<SettingEntry>& entries, std::string_view group, std::string_view leaf, std::string_view path,
        const std::optional<ColorSpec>& value, bool advanced = false
    ) {
      entries.push_back(makeEntry(
          SettingsSection::Effects, std::string(group), label(std::string(leaf) + ".title"),
          label(std::string(leaf) + ".description"), {"shell", "effects", std::string(path)},
          colorSpecPicker(value, true, i18n::tr("settings.effects.color.inherit")), "effect glow neon color", advanced
      ));
    }

  } // namespace

  void addEffectsSettings(std::vector<SettingEntry>& entries, const Config& cfg, const RegistryEnvironment& env) {
    const auto& fx = cfg.shell.effects;
    const std::string activePreset = env.effectsActivePreset.empty() ? effects::activePresetId(cfg)
                                                                     : env.effectsActivePreset;

    entries.push_back(makeEntry(
        SettingsSection::Effects, "presets", label("presets.preset.title"), label("presets.preset.description"),
        {"shell", "effects", "active_preset"}, SelectSetting{env.effectPresets, activePreset},
        "effect preset aurora neon glass minimal profile", false
    ));
    addToggle(entries, "presets", "presets.enabled", "enabled", fx.enabled);
    addSlider(entries, "presets", "presets.master-intensity", "master_intensity", fx.masterIntensity,
              kEffectsIntensityRange);

    addSlider(entries, "glow", "glow.intensity", "glow_intensity", fx.glowIntensity, kEffectsIntensityRange);
    addSlider(entries, "glow", "glow.size", "glow_size", fx.glowSize, kEffectsSizeRange);
    addColor(entries, "glow", "glow.color", "glow_color", fx.glowColor);
    addSlider(entries, "glow", "wash.intensity", "wash_intensity", fx.washIntensity, kEffectsIntensityRange);
    addSlider(entries, "glow", "wash.size", "wash_size", fx.washSize, kEffectsSizeRange);
    addColor(entries, "glow", "wash.color", "wash_color", fx.washColor);
    addToggle(entries, "glow", "text-glow.enabled", "text_glow_enabled", fx.textGlowEnabled);
    addSlider(entries, "glow", "text-glow.intensity", "text_glow_intensity", fx.textGlowIntensity,
              kEffectsIntensityRange);
    addToggle(entries, "glow", "nav-glow.enabled", "nav_glow_enabled", fx.navGlowEnabled);

    addSlider(entries, "glass", "glass.intensity", "glass_intensity", fx.glassIntensity, kEffectsIntensityRange);
    addSlider(entries, "glass", "glass.opacity", "glass_opacity", fx.glassOpacity, kEffectsIntensityRange);
    addSlider(entries, "glass", "border.alpha", "border_alpha", fx.borderAlpha, kEffectsIntensityRange);
    addSlider(entries, "glass", "border.width", "border_width", fx.borderWidth, kEffectsSizeRange);
    addSlider(entries, "glass", "radius.scale", "radius_scale", fx.radiusScale, kEffectsSizeRange);
    addSlider(entries, "glass", "softness", "softness", fx.softness, kEffectsIntensityRange);

    constexpr std::array<std::string_view, 7> kSurfaces{
        "control_center", "settings", "bar", "dock", "notifications", "osd", "window"
    };
    constexpr std::array<std::string_view, 5> kSurfaceFields{
        "enabled", "intensity", "opacity", "border_alpha", "radius_scale"
    };
    for (const std::string_view surface : kSurfaces) {
      const auto* source = &fx.controlCenter;
      if (surface == "settings") {
        source = &fx.settings;
      } else if (surface == "bar") {
        source = &fx.bar;
      } else if (surface == "dock") {
        source = &fx.dock;
      } else if (surface == "notifications") {
        source = &fx.notifications;
      } else if (surface == "osd") {
        source = &fx.osd;
      } else if (surface == "window") {
        source = &fx.window;
      }
      const std::string surfaceName = i18n::tr("settings.effects.surfaces." + std::string(surface) + ".name");
      const std::vector<std::string> pathPrefix{"shell", "effects", std::string(surface)};
      for (const std::string_view field : kSurfaceFields) {
        const std::string title = surfaceName + " · " + label("surfaces." + std::string(field) + ".title");
        const std::string description = surfaceName + " · " + label("surfaces." + std::string(field) + ".description");
        std::vector<std::string> path = pathPrefix;
        path.emplace_back(field);

        if (field == "enabled") {
          entries.push_back(makeEntry(
              SettingsSection::Effects, "surfaces", title, description, std::move(path),
              ToggleSetting{source->enabled}, "effect surface " + std::string(surface), false
          ));
          continue;
        }

        double value = 1.0;
        const aurora::config::schema::Range<float>* range = &kEffectsIntensityRange;
        if (field == "intensity") {
          value = source->intensity;
        } else if (field == "opacity") {
          value = source->opacity;
          range = &kUnitRange;
        } else if (field == "border_alpha") {
          value = source->borderAlpha;
        } else {
          value = source->radiusScale;
          range = &kEffectsSizeRange;
        }
        entries.push_back(makeEntry(
            SettingsSection::Effects, "surfaces", title, description, std::move(path), sliderFor(value, *range, false),
            "effect surface " + std::string(surface), false
        ));
      }
    }

    addSlider(entries, "advanced", "advanced.hue-shift", "hue_shift", fx.hueShift, kEffectsHueShiftRange, true);
    addSlider(entries, "advanced", "advanced.saturation", "saturation", fx.saturation, kEffectsSaturationRange, true);
    addSlider(entries, "advanced", "advanced.lightness", "lightness", fx.lightness, kEffectsLightnessRange, true);
  }

} // namespace settings::registry
