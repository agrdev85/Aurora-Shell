#include "config/config_types.h"
#include "config/schema/config_schema.h"
#include "config/schema/config_schema_fields.h"
#include "config/schema/engine.h"
#include "config/schema/field.h"
#include "config/schema/ranges.h"

#include <optional>
#include <string_view>

namespace aurora::config::schema {

  namespace {

    const Schema<VisualPackConfig::SurfaceOverrides>& visualPackSurfaceSchema() {
      static const Schema<VisualPackConfig::SurfaceOverrides> s = {
          optionalBoolField(&VisualPackConfig::SurfaceOverrides::enabled, "enabled"),
          optionalFloatField(&VisualPackConfig::SurfaceOverrides::intensity, "intensity", kEffectsIntensityRange),
          optionalFloatField(&VisualPackConfig::SurfaceOverrides::opacity, "opacity", kUnitRange),
          optionalFloatField(&VisualPackConfig::SurfaceOverrides::borderAlpha, "border_alpha", kEffectsIntensityRange),
          optionalFloatField(&VisualPackConfig::SurfaceOverrides::radiusScale, "radius_scale", kEffectsSizeRange),
      };
      return s;
    }

    const Schema<VisualPackConfig::EffectOverrides>& visualPackEffectsSchema() {
      static const Schema<VisualPackConfig::EffectOverrides> s = {
          optionalBoolField(&VisualPackConfig::EffectOverrides::enabled, "enabled"),
          optionalTrimmedStringField(&VisualPackConfig::EffectOverrides::activePreset, "active_preset"),
          optionalFloatField(&VisualPackConfig::EffectOverrides::masterIntensity, "master_intensity",
                             kEffectsIntensityRange),
          optionalFloatField(&VisualPackConfig::EffectOverrides::glowIntensity, "glow_intensity",
                             kEffectsIntensityRange),
          optionalFloatField(&VisualPackConfig::EffectOverrides::glowSize, "glow_size", kEffectsSizeRange),
          optionalColorField(&VisualPackConfig::EffectOverrides::glowColor, "glow_color"),
          optionalFloatField(&VisualPackConfig::EffectOverrides::washIntensity, "wash_intensity",
                             kEffectsIntensityRange),
          optionalFloatField(&VisualPackConfig::EffectOverrides::washSize, "wash_size", kEffectsSizeRange),
          optionalColorField(&VisualPackConfig::EffectOverrides::washColor, "wash_color"),
          optionalBoolField(&VisualPackConfig::EffectOverrides::textGlowEnabled, "text_glow_enabled"),
          optionalFloatField(&VisualPackConfig::EffectOverrides::textGlowIntensity, "text_glow_intensity",
                             kEffectsIntensityRange),
          optionalBoolField(&VisualPackConfig::EffectOverrides::navGlowEnabled, "nav_glow_enabled"),
          optionalFloatField(&VisualPackConfig::EffectOverrides::glassIntensity, "glass_intensity",
                             kEffectsIntensityRange),
          optionalFloatField(&VisualPackConfig::EffectOverrides::glassOpacity, "glass_opacity", kEffectsIntensityRange),
          optionalFloatField(&VisualPackConfig::EffectOverrides::borderAlpha, "border_alpha", kEffectsIntensityRange),
          optionalFloatField(&VisualPackConfig::EffectOverrides::borderWidth, "border_width", kEffectsSizeRange),
          optionalFloatField(&VisualPackConfig::EffectOverrides::radiusScale, "radius_scale", kEffectsSizeRange),
          optionalFloatField(&VisualPackConfig::EffectOverrides::softness, "softness", kEffectsIntensityRange),
          optionalFloatField(&VisualPackConfig::EffectOverrides::hueShift, "hue_shift", kEffectsHueShiftRange),
          optionalFloatField(&VisualPackConfig::EffectOverrides::saturation, "saturation", kEffectsSaturationRange),
          optionalFloatField(&VisualPackConfig::EffectOverrides::lightness, "lightness", kEffectsLightnessRange),
          subTable(&VisualPackConfig::EffectOverrides::controlCenter, "control_center", visualPackSurfaceSchema()),
          subTable(&VisualPackConfig::EffectOverrides::settings, "settings", visualPackSurfaceSchema()),
          subTable(&VisualPackConfig::EffectOverrides::bar, "bar", visualPackSurfaceSchema()),
          subTable(&VisualPackConfig::EffectOverrides::dock, "dock", visualPackSurfaceSchema()),
          subTable(&VisualPackConfig::EffectOverrides::notifications, "notifications", visualPackSurfaceSchema()),
          subTable(&VisualPackConfig::EffectOverrides::osd, "osd", visualPackSurfaceSchema()),
          subTable(&VisualPackConfig::EffectOverrides::window, "window", visualPackSurfaceSchema()),
      };
      return s;
    }

    const Schema<VisualPackConfig::LayoutControlCenter>& visualPackControlCenterLayoutSchema() {
      static const Schema<VisualPackConfig::LayoutControlCenter> s = {
          optionalBoolField(&VisualPackConfig::LayoutControlCenter::showShortcutLabels, "show_shortcut_labels"),
          optionalBoolField(&VisualPackConfig::LayoutControlCenter::showShortcuts, "show_shortcuts"),
          optionalBoolField(&VisualPackConfig::LayoutControlCenter::showSystemRow, "show_system_row"),
          optionalBoolField(&VisualPackConfig::LayoutControlCenter::showBottomNav, "show_bottom_nav"),
          optionalBoolField(&VisualPackConfig::LayoutControlCenter::showFooter, "show_footer"),
          optionalIntField(&VisualPackConfig::LayoutControlCenter::quickActions, "quick_actions",
                           Range<std::int64_t>{1, 5, 1}),
          optionalIntField(&VisualPackConfig::LayoutControlCenter::hazeParticles, "haze_particles",
                           Range<std::int64_t>{0, 12, 1}),
          optionalStringVectorField(&VisualPackConfig::LayoutControlCenter::bottomNavOrder, "bottom_nav_order"),
          optionalStringVectorField(&VisualPackConfig::LayoutControlCenter::tabOrder, "tab_order"),
      };
      return s;
    }

    const Schema<VisualPackConfig::LayoutSettings>& visualPackSettingsLayoutSchema() {
      static const Schema<VisualPackConfig::LayoutSettings> s = {
          optionalBoolField(&VisualPackConfig::LayoutSettings::showHeaderClock, "show_header_clock"),
          optionalBoolField(&VisualPackConfig::LayoutSettings::showSidebar, "show_sidebar"),
          optionalBoolField(&VisualPackConfig::LayoutSettings::showStatsRow, "show_stats_row"),
          optionalBoolField(&VisualPackConfig::LayoutSettings::showActionGrid, "show_action_grid"),
          // Deprecated, no-op: settings navigation now lives in the sidebar. Keep validating the key
          // so existing visual packs load unchanged; remove in v2.0.
          optionalBoolField(&VisualPackConfig::LayoutSettings::showBottomNav, "show_bottom_nav"),
          optionalIntField(&VisualPackConfig::LayoutSettings::sidebarWidth, "sidebar_width",
                           Range<std::int64_t>{180, 420, 10}),
          optionalIntField(&VisualPackConfig::LayoutSettings::hazeParticles, "haze_particles",
                           Range<std::int64_t>{0, 12, 1}),
          // Deprecated, no-op: see show_bottom_nav.
          optionalStringVectorField(&VisualPackConfig::LayoutSettings::bottomNavOrder, "bottom_nav_order"),
          optionalStringVectorField(&VisualPackConfig::LayoutSettings::sidebarOrder, "sidebar_order"),
      };
      return s;
    }

    const Schema<VisualPackConfig::LayoutOverrides>& visualPackLayoutSchema() {
      static const Schema<VisualPackConfig::LayoutOverrides> s = {
          subTable(&VisualPackConfig::LayoutOverrides::controlCenter, "control_center",
                   visualPackControlCenterLayoutSchema()),
          subTable(&VisualPackConfig::LayoutOverrides::settings, "settings", visualPackSettingsLayoutSchema()),
      };
      return s;
    }

  } // namespace

  const Schema<VisualPackConfig>& visualPackSchema() {
    static const Schema<VisualPackConfig> s = {
        field(&VisualPackConfig::enabled, "enabled"),
        pathStringField(&VisualPackConfig::packDir, "pack_dir"),
        field(&VisualPackConfig::activePack, "active_pack"),
        subTable(&VisualPackConfig::effectOverrides, "effect_overrides", visualPackEffectsSchema()),
        subTable(&VisualPackConfig::layout, "layout", visualPackLayoutSchema()),
    };
    return s;
  }

} // namespace aurora::config::schema
