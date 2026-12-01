#pragma once

#include <filesystem>

namespace aurora::theme {

  std::filesystem::path offlineCommunityDir();
  bool offlinePaletteCatalogAvailable();
  bool offlineTemplateCatalogAvailable();
  void seedOfflineCatalogs();

} // namespace aurora::theme
