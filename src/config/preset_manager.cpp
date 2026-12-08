#include "config/preset_manager.h"

#include "config/atomic_file.h"
#include "config/config_export.h"
#include "config/config_merge.h"
#include "config/config_service.h"
#include "config/config_validate.h"
#include "config/preset_migrations.h"
#include "config/schema/diagnostics.h"
#include "security/preset_signing.h"
#include "util/file_utils.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <format>
#include <fstream>
#include <optional>
#include <set>
#include <sstream>
#include <system_error>

#include <sys/wait.h>
#include <unistd.h>

#include <sodium.h>

namespace aurora::config {
  namespace {

    std::filesystem::path resolveAssetsDir() {
      if (const char* env = std::getenv("AURORA_ASSETS_DIR"); env && *env) {
        return env;
      }
#ifdef AURORA_INSTALL_PREFIX
      return std::filesystem::path(AURORA_INSTALL_PREFIX) / AURORA_INSTALL_DATADIR / "aurora-shell" / "assets";
#else
      return std::filesystem::path("/usr/local/share/aurora-shell/assets");
#endif
    }

    std::string readFileOrError(const std::filesystem::path& path, std::string& error) {
      std::ifstream in(path, std::ios::binary);
      if (!in.is_open()) {
        error = std::format("failed to open '{}'", path.string());
        return {};
      }
      std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      if (in.bad()) {
        error = std::format("failed to read '{}'", path.string());
        return {};
      }
      return content;
    }

    toml::table parsePresetFile(const std::filesystem::path& path, std::string& error) {
      try {
        return toml::parse_file(path.string());
      } catch (const toml::parse_error& e) {
        error = std::format("failed to parse '{}': {}", path.string(), e.description());
        return {};
      }
    }

    PresetMetadata readMetadata(const toml::table& table) {
      PresetMetadata meta;
      if (const auto* p = table["aurora_preset"].as_table()) {
        meta.id = (*p)["id"].value_or<std::string>("");
        meta.name = (*p)["name"].value_or<std::string>("");
        meta.version = (*p)["version"].value_or<std::string>("");
        meta.author = (*p)["author"].value_or<std::string>("");
        meta.description = (*p)["description"].value_or<std::string>("");
        meta.sha256 = (*p)["sha256"].value_or<std::string>("");
        meta.signature = (*p)["signature"].value_or<std::string>("");
        meta.signer = (*p)["signer"].value_or<std::string>("");
        meta.signatureAlg = (*p)["signature_alg"].value_or<std::string>("");
        meta.schemaVersion = (*p)["schema_version"].value_or<std::int64_t>(1);
      }
      return meta;
    }

    std::string sha256Hex(std::string_view data) {
      std::array<unsigned char, crypto_hash_sha256_BYTES> digest{};
      crypto_hash_sha256(
          digest.data(), reinterpret_cast<const unsigned char*>(data.data()), static_cast<unsigned long long>(data.size())
      );
      std::array<char, crypto_hash_sha256_BYTES * 2 + 1> hex{};
      sodium_bin2hex(hex.data(), hex.size(), digest.data(), digest.size());
      return std::string(hex.data());
    }

    std::string canonicalBody(const toml::table& table) {
      toml::table body = table;
      body.erase("aurora_preset");
      std::ostringstream oss;
      oss << body;
      return oss.str();
    }

    bool eraseTomlPath(toml::table& root, const std::vector<std::string>& path) {
      if (path.empty()) {
        return false;
      }
      std::vector<toml::table*> chain;
      chain.push_back(&root);
      for (std::size_t i = 0; i + 1 < path.size(); ++i) {
        auto* next = chain.back()->get_as<toml::table>(path[i]);
        if (next == nullptr) {
          return false;
        }
        chain.push_back(next);
      }
      if (chain.back()->erase(path.back()) == 0) {
        return false;
      }
      for (std::size_t i = path.size(); i > 1; --i) {
        if (!chain[i - 1]->empty()) {
          break;
        }
        chain[i - 2]->erase(path[i - 2]);
      }
      return true;
    }

    [[maybe_unused]] void clearCoveredRootKeys(
        const std::filesystem::path& configDir, const std::filesystem::path& presetFileOrBundle,
        std::vector<std::string>& warnings
    ) {
      const auto paths = PresetManager::overridePaths(presetFileOrBundle);
      if (paths.empty()) {
        return;
      }
      std::error_code ec;
      const auto canonicalConfig = std::filesystem::weakly_canonical(configDir, ec);
      if (ec) {
        return;
      }
      for (const auto& it : std::filesystem::directory_iterator(canonicalConfig, ec)) {
        if (ec || !it.is_regular_file(ec)) {
          continue;
        }
        const auto file = it.path();
        if (file.extension() != ".toml") {
          continue;
        }
        const auto name = file.filename().string();
        if (name == std::string(kAuroraPresetFilename)) {
          continue;
        }
        std::string error;
        auto table = parsePresetFile(file, error);
        if (!error.empty()) {
          continue;
        }
        bool changed = false;
        for (const auto& path : paths) {
          changed = eraseTomlPath(table, path) || changed;
        }
        if (!changed) {
          continue;
        }
        const auto backup = file.string() + ".bak";
        std::filesystem::copy_file(file, backup, std::filesystem::copy_options::overwrite_existing, ec);
        std::ostringstream oss;
        oss << table;
        if (!writeTextFileAtomic(file, oss.str())) {
          warnings.push_back("failed to clear covered keys in " + name);
          continue;
        }
        warnings.push_back("cleared preset-covered keys in " + name + " (backup: " + backup + ")");
      }
    }

    void collectPresetLeafPaths(
        const toml::table& table, std::vector<std::string>& prefix,
        std::vector<std::vector<std::string>>& paths
    ) {
      for (const auto& [key, node] : table) {
        const std::string name(key.str());
        if (prefix.empty() && (name == "aurora_preset" || name == "include")) {
          continue;
        }
        prefix.push_back(name);
        if (const auto* child = node.as_table()) {
          if (!child->empty()) {
            collectPresetLeafPaths(*child, prefix, paths);
          }
        } else {
          paths.push_back(prefix);
        }
        prefix.pop_back();
      }
    }

    void collectPresetPaths(
        const std::filesystem::path& file, std::set<std::filesystem::path>& visited,
        std::vector<std::vector<std::string>>& paths, int depth
    ) {
      if (depth > 8) {
        return;
      }
      std::error_code ec;
      const auto canonical = std::filesystem::weakly_canonical(file, ec);
      if (ec || !std::filesystem::is_regular_file(canonical, ec)) {
        return;
      }
      if (!visited.insert(canonical).second) {
        return;
      }
      std::string error;
      auto table = parsePresetFile(canonical, error);
      if (!error.empty()) {
        return;
      }
      if (const auto* inc = table["include"].as_table()) {
        if (const auto* files = (*inc)["files"].as_array()) {
          for (const auto& node : *files) {
            const auto entry = node.value<std::string>();
            if (!entry.has_value() || entry->empty()) {
              continue;
            }
            collectPresetPaths(
                FileUtils::resolvePath(*entry, canonical.parent_path().string()), visited, paths, depth + 1
            );
          }
        }
      }
      table.erase("aurora_preset");
      table.erase("include");
      std::vector<std::string> prefix;
      collectPresetLeafPaths(table, prefix, paths);
    }

    std::string validateMetadata(const toml::table& table) {
      const auto node = table["aurora_preset"];
      if (!node) return {};
      const auto* p = node.as_table();
      if (!p) return "aurora_preset must be a table";
      for (const auto& [k, v] : *p) {
        const auto key = std::string(k.str());
        if (key != "id" && key != "name" && key != "version" && key != "author" && key != "description" &&
            key != "schema_version" && key != "created_at" && key != "sha256" && key != "signature" &&
            key != "signer" && key != "signature_alg") {
          return "unknown aurora_preset key: " + key;
        }
        if (key == "schema_version") {
          if (!v.value<std::int64_t>().has_value()) return "aurora_preset.schema_version must be an integer";
          continue;
        }
        if (!v.is_string()) return "aurora_preset." + key + " must be a string";
        if (v.value_or<std::string>("").size() > 256) return "aurora_preset." + key + " is too long";
      }
      return {};
    }

    toml::table metadataTable(const PresetMetadata& meta) {
      toml::table p;
      if (!meta.id.empty()) p.insert_or_assign("id", meta.id);
      if (!meta.name.empty()) p.insert_or_assign("name", meta.name);
      if (!meta.version.empty()) p.insert_or_assign("version", meta.version);
      if (!meta.author.empty()) p.insert_or_assign("author", meta.author);
      if (!meta.description.empty()) p.insert_or_assign("description", meta.description);
      return p;
    }

    std::string signingPayload(const PresetMetadata& meta, std::string_view body) {
      return aurora::security::presetSigningPayload(
          meta.id, meta.name, meta.version, meta.schemaVersion, meta.sha256, body
      );
    }

    bool verifyPresetTrust(
        const std::filesystem::path& configDir, const PresetMetadata& meta, std::string_view body, std::string& error,
        std::vector<std::string>& warnings
    ) {
      using namespace aurora::security;
      const auto mode = presetTrustMode(configDir);
      if (mode == PresetTrustMode::Off) return true;
      if (meta.signature.empty()) {
        if (mode == PresetTrustMode::Require) {
          error = "preset is unsigned";
          return false;
        }
        warnings.push_back("preset is unsigned");
        return true;
      }
      if (meta.signatureAlg != "ed25519") {
        error = "unsupported preset signature algorithm";
        return false;
      }
      std::string verifyError;
      if (!verifyPresetSignature(meta.signer, meta.signature, signingPayload(meta, body), verifyError)) {
        error = "preset signature invalid: " + verifyError;
        return false;
      }
      const auto keys = loadTrustedPresetKeys(configDir);
      if (std::ranges::find(keys, meta.signer) == keys.end()) {
        if (mode == PresetTrustMode::Require) {
          error = "preset signer is not trusted";
          return false;
        }
        warnings.push_back("preset signer is not trusted");
        return true;
      }
      return true;
    }

    bool copyFileSafe(const std::filesystem::path& src, const std::filesystem::path& dst, std::error_code& ec) {
      std::filesystem::create_directories(dst.parent_path(), ec);
      if (ec) return false;
      std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing, ec);
      return !ec;
    }

    void injectWallpaperState(toml::table& body, const std::filesystem::path& statePath) {
      if (statePath.empty()) {
        return;
      }
      std::error_code ec;
      if (!std::filesystem::is_regular_file(statePath, ec)) {
        return;
      }
      try {
        auto settings = toml::parse_file(statePath.string());
        const auto* srcWallpaper = settings["wallpaper"].as_table();
        if (srcWallpaper == nullptr) {
          return;
        }
        if (body["wallpaper"].as_table() == nullptr) {
          body.insert_or_assign("wallpaper", toml::table{});
        }
        auto* dstWallpaper = body["wallpaper"].as_table();
        if (dstWallpaper == nullptr) {
          return;
        }
        for (const auto* key : {"default", "last", "monitors", "monitor", "favorite"}) {
          if (auto node = srcWallpaper->get(key)) {
            dstWallpaper->insert_or_assign(key, *node);
          }
        }
      } catch (const toml::parse_error&) {
      }
    }

  } // namespace

  PresetMetadata PresetManager::metadataFromConfig(const Config&) {
    PresetMetadata meta;
    meta.version = "1.0.0";
    return meta;
  }

  std::filesystem::path PresetManager::presetPath(const std::filesystem::path& configDir) {
    return configDir / std::string(kAuroraPresetFilename);
  }

  std::vector<PresetEntry> PresetManager::listBundledPresets(const std::filesystem::path& assetsDir) {
    std::vector<PresetEntry> entries;
    const auto assets = assetsDir.empty() ? resolveAssetsDir() : assetsDir;
    const auto dir = assets / "plugins" / "visual-pack-manager" / "presets";
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return entries;
    for (const auto& it : std::filesystem::directory_iterator(dir, ec)) {
      if (ec || !it.is_regular_file(ec) || it.path().extension() != ".toml") continue;
      std::string error;
      auto table = parsePresetFile(it.path(), error);
      PresetEntry entry;
      entry.name = it.path().stem().string();
      entry.path = it.path();
      if (error.empty()) entry.metadata = readMetadata(table);
      if (entry.metadata.name.empty()) entry.metadata.name = entry.name;
      entries.push_back(std::move(entry));
    }
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    return entries;
  }

  PresetOpResult PresetManager::exportPreset(
      const std::filesystem::path& configDir, const std::filesystem::path& statePath,
      const std::filesystem::path& outputPath, PresetExportMode mode, CredentialExportMode credentials,
      const std::vector<std::string>& sections, bool sign
  ) {
    std::string error;
    std::string content = mode == PresetExportMode::Merged
                              ? ConfigService::buildMergedUserConfigFromSources(
                                    configDir.string(), statePath.string(), &error, credentials
                                )
                              : ConfigService::buildEffectiveConfigFromSources(
                                    configDir.string(), statePath.string(), &error, credentials
                                );
    if (!error.empty()) {
      return {.ok = false, .message = error};
    }
    toml::table body;
    try {
      body = toml::parse(content);
    } catch (const toml::parse_error& e) {
      return {.ok = false, .message = std::string(e.description())};
    }
    body.erase("aurora_preset");
    injectWallpaperState(body, statePath);
    if (!sections.empty()) {
      for (auto it = body.begin(); it != body.end();) {
        if (!std::ranges::any_of(sections, [&](const std::string& s) { return s == it->first.str(); })) {
          it = body.erase(it);
        } else {
          ++it;
        }
      }
    }
    toml::table out;
    PresetMetadata meta;
    meta.id = outputPath.stem().string();
    meta.name = outputPath.stem().string();
    meta.version = "1.0.0";
    meta.schemaVersion = currentPresetSchemaVersion();
    const auto bodyText = canonicalBody(body);
    meta.sha256 = sha256Hex(bodyText);
    auto m = metadataTable(meta);
    m.insert_or_assign("schema_version", static_cast<std::int64_t>(meta.schemaVersion));
    m.insert_or_assign("sha256", meta.sha256);
    if (sign) {
      std::string signError;
      const auto key = aurora::security::loadOrCreatePresetSigningKey(configDir, signError);
      if (!signError.empty()) {
        return {.ok = false, .message = signError};
      }
      meta.signatureAlg = "ed25519";
      meta.signer = key.publicHex;
      meta.signature = aurora::security::signPresetPayload(key, signingPayload(meta, bodyText), signError);
      if (!signError.empty()) {
        return {.ok = false, .message = signError};
      }
      m.insert_or_assign("signature_alg", meta.signatureAlg);
      m.insert_or_assign("signer", meta.signer);
      m.insert_or_assign("signature", meta.signature);
    }
    out.insert_or_assign("aurora_preset", m);
    for (auto&& [k, v] : body) {
      out.insert_or_assign(k, v);
    }
    std::ostringstream oss;
    oss << out;
    if (!writeTextFileAtomic(outputPath, oss.str())) {
      return {.ok = false, .message = "failed to write preset"};
    }
    return {.ok = true, .message = outputPath.string()};
  }

  namespace {
    std::filesystem::path autoBackupDir(const std::filesystem::path& configDir) {
      return configDir / "presets" / "backups" / "auto";
    }

    std::string backupTimestamp() {
      using clock = std::chrono::system_clock;
      const auto now = clock::now();
      const auto t = clock::to_time_t(now);
      std::tm tm{};
      localtime_r(&t, &tm);
      const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
      char buf[64];
      std::snprintf(buf, sizeof(buf), "%04d%02d%02d-%02d%02d%02d-%03lld",
          tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec,
          static_cast<long long>(ms.count()));
      return std::string(buf);
    }

    void pruneAutoBackups(const std::filesystem::path& configDir, std::size_t keep = 10) {
      std::error_code ec;
      const auto dir = autoBackupDir(configDir);
      if (!std::filesystem::is_directory(dir, ec)) return;
      std::vector<std::filesystem::path> dirs;
      for (const auto& it : std::filesystem::directory_iterator(dir, ec)) {
        if (!ec && it.is_directory(ec)) dirs.push_back(it.path());
      }
      std::sort(dirs.begin(), dirs.end());
      while (dirs.size() > keep) {
        std::filesystem::remove_all(dirs.front(), ec);
        dirs.erase(dirs.begin());
      }
    }

    PresetOpResult createAutoBackup(const std::filesystem::path& configDir, const std::filesystem::path& stateDir) {
      const auto dir = autoBackupDir(configDir) / backupTimestamp();
      auto res = PresetManager::backupConfig(configDir, dir, stateDir);
      if (res.ok) pruneAutoBackups(configDir);
      return res;
    }

    std::optional<std::filesystem::path> latestAutoBackup(const std::filesystem::path& configDir) {
      std::error_code ec;
      const auto dir = autoBackupDir(configDir);
      if (!std::filesystem::is_directory(dir, ec)) return std::nullopt;
      std::vector<std::filesystem::path> dirs;
      for (const auto& it : std::filesystem::directory_iterator(dir, ec)) {
        if (!ec && it.is_directory(ec)) dirs.push_back(it.path());
      }
      if (dirs.empty()) return std::nullopt;
      std::sort(dirs.begin(), dirs.end());
      return dirs.back();
    }

    void applyWallpaperState(const toml::table& source, const std::filesystem::path& stateDir,
                             std::vector<std::string>& warnings) {
      if (stateDir.empty()) return;
      const auto* srcWallpaper = source["wallpaper"].as_table();
      if (srcWallpaper == nullptr) return;
      const auto statePath = stateDir / "settings.toml";
      std::error_code ec;
      std::filesystem::create_directories(stateDir, ec);
      toml::table settings;
      if (std::filesystem::is_regular_file(statePath, ec)) {
        try { settings = toml::parse_file(statePath.string()); } catch (const toml::parse_error&) { settings = toml::table{}; }
      }
      if (settings["wallpaper"].as_table() == nullptr) settings.insert_or_assign("wallpaper", toml::table{});
      auto* dstWallpaper = settings["wallpaper"].as_table();
      if (dstWallpaper == nullptr) return;
      bool changed = false;
      for (const auto* key : {"default", "last", "monitors", "monitor", "favorite"}) {
        if (auto node = srcWallpaper->get(key)) {
          dstWallpaper->insert_or_assign(key, *node);
          changed = true;
        }
      }
      if (!changed) return;
      std::ostringstream oss;
      oss << settings;
      if (!writeTextFileAtomic(statePath, oss.str())) {
        warnings.push_back("failed to apply wallpaper state to settings.toml");
      }
    }

    toml::table parseBundleMerged(const std::filesystem::path& bundleDir, std::string& error) {
      std::error_code ec;
      const auto canonicalDir = std::filesystem::weakly_canonical(bundleDir, ec);
      const auto manifestPath = canonicalDir / "preset.toml";
      auto manifest = parsePresetFile(manifestPath, error);
      if (!error.empty()) return {};
      toml::table merged;
      if (const auto* inc = manifest["include"].as_table()) {
        if (const auto* arr = (*inc)["files"].as_array()) {
          for (const auto& node : *arr) {
            const auto entry = node.value<std::string>();
            if (!entry.has_value()) continue;
            auto fileTable = parsePresetFile(FileUtils::resolvePath(*entry, canonicalDir.string()), error);
            if (!error.empty()) return {};
            for (auto&& [k, v] : fileTable) merged.insert_or_assign(k, v);
          }
        }
      }
      for (auto&& [k, v] : manifest) {
        const auto key = std::string(k.str());
        if (key == "aurora_preset" || key == "include") continue;
        merged.insert_or_assign(k, v);
      }
      return merged;
    }

    bool hasTarGzSuffix(const std::filesystem::path& p) {
      const auto name = p.filename().string();
      return name.ends_with(".tar.gz") || name.ends_with(".tgz");
    }

    std::string shellQuote(const std::string& s) {
      std::string out;
      out.push_back('\'');
      for (char c : s) {
        if (c == '\'') {
          out.push_back('\'');
          out.push_back('\\');
          out.push_back('\'');
          out.push_back('\'');
        } else {
          out.push_back(c);
        }
      }
      out.push_back('\'');
      return out;
    }

    PresetOpResult runCommand(const std::string& cmd) {
      const int rc = std::system(cmd.c_str());
      if (rc == -1) return {.ok = false, .message = "failed to execute tar"};
      if (WIFEXITED(rc) && WEXITSTATUS(rc) == 0) return {.ok = true, .message = {}};
      return {.ok = false, .message = std::format("tar failed (exit {})", WIFEXITED(rc) ? WEXITSTATUS(rc) : rc)};
    }

    PresetOpResult archiveBundleDir(const std::filesystem::path& bundleDir, const std::filesystem::path& archivePath) {
      std::error_code ec;
      std::filesystem::create_directories(archivePath.parent_path(), ec);
      const auto parent = bundleDir.parent_path();
      const auto name = bundleDir.filename().string();
      const std::string cmd = "tar -czf " + shellQuote(archivePath.string()) + " -C " + shellQuote(parent.string()) + " " + shellQuote(name);
      auto r = runCommand(cmd);
      if (!r.ok) return {.ok = false, .message = "failed to create archive: " + r.message};
      return {.ok = true, .message = archivePath.string()};
    }

    PresetOpResult extractBundleArchive(const std::filesystem::path& archivePath, const std::filesystem::path& destDir) {
      std::error_code ec;
      std::filesystem::create_directories(destDir, ec);
      const std::string cmd = "tar -xzf " + shellQuote(archivePath.string()) + " -C " + shellQuote(destDir.string());
      auto r = runCommand(cmd);
      if (!r.ok) return {.ok = false, .message = "failed to extract archive: " + r.message};
      // Find bundle root (directory containing preset.toml)
      if (std::filesystem::is_regular_file(destDir / "preset.toml", ec)) return {.ok = true, .message = destDir.string()};
      for (const auto& it : std::filesystem::directory_iterator(destDir, ec)) {
        if (ec) break;
        if (it.is_directory(ec) && std::filesystem::is_regular_file(it.path() / "preset.toml", ec)) {
          return {.ok = true, .message = it.path().string()};
        }
      }
      return {.ok = false, .message = "archive does not contain a preset bundle (preset.toml missing)"};
    }
  }

  PresetOpResult PresetManager::importPreset(
      const std::filesystem::path& configDir, const std::filesystem::path& presetFile,
      const std::filesystem::path& stateDir
  ) {
    std::error_code ec;
    const auto canonical = std::filesystem::weakly_canonical(presetFile, ec);
    if (ec) {
      return {.ok = false, .message = "invalid preset path"};
    }
    if (!std::filesystem::is_regular_file(canonical, ec)) {
      return {.ok = false, .message = "preset must be a regular file"};
    }
    auto autoBackup = createAutoBackup(configDir, stateDir);
    std::string error;
    auto table = parsePresetFile(canonical, error);
    if (!error.empty()) {
      return {.ok = false, .message = error};
    }
    if (auto metaError = validateMetadata(table); !metaError.empty()) {
      return {.ok = false, .message = metaError};
    }
    const auto meta = readMetadata(table);
    const auto originalBody = canonicalBody(table);
    if (!meta.sha256.empty()) {
      const auto actual = sha256Hex(originalBody);
      if (actual != meta.sha256) {
        return {.ok = false, .message = "preset checksum mismatch"};
      }
    }
    std::vector<std::string> warnings;
    if (!verifyPresetTrust(configDir, meta, originalBody, error, warnings)) {
      return {.ok = false, .message = error};
    }
    schema::Diagnostics migrationDiag;
    const int storedVersion = storedPresetSchemaVersion(table, migrationDiag);
    if (migrationDiag.hasErrors()) {
      return {.ok = false, .message = migrationDiag.entries.front().describe()};
    }
    const int migratedVersion = applyPendingPresetMigrations(table, storedVersion, migrationDiag);
    const bool migrated = migratedVersion != storedVersion;
    if (migrated && !meta.signature.empty()) {
      warnings.push_back("preset migrated in memory; signed file left unchanged");
    }
    std::string content = readFileOrError(canonical, error);
    if (!error.empty()) {
      return {.ok = false, .message = error};
    }
    if (content.size() > 512 * 1024) {
      return {.ok = false, .message = "preset file too large"};
    }
    toml::table body = table;
    body.erase("aurora_preset");
    const auto diagnostics = validateMergedConfig(body, ConfigOriginIndex{});
    for (const auto& entry : diagnostics.entries) {
      if (entry.severity == aurora::config::schema::Diagnostics::Severity::Error) {
        return {.ok = false, .message = entry.describe()};
      }
    }
    if (migrated && meta.signature.empty()) {
      std::ostringstream migratedOut;
      migratedOut << table;
      content = migratedOut.str();
    }
    const auto target = presetPath(configDir);
    const auto backup = target.string() + ".bak";
    if (std::filesystem::exists(target, ec)) {
      std::filesystem::copy_file(target, backup, std::filesystem::copy_options::overwrite_existing, ec);
    }
    std::filesystem::create_directories(configDir, ec);
    if (!writeTextFileAtomic(target, content)) {
      std::error_code rec;
      if (std::filesystem::exists(backup, rec)) {
        std::filesystem::copy_file(backup, target, std::filesystem::copy_options::overwrite_existing, rec);
      }
      return {.ok = false, .message = "failed to write preset"};
    }
    std::filesystem::remove(backup, ec);
    applyWallpaperState(body, stateDir, warnings);
    if (autoBackup.ok) warnings.push_back("auto-backup: " + autoBackup.message);
    return {.ok = true, .message = presetPath(configDir).string(), .warnings = std::move(warnings)};
  }

  PresetOpResult PresetManager::applyPreset(
      const std::filesystem::path& configDir, std::string_view presetName, const std::filesystem::path& stateDir
  ) {
    if (presetName.empty() || presetName.find('/') != std::string_view::npos || presetName.find('\\') != std::string_view::npos ||
        presetName.find("..") != std::string_view::npos) {
      return {.ok = false, .message = "invalid preset name"};
    }
    const auto libraryBundle = libraryDir(configDir) / std::string(presetName);
    if (std::filesystem::is_directory(libraryBundle)) {
      return importBundle(configDir, libraryBundle, stateDir);
    }
    const auto librarySource = libraryDir(configDir) / (std::string(presetName) + ".toml");
    if (std::filesystem::is_regular_file(librarySource)) {
      return importPreset(configDir, librarySource, stateDir);
    }
    const auto source = resolveAssetsDir() / "plugins" / "visual-pack-manager" / "presets" / (std::string(presetName) + ".toml");
    if (!std::filesystem::is_regular_file(source)) {
      return {.ok = false, .message = std::format("preset not found: {}", std::string(presetName))};
    }
    return importPreset(configDir, source, stateDir);
  }

  PresetOpResult PresetManager::exportBundle(
      const std::filesystem::path& configDir, const std::filesystem::path& statePath,
      const std::filesystem::path& outputDir, const std::vector<std::string>& sections,
      CredentialExportMode credentials, bool sign
  ) {
    if (hasTarGzSuffix(outputDir)) {
      std::error_code ec;
      const auto tmpBase = std::filesystem::temp_directory_path() / ("aurora-bundle-" + std::to_string(::getpid()));
      const auto tmpBundle = tmpBase / outputDir.stem().stem(); // foo.tar.gz -> foo
      std::filesystem::remove_all(tmpBase, ec);
      std::filesystem::create_directories(tmpBundle, ec);
      auto res = exportBundle(configDir, statePath, tmpBundle, sections, credentials, sign);
      if (!res.ok) {
        std::filesystem::remove_all(tmpBase, ec);
        return res;
      }
      auto ar = archiveBundleDir(tmpBundle, outputDir);
      std::filesystem::remove_all(tmpBase, ec);
      return ar;
    }
    std::string error;
    std::string content = ConfigService::buildMergedUserConfigFromSources(
        configDir.string(), statePath.string(), &error, credentials
    );
    if (!error.empty()) {
      return {.ok = false, .message = error};
    }
    toml::table body;
    try {
      body = toml::parse(content);
    } catch (const toml::parse_error& e) {
      return {.ok = false, .message = std::string(e.description())};
    }
    body.erase("aurora_preset");
    injectWallpaperState(body, statePath);
    body.erase("include");

    if (!sections.empty()) {
      for (auto it = body.begin(); it != body.end();) {
        if (!std::ranges::any_of(sections, [&](const std::string& s) { return s == it->first.str(); })) {
          it = body.erase(it);
        } else {
          ++it;
        }
      }
    }

    std::error_code ec;
    std::filesystem::create_directories(outputDir, ec);
    if (ec) {
      return {.ok = false, .message = "failed to create bundle output directory"};
    }

    toml::table presetTable;
    PresetMetadata meta;
    meta.id = outputDir.filename().string();
    meta.name = outputDir.filename().string();
    meta.version = "1.0.0";
    meta.schemaVersion = currentPresetSchemaVersion();

    toml::table assets;
    // Bundle custom palette JSON when referenced.
    if (const auto* theme = body["theme"].as_table()) {
      const auto paletteName = (*theme)["custom_palette"].value<std::string>().value_or("");
      const auto source = (*theme)["source"].value<std::string>().value_or("");
      if (source == "custom" && !paletteName.empty()) {
        const auto src = std::filesystem::path(configDir) / "palettes" / (paletteName + ".json");
        std::error_code ec2;
        if (std::filesystem::is_regular_file(src, ec2)) {
          std::filesystem::create_directories(outputDir / "assets" / "palettes", ec2);
          const auto rel = std::filesystem::path("assets") / "palettes" / (paletteName + ".json");
          std::filesystem::copy_file(src, outputDir / rel, std::filesystem::copy_options::overwrite_existing, ec2);
          if (!ec2) {
            toml::table custom;
            custom.insert_or_assign(paletteName, rel.generic_string());
            assets.insert_or_assign("custom_palettes", std::move(custom));
            // also write assets manifest file for import
          }
        }
      }
    }
    // Bundle active wallpaper image (best-effort).
    auto bundleWallpaperPath = [&](const std::string& pathValue) {
      if (pathValue.empty() || pathValue.rfind("color:", 0) == 0) return;
      const auto src = std::filesystem::path(FileUtils::expandUserPath(pathValue));
      std::error_code ec2;
      if (!std::filesystem::is_regular_file(src, ec2)) return;
      const auto size = std::filesystem::file_size(src, ec2);
      if (ec2 || size > 25 * 1024 * 1024) return;
      std::filesystem::create_directories(outputDir / "assets" / "wallpaper", ec2);
      const auto ext = src.extension().string();
      const auto rel = std::filesystem::path("assets") / "wallpaper" / ("active" + ext);
      std::filesystem::copy_file(src, outputDir / rel, std::filesystem::copy_options::overwrite_existing, ec2);
      if (ec2) return;
      assets.insert_or_assign("wallpaper_active", rel.generic_string());
      assets.insert_or_assign("wallpaper_original", pathValue);
    };
    if (const auto* wallpaper = body["wallpaper"].as_table()) {
      if (const auto* def = (*wallpaper)["default"].as_table()) {
        if (auto p = (*def)["path"].value<std::string>()) bundleWallpaperPath(*p);
      }
      if (const auto* last = (*wallpaper)["last"].as_table()) {
        if (auto p = (*last)["path"].value<std::string>()) bundleWallpaperPath(*p);
      }
      if (const auto* monitors = (*wallpaper)["monitors"].as_table()) {
        for (const auto& [mk, mv] : *monitors) {
          if (const auto* t = mv.as_table()) {
            if (auto p = (*t)["path"].value<std::string>()) { bundleWallpaperPath(*p); break; }
          }
        }
      }
    }

    toml::table includeTable;
    toml::array filesArray;

    for (auto&& [k, v] : body) {
      const std::string tableName = std::string(k.str());
      const std::string filename = tableName + ".toml";
      toml::table singleTable;
      singleTable.insert_or_assign(k, v);
      std::ostringstream oss;
      oss << singleTable;
      const std::filesystem::path filePath = outputDir / filename;
      if (!writeTextFileAtomic(filePath, oss.str())) {
        return {.ok = false, .message = "failed to write bundle file: " + filename};
      }
      filesArray.push_back(filename);
    }

    includeTable.insert_or_assign("files", filesArray);
    presetTable.insert_or_assign("include", includeTable);
    if (!assets.empty()) {
      presetTable.insert_or_assign("assets", assets);
      std::ostringstream aoss;
      aoss << assets;
      (void)writeTextFileAtomic(outputDir / "assets.toml", aoss.str());
    }

    std::string aggregateBody = canonicalBody(presetTable);
    meta.sha256 = sha256Hex(aggregateBody);
    auto m = metadataTable(meta);
    m.insert_or_assign("schema_version", static_cast<std::int64_t>(meta.schemaVersion));
    m.insert_or_assign("sha256", meta.sha256);

    if (sign) {
      std::string signError;
      const auto key = aurora::security::loadOrCreatePresetSigningKey(configDir, signError);
      if (!signError.empty()) {
        return {.ok = false, .message = signError};
      }
      meta.signatureAlg = "ed25519";
      meta.signer = key.publicHex;
      meta.signature = aurora::security::signPresetPayload(key, signingPayload(meta, aggregateBody), signError);
      if (!signError.empty()) {
        return {.ok = false, .message = signError};
      }
      m.insert_or_assign("signature_alg", meta.signatureAlg);
      m.insert_or_assign("signer", meta.signer);
      m.insert_or_assign("signature", meta.signature);
    }

    presetTable.insert_or_assign("aurora_preset", m);
    std::ostringstream manifestOss;
    manifestOss << presetTable;
    const auto manifestPath = outputDir / "preset.toml";
    if (!writeTextFileAtomic(manifestPath, manifestOss.str())) {
      return {.ok = false, .message = "failed to write preset.toml manifest"};
    }

    return {.ok = true, .message = outputDir.string()};
  }

  PresetOpResult PresetManager::importBundle(
      const std::filesystem::path& configDir, const std::filesystem::path& bundleDir,
      const std::filesystem::path& stateDir
  ) {
    std::error_code ec;
    std::filesystem::path tmpBase;
    std::filesystem::path actualDir = bundleDir;
    if (std::filesystem::is_regular_file(bundleDir, ec) && hasTarGzSuffix(bundleDir)) {
      tmpBase = std::filesystem::temp_directory_path() / ("aurora-import-" + std::to_string(::getpid()) + "-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
      std::filesystem::remove_all(tmpBase, ec);
      auto ex = extractBundleArchive(bundleDir, tmpBase);
      if (!ex.ok) { std::filesystem::remove_all(tmpBase, ec); return ex; }
      actualDir = ex.message;
    }
    struct TmpCleanup { std::filesystem::path p; ~TmpCleanup(){ if(!p.empty()){std::error_code e; std::filesystem::remove_all(p,e);} } } tmpCleanup{tmpBase};
    const auto canonicalDir = std::filesystem::weakly_canonical(actualDir, ec);
    if (ec || !std::filesystem::is_directory(canonicalDir, ec)) {
      return {.ok = false, .message = "bundle directory/archive not found or invalid"};
    }
    auto autoBackup = createAutoBackup(configDir, stateDir);
    const auto manifestPath = canonicalDir / "preset.toml";
    if (!std::filesystem::is_regular_file(manifestPath, ec)) {
      return {.ok = false, .message = "preset.toml not found in bundle directory"};
    }

    std::string error;
    auto table = parsePresetFile(manifestPath, error);
    if (!error.empty()) {
      return {.ok = false, .message = error};
    }
    if (auto metaError = validateMetadata(table); !metaError.empty()) {
      return {.ok = false, .message = metaError};
    }
    const auto meta = readMetadata(table);
    const auto originalBody = canonicalBody(table);
    if (!meta.sha256.empty()) {
      const auto actual = sha256Hex(originalBody);
      if (actual != meta.sha256) {
        return {.ok = false, .message = "bundle manifest checksum mismatch"};
      }
    }
    std::vector<std::string> warnings;
    if (!verifyPresetTrust(configDir, meta, originalBody, error, warnings)) {
      return {.ok = false, .message = error};
    }

    const auto* inc = table["include"].as_table();
    if (inc == nullptr) {
      return {.ok = false, .message = "bundle missing [include] table in preset.toml"};
    }
    const auto* arr = (*inc)["files"].as_array();
    if (arr == nullptr || arr->empty()) {
      return {.ok = false, .message = "bundle [include].files array is missing or empty"};
    }
    if (arr->size() > 30) {
      return {.ok = false, .message = "bundle contains too many included files"};
    }

    for (const auto& node : *arr) {
      auto s = node.value<std::string>();
      if (!s.has_value() || s->empty()) {
        return {.ok = false, .message = "invalid include entry in bundle"};
      }
      std::filesystem::path target = FileUtils::resolvePath(*s, canonicalDir.string());
      auto canonicalTarget = std::filesystem::weakly_canonical(target, ec);
      if (ec) {
        return {.ok = false, .message = "invalid include file path: " + *s};
      }
      auto rel = std::filesystem::relative(canonicalTarget, canonicalDir, ec);
      if (ec || rel.empty() || rel.string().starts_with("..")) {
        return {.ok = false, .message = "bundle include file escapes bundle directory: " + *s};
      }
      if (!std::filesystem::is_regular_file(canonicalTarget, ec)) {
        return {.ok = false, .message = "bundle include file not found: " + *s};
      }
      if (std::filesystem::file_size(canonicalTarget, ec) > 512 * 1024) {
        return {.ok = false, .message = "bundle include file too large: " + *s};
      }

      auto fileTable = parsePresetFile(canonicalTarget, error);
      if (!error.empty()) {
        return {.ok = false, .message = error};
      }
      schema::Diagnostics diag;
      const auto diagnostics = validateMergedConfig(fileTable, ConfigOriginIndex{});
      for (const auto& entry : diagnostics.entries) {
        if (entry.severity == aurora::config::schema::Diagnostics::Severity::Error) {
          return {.ok = false, .message = entry.describe()};
        }
      }
    }

    const auto libDir = libraryDir(configDir);
    const std::string bundleName = canonicalDir.filename().string();
    const auto targetBundleDir = libDir / bundleName;

    if (canonicalDir != targetBundleDir) {
      std::error_code copyEc;
      std::filesystem::create_directories(targetBundleDir, copyEc);
      for (const auto& entry : std::filesystem::directory_iterator(canonicalDir, copyEc)) {
        if (copyEc) break;
        if (entry.is_regular_file(copyEc)) {
          std::filesystem::copy_file(entry.path(), targetBundleDir / entry.path().filename(),
                                     std::filesystem::copy_options::overwrite_existing, copyEc);
        }
      }
      const auto srcAssets = canonicalDir / "assets";
      if (std::filesystem::is_directory(srcAssets, copyEc)) {
        for (auto it = std::filesystem::recursive_directory_iterator(srcAssets, copyEc);
             it != std::filesystem::recursive_directory_iterator(); ++it) {
          if (copyEc) break;
          const auto rel = std::filesystem::relative(it->path(), srcAssets, copyEc);
          const auto dst = targetBundleDir / "assets" / rel;
          if (it->is_directory(copyEc)) std::filesystem::create_directories(dst, copyEc);
          else if (it->is_regular_file(copyEc)) {
            std::filesystem::create_directories(dst.parent_path(), copyEc);
            std::filesystem::copy_file(it->path(), dst, std::filesystem::copy_options::overwrite_existing, copyEc);
          }
        }
      }
    }

    // Restore bundled assets (palettes / wallpaper) into user locations.
    auto installBundleAssets = [&](const std::filesystem::path& bundleRoot) {
      std::error_code ec2;
      toml::table assetsTable;
      if (const auto* a = table["assets"].as_table()) {
        assetsTable = *a;
      } else {
        const auto assetsPath = bundleRoot / "assets.toml";
        if (std::filesystem::is_regular_file(assetsPath, ec2)) {
          try { assetsTable = toml::parse_file(assetsPath.string()); } catch (...) { assetsTable = toml::table{}; }
        }
      }
      if (assetsTable.empty()) return;

      auto sanitizeName = [](std::string name) {
        std::string out;
        out.reserve(name.size());
        for (char c : name) {
          const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                          c == '-' || c == '_' || c == ' ';
          out.push_back(ok ? c : '-');
        }
        while (!out.empty() && (out.front() == ' ' || out.front() == '-')) out.erase(out.begin());
        while (!out.empty() && (out.back() == ' ' || out.back() == '-')) out.pop_back();
        if (out.empty()) out = "imported-palette";
        return out;
      };

      std::string installedPaletteName;
      if (const auto* custom = assetsTable["custom_palettes"].as_table()) {
        const auto dstDir = configDir / "palettes";
        std::filesystem::create_directories(dstDir, ec2);
        for (const auto& [k, v] : *custom) {
          const auto rel = v.value<std::string>().value_or("");
          if (rel.empty()) continue;
          auto src = bundleRoot / rel;
          if (!std::filesystem::is_regular_file(src, ec2)) continue;
          std::string base = sanitizeName(std::string(k.str()));
          std::string name = base;
          auto dst = dstDir / (name + ".json");
          int n = 2;
          while (std::filesystem::exists(dst, ec2)) {
            // if same content, reuse
            std::string existing, incoming;
            {
              std::ifstream in(dst, std::ios::binary);
              existing.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            }
            {
              std::ifstream in(src, std::ios::binary);
              incoming.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            }
            if (!existing.empty() && existing == incoming) break;
            name = base + "-" + std::to_string(n++);
            dst = dstDir / (name + ".json");
          }
          if (!std::filesystem::exists(dst, ec2)) {
            std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing, ec2);
          }
          if (!ec2) installedPaletteName = name;
        }
      }

      const auto wpRel = assetsTable["wallpaper_active"].value<std::string>().value_or("");
      std::filesystem::path installedWallpaper;
      if (!wpRel.empty()) {
        auto src = bundleRoot / wpRel;
        if (std::filesystem::is_regular_file(src, ec2)) {
          const auto dstDir = configDir / "presets" / "assets";
          std::filesystem::create_directories(dstDir, ec2);
          const auto dst = dstDir / (bundleName + src.extension().string());
          std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing, ec2);
          if (!ec2) installedWallpaper = dst;
        }
      }

      // Rewrite copied bundle files (NOT source) so imported preset points to installed assets.
      if (!installedPaletteName.empty() || !installedWallpaper.empty()) {
        const auto themeToml = bundleRoot / "theme.toml";
        if (!installedPaletteName.empty() && std::filesystem::is_regular_file(themeToml, ec2)) {
          try {
            auto tt = toml::parse_file(themeToml.string());
            if (auto* theme = tt["theme"].as_table()) {
              theme->insert_or_assign("custom_palette", installedPaletteName);
            }
            std::ostringstream oss; oss << tt; (void)writeTextFileAtomic(themeToml, oss.str());
          } catch (...) {}
        }
        if (!installedWallpaper.empty()) {
          const auto wallpaperToml = bundleRoot / "wallpaper.toml";
          if (std::filesystem::is_regular_file(wallpaperToml, ec2)) {
            try {
              auto wt = toml::parse_file(wallpaperToml.string());
              bool changed = false;
              if (auto* wallpaper = wt["wallpaper"].as_table()) {
                for (const auto* key : {"default", "last"}) {
                  auto* t = (*wallpaper)[key].as_table();
                  if (!t) continue;
                  auto path = (*t)["path"].value<std::string>().value_or("");
                  if (path.empty() || path.rfind("color:", 0) == 0) continue;
                  t->insert_or_assign("path", installedWallpaper.string());
                  changed = true;
                }
                if (auto* monitors = (*wallpaper)["monitors"].as_table()) {
                  for (auto&& [mk, mv] : *monitors) {
                    auto* t = mv.as_table();
                    if (!t) continue;
                    auto path = (*t)["path"].value<std::string>().value_or("");
                    if (path.empty() || path.rfind("color:", 0) == 0) continue;
                    t->insert_or_assign("path", installedWallpaper.string());
                    changed = true;
                  }
                }
              }
              if (changed) { std::ostringstream oss; oss << wt; (void)writeTextFileAtomic(wallpaperToml, oss.str()); }
            } catch (...) {}
          }
        }
      }
    };
    installBundleAssets(targetBundleDir);

    toml::table presetInclude;
    toml::array includeFiles;
    includeFiles.push_back("presets/" + bundleName + "/preset.toml");
    presetInclude.insert_or_assign("files", includeFiles);

    toml::table presetRoot;
    presetRoot.insert_or_assign("include", presetInclude);

    std::ostringstream oss;
    oss << presetRoot;

    const auto targetPreset = presetPath(configDir);
    const auto backup = targetPreset.string() + ".bak";
    if (std::filesystem::exists(targetPreset, ec)) {
      std::filesystem::copy_file(targetPreset, backup, std::filesystem::copy_options::overwrite_existing, ec);
    }
    std::filesystem::create_directories(configDir, ec);
    if (!writeTextFileAtomic(targetPreset, oss.str())) {
      std::error_code rec;
      if (std::filesystem::exists(backup, rec)) {
        std::filesystem::copy_file(backup, targetPreset, std::filesystem::copy_options::overwrite_existing, rec);
      }
      return {.ok = false, .message = "failed to write active preset include"};
    }
    std::filesystem::remove(backup, ec);
    {
      std::string mergeError;
      const auto merged = parseBundleMerged(targetBundleDir, mergeError);
      if (mergeError.empty()) {
        applyWallpaperState(merged, stateDir, warnings);
      } else {
        warnings.push_back("failed to read imported bundle for wallpaper state: " + mergeError);
      }
    }
    if (autoBackup.ok) warnings.push_back("auto-backup: " + autoBackup.message);

    return {.ok = true, .message = targetPreset.string(), .warnings = std::move(warnings)};
  }

  PresetOpResult PresetManager::deletePresetEntry(
      const std::filesystem::path& configDir, const std::filesystem::path& presetFileOrBundleDir
  ) {
    std::error_code ec;
    auto canonical = std::filesystem::weakly_canonical(presetFileOrBundleDir, ec);
    if (ec) {
      return {.ok = false, .message = "invalid preset path"};
    }
    const auto lib = std::filesystem::weakly_canonical(libraryDir(configDir), ec);
    if (ec) {
      return {.ok = false, .message = "preset library not found"};
    }
    const auto rel = std::filesystem::relative(canonical, lib, ec);
    if (ec || rel.empty() || rel.native().starts_with("..")) {
      return {.ok = false, .message = "only library presets can be deleted"};
    }

    if (std::filesystem::is_regular_file(canonical, ec) && canonical.extension() == ".toml") {
      std::filesystem::remove(canonical, ec);
      if (ec) {
        return {.ok = false, .message = "failed to delete preset"};
      }
      return {.ok = true, .message = canonical.filename().string()};
    }
    if (std::filesystem::is_directory(canonical, ec)) {
      if (!std::filesystem::is_regular_file(canonical / "preset.toml", ec)) {
        return {.ok = false, .message = "not a preset bundle"};
      }
      std::filesystem::remove_all(canonical, ec);
      if (ec) {
        return {.ok = false, .message = "failed to delete bundle"};
      }
      return {.ok = true, .message = canonical.filename().string()};
    }
    return {.ok = false, .message = "preset not found"};
  }

  std::vector<PresetEntry> PresetManager::listBundles(const std::filesystem::path& configDir) {
    std::vector<PresetEntry> entries = listLibraryPresets(configDir);
    std::error_code ec;
    const auto dir = libraryDir(configDir);
    if (!std::filesystem::is_directory(dir, ec)) return entries;
    for (const auto& it : std::filesystem::directory_iterator(dir, ec)) {
      if (ec || !it.is_directory(ec)) continue;
      const auto manifest = it.path() / "preset.toml";
      if (!std::filesystem::is_regular_file(manifest, ec)) continue;
      std::string error;
      auto table = parsePresetFile(manifest, error);
      PresetEntry entry;
      entry.name = it.path().filename().string();
      entry.path = manifest;
      if (error.empty()) entry.metadata = readMetadata(table);
      if (entry.metadata.name.empty()) entry.metadata.name = entry.name;
      if (!std::ranges::any_of(entries, [&](const auto& e) { return e.name == entry.name; })) {
        entries.push_back(std::move(entry));
      }
    }
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    return entries;
  }

  PresetOpResult PresetManager::saveBundleFromCurrent(
      const std::filesystem::path& configDir, const std::filesystem::path& statePath,
      std::string_view name, const std::vector<std::string>& sections
  ) {
    if (name.empty() || name.find('/') != std::string_view::npos || name.find('\\') != std::string_view::npos ||
        name.find("..") != std::string_view::npos) {
      return {.ok = false, .message = "invalid bundle name"};
    }
    const auto outputDir = libraryDir(configDir) / std::string(name);
    return exportBundle(configDir, statePath, outputDir, sections, CredentialExportMode::Omit, false);
  }

  std::filesystem::path PresetManager::libraryDir(const std::filesystem::path& configDir) {
    return configDir / "presets";
  }

  std::vector<PresetEntry> PresetManager::listLibraryPresets(const std::filesystem::path& configDir) {
    std::vector<PresetEntry> entries;
    std::error_code ec;
    const auto dir = libraryDir(configDir);
    if (!std::filesystem::is_directory(dir, ec)) return entries;
    for (const auto& it : std::filesystem::directory_iterator(dir, ec)) {
      if (ec || !it.is_regular_file(ec) || it.path().extension() != ".toml") continue;
      std::string error;
      auto table = parsePresetFile(it.path(), error);
      PresetEntry entry;
      entry.name = it.path().stem().string();
      entry.path = it.path();
      if (error.empty()) entry.metadata = readMetadata(table);
      if (entry.metadata.name.empty()) entry.metadata.name = entry.name;
      entries.push_back(std::move(entry));
    }
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    return entries;
  }

  PresetOpResult PresetManager::saveToLibrary(
      const std::filesystem::path& configDir, const std::filesystem::path& presetFile, std::string_view name
  ) {
    if (name.empty() || name.find('/') != std::string_view::npos || name.find('\\') != std::string_view::npos ||
        name.find("..") != std::string_view::npos) {
      return {.ok = false, .message = "invalid preset name"};
    }
    std::error_code ec;
    const auto canonical = std::filesystem::weakly_canonical(presetFile, ec);
    if (ec || !std::filesystem::is_regular_file(canonical, ec)) {
      return {.ok = false, .message = "invalid preset file"};
    }
    std::string error;
    auto table = parsePresetFile(canonical, error);
    if (!error.empty()) return {.ok = false, .message = error};
    if (auto metaError = validateMetadata(table); !metaError.empty()) return {.ok = false, .message = metaError};
    const auto meta = readMetadata(table);
    if (!meta.sha256.empty() && sha256Hex(canonicalBody(table)) != meta.sha256) {
      return {.ok = false, .message = "preset checksum mismatch"};
    }
    std::vector<std::string> warnings;
    if (!verifyPresetTrust(configDir, meta, canonicalBody(table), error, warnings)) {
      return {.ok = false, .message = error};
    }
    const auto target = libraryDir(configDir) / (std::string(name) + ".toml");
    std::filesystem::create_directories(target.parent_path(), ec);
    std::filesystem::copy_file(canonical, target, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) return {.ok = false, .message = "failed to save preset to library"};
    return {.ok = true, .message = target.string()};
  }

  PresetOpResult PresetManager::resetPreset(const std::filesystem::path& configDir, const std::filesystem::path& stateDir) {
    const auto target = presetPath(configDir);
    std::error_code ec;
    if (!std::filesystem::exists(target, ec)) {
      return {.ok = true, .message = "no preset active"};
    }
    // Prefer restoring the latest automatic pre-apply backup (config + state) for coherence.
    if (const auto latest = latestAutoBackup(configDir)) {
      auto restored = restoreBackup(configDir, *latest, stateDir);
      if (!restored.ok) return restored;
      // Ensure active preset marker is gone even if backup predated marker state.
      std::filesystem::remove(target, ec);
      return {.ok = true, .message = "preset reset; restored auto-backup: " + latest->string(), .warnings = restored.warnings};
    }

    const auto backup = target.string() + ".bak";
    std::filesystem::copy_file(target, backup, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
      return {.ok = false, .message = std::format("failed to backup preset: {}", ec.message())};
    }
    std::filesystem::remove(target, ec);
    if (ec) {
      return {.ok = false, .message = std::format("failed to remove preset: {}", ec.message())};
    }
    return {.ok = true, .message = "preset removed; backup: " + backup};
  }

  PresetOpResult PresetManager::backupConfig(
      const std::filesystem::path& configDir, const std::filesystem::path& backupDir,
      const std::filesystem::path& stateDir
  ) {
    std::error_code ec;
    std::filesystem::create_directories(backupDir, ec);
    if (ec) return {.ok = false, .message = "failed to create backup directory"};
    size_t count = 0;
    for (const auto& it : std::filesystem::directory_iterator(configDir, ec)) {
      if (ec) break;
      if (!it.is_regular_file(ec)) continue;
      const auto ext = it.path().extension().string();
      if (ext != ".toml" && ext != ".json") continue;
      if (copyFileSafe(it.path(), backupDir / it.path().filename(), ec)) ++count;
    }
    if (!stateDir.empty()) {
      std::error_code sec;
      const auto settings = stateDir / "settings.toml";
      if (std::filesystem::is_regular_file(settings, sec)) {
        if (copyFileSafe(settings, backupDir / "state" / "settings.toml", ec)) ++count;
      }
    }
    if (ec) return {.ok = false, .message = "backup failed"};
    return {.ok = true, .message = std::format("backup created: {} files", count)};
  }

  PresetOpResult PresetManager::restoreBackup(
      const std::filesystem::path& configDir, const std::filesystem::path& backupDir,
      const std::filesystem::path& stateDir
  ) {
    std::error_code ec;
    if (!std::filesystem::is_directory(backupDir, ec)) return {.ok = false, .message = "backup directory not found"};
    size_t count = 0;
    for (const auto& it : std::filesystem::directory_iterator(backupDir, ec)) {
      if (ec) break;
      if (!it.is_regular_file(ec)) continue;
      const auto ext = it.path().extension().string();
      if (ext != ".toml" && ext != ".json") continue;
      if (copyFileSafe(it.path(), configDir / it.path().filename(), ec)) ++count;
    }
    if (!stateDir.empty()) {
      const auto settings = backupDir / "state" / "settings.toml";
      std::error_code sec;
      if (std::filesystem::is_regular_file(settings, sec)) {
        if (copyFileSafe(settings, stateDir / "settings.toml", ec)) ++count;
      }
    }
    if (ec) return {.ok = false, .message = "restore failed"};
    return {.ok = true, .message = std::format("backup restored: {} files", count)};
  }

  PresetOpResult PresetManager::presetKeygen(const std::filesystem::path& configDir) {
    std::string error;
    const auto key = aurora::security::loadOrCreatePresetSigningKey(configDir, error);
    if (!error.empty()) return {.ok = false, .message = error};
    if (!aurora::security::addTrustedPresetKey(configDir, key.publicHex, error)) {
      return {.ok = false, .message = error};
    }
    return {.ok = true, .message = "public key: " + key.publicHex};
  }

  PresetOpResult PresetManager::presetSignFile(
      const std::filesystem::path& configDir, const std::filesystem::path& file
  ) {
    std::error_code ec;
    const auto canonical = std::filesystem::weakly_canonical(file, ec);
    if (ec || !std::filesystem::is_regular_file(canonical, ec)) {
      return {.ok = false, .message = "preset must be a regular file"};
    }
    std::string error;
    auto table = parsePresetFile(canonical, error);
    if (!error.empty()) return {.ok = false, .message = error};
    if (auto metaError = validateMetadata(table); !metaError.empty()) return {.ok = false, .message = metaError};
    auto meta = readMetadata(table);
    const auto body = canonicalBody(table);
    meta.schemaVersion = currentPresetSchemaVersion();
    meta.sha256 = sha256Hex(body);
    const auto key = aurora::security::loadOrCreatePresetSigningKey(configDir, error);
    if (!error.empty()) return {.ok = false, .message = error};
    meta.signatureAlg = "ed25519";
    meta.signer = key.publicHex;
    meta.signature = aurora::security::signPresetPayload(key, signingPayload(meta, body), error);
    if (!error.empty()) return {.ok = false, .message = error};
    auto* preset = table["aurora_preset"].as_table();
    if (preset == nullptr) {
      toml::table created;
      table.insert_or_assign("aurora_preset", created);
      preset = table["aurora_preset"].as_table();
    }
    preset->insert_or_assign("schema_version", static_cast<std::int64_t>(meta.schemaVersion));
    preset->insert_or_assign("sha256", meta.sha256);
    preset->insert_or_assign("signature_alg", meta.signatureAlg);
    preset->insert_or_assign("signer", meta.signer);
    preset->insert_or_assign("signature", meta.signature);
    std::ostringstream oss;
    oss << table;
    if (!writeTextFileAtomic(canonical, oss.str())) {
      return {.ok = false, .message = "failed to write preset"};
    }
    return {.ok = true, .message = "preset signed: " + canonical.string()};
  }

  PresetOpResult PresetManager::presetVerifyFile(
      const std::filesystem::path& configDir, const std::filesystem::path& file
  ) {
    std::error_code ec;
    const auto canonical = std::filesystem::weakly_canonical(file, ec);
    if (ec || !std::filesystem::is_regular_file(canonical, ec)) {
      return {.ok = false, .message = "preset must be a regular file"};
    }
    std::string error;
    auto table = parsePresetFile(canonical, error);
    if (!error.empty()) return {.ok = false, .message = error};
    if (auto metaError = validateMetadata(table); !metaError.empty()) return {.ok = false, .message = metaError};
    const auto meta = readMetadata(table);
    const auto body = canonicalBody(table);
    if (!meta.sha256.empty() && sha256Hex(body) != meta.sha256) {
      return {.ok = false, .message = "preset checksum mismatch"};
    }
    std::vector<std::string> warnings;
    if (!verifyPresetTrust(configDir, meta, body, error, warnings)) {
      return {.ok = false, .message = error};
    }
    std::string message = "trust: ";
    message += aurora::security::presetTrustName(
        meta.signature.empty() ? aurora::security::PresetTrust::Unsigned : aurora::security::PresetTrust::Valid
    );
    return {.ok = true, .message = message, .warnings = std::move(warnings)};
  }

  PresetOpResult PresetManager::presetTrustAdd(
      const std::filesystem::path& configDir, std::string_view publicHex
  ) {
    std::string error;
    if (!aurora::security::addTrustedPresetKey(configDir, publicHex, error)) {
      return {.ok = false, .message = error};
    }
    return {.ok = true, .message = "trusted key added"};
  }

  PresetOpResult PresetManager::presetTrustRemove(
      const std::filesystem::path& configDir, std::string_view publicHex
  ) {
    std::string error;
    if (!aurora::security::removeTrustedPresetKey(configDir, publicHex, error)) {
      return {.ok = false, .message = error};
    }
    return {.ok = true, .message = "trusted key removed"};
  }

  std::vector<std::vector<std::string>> PresetManager::overridePaths(
      const std::filesystem::path& presetFileOrBundle
  ) {
    std::error_code ec;
    auto target = presetFileOrBundle;
    if (std::filesystem::is_directory(target, ec)) {
      target /= "preset.toml";
    }
    std::vector<std::vector<std::string>> paths;
    std::set<std::filesystem::path> visited;
    collectPresetPaths(target, visited, paths, 0);
    std::ranges::sort(paths);
    paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
    return paths;
  }

  PresetOpResult PresetManager::previewPreset(
      const std::filesystem::path& configDir, const std::filesystem::path& file, PresetPreview& preview
  ) {
    std::error_code ec;
    const auto canonical = std::filesystem::weakly_canonical(file, ec);
    if (ec || !std::filesystem::is_regular_file(canonical, ec)) {
      return {.ok = false, .message = "preset must be a regular file"};
    }
    std::string error;
    auto table = parsePresetFile(canonical, error);
    if (!error.empty()) return {.ok = false, .message = error};
    if (auto metaError = validateMetadata(table); !metaError.empty()) return {.ok = false, .message = metaError};
    const auto meta = readMetadata(table);
    const auto body = canonicalBody(table);
    if (!meta.sha256.empty() && sha256Hex(body) != meta.sha256) {
      return {.ok = false, .message = "preset checksum mismatch"};
    }
    if (!verifyPresetTrust(configDir, meta, body, error, preview.warnings)) {
      return {.ok = false, .message = error};
    }
    schema::Diagnostics migrationDiag;
    const int stored = storedPresetSchemaVersion(table, migrationDiag);
    if (migrationDiag.hasErrors()) return {.ok = false, .message = migrationDiag.entries.front().describe()};
    preview.needsMigration = applyPendingPresetMigrations(table, stored, migrationDiag) != stored;
    preview.schemaVersion = stored;
    preview.metadata = meta;
    table.erase("aurora_preset");
    for (auto&& [key, value] : table) {
      preview.sections.emplace_back(key.str());
    }
    std::ranges::sort(preview.sections);
    return {.ok = true, .message = "preset preview ready"};
  }

  PresetOpResult PresetManager::presetTrustList(const std::filesystem::path& configDir) {
    const auto keys = aurora::security::loadTrustedPresetKeys(configDir);
    std::string message;
    for (const auto& key : keys) {
      if (!message.empty()) message += "\n";
      message += key;
    }
    if (message.empty()) message = "no trusted keys";
    return {.ok = true, .message = message};
  }

} // namespace aurora::config
