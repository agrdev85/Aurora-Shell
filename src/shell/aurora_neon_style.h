#pragma once

#include "config/config_types.h"
#include "ui/controls/box.h"
#include "ui/controls/button.h"
#include "ui/controls/flex.h"
#include "ui/controls/glyph.h"
#include "ui/controls/label.h"
#include "ui/controls/scroll_view.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

namespace aurora::neon {

  enum class EffectSurface : std::uint8_t {
    ControlCenter = 0,
    Settings = 1,
    Bar = 2,
    Dock = 3,
    Notifications = 4,
    Osd = 5,
    Window = 6,
  };

  struct EffectSurfaceRuntime {
    bool enabled = true;
    float intensity = 1.0F;
    float opacity = 1.0F;
    float borderAlpha = 1.0F;
    float radiusScale = 1.0F;

    bool operator==(const EffectSurfaceRuntime&) const = default;
  };

  struct EffectsRuntime {
    bool enabled = true;
    float masterIntensity = 1.0F;
    float glowIntensity = 1.0F;
    float glowSize = 1.0F;
    std::optional<ColorSpec> glowColor;
    float washIntensity = 1.0F;
    float washSize = 1.0F;
    std::optional<ColorSpec> washColor;
    bool textGlowEnabled = true;
    float textGlowIntensity = 1.0F;
    bool navGlowEnabled = true;
    float glassIntensity = 1.0F;
    float glassOpacity = 1.0F;
    float borderAlpha = 1.0F;
    float borderWidth = 1.0F;
    float radiusScale = 1.0F;
    float softness = 1.0F;
    float hueShift = 0.0F;
    float saturation = 1.0F;
    float lightness = 0.0F;
    std::array<EffectSurfaceRuntime, 7> surfaces;

    bool operator==(const EffectsRuntime&) const = default;
  };

  EffectsRuntime defaultEffectsRuntime();
  ShellConfig::EffectsConfig effectsConfigWithVisualPack(const Config& config);
  EffectsRuntime effectsRuntimeFromConfig(const ShellConfig::EffectsConfig& config);
  EffectsRuntime effectsRuntimeFromConfig(const Config& config);
  void setEffectsRuntime(EffectsRuntime runtime);
  const EffectsRuntime& effectsRuntime();
  const EffectSurfaceRuntime& effectsSurfaceRuntime(EffectSurface surface) noexcept;
  ColorSpec effectColor(const std::optional<ColorSpec>& override, ColorRole fallback, float alpha,
                        EffectSurface surface = EffectSurface::ControlCenter);

  Color neonSurfaceColor(ColorRole role, float alpha, float hueShift = 0.0F,
                         EffectSurface surface = EffectSurface::ControlCenter);
  Color neonAccentColor(ColorRole role, float alpha, float hueShift = 0.0F,
                        EffectSurface surface = EffectSurface::ControlCenter);
  ColorSpec glassFill(float opacity, EffectSurface surface = EffectSurface::ControlCenter);
  ColorSpec glassElevatedFill(float opacity, EffectSurface surface = EffectSurface::ControlCenter);
  ColorSpec glassControlFill(float opacity, EffectSurface surface = EffectSurface::ControlCenter);
  ColorSpec glassActiveFill(float opacity, EffectSurface surface = EffectSurface::ControlCenter);
  ColorSpec accentBorder(float alpha, ColorRole role = ColorRole::Primary,
                         EffectSurface surface = EffectSurface::ControlCenter);
  ColorSpec accentFill(float alpha, ColorRole role = ColorRole::Primary,
                       EffectSurface surface = EffectSurface::ControlCenter);
  ColorSpec neonGradientStart(float alpha, EffectSurface surface = EffectSurface::ControlCenter);
  ColorSpec neonGradientEnd(ColorRole accent, float alpha,
                            EffectSurface surface = EffectSurface::ControlCenter);
  float borderWidth(float scale, EffectSurface surface = EffectSurface::ControlCenter);

  void applyGlassCard(
      Flex& card, float scale, float opacity, ColorRole accent = ColorRole::Primary, float accentAlpha = 0.28F,
      EffectSurface surface = EffectSurface::ControlCenter
  );
  void applyGlassRow(
      Flex& row, float scale, float opacity = 0.55F, ColorRole accent = ColorRole::Primary, float accentAlpha = 0.2F,
      EffectSurface surface = EffectSurface::ControlCenter
  );
  void applyGlassTile(
      Flex& tile, float scale, float opacity, ColorRole accent = ColorRole::Primary, bool active = false,
      EffectSurface surface = EffectSurface::ControlCenter
  );
  void applySidebarGlass(Flex& sidebar, float scale, float opacity,
                         EffectSurface surface = EffectSurface::ControlCenter);
  void applySidebarGlass(ScrollView& sidebar, float scale, float opacity,
                         EffectSurface surface = EffectSurface::ControlCenter);
  void applyPanelGlass(Flex& panel, float scale, float opacity,
                       EffectSurface surface = EffectSurface::ControlCenter);
  void applyWindowGlass(Box& box, float scale, float opacity,
                        EffectSurface surface = EffectSurface::ControlCenter);
  float radiusScale(EffectSurface surface = EffectSurface::ControlCenter);
  float opacityScale(EffectSurface surface = EffectSurface::ControlCenter);
  float glowIntensityScale(EffectSurface surface = EffectSurface::ControlCenter);
  std::unique_ptr<Box> makeGlowOrb(float size, ColorRole role, float alpha,
                                   EffectSurface surface = EffectSurface::ControlCenter);
  std::unique_ptr<Box> makeGlowOrb(float size, const ColorSpec& color, float alpha,
                                   EffectSurface surface = EffectSurface::ControlCenter);
  std::unique_ptr<Box> makeAmbientWash(float width, float height, ColorRole role, float alpha,
                                       EffectSurface surface = EffectSurface::ControlCenter);
  std::unique_ptr<Box> makeAmbientWash(float width, float height, const ColorSpec& color, float alpha,
                                       EffectSurface surface = EffectSurface::ControlCenter);
  void applyTextGlow(Label& label, float scale, ColorRole role = ColorRole::Primary, float alpha = 0.32F,
                     EffectSurface surface = EffectSurface::ControlCenter);
  void applyTextGlow(Label& label, float scale, const ColorSpec& color, float alpha = 0.32F,
                     EffectSurface surface = EffectSurface::ControlCenter);
  void applyNavButton(Button& button, float scale, bool selected, bool circular = false,
                      EffectSurface surface = EffectSurface::ControlCenter);

} // namespace aurora::neon
