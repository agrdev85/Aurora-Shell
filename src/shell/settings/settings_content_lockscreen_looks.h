#pragma once

#include <functional>
#include <string>
#include <string_view>

class ConfigService;
class Flex;
class Renderer;
struct Config;

namespace settings {

  struct SettingsLockscreenLooksContext {
    const Config* config = nullptr;
    ConfigService* configService = nullptr;
    Renderer* renderer = nullptr;
    float scale = 1.0F;
    std::string_view searchQuery;
    std::string pendingDeleteLookId;
    std::function<void()> requestRebuild;
    std::function<void()> openSaveDialog;
    std::function<void(std::string)> requestDeleteLook;
  };

  void addSettingsLockscreenLooks(Flex& content, SettingsLockscreenLooksContext ctx);

} // namespace settings
