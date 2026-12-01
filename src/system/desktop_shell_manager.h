#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct XkbLayoutOption {
  std::string value;
  std::string label;
  std::string variant;
};

struct DisplayModeOption {
  std::string value;
  std::string label;
};

struct DisplayApplySpec {
  std::string output;
  std::string mode;
  float scale = 1.0F;
  std::string transform = "normal";
  bool enabled = true;
};

class DesktopShellManager {
public:
  static DesktopShellManager& instance();

  bool toolAvailable(std::string_view tool) const;
  std::filesystem::path niriConfigPath() const;
  std::string readNiriConfig() const;
  bool writeNiriConfig(const std::string& contents) const;
  bool reloadNiri() const;

  std::vector<XkbLayoutOption> availableXkbLayouts() const;
  std::vector<std::string> configuredXkbLayouts() const;
  std::string configuredXkbSwitchKey() const;
  bool applyXkbLayouts(const std::vector<std::string>& layouts, const std::string& switchKey) const;

  std::vector<std::string> availableThemeNames(std::string_view category) const;
  std::string themePreviewSource(std::string_view category, const std::string& theme) const;
  bool applyGtkAppearance(
      const std::string& gtkTheme, const std::string& iconTheme, const std::string& cursorTheme,
      std::string_view colorScheme = {}
  ) const;
  bool applyNiriCursorTheme(const std::string& cursorTheme) const;
  bool applyNiriBinds(const std::unordered_map<std::string, std::string>& binds) const;
  bool applyQtAppearance(const std::string& qtTheme) const;
  std::string lastError() const;

  std::vector<DisplayModeOption> availableDisplayModes(const std::string& output) const;
  std::string currentDisplayMode(const std::string& output) const;
  float currentDisplayScale(const std::string& output) const;
  std::string currentDisplayTransform(const std::string& output) const;
  bool applyDisplay(const DisplayApplySpec& spec) const;
  bool applyPowerProfile(const std::string& profile) const;
  std::vector<std::string> availableDisks() const;
  bool preventDiskSpindown(bool prevent, const std::vector<std::string>& devices) const;

  bool applyVolume(double volume) const;
  std::vector<std::string> availableWifiNetworks() const;
  bool scanWifi() const;
  bool connectWifi(const std::string& ssid) const;

  bool notify(std::string_view summary, std::string_view body) const;

private:
  DesktopShellManager() = default;

  mutable std::string m_lastError;
};
