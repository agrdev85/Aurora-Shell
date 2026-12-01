#include "config/preset_manager.h"

#include "config/atomic_file.h"
#include "config/config_export.h"
#include "config/config_merge.h"
#include "config/config_service.h"
#include "config/config_validate.h"
#include "config/preset_migrations.h"
#include "config/schema/diagnostics.h"
#include "security/preset_signing.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <format>
#include <fstream>
#include <sstream>
#include <system_error>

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

  PresetOpResult PresetManager::importPreset(
      const std::filesystem::path& configDir, const std::filesystem::path& presetFile
  ) {
    std::error_code ec;
    const auto canonical = std::filesystem::weakly_canonical(presetFile, ec);
    if (ec) {
      return {.ok = false, .message = "invalid preset path"};
    }
    if (!std::filesystem::is_regular_file(canonical, ec)) {
      return {.ok = false, .message = "preset must be a regular file"};
    }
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
    return {.ok = true, .message = presetPath(configDir).string(), .warnings = std::move(warnings)};
  }

  PresetOpResult PresetManager::applyPreset(const std::filesystem::path& configDir, std::string_view presetName) {
    if (presetName.empty() || presetName.find('/') != std::string_view::npos || presetName.find('\\') != std::string_view::npos ||
        presetName.find("..") != std::string_view::npos) {
      return {.ok = false, .message = "invalid preset name"};
    }
    const auto librarySource = libraryDir(configDir) / (std::string(presetName) + ".toml");
    if (std::filesystem::is_regular_file(librarySource)) {
      return importPreset(configDir, librarySource);
    }
    const auto source = resolveAssetsDir() / "plugins" / "visual-pack-manager" / "presets" / (std::string(presetName) + ".toml");
    if (!std::filesystem::is_regular_file(source)) {
      return {.ok = false, .message = std::format("preset not found: {}", std::string(presetName))};
    }
    return importPreset(configDir, source);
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

  PresetOpResult PresetManager::resetPreset(const std::filesystem::path& configDir) {
    const auto target = presetPath(configDir);
    std::error_code ec;
    if (!std::filesystem::exists(target, ec)) {
      return {.ok = true, .message = "no preset active"};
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
