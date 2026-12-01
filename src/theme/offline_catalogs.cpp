#include "theme/offline_catalogs.h"

#include "community_palettes.h"
#include "community_templates.h"
#include "config/atomic_file.h"
#include "core/files/resource_paths.h"
#include "core/log.h"
#include "theme/checksum.h"

#include <exception>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>
#include <system_error>

namespace aurora::theme {

  namespace {

    constexpr Logger kLog("offline_catalogs");

    std::filesystem::path offlinePaletteCatalogPath() { return offlineCommunityDir() / "palettes.json"; }

    std::filesystem::path offlineTemplateCatalogPath() { return offlineCommunityDir() / "templates.json"; }

    bool isRegularFile(const std::filesystem::path& path) {
      std::error_code ec;
      return std::filesystem::is_regular_file(path, ec);
    }

    bool isDirectory(const std::filesystem::path& path) {
      std::error_code ec;
      return std::filesystem::is_directory(path, ec);
    }

    void copyIfMissing(const std::filesystem::path& source, const std::filesystem::path& target) {
      if (!isRegularFile(source) || isRegularFile(target)) {
        return;
      }
      std::error_code ec;
      std::filesystem::create_directories(target.parent_path(), ec);
      if (ec) {
        kLog.warn("cannot create offline catalog directory {}: {}", target.parent_path().string(), ec.message());
        return;
      }
      std::filesystem::copy_file(source, target, std::filesystem::copy_options::none, ec);
      if (ec) {
        kLog.warn("cannot seed offline catalog file {}: {}", target.string(), ec.message());
      }
    }

    void seedTemplateMetadata(const std::filesystem::path& catalog, const std::filesystem::path& cacheDir) {
      std::ifstream in(catalog);
      if (!in) {
        return;
      }
      std::stringstream buf;
      buf << in.rdbuf();
      nlohmann::json root;
      try {
        root = nlohmann::json::parse(buf.str());
      } catch (const std::exception& e) {
        kLog.warn("cannot parse bundled template catalog: {}", e.what());
        return;
      }
      const auto entries = root.find("templates");
      if (entries == root.end() || !entries->is_array()) {
        return;
      }

      for (const auto& entry : *entries) {
        if (!entry.is_object()) {
          continue;
        }
        const auto idIt = entry.find("name");
        if (idIt == entry.end() || !idIt->is_string() || !isSafeCommunityTemplateId(idIt->get<std::string>())) {
          continue;
        }
        const std::string id = idIt->get<std::string>();
        const auto filesIt = entry.find("files");
        if (filesIt == entry.end() || !filesIt->is_array()) {
          continue;
        }

        const std::filesystem::path dir = cacheDir / id;
        const std::filesystem::path metadataPath = dir / ".aurora-cache.json";
        if (isRegularFile(metadataPath)) {
          continue;
        }

        nlohmann::json metadata;
        metadata["version"] = 1;
        metadata["files"] = nlohmann::json::object();
        bool haveFiles = false;
        for (const auto& file : *filesIt) {
          if (!file.is_object()) {
            continue;
          }
          const auto nameIt = file.find("name");
          if (nameIt == file.end() || !nameIt->is_string()) {
            continue;
          }
          const std::string name = nameIt->get<std::string>();
          const auto md5It = file.find("md5");
          std::string md5 = md5It != file.end() && md5It->is_string() ? md5It->get<std::string>() : util::fileMd5Hex(dir / name);
          if (!name.empty() && !md5.empty()) {
            metadata["files"][name] = md5;
            haveFiles = true;
          }
        }
        if (haveFiles && !writeTextFileAtomic(metadataPath, metadata.dump(2) + '\n')) {
          kLog.warn("cannot write offline template metadata {}", metadataPath.string());
        }
      }
    }

    void seedOnce() {
      const std::filesystem::path root = offlineCommunityDir();
      if (!isDirectory(root)) {
        return;
      }

      const auto bundledPalettes = offlinePaletteCatalogPath();
      const auto bundledTemplates = offlineTemplateCatalogPath();
      copyIfMissing(bundledPalettes, communityPaletteCacheDir() / ".catalog" / "palettes.json");
      copyIfMissing(bundledTemplates, communityTemplatesCacheDir() / "catalog.json");

      const std::filesystem::path paletteDir = root / "palettes";
      if (isDirectory(paletteDir)) {
        const auto targetDir = communityPaletteCacheDir();
        std::error_code ec;
        for (const auto& file : std::filesystem::directory_iterator(paletteDir, ec)) {
          if (file.is_regular_file(ec)) {
            copyIfMissing(file.path(), targetDir / file.path().filename());
          }
        }
      }

      const std::filesystem::path templateDir = root / "templates";
      const auto targetRoot = communityTemplatesCacheDir();
      std::error_code ec;
      for (const auto& entry : std::filesystem::directory_iterator(templateDir, ec)) {
        if (!entry.is_directory(ec)) {
          continue;
        }
        std::error_code walkEc;
        for (const auto& file : std::filesystem::recursive_directory_iterator(entry.path(), walkEc)) {
          if (file.is_regular_file(walkEc)) {
            const auto relative = std::filesystem::relative(file.path(), entry.path(), walkEc);
            if (!relative.empty()) {
              copyIfMissing(file.path(), targetRoot / entry.path().filename() / relative);
            }
          }
        }
      }
      if (isRegularFile(bundledTemplates)) {
        seedTemplateMetadata(bundledTemplates, targetRoot);
      }
    }

  } // namespace

  std::filesystem::path offlineCommunityDir() { return paths::assetPath("offline/community"); }

  bool offlinePaletteCatalogAvailable() { return isRegularFile(offlinePaletteCatalogPath()); }

  bool offlineTemplateCatalogAvailable() { return isRegularFile(offlineTemplateCatalogPath()); }

  void seedOfflineCatalogs() {
    static std::once_flag once;
    std::call_once(once, seedOnce);
  }

} // namespace aurora::theme
