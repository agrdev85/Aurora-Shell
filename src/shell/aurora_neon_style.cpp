#include "shell/aurora_neon_style.h"
#include "shell/aurora_glass_tokens.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace aurora::neon {

  namespace {

    EffectsRuntime g_effectsRuntime = defaultEffectsRuntime();

    std::size_t surfaceIndex(EffectSurface surface) noexcept {
      const auto index = static_cast<std::size_t>(surface);
      return index < g_effectsRuntime.surfaces.size() ? index : 0U;
    }

    float surfaceFactor(EffectSurface surface) noexcept {
      const auto& runtime = g_effectsRuntime;
      const auto& side = runtime.surfaces[surfaceIndex(surface)];
      if (!runtime.enabled || !side.enabled) {
        return 0.0F;
      }
      return std::max(0.0F, runtime.masterIntensity * side.intensity);
    }

    float glassFactor(EffectSurface surface) noexcept {
      const auto& runtime = g_effectsRuntime;
      const auto& side = runtime.surfaces[surfaceIndex(surface)];
      return surfaceFactor(surface) * std::max(0.0F, runtime.glassIntensity * side.opacity);
    }

    float glowFactor(EffectSurface surface) noexcept {
      return surfaceFactor(surface) * std::max(0.0F, g_effectsRuntime.glowIntensity);
    }

    float washFactor(EffectSurface surface) noexcept {
      return surfaceFactor(surface) * std::max(0.0F, g_effectsRuntime.washIntensity);
    }

    float scaledAlpha(float alpha, float factor) noexcept {
      if (factor <= 0.0F) {
        return 0.0F;
      }
      return std::clamp(alpha * factor, 0.0F, 1.0F);
    }

    float radiusFactor(EffectSurface surface) noexcept {
      const auto& runtime = g_effectsRuntime;
      const auto& side = runtime.surfaces[surfaceIndex(surface)];
      return std::max(0.0F, runtime.radiusScale * side.radiusScale);
    }

    float softnessFor([[maybe_unused]] EffectSurface surface, float base) noexcept {
      return std::clamp(base * std::max(0.0F, g_effectsRuntime.softness), 0.0F, 1.0F);
    }

    constexpr float kNeonCardRadius = 20.0F;
    constexpr float kNeonRowRadius = 16.0F;
    constexpr float kNeonTileRadius = 14.0F;

    template <typename T> void applyOverride(const std::optional<T>& value, T& target) {
      if (value.has_value()) {
        target = *value;
      }
    }

    template <typename T> void applyOverride(const std::optional<T>& value, std::optional<T>& target) {
      if (value.has_value()) {
        target = value;
      }
    }

    void applySurfaceOverride(
        const VisualPackConfig::SurfaceOverrides& override, ShellConfig::SurfaceEffectsConfig& target
    ) {
      applyOverride(override.enabled, target.enabled);
      applyOverride(override.intensity, target.intensity);
      applyOverride(override.opacity, target.opacity);
      applyOverride(override.borderAlpha, target.borderAlpha);
      applyOverride(override.radiusScale, target.radiusScale);
    }

    Color tunedColor(ColorRole role, float alpha, float hueShift, bool accent, float factor) {
      Color base = resolveColorSpec(colorSpecFromRole(role));
      float hue = 0.0F;
      float saturation = 0.0F;
      float lightness = 0.0F;
      rgbToHsl(base, hue, saturation, lightness);
      const bool light = isResolvedLightTheme();
      const float tunedSaturation = accent
          ? (light ? std::max(saturation, 0.80F) : std::max(saturation, 0.94F))
          : (light ? std::clamp(saturation, 0.45F, 0.78F) : std::max(saturation, 0.88F));
      const float finalSaturation = std::clamp(tunedSaturation * g_effectsRuntime.saturation, 0.0F, 1.0F);
      const float baseLightness = accent
          ? (light ? 0.40F : 0.60F)
          : (light ? 0.66F : 0.28F);
      const float finalLightness = std::clamp(baseLightness + g_effectsRuntime.lightness, 0.0F, 1.0F);
      return hsl(
          hue + hueShift + g_effectsRuntime.hueShift, finalSaturation, finalLightness, scaledAlpha(alpha, factor)
      );
    }

  } // namespace

  EffectsRuntime defaultEffectsRuntime() {
    EffectsRuntime runtime;
    return runtime;
  }

  EffectsRuntime effectsRuntimeFromConfig(const ShellConfig::EffectsConfig& config) {
    EffectsRuntime runtime;
    runtime.enabled = config.enabled;
    runtime.masterIntensity = config.masterIntensity;
    runtime.glowIntensity = config.glowIntensity;
    runtime.glowSize = config.glowSize;
    runtime.glowColor = config.glowColor;
    runtime.washIntensity = config.washIntensity;
    runtime.washSize = config.washSize;
    runtime.washColor = config.washColor;
    runtime.textGlowEnabled = config.textGlowEnabled;
    runtime.textGlowIntensity = config.textGlowIntensity;
    runtime.navGlowEnabled = config.navGlowEnabled;
    runtime.glassIntensity = config.glassIntensity;
    runtime.glassOpacity = config.glassOpacity;
    runtime.borderAlpha = config.borderAlpha;
    runtime.borderWidth = config.borderWidth;
    runtime.radiusScale = config.radiusScale;
    runtime.softness = config.softness;
    runtime.hueShift = config.hueShift;
    runtime.saturation = config.saturation;
    runtime.lightness = config.lightness;

    const auto copySurface = [](const ShellConfig::SurfaceEffectsConfig& source) {
      return EffectSurfaceRuntime{
          .enabled = source.enabled,
          .intensity = source.intensity,
          .opacity = source.opacity,
          .borderAlpha = source.borderAlpha,
          .radiusScale = source.radiusScale,
      };
    };

    runtime.surfaces[static_cast<std::size_t>(EffectSurface::ControlCenter)] = copySurface(config.controlCenter);
    runtime.surfaces[static_cast<std::size_t>(EffectSurface::Settings)] = copySurface(config.settings);
    runtime.surfaces[static_cast<std::size_t>(EffectSurface::Bar)] = copySurface(config.bar);
    runtime.surfaces[static_cast<std::size_t>(EffectSurface::Dock)] = copySurface(config.dock);
    runtime.surfaces[static_cast<std::size_t>(EffectSurface::Notifications)] = copySurface(config.notifications);
    runtime.surfaces[static_cast<std::size_t>(EffectSurface::Osd)] = copySurface(config.osd);
    runtime.surfaces[static_cast<std::size_t>(EffectSurface::Window)] = copySurface(config.window);
    return runtime;
  }

  ShellConfig::EffectsConfig effectsConfigWithVisualPack(const Config& config) {
    ShellConfig::EffectsConfig effects = config.shell.effects;
    const auto* pack = activeVisualPack(config);
    if (pack == nullptr) {
      return effects;
    }
    const auto& override = pack->effectOverrides;
    applyOverride(override.enabled, effects.enabled);
    applyOverride(override.activePreset, effects.activePreset);
    applyOverride(override.masterIntensity, effects.masterIntensity);
    applyOverride(override.glowIntensity, effects.glowIntensity);
    applyOverride(override.glowSize, effects.glowSize);
    applyOverride(override.glowColor, effects.glowColor);
    applyOverride(override.washIntensity, effects.washIntensity);
    applyOverride(override.washSize, effects.washSize);
    applyOverride(override.washColor, effects.washColor);
    applyOverride(override.textGlowEnabled, effects.textGlowEnabled);
    applyOverride(override.textGlowIntensity, effects.textGlowIntensity);
    applyOverride(override.navGlowEnabled, effects.navGlowEnabled);
    applyOverride(override.glassIntensity, effects.glassIntensity);
    applyOverride(override.glassOpacity, effects.glassOpacity);
    applyOverride(override.borderAlpha, effects.borderAlpha);
    applyOverride(override.borderWidth, effects.borderWidth);
    applyOverride(override.radiusScale, effects.radiusScale);
    applyOverride(override.softness, effects.softness);
    applyOverride(override.hueShift, effects.hueShift);
    applyOverride(override.saturation, effects.saturation);
    applyOverride(override.lightness, effects.lightness);
    applySurfaceOverride(override.controlCenter, effects.controlCenter);
    applySurfaceOverride(override.settings, effects.settings);
    applySurfaceOverride(override.bar, effects.bar);
    applySurfaceOverride(override.dock, effects.dock);
    applySurfaceOverride(override.notifications, effects.notifications);
    applySurfaceOverride(override.osd, effects.osd);
    applySurfaceOverride(override.window, effects.window);
    return effects;
  }

  EffectsRuntime effectsRuntimeFromConfig(const Config& config) {
    return effectsRuntimeFromConfig(effectsConfigWithVisualPack(config));
  }

  void setEffectsRuntime(EffectsRuntime runtime) { g_effectsRuntime = std::move(runtime); }

  const EffectsRuntime& effectsRuntime() { return g_effectsRuntime; }

  const EffectSurfaceRuntime& effectsSurfaceRuntime(EffectSurface surface) noexcept {
    return g_effectsRuntime.surfaces[surfaceIndex(surface)];
  }

  ColorSpec effectColor(const std::optional<ColorSpec>& override, ColorRole fallback, float alpha,
                         EffectSurface surface) {
    ColorSpec color = override.value_or(colorSpecFromRole(fallback));
    color.alpha = std::clamp(color.alpha * alpha * surfaceFactor(surface), 0.0F, 1.0F);
    return color;
  }

  Color neonSurfaceColor(ColorRole role, float alpha, float hueShift, EffectSurface surface) {
    return tunedColor(role, alpha, hueShift, false, glassFactor(surface));
  }

  Color neonAccentColor(ColorRole role, float alpha, float hueShift, EffectSurface surface) {
    return tunedColor(role, alpha, hueShift, true, glowFactor(surface));
  }

  ColorSpec glassFill(float opacity, EffectSurface surface) {
    const float factor = glassFactor(surface);
    if (factor <= 0.0F) {
      return colorSpecFromRole(ColorRole::SurfaceContainer, std::clamp(opacity, 0.44F, 0.90F));
    }
    const float adjusted = std::clamp(opacity * g_effectsRuntime.glassOpacity, 0.0F, 2.0F);
    const float alpha = std::clamp(0.42F + adjusted * 0.16F, 0.44F, 0.60F);
    return colorSpecFromRole(ColorRole::SurfaceContainer, std::clamp(alpha * factor, 0.0F, 1.0F));
  }

  ColorSpec glassElevatedFill(float opacity, EffectSurface surface) {
    const float factor = glassFactor(surface);
    if (factor <= 0.0F) {
      return colorSpecFromRole(ColorRole::SurfaceContainerHigh, std::clamp(opacity + 0.10F, 0.52F, 0.95F));
    }
    const float adjusted = std::clamp(opacity * g_effectsRuntime.glassOpacity, 0.0F, 2.0F);
    const float alpha = std::clamp(0.50F + adjusted * 0.18F, 0.52F, 0.68F);
    return colorSpecFromRole(ColorRole::SurfaceContainerHigh, std::clamp(alpha * factor, 0.0F, 1.0F));
  }

  ColorSpec glassControlFill(float opacity, EffectSurface surface) {
    const float factor = glassFactor(surface);
    if (factor <= 0.0F) {
      return colorSpecFromRole(ColorRole::SurfaceContainerLow, std::clamp(opacity, 0.40F, 0.90F));
    }
    const float adjusted = std::clamp(opacity * g_effectsRuntime.glassOpacity, 0.0F, 2.0F);
    const float alpha = std::clamp(0.38F + adjusted * 0.14F, 0.40F, 0.52F);
    return colorSpecFromRole(ColorRole::SurfaceContainerLow, std::clamp(alpha * factor, 0.0F, 1.0F));
  }

  ColorSpec glassActiveFill(float opacity, EffectSurface surface) {
    const float factor = glassFactor(surface);
    const float adjusted = std::clamp(opacity, 0.0F, 1.0F);
    const float alpha = factor <= 0.0F
        ? std::clamp(0.48F + adjusted * 0.08F, 0.48F, 0.62F)
        : std::clamp((0.44F + adjusted * 0.10F) * factor, 0.36F, 0.58F);
    return colorSpecFromRole(ColorRole::SurfaceContainerHigh, alpha);
  }

  ColorSpec accentBorder(float alpha, ColorRole role, EffectSurface surface) {
    const auto& side = effectsSurfaceRuntime(surface);
    const float soft = std::clamp(
        alpha * 0.28F * g_effectsRuntime.borderAlpha * side.borderAlpha, 0.0F, 1.0F
    );
    return fixedColorSpec(neonAccentColor(role, soft, -8.0F, surface));
  }

  ColorSpec accentFill(float alpha, ColorRole role, EffectSurface surface) {
    const auto& side = effectsSurfaceRuntime(surface);
    const float soft = std::clamp(
        alpha * 0.32F * g_effectsRuntime.borderAlpha * side.borderAlpha, 0.0F, 1.0F
    );
    return fixedColorSpec(neonSurfaceColor(role, soft, -12.0F, surface));
  }

  ColorSpec neonGradientStart(float alpha, EffectSurface surface) {
    const float factor = surfaceFactor(surface);
    return colorSpecFromRole(ColorRole::Surface, std::clamp(alpha * (factor <= 0.0F ? 1.0F : factor), 0.0F, 0.30F));
  }

  ColorSpec neonGradientEnd(ColorRole accent, float alpha, EffectSurface surface) {
    (void)accent;
    const float factor = surfaceFactor(surface);
    return colorSpecFromRole(
        ColorRole::SurfaceContainerHigh, std::clamp(alpha * (factor <= 0.0F ? 1.0F : factor), 0.0F, 0.28F)
    );
  }

  float borderWidth(float scale, EffectSurface surface) {
    const auto& side = effectsSurfaceRuntime(surface);
    return std::max(0.0F, 1.0F * scale * g_effectsRuntime.borderWidth * side.borderAlpha);
  }

  void applyGlassCard(
      Flex& card, float scale, float opacity, ColorRole accent, float accentAlpha, EffectSurface surface
  ) {
    const float alpha = std::clamp(0.12F + opacity * 0.12F, 0.12F, 0.26F);
    card.setGradientFill(neonGradientStart(alpha, surface), neonGradientEnd(accent, alpha, surface),
                         GradientDirection::Vertical);
    if (Style::cardBordersEnabled()) {
      card.setBorder(accentBorder(accentAlpha, accent, surface), borderWidth(scale, surface));
    } else {
      card.clearBorder();
    }
    card.setSoftness(softnessFor(surface, 0.85F));
    card.setStyleRadius(aurora::glass::tokensFor(surface, scale).radius, 1.0F);
  }

  void applyGlassRow(Flex& row, float scale, float opacity, ColorRole accent, float accentAlpha,
                     EffectSurface surface) {
    const float alpha = std::clamp(0.10F + opacity * 0.10F, 0.10F, 0.22F);
    row.setGradientFill(neonGradientStart(alpha, surface), neonGradientEnd(accent, alpha, surface),
                        GradientDirection::Horizontal);
    if (Style::cardBordersEnabled()) {
      row.setBorder(accentBorder(accentAlpha, accent, surface), borderWidth(scale, surface));
    } else {
      row.clearBorder();
    }
    row.setSoftness(softnessFor(surface, 0.90F));
    row.setStyleRadius(aurora::glass::tokensFor(surface, scale).radius, 0.8F);
  }

  void applyGlassTile(Flex& tile, float scale, float opacity, ColorRole accent, bool active, EffectSurface surface) {
    const float alpha = std::clamp(0.08F + opacity * 0.10F + (active ? 0.06F : 0.0F), 0.08F, 0.24F);
    tile.setGradientFill(neonGradientStart(alpha, surface), neonGradientEnd(accent, alpha, surface),
                         GradientDirection::Vertical);
    if (Style::cardBordersEnabled()) {
      tile.setBorder(accentBorder(active ? 0.9F : 0.35F, accent, surface), borderWidth(scale, surface));
    } else {
      tile.clearBorder();
    }
    tile.setSoftness(softnessFor(surface, 0.95F));
    tile.setStyleRadius(aurora::glass::tokensFor(surface, scale).radius, 0.7F);
  }

  void applySidebarGlass(Flex& sidebar, float scale, float opacity, EffectSurface surface) {
    const float alpha = std::clamp(0.10F + opacity * 0.10F, 0.10F, 0.22F);
    sidebar.setGradientFill(
        neonGradientStart(alpha, surface), neonGradientEnd(ColorRole::Tertiary, alpha, surface),
        GradientDirection::Vertical
    );
    if (Style::cardBordersEnabled()) {
      sidebar.setBorder(accentBorder(0.34F, ColorRole::Tertiary, surface), borderWidth(scale, surface));
    } else {
      sidebar.clearBorder();
    }
    sidebar.setSoftness(softnessFor(surface, 0.90F));
    sidebar.setStyleRadius(aurora::glass::tokensFor(surface, scale).radius, 1.0F);
  }

  void applySidebarGlass(ScrollView& sidebar, float scale, float opacity, EffectSurface surface) {
    const float alpha = std::clamp(0.10F + opacity * 0.10F, 0.10F, 0.22F);
    sidebar.setGradientFill(
        neonGradientStart(alpha, surface), neonGradientEnd(ColorRole::Tertiary, alpha, surface),
        GradientDirection::Vertical
    );
    if (Style::cardBordersEnabled()) {
      sidebar.setBorder(accentBorder(0.34F, ColorRole::Tertiary, surface), borderWidth(scale, surface));
    } else {
      sidebar.clearBorder();
    }
  }

  void applyPanelGlass(Flex& panel, float scale, float opacity, EffectSurface surface) {
    const float alpha = std::clamp(0.06F + opacity * 0.08F, 0.06F, 0.18F);
    panel.setGradientFill(
        neonGradientStart(alpha, surface), neonGradientEnd(ColorRole::Tertiary, alpha, surface),
        GradientDirection::Horizontal
    );
    if (Style::cardBordersEnabled()) {
      panel.setBorder(accentBorder(0.42F, ColorRole::Tertiary, surface), borderWidth(scale, surface));
    } else {
      panel.clearBorder();
    }
    panel.setSoftness(softnessFor(surface, 1.0F));
    panel.setStyleRadius(aurora::glass::tokensFor(surface, scale).radius, 1.0F);
  }


  float radiusScale(EffectSurface surface) { return radiusFactor(surface); }
  float opacityScale(EffectSurface surface) { return glassFactor(surface); }
  float glowIntensityScale(EffectSurface surface) { return glowFactor(surface); }

  void applyWindowGlass(Box& box, float scale, float opacity, EffectSurface surface) {
    const float alpha = std::clamp(0.08F + opacity * 0.08F, 0.08F, 0.20F);
    box.setGradientFill(
        neonGradientStart(alpha, surface), neonGradientEnd(ColorRole::Primary, alpha, surface),
        GradientDirection::Horizontal
    );
    if (Style::cardBordersEnabled()) {
      box.setBorder(accentBorder(0.40F, ColorRole::Tertiary, surface), borderWidth(scale, surface));
    } else {
      box.clearBorder();
    }
    box.setSoftness(softnessFor(surface, 1.0F));
    box.setStyleRadius(aurora::glass::tokensFor(surface, scale).radius, 1.0F);
  }

  std::unique_ptr<Box> makeGlowOrb(float size, ColorRole role, float alpha, EffectSurface surface) {
    auto orb = std::make_unique<Box>();
    const float clamped = std::clamp(alpha, 0.05F, 0.24F);
    orb->setGradientFill(
        fixedColorSpec(tunedColor(role, clamped, -10.0F, true, glowFactor(surface))),
        fixedColorSpec(tunedColor(role, clamped, 10.0F, true, glowFactor(surface))),
        GradientDirection::Horizontal
    );
    const float scaledSize = std::max(0.0F, size * std::max(0.0F, g_effectsRuntime.glowSize));
    orb->setRadius(scaledSize * 0.5F);
    orb->setSoftness(softnessFor(surface, 1.0F));
    orb->setSize(scaledSize, scaledSize);
    orb->setParticipatesInLayout(false);
    orb->setZIndex(-3);
    return orb;
  }

  std::unique_ptr<Box> makeGlowOrb(float size, const ColorSpec& color, float alpha, EffectSurface surface) {
    auto orb = std::make_unique<Box>();
    const float intensity = std::max(0.0F, g_effectsRuntime.glowIntensity);
    const ColorSpec start = effectColor(
        std::optional<ColorSpec>{color}, ColorRole::Primary, alpha * intensity, surface
    );
    orb->setGradientFill(start, start, GradientDirection::Horizontal);
    const float scaledSize = std::max(0.0F, size * std::max(0.0F, g_effectsRuntime.glowSize));
    orb->setRadius(scaledSize * 0.5F);
    orb->setSoftness(softnessFor(surface, 1.0F));
    orb->setSize(scaledSize, scaledSize);
    orb->setParticipatesInLayout(false);
    orb->setZIndex(-3);
    return orb;
  }

  std::unique_ptr<Box> makeAmbientWash(float width, float height, ColorRole role, float alpha, EffectSurface surface) {
    auto wash = std::make_unique<Box>();
    const float clamped = std::clamp(alpha, 0.04F, 0.20F);
    wash->setGradientFill(
        fixedColorSpec(tunedColor(ColorRole::Primary, clamped, -30.0F, false, washFactor(surface))),
        fixedColorSpec(tunedColor(role, clamped, 20.0F, true, washFactor(surface))),
        GradientDirection::Horizontal
    );
    wash->setStyleRadius(kNeonRowRadius, radiusFactor(surface));
    wash->setSoftness(softnessFor(surface, 1.0F));
    const float scaledWidth = std::max(0.0F, width * std::max(0.0F, g_effectsRuntime.washSize));
    const float scaledHeight = std::max(0.0F, height * std::max(0.0F, g_effectsRuntime.washSize));
    wash->setSize(scaledWidth, scaledHeight);
    wash->setParticipatesInLayout(false);
    wash->setZIndex(-4);
    return wash;
  }

  std::unique_ptr<Box>
  makeAmbientWash(float width, float height, const ColorSpec& color, float alpha, EffectSurface surface) {
    auto wash = std::make_unique<Box>();
    const float intensity = std::max(0.0F, g_effectsRuntime.washIntensity);
    const ColorSpec fill = effectColor(
        std::optional<ColorSpec>{color}, ColorRole::Primary, alpha * intensity, surface
    );
    wash->setGradientFill(fill, fill, GradientDirection::Horizontal);
    wash->setStyleRadius(kNeonRowRadius, radiusFactor(surface));
    wash->setSoftness(softnessFor(surface, 1.0F));
    const float scaledWidth = std::max(0.0F, width * std::max(0.0F, g_effectsRuntime.washSize));
    const float scaledHeight = std::max(0.0F, height * std::max(0.0F, g_effectsRuntime.washSize));
    wash->setSize(scaledWidth, scaledHeight);
    wash->setParticipatesInLayout(false);
    wash->setZIndex(-4);
    return wash;
  }

  void applyTextGlow(Label& label, float scale, ColorRole role, float alpha, EffectSurface surface) {
    const auto& runtime = g_effectsRuntime;
    if (!runtime.enabled || !runtime.textGlowEnabled || surfaceFactor(surface) <= 0.0F) {
      label.clearShadow();
      return;
    }
    const float intensity = std::max(0.0F, runtime.textGlowIntensity);
    const float blur = std::clamp(runtime.glowSize, 0.25F, 3.0F) * scale;
    label.setShadow(
        fixedColorSpec(neonAccentColor(role, alpha * intensity, 0.0F, surface)), 0.0F, blur
    );
  }

  void applyTextGlow(Label& label, float scale, const ColorSpec& color, float alpha, EffectSurface surface) {
    const auto& runtime = g_effectsRuntime;
    if (!runtime.enabled || !runtime.textGlowEnabled || surfaceFactor(surface) <= 0.0F) {
      label.clearShadow();
      return;
    }
    const float intensity = std::max(0.0F, runtime.textGlowIntensity);
    const float blur = std::clamp(runtime.glowSize, 0.25F, 3.0F) * scale;
    label.setShadow(
        effectColor(std::optional<ColorSpec>{color}, ColorRole::Primary, alpha * intensity, surface), 0.0F, blur
    );
  }

  void applyNavButton(Button& button, float scale, bool selected, bool circular, EffectSurface surface) {
    const auto state = [](ColorSpec bg, ColorSpec border, ColorSpec label) {
      return Button::ButtonStateColors{.bg = std::move(bg), .border = std::move(border), .label = std::move(label)};
    };

    Button::ButtonPalette palette;
    palette.borderWidth = Style::buttonBordersEnabled() ? borderWidth(scale, surface) : 0.0F;
    if (selected) {
      palette.normal = state(
          glassActiveFill(0.30F, surface),
          accentBorder(0.95F, ColorRole::Primary, surface), colorSpecFromRole(ColorRole::OnSurface)
      );
      palette.hover = state(
          glassActiveFill(0.42F, surface),
          accentBorder(1.0F, ColorRole::Primary, surface), colorSpecFromRole(ColorRole::OnSurface)
      );
      palette.pressed = state(
          glassActiveFill(0.58F, surface),
          accentBorder(1.0F, ColorRole::Primary, surface), colorSpecFromRole(ColorRole::OnSurface)
      );
      palette.disabled = state(
          glassControlFill(0.14F, surface),
          accentBorder(0.14F, ColorRole::Primary, surface),
          colorSpecFromRole(ColorRole::OnSurface, Style::disabledAlpha)
      );
      palette.selected = state(
          glassActiveFill(0.34F, surface),
          accentBorder(0.95F, ColorRole::Primary, surface), colorSpecFromRole(ColorRole::OnSurface)
      );
    } else {
      palette.normal = state(
          glassControlFill(0.30F, surface), accentBorder(0.18F, ColorRole::Primary, surface),
          colorSpecFromRole(ColorRole::OnSurfaceVariant)
      );
      palette.hover = state(
          fixedColorSpec(neonSurfaceColor(ColorRole::Primary, 0.24F, -14.0F, surface)),
          accentBorder(0.55F, ColorRole::Primary, surface), colorSpecFromRole(ColorRole::OnSurface)
      );
      palette.pressed = state(
          fixedColorSpec(neonSurfaceColor(ColorRole::Primary, 0.36F, 0.0F, surface)),
          accentBorder(0.75F, ColorRole::Primary, surface), colorSpecFromRole(ColorRole::OnSurface)
      );
      palette.disabled = state(
          glassControlFill(0.12F, surface), accentBorder(0.08F, ColorRole::Primary, surface),
          colorSpecFromRole(ColorRole::OnSurfaceVariant, Style::disabledAlpha)
      );
      palette.selected = state(
          fixedColorSpec(neonSurfaceColor(ColorRole::Primary, 0.28F, -10.0F, surface)),
          accentBorder(0.70F, ColorRole::Primary, surface), colorSpecFromRole(ColorRole::OnSurface)
      );
    }
    button.setStyleRadius(circular ? kNeonCardRadius : kNeonTileRadius, scale * radiusFactor(surface));
    button.setCustomPalette(std::move(palette));
    const bool navGlow = g_effectsRuntime.enabled && g_effectsRuntime.navGlowEnabled && surfaceFactor(surface) > 0.0F;
    const float glowBlur = std::clamp(g_effectsRuntime.glowSize, 0.25F, 3.0F) * scale;
    if (button.label() != nullptr) {
      if (selected && navGlow) {
        button.label()->setShadow(
            fixedColorSpec(neonAccentColor(ColorRole::Tertiary, 0.32F, 0.0F, surface)), 0.0F, glowBlur
        );
      } else {
        button.label()->clearShadow();
      }
    }
    if (button.glyph() != nullptr) {
      if (selected && navGlow) {
        button.glyph()->setShadow(
            fixedColorSpec(neonAccentColor(ColorRole::Tertiary, 0.46F, 0.0F, surface)), 0.0F, glowBlur * 1.2F
        );
      } else {
        button.glyph()->clearShadow();
      }
    }
  }

} // namespace aurora::neon
