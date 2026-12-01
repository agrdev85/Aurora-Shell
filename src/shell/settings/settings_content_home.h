#pragma once

#include <functional>
#include <string>
#include <string_view>

struct Config;
class Flex;
class SystemMonitorService;
class INetworkService;

namespace settings {

  struct SettingsHomeContext {
    float scale = 1.0F;
    std::string_view selectedSection;
    std::string_view searchQuery;
    bool searchActive = false;
    Flex* pageTitleRow = nullptr;
    Flex* groupJumpRow = nullptr;
    const Config* config = nullptr;

    SystemMonitorService* systemMonitor = nullptr;
    INetworkService* network = nullptr;

    std::function<void(std::string sectionId)> selectSection;
    bool showAdvanced = false;
    std::function<void(bool)> setShowAdvanced;
    std::function<void()> requestContentRebuild;
  };

  void addSettingsHome(Flex& content, SettingsHomeContext ctx);

} // namespace settings
