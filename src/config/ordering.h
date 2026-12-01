#pragma once

#include <algorithm>
#include <string>
#include <vector>

namespace aurora::config {

  template <typename T, typename IdOf>
  std::vector<T> applyPreferredOrder(std::vector<T> items, const std::vector<std::string>& preferred, IdOf idOf) {
    std::vector<T> result;
    result.reserve(items.size());
    for (const auto& key : preferred) {
      const auto it = std::ranges::find_if(items, [&](const T& item) { return idOf(item) == key; });
      if (it != items.end()) {
        result.push_back(*it);
        items.erase(it);
      }
    }
    result.insert(result.end(), items.begin(), items.end());
    return result;
  }

} // namespace aurora::config
