#pragma once

#include "config/config_credentials.h"
#include "config/config_types.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace aurora::config {

  enum class PresetExportMode : uint8_t {
    Merged,
    Full,
  };

  struct PresetMetadata {
    std::string id;
    std::string name;
    std::string version;
    std::string author;
    std::string description;
    std::string sha256;
    std::string signature;
    std::string signer;
    std::string signatureAlg;
    std::int64_t schemaVersion = 1;
  };

  struct PresetOpResult {
    bool ok = false;
    std::string message;
    std::vector<std::string> warnings;
  };

  struct PresetEntry {
    std::string name;
    std::filesystem::path path;
    PresetMetadata metadata;
  };

  struct PresetPreview {
    PresetMetadata metadata;
    std::vector<std::string> sections;
    std::vector<std::string> warnings;
    int schemaVersion = 1;
    bool needsMigration = false;
  };

  struct PresetManager {
    static PresetMetadata metadataFromConfig(const Config& config);
    static std::vector<PresetEntry> listBundledPresets(const std::filesystem::path& assetsDir = {});
    static std::vector<PresetEntry> listLibraryPresets(const std::filesystem::path& configDir);
    static PresetOpResult saveToLibrary(
        const std::filesystem::path& configDir, const std::filesystem::path& presetFile, std::string_view name
    );
    static std::filesystem::path libraryDir(const std::filesystem::path& configDir);
    static PresetOpResult exportPreset(
        const std::filesystem::path& configDir, const std::filesystem::path& statePath,
        const std::filesystem::path& outputPath, PresetExportMode mode, CredentialExportMode credentials,
        const std::vector<std::string>& sections = {}, bool sign = false
    );
    static PresetOpResult exportBundle(
        const std::filesystem::path& configDir, const std::filesystem::path& statePath,
        const std::filesystem::path& outputDir, const std::vector<std::string>& sections = {},
        CredentialExportMode credentials = CredentialExportMode::Omit, bool sign = false
    );
    static PresetOpResult importPreset(
        const std::filesystem::path& configDir, const std::filesystem::path& presetPath,
        const std::filesystem::path& stateDir = {}
    );
    static PresetOpResult importBundle(
        const std::filesystem::path& configDir, const std::filesystem::path& bundleDir,
        const std::filesystem::path& stateDir = {}
    );
    static std::vector<PresetEntry> listBundles(const std::filesystem::path& configDir);
    static PresetOpResult deletePresetEntry(
        const std::filesystem::path& configDir, const std::filesystem::path& presetFileOrBundleDir
    );
    static PresetOpResult saveBundleFromCurrent(
        const std::filesystem::path& configDir, const std::filesystem::path& statePath,
        std::string_view name, const std::vector<std::string>& sections = {}
    );
    static PresetOpResult applyPreset(
        const std::filesystem::path& configDir, std::string_view presetName,
        const std::filesystem::path& stateDir = {}
    );
    static PresetOpResult resetPreset(
        const std::filesystem::path& configDir, const std::filesystem::path& stateDir = {}
    );
    static PresetOpResult backupConfig(
        const std::filesystem::path& configDir, const std::filesystem::path& backupDir,
        const std::filesystem::path& stateDir = {}
    );
    static PresetOpResult restoreBackup(
        const std::filesystem::path& configDir, const std::filesystem::path& backupDir,
        const std::filesystem::path& stateDir = {}
    );
    static std::filesystem::path presetPath(const std::filesystem::path& configDir);
    static PresetOpResult presetKeygen(const std::filesystem::path& configDir);
    static PresetOpResult presetSignFile(const std::filesystem::path& configDir, const std::filesystem::path& file);
    static PresetOpResult presetVerifyFile(const std::filesystem::path& configDir, const std::filesystem::path& file);
    static PresetOpResult presetTrustAdd(const std::filesystem::path& configDir, std::string_view publicHex);
    static PresetOpResult presetTrustRemove(const std::filesystem::path& configDir, std::string_view publicHex);
    static PresetOpResult presetTrustList(const std::filesystem::path& configDir);
    static PresetOpResult previewPreset(
        const std::filesystem::path& configDir, const std::filesystem::path& file, PresetPreview& preview
    );
    // Leaf override paths defined by a preset file or bundle, following [include].files.
    // Used to retire settings.toml overrides that would otherwise mask an applied preset.
    static std::vector<std::vector<std::string>> overridePaths(
        const std::filesystem::path& presetFileOrBundle
    );
  };

} // namespace aurora::config
