#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string_view>

struct Config;
class ConfigService;
class Flex;

namespace settings {

  struct SettingsPresetsContext {
    float scale = 1.0F;
    std::string_view selectedSection;
    std::string_view searchQuery;
    Flex* pageTitleRow = nullptr;
    Flex* groupJumpRow = nullptr;
    const Config* config = nullptr;
    ConfigService* configService = nullptr;
    std::filesystem::path configDir;
    std::filesystem::path stateDir;
    std::filesystem::path settingsPath;
    std::size_t activeTab = 0;

    std::function<void(std::size_t)> selectTab;
    std::function<void()> requestRebuild;
    std::function<void()> reloadConfig;
    std::function<void()> openSavePreset;
    std::function<void()> openRestoreDialog;
    std::function<void()> openThemeExportDialog;
    std::function<void()> openThemeImportDialog;
    std::function<void()> openEffectSaveDialog;
    std::function<void()> openEffectRenameDialog;
    std::function<void()> openEffectDeleteDialog;
    std::function<void()> resetEffects;
    std::function<void(std::string)> selectSection;
  };

  void addSettingsPresets(Flex& content, SettingsPresetsContext ctx);

} // namespace settings
