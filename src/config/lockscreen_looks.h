#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class ConfigService;

namespace aurora::config {

  struct LockscreenLookWidgetPreview {
    float cx = 0.0F;
    float cy = 0.0F;
    float boxWidth = 0.0F;
    float boxHeight = 0.0F;
    float placementWidth = 1366.0F;
    float placementHeight = 768.0F;
  };

  struct LockscreenLookClockPreview {
    LockscreenLookWidgetPreview geometry;
    std::string format;
    std::string color;
    std::string fontFamily;
    bool centerText = true;
    bool shadow = false;
  };

  struct LockscreenLookExtraWidgetPreview {
    LockscreenLookWidgetPreview geometry;
    std::string type;
    std::string text;
    std::string color;
    std::string fontFamily;
    bool shadow = false;
    float opacity = 1.0F;
  };

  struct LockscreenLookLoginPreview {
    LockscreenLookWidgetPreview geometry;
    std::string layout;
    std::string backgroundColor;
    float backgroundOpacity = 0.88F;
    float backgroundRadius = 12.0F;
    float inputOpacity = 1.0F;
    float inputRadius = 6.0F;
    bool showAvatar = false;
    bool showSessionButtons = true;
    bool sessionButtonsRound = false;
    bool sessionButtonsOnBottom = false;
  };

  struct LockscreenLookEntry {
    std::string id;
    std::string name;
    std::string description;
    std::filesystem::path path;
    std::filesystem::path manifest;
    std::filesystem::path preview;
    // Resolved wallpaper used to compose the gallery thumbnail (falls back to preview).
    std::filesystem::path background;
    // Hex color for solid `color:#RRGGBB` wallpapers, used when no image is available.
    std::string wallpaperColor;
    bool blurredDesktop = false;
    float blurIntensity = 0.0F;
    std::string tintColor;
    float tintIntensity = 0.0F;
    std::vector<LockscreenLookClockPreview> clocks;
    std::vector<LockscreenLookExtraWidgetPreview> extraWidgets;
    std::optional<LockscreenLookLoginPreview> login;
    bool user = false;
  };

  struct LockscreenLookResult {
    bool ok = false;
    std::string message;
    std::string id;
    std::filesystem::path path;
  };

  std::filesystem::path bundledLockscreenLooksDir();
  std::filesystem::path userLockscreenLooksDir();
  std::vector<LockscreenLookEntry> listLockscreenLooks();
  std::optional<LockscreenLookEntry> findLockscreenLook(std::string_view id);
  std::string currentLockscreenLook(const ConfigService& config);
  std::string makeLockscreenLookId(std::string_view name);
  bool applyLockscreenLook(ConfigService& config, std::string_view id, std::string* error = nullptr);
  bool resetLockscreenLook(ConfigService& config, std::string* error = nullptr);
  LockscreenLookResult saveLockscreenLookFromCurrent(ConfigService& config, std::string_view name);
  LockscreenLookResult exportLockscreenLook(std::string_view id, const std::filesystem::path& output);
  LockscreenLookResult importLockscreenLook(const std::filesystem::path& archive);
  LockscreenLookResult deleteLockscreenLook(ConfigService& config, std::string_view id);

} // namespace aurora::config
