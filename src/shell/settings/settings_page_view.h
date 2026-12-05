#pragma once

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class Flex;
class Button;

namespace settings {

  struct GroupPillProps {
    std::string id;
    std::string label;
    bool active = false;
    std::function<void()> onClick;
  };

  struct SettingsPageHeaderProps {
    std::string_view title;
    std::string_view glyph;
    std::string_view description;
    float scale = 1.0F;
    std::string_view searchQuery;
    Flex* pageTitleRow = nullptr;
  };

  void setupSettingsPageHeader(Flex& section, const SettingsPageHeaderProps& props);

  void setupSettingsPagePills(
      Flex& groupJumpRow, std::string_view searchQuery,
      const std::vector<GroupPillProps>& pills,
      std::unordered_map<std::string, Button*>* outPillByGroup = nullptr
  );

} // namespace settings
