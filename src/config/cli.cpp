#include "config/cli.h"

#include "cli/help.h"
#include "cli/parse.h"
#include "cli/schema_config.h"
#include "config/config_merge.h"
#include "config/config_service.h"
#include "config/config_validate.h"
#include "config/lockscreen_looks.h"
#include "config/preset_manager.h"
#include "config/toml.h" // IWYU pragma: keep
#include "core/log.h"
#include "shell/settings/settings_registry.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <unistd.h>
#include <utility>
#include <vector>

namespace aurora::config {
  namespace {

    struct ReplayOptions {
      std::filesystem::path reportPath;
      std::filesystem::path targetDir;
      bool flattened = false;
      bool force = false;
    };

    struct SettingsCountSet {
      std::size_t total = 0;
      std::size_t visibleNormal = 0;
      std::size_t visibleAdvanced = 0;
    };

    bool passesVisibility(const Config& cfg, const settings::SettingEntry& entry) {
      return !entry.visibleWhen || entry.visibleWhen(cfg);
    }

    bool visibleWithAdvanced(const Config& cfg, const settings::SettingEntry& entry, bool showAdvanced) {
      return (showAdvanced || !entry.advanced) && passesVisibility(cfg, entry);
    }

    SettingsCountSet countSettingsEntries(const std::vector<settings::SettingEntry>& entries, const Config& cfg) {
      SettingsCountSet out;
      out.total = entries.size();
      for (const auto& entry : entries) {
        if (visibleWithAdvanced(cfg, entry, false)) {
          ++out.visibleNormal;
        }
        if (visibleWithAdvanced(cfg, entry, true)) {
          ++out.visibleAdvanced;
        }
      }
      return out;
    }

    std::size_t countAdvancedMarked(const std::vector<settings::SettingEntry>& entries) {
      return static_cast<std::size_t>(std::ranges::count(entries, true, &settings::SettingEntry::advanced));
    }

    std::size_t countConditionallyHidden(const std::vector<settings::SettingEntry>& entries, const Config& cfg) {
      return static_cast<std::size_t>(std::ranges::count_if(entries, [&](const settings::SettingEntry& entry) {
        return !passesVisibility(cfg, entry);
      }));
    }

    int runSettingsCount(int argc, char* argv[]) {
      auto parsed = cli::parseOrReport(
          cli::kConfigSettingsCountCmd, "aurora-shell config settings-count",
          std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)}
      );
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }

      setLogLevel(LogLevel::Warn);
      ConfigService configService;
      const Config& cfg = configService.config();
      settings::RegistryEnvironment env;
      std::vector<settings::SettingEntry> registry = settings::buildSettingsRegistry(cfg, nullptr, nullptr, env);
      const SettingsCountSet registryCounts = countSettingsEntries(registry, cfg);

      std::println("Settings controls");
      std::println("Unit: one SettingEntry row/control. Dropdown options are not counted.");
      std::println("Runtime action buttons inserted by SettingsWindow are not counted.");

      std::println();
      std::println("Other totals");
      std::println("  total registry controls:       {}", registryCounts.total);
      std::println("  visible with Advanced off:     {}", registryCounts.visibleNormal);
      std::println("  visible with Advanced on:      {}", registryCounts.visibleAdvanced);
      std::println("  advanced-marked controls:      {}", countAdvancedMarked(registry));
      std::println("  conditionally hidden controls: {}", countConditionallyHidden(registry, cfg));
      std::println(
          "  visible only with Advanced on: {}", registryCounts.visibleAdvanced - registryCounts.visibleNormal
      );

      std::map<std::string, SettingsCountSet> sectionCounts;
      for (const auto& descriptor : settings::settingsSectionDescriptors()) {
        sectionCounts.emplace(std::string(descriptor.id), SettingsCountSet{});
      }
      for (const auto& entry : registry) {
        auto& counts = sectionCounts[std::string(settings::settingsSectionId(entry.section))];
        ++counts.total;
        if (visibleWithAdvanced(cfg, entry, false)) {
          ++counts.visibleNormal;
        }
        if (visibleWithAdvanced(cfg, entry, true)) {
          ++counts.visibleAdvanced;
        }
      }

      std::println();
      std::println("By section");
      std::println("  {:<14} {:>8} {:>8} {:>8}", "section", "total", "normal", "advanced");
      for (const auto& descriptor : settings::settingsSectionDescriptors()) {
        const auto it = sectionCounts.find(std::string(descriptor.id));
        if (it == sectionCounts.end() || it->second.total == 0) {
          continue;
        }
        std::println(
            "  {:<14} {:>8} {:>8} {:>8}", descriptor.id, it->second.total, it->second.visibleNormal,
            it->second.visibleAdvanced
        );
      }

      return 0;
    }

    std::expected<void, std::string> writeTextFile(const std::filesystem::path& path, std::string_view content) {
      std::error_code ec;
      std::filesystem::create_directories(path.parent_path(), ec);
      if (ec) {
        return std::unexpected("failed to create " + path.parent_path().string() + ": " + ec.message());
      }

      std::ofstream out(path, std::ios::binary | std::ios::trunc);
      if (!out.is_open()) {
        return std::unexpected("failed to open " + path.string());
      }
      out.write(content.data(), static_cast<std::streamsize>(content.size()));
      if (!out.good()) {
        return std::unexpected("failed to write " + path.string());
      }
      return {};
    }

    std::optional<std::filesystem::path> safeRelativePath(const toml::table& table, std::string_view fallback) {
      std::string raw;
      if (auto value = table["relative_path"].value<std::string>()) {
        raw = *value;
      } else {
        raw = std::string(fallback);
      }
      if (raw.empty()) {
        return std::nullopt;
      }

      std::filesystem::path path(raw);
      if (path.is_absolute()) {
        return std::nullopt;
      }
      for (const auto& part : path) {
        if (part == "..") {
          return std::nullopt;
        }
      }
      return path.lexically_normal();
    }

    std::expected<void, std::string> prepareTarget(const std::filesystem::path& target, bool force) {
      std::error_code ec;
      if (std::filesystem::exists(target, ec) && !force) {
        return std::unexpected("target already exists; pass --force to replace it: " + target.string());
      }
      std::filesystem::create_directories(target, ec);
      if (ec) {
        return std::unexpected("failed to create target " + target.string() + ": " + ec.message());
      }
      return {};
    }

    int replayReport(const ReplayOptions& options, const char* argv0) {
      toml::table report;
      try {
        report = toml::parse_file(options.reportPath.string());
      } catch (const toml::parse_error& e) {
        std::println(stderr, "error: failed to parse report: {}", e.what());
        return 1;
      }

      const std::filesystem::path target = std::filesystem::absolute(options.targetDir).lexically_normal();
      if (auto prepared = prepareTarget(target, options.force); !prepared) {
        std::println(stderr, "error: {}", prepared.error());
        return 1;
      }

      const std::filesystem::path configHome = target / "config-home";
      const std::filesystem::path stateHome = target / "state-home";
      const std::filesystem::path configDir = configHome / "aurora-shell";
      const std::filesystem::path stateDir = stateHome / "aurora-shell";

      // Validate the whole report before --force deletes anything.
      std::vector<std::pair<std::filesystem::path, std::string>> configFiles;
      if (options.flattened) {
        const auto merged = report["merged_config"]["content"].value<std::string>();
        if (!merged.has_value()) {
          std::println(stderr, "error: report has no [merged_config].content");
          return 1;
        }
        configFiles.emplace_back(configDir / "config.toml", *merged);
      } else if (const auto* sources = report["config_sources"].as_array(); sources != nullptr) {
        std::size_t fallbackIndex = 0;
        for (const auto& sourceNode : *sources) {
          const auto* source = sourceNode.as_table();
          if (source == nullptr) {
            continue;
          }
          const auto content = (*source)["content"].value<std::string>();
          if (!content.has_value()) {
            continue;
          }

          const auto relative = safeRelativePath(*source, "config_" + std::to_string(fallbackIndex++) + ".toml");
          if (!relative.has_value()) {
            std::println(stderr, "error: report contains an unsafe config source path");
            return 1;
          }
          configFiles.emplace_back(configDir / *relative, *content);
        }
      }

      if (options.force) {
        std::error_code ec;
        std::filesystem::remove_all(configHome, ec);
        if (ec) {
          std::println(stderr, "error: failed to remove {}: {}", configHome.string(), ec.message());
          return 1;
        }
        std::filesystem::remove_all(stateHome, ec);
        if (ec) {
          std::println(stderr, "error: failed to remove {}: {}", stateHome.string(), ec.message());
          return 1;
        }
      }

      for (const auto& [path, content] : configFiles) {
        if (auto written = writeTextFile(path, content); !written) {
          std::println(stderr, "error: {}", written.error());
          return 1;
        }
      }

      if (options.flattened) {
        std::error_code ec;
        std::filesystem::create_directories(stateDir, ec);
        if (ec) {
          std::println(stderr, "error: failed to create {}: {}", stateDir.string(), ec.message());
          return 1;
        }
      } else {
        const auto* state = report["state_settings"].as_table();
        bool stateExists = state != nullptr;
        if (state != nullptr) {
          if (auto exists = (*state)["exists"].value<bool>()) {
            stateExists = *exists;
          }
        }
        if (stateExists && state != nullptr) {
          const auto content = (*state)["content"].value<std::string>().value_or("");
          if (auto written = writeTextFile(stateDir / "settings.toml", content); !written) {
            std::println(stderr, "error: {}", written.error());
            return 1;
          }
        } else {
          std::error_code ec;
          std::filesystem::create_directories(stateDir, ec);
          if (ec) {
            std::println(stderr, "error: failed to create {}: {}", stateDir.string(), ec.message());
            return 1;
          }
        }

        const auto* appState = report["app_state"].as_table();
        bool appStateExists = appState != nullptr;
        if (appState != nullptr) {
          if (auto exists = (*appState)["exists"].value<bool>()) {
            appStateExists = *exists;
          }
        }
        if (appStateExists && appState != nullptr) {
          const auto content = (*appState)["content"].value<std::string>().value_or("");
          if (auto written = writeTextFile(stateDir / "state.toml", content); !written) {
            std::println(stderr, "error: {}", written.error());
            return 1;
          }
        }
      }

      std::println("Replayed support report into {}", target.string());
      std::println();
      std::println("Config home: {}", configHome.string());
      std::println("State home:  {}", stateHome.string());
      std::println();
      std::println("Run with:");
      std::println(
          "  AURORA_CONFIG_HOME={} AURORA_STATE_HOME={} {}", StringUtils::shellQuote(configHome.string()),
          StringUtils::shellQuote(stateHome.string()), StringUtils::shellQuote(argv0)
      );
      return 0;
    }

    // ANSI color only when the stream is a terminal and NO_COLOR is unset, so
    // piped/redirected output stays clean.
    bool useColor(std::FILE* stream) {
      static const bool noColor = std::getenv("NO_COLOR") != nullptr;
      return !noColor && isatty(fileno(stream)) != 0;
    }

    int runValidate(int argc, char* argv[]) {
      auto parsed = cli::parseOrReport(
          cli::kConfigValidateCmd, "aurora-shell config validate",
          std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)}
      );
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      const std::string pathArg =
          parsed->positionals.empty() ? std::string{} : std::string(parsed->positionals.front());

      // Validation reports through diagnostics below; silence incidental INFO logs
      // (e.g. the plugin registry scan) so only validation results reach the user.
      setLogLevel(LogLevel::Warn);
      schema::Diagnostics diagnostics;

      if (pathArg.empty()) {
        const std::string configDir = FileUtils::configDir();
        std::string settingsPath;
        if (const std::string stateDir = FileUtils::stateDir(); !stateDir.empty()) {
          settingsPath = stateDir + "/settings.toml";
        }
        diagnostics = validateConfigSources(configDir, systemConfigDirs(), settingsPath);
      } else {
        std::error_code ec;
        const std::filesystem::path inputPath(pathArg);
        const auto status = std::filesystem::status(inputPath, ec);
        if (ec) {
          std::println(stderr, "error: failed to inspect {}: {}", pathArg, ec.message());
          return 1;
        }
        if (std::filesystem::is_directory(status)) {
          diagnostics = validateConfigSources(pathArg, {}, {});
        } else if (std::filesystem::is_regular_file(status)) {
          diagnostics = validateConfigFile(pathArg);
        } else {
          std::println(stderr, "error: path is not a regular file or directory: {}", pathArg);
          return 1;
        }
      }

      const bool colorErr = useColor(stderr);
      const bool colorOut = useColor(stdout);

      std::size_t errors = 0;
      std::size_t warnings = 0;
      for (const auto& entry : diagnostics.entries) {
        const bool isError = entry.severity == schema::Diagnostics::Severity::Error;
        (isError ? errors : warnings)++;
        std::FILE* out = isError ? stderr : stdout;
        const char* tag = isError ? "ERROR" : "WARN "; // padded to align the path column
        const char* color = (isError ? colorErr : colorOut) ? (isError ? "\033[31m" : "\033[33m") : "";
        const char* reset = *color != '\0' ? "\033[0m" : "";
        const std::string location = entry.origin.valid() ? entry.origin.format() + ": " : std::string{};
        std::println(out, "{}{}{} {}{}: {}", color, tag, reset, location, entry.path, entry.message);
      }

      if (errors > 0) {
        const char* c = colorErr ? "\033[31m" : "";
        const char* r = colorErr ? "\033[0m" : "";
        std::println(stderr);
        std::println(stderr, "{}✗ Config is invalid{} ({} error(s), {} warning(s))", c, r, errors, warnings);
        return 1;
      }
      const char* c = colorOut ? "\033[32m" : "";
      const char* r = colorOut ? "\033[0m" : "";
      if (warnings > 0) {
        std::println();
        std::println("{}✓ Config is valid{} ({} warning(s))", c, r, warnings);
      } else {
        std::println("{}✓ Config is valid{}", c, r);
      }
      return 0;
    }

    int runExport(int argc, char* argv[]) {
      auto parsed = cli::parseOrReport(
          cli::kConfigExportCmd, "aurora-shell config export",
          std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)}
      );
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      const std::string_view mode =
          parsed->positionals.empty() ? std::string_view{"merged"} : parsed->positionals.front();
      const auto credentials =
          aurora::config::credentialExportModeFromString(parsed->valueOr("--credentials", "keep"));
      if (!credentials) {
        std::println(stderr, "error: expected --credentials keep, omit, or blank");
        return 1;
      }

      const std::string configDir = FileUtils::configDir();
      std::string settingsPath;
      if (const std::string stateDir = FileUtils::stateDir(); !stateDir.empty()) {
        settingsPath = stateDir + "/settings.toml";
      }

      std::string error;
      std::string content;
      if (mode == "merged") {
        content = ConfigService::buildMergedUserConfigFromSources(configDir, settingsPath, &error, *credentials);
      } else if (mode == "full") {
        content = ConfigService::buildEffectiveConfigFromSources(configDir, settingsPath, &error, *credentials);
      } else {
        std::println(stderr, "error: expected merged or full");
        return 1;
      }

      if (!error.empty()) {
        std::println(stderr, "error: {}", error);
        return 1;
      }

      std::fputs(content.c_str(), stdout);
      return 0;
    }

  } // namespace

  int runCli(int argc, char* argv[]) {
    if (argc < 3 || std::strcmp(argv[2], "--help") == 0 || std::strcmp(argv[2], "-h") == 0) {
      std::print("{}", cli::renderHelp(cli::kConfigCmd, "aurora-shell config"));
      return argc < 3 ? 1 : 0;
    }

    if (std::strcmp(argv[2], "validate") == 0) {
      return runValidate(argc, argv);
    }
    if (std::strcmp(argv[2], "export") == 0) {
      return runExport(argc, argv);
    }
    if (std::strcmp(argv[2], "export-preset") == 0) {
      auto parsed = cli::parseOrReport(
          cli::kConfigExportPresetCmd, "aurora-shell config export-preset",
          std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)}
      );
      if (!parsed) return 1;
      if (parsed->helpRequested) return 0;
      const auto output = parsed->value("--output");
      if (output.empty()) { std::println(stderr, "error: --output is required"); return 1; }
      const auto credentials = aurora::config::credentialExportModeFromString(parsed->valueOr("--credentials", "omit"));
      if (!credentials) { std::println(stderr, "error: expected --credentials keep, omit, or blank"); return 1; }
      std::string settingsPath;
      if (const std::string stateDir = FileUtils::stateDir(); !stateDir.empty()) settingsPath = stateDir + "/settings.toml";
      const std::string_view mode = parsed->valueOr("--mode", "merged");
      std::vector<std::string> sections;
      for (const auto v : parsed->values("--section")) sections.emplace_back(v);
      aurora::config::PresetOpResult result;
      if (parsed->has("--bundle")) {
        std::filesystem::path outPath{std::string(output)};
        auto name = outPath.filename().string();
        if (!name.ends_with(".tar.gz") && !name.ends_with(".tgz")) {
          outPath = std::filesystem::path(outPath.string() + ".tar.gz");
        }
        result = aurora::config::PresetManager::exportBundle(
            FileUtils::configDir(), settingsPath, outPath,
            sections, *credentials, parsed->has("--sign"));
      } else {
        result = aurora::config::PresetManager::exportPreset(
            FileUtils::configDir(), settingsPath, std::filesystem::path(std::string(output)),
            mode == "full" ? aurora::config::PresetExportMode::Full : aurora::config::PresetExportMode::Merged,
            *credentials, sections, parsed->has("--sign"));
      }
      if (!result.ok) { std::println(stderr, "error: {}", result.message); return 1; }
      std::println("{}", result.message);
      return 0;
    }
    if (std::strcmp(argv[2], "import-preset") == 0) {
      auto parsed = cli::parseOrReport(
          cli::kConfigImportPresetCmd, "aurora-shell config import-preset",
          std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)}
      );
      if (!parsed) return 1;
      if (parsed->helpRequested) return 0;
      if (parsed->positionals.empty()) { std::println(stderr, "error: preset file or directory is required"); return 1; }
      const std::filesystem::path target(parsed->positionals.front());
      std::error_code ec;
      aurora::config::PresetOpResult result;
      const std::filesystem::path stateDir = std::filesystem::path(FileUtils::stateDir());
      const auto name = target.filename().string();
      const bool isArchive = name.ends_with(".tar.gz") || name.ends_with(".tgz");
      if (std::filesystem::is_directory(target, ec) || isArchive) {
        result = aurora::config::PresetManager::importBundle(FileUtils::configDir(), target, stateDir);
      } else {
        result = aurora::config::PresetManager::importPreset(FileUtils::configDir(), target, stateDir);
      }
      if (!result.ok) { std::println(stderr, "error: {}", result.message); return 1; }
      {
        ConfigService configService;
        bool changed = false;
        const auto clearTarget = (std::filesystem::is_directory(target, ec) || isArchive)
            ? aurora::config::PresetManager::presetPath(FileUtils::configDir())
            : target;
        (void)configService.clearOverridesForPreset(clearTarget, &changed);
      }
      std::println("{}", result.message);
      return 0;
    }
    if (std::strcmp(argv[2], "apply-preset") == 0) {
      auto parsed = cli::parseOrReport(
          cli::kConfigApplyPresetCmd, "aurora-shell config apply-preset",
          std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)}
      );
      if (!parsed) return 1;
      if (parsed->helpRequested) return 0;
      if (parsed->positionals.empty()) { std::println(stderr, "error: preset name is required"); return 1; }
      const std::filesystem::path stateDir = std::filesystem::path(FileUtils::stateDir());
      auto result = aurora::config::PresetManager::applyPreset(FileUtils::configDir(), parsed->positionals.front(), stateDir);
      if (!result.ok) { std::println(stderr, "error: {}", result.message); return 1; }
      {
        ConfigService configService;
        bool changed = false;
        (void)configService.clearOverridesForPreset(
            aurora::config::PresetManager::presetPath(FileUtils::configDir()), &changed
        );
      }
      std::println("{}", result.message);
      return 0;
    }
    if (std::strcmp(argv[2], "reset-preset") == 0) {
      auto parsed = cli::parseOrReport(
          cli::kConfigResetPresetCmd, "aurora-shell config reset-preset",
          std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)}
      );
      if (!parsed) return 1;
      if (parsed->helpRequested) return 0;
      auto result = aurora::config::PresetManager::resetPreset(FileUtils::configDir(), FileUtils::stateDir());
      if (!result.ok) { std::println(stderr, "error: {}", result.message); return 1; }
      std::println("{}", result.message);
      return 0;
    }
    if (std::strcmp(argv[2], "list-presets") == 0) {
      auto parsed = cli::parseOrReport(cli::kConfigListPresetsCmd, "aurora-shell config list-presets", std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)});
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      for (const auto& p : aurora::config::PresetManager::listBundledPresets()) {
        std::println("bundled  {}  {}", p.name, p.metadata.name);
      }
      for (const auto& p : aurora::config::PresetManager::listBundles(FileUtils::configDir())) {
        std::println("library  {}  {}", p.name, p.metadata.name);
      }
      return 0;
    }
    if (std::strcmp(argv[2], "list-lockscreen-looks") == 0) {
      auto parsed = cli::parseOrReport(
          cli::kConfigListLockscreenLooksCmd, "aurora-shell config list-lockscreen-looks",
          std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)}
      );
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      for (const auto& look : aurora::config::listLockscreenLooks()) {
        std::println("{:<8} {:<16} {}", look.user ? "user" : "bundled", look.id, look.name);
      }
      return 0;
    }
    if (std::strcmp(argv[2], "apply-lockscreen-look") == 0) {
      auto parsed = cli::parseOrReport(
          cli::kConfigApplyLockscreenLookCmd, "aurora-shell config apply-lockscreen-look",
          std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)}
      );
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      if (parsed->positionals.empty()) {
        std::println(stderr, "error: look id is required");
        return 1;
      }
      ConfigService configService;
      std::string error;
      if (!aurora::config::applyLockscreenLook(configService, parsed->positionals.front(), &error)) {
        std::println(stderr, "error: {}", error);
        return 1;
      }
      std::println("Applied lock screen look '{}'", parsed->positionals.front());
      return 0;
    }
    if (std::strcmp(argv[2], "current-lockscreen-look") == 0) {
      auto parsed = cli::parseOrReport(
          cli::kConfigCurrentLockscreenLookCmd, "aurora-shell config current-lockscreen-look",
          std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)}
      );
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      ConfigService configService;
      const std::string current = aurora::config::currentLockscreenLook(configService);
      if (current.empty()) {
        std::println("none");
      } else {
        std::println("{}", current);
      }
      return 0;
    }
    if (std::strcmp(argv[2], "reset-lockscreen-look") == 0) {
      auto parsed = cli::parseOrReport(
          cli::kConfigResetLockscreenLookCmd, "aurora-shell config reset-lockscreen-look",
          std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)}
      );
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      ConfigService configService;
      std::string error;
      if (!aurora::config::resetLockscreenLook(configService, &error)) {
        std::println(stderr, "error: {}", error);
        return 1;
      }
      std::println("Cleared lock screen look");
      return 0;
    }
    if (std::strcmp(argv[2], "save-lockscreen-look") == 0) {
      auto parsed = cli::parseOrReport(
          cli::kConfigSaveLockscreenLookCmd, "aurora-shell config save-lockscreen-look",
          std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)}
      );
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      if (parsed->positionals.empty()) {
        std::println(stderr, "error: look name is required");
        return 1;
      }
      ConfigService configService;
      const auto result = aurora::config::saveLockscreenLookFromCurrent(configService, parsed->positionals.front());
      if (!result.ok) {
        std::println(stderr, "error: {}", result.message);
        return 1;
      }
      if (!result.message.empty()) {
        std::println(stderr, "warning: {}", result.message);
      }
      std::println("Saved lock screen look '{}'", result.id);
      return 0;
    }
    if (std::strcmp(argv[2], "export-lockscreen-look") == 0) {
      auto parsed = cli::parseOrReport(
          cli::kConfigExportLockscreenLookCmd, "aurora-shell config export-lockscreen-look",
          std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)}
      );
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      if (parsed->positionals.size() < 2) {
        std::println(stderr, "error: look id and output path are required");
        return 1;
      }
      const auto result = aurora::config::exportLockscreenLook(
          parsed->positionals[0], std::filesystem::path(parsed->positionals[1])
      );
      if (!result.ok) {
        std::println(stderr, "error: {}", result.message);
        return 1;
      }
      std::println("Exported lock screen look '{}' to {}", result.id, result.path.string());
      return 0;
    }
    if (std::strcmp(argv[2], "import-lockscreen-look") == 0) {
      auto parsed = cli::parseOrReport(
          cli::kConfigImportLockscreenLookCmd, "aurora-shell config import-lockscreen-look",
          std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)}
      );
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      if (parsed->positionals.empty()) {
        std::println(stderr, "error: look archive is required");
        return 1;
      }
      const auto result = aurora::config::importLockscreenLook(std::filesystem::path(parsed->positionals.front()));
      if (!result.ok) {
        std::println(stderr, "error: {}", result.message);
        return 1;
      }
      std::println("Imported lock screen look '{}'", result.id);
      return 0;
    }
    if (std::strcmp(argv[2], "delete-lockscreen-look") == 0) {
      auto parsed = cli::parseOrReport(
          cli::kConfigDeleteLockscreenLookCmd, "aurora-shell config delete-lockscreen-look",
          std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)}
      );
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      if (parsed->positionals.empty()) {
        std::println(stderr, "error: look id is required");
        return 1;
      }
      ConfigService configService;
      const auto result = aurora::config::deleteLockscreenLook(configService, parsed->positionals.front());
      if (!result.ok) {
        std::println(stderr, "error: {}", result.message);
        return 1;
      }
      if (!result.message.empty()) {
        std::println(stderr, "warning: {}", result.message);
      }
      std::println("Deleted lock screen look '{}'", result.id);
      return 0;
    }
    if (std::strcmp(argv[2], "save-preset") == 0) {
      auto parsed = cli::parseOrReport(cli::kConfigSavePresetCmd, "aurora-shell config save-preset", std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)});
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      if (parsed->positionals.size() < 2) { std::println(stderr, "error: file and name are required"); return 1; }
      auto result = aurora::config::PresetManager::saveToLibrary(FileUtils::configDir(), parsed->positionals[0], parsed->positionals[1]);
      if (!result.ok) { std::println(stderr, "error: {}", result.message); return 1; }
      std::println("{}", result.message); return 0;
    }
    if (std::strcmp(argv[2], "backup-config") == 0) {
      auto parsed = cli::parseOrReport(cli::kConfigBackupPresetCmd, "aurora-shell config backup-config", std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)});
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      if (parsed->positionals.empty()) { std::println(stderr, "error: backup dir is required"); return 1; }
      auto result = aurora::config::PresetManager::backupConfig(FileUtils::configDir(), parsed->positionals.front(), FileUtils::stateDir());
      if (!result.ok) { std::println(stderr, "error: {}", result.message); return 1; }
      std::println("{}", result.message); return 0;
    }
    if (std::strcmp(argv[2], "restore-config") == 0) {
      auto parsed = cli::parseOrReport(cli::kConfigRestorePresetCmd, "aurora-shell config restore-config", std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)});
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      if (parsed->positionals.empty()) { std::println(stderr, "error: backup dir is required"); return 1; }
      auto result = aurora::config::PresetManager::restoreBackup(FileUtils::configDir(), parsed->positionals.front(), FileUtils::stateDir());
      if (!result.ok) { std::println(stderr, "error: {}", result.message); return 1; }
      std::println("{}", result.message); return 0;
    }
    if (std::strcmp(argv[2], "preview-preset") == 0) {
      auto parsed = cli::parseOrReport(cli::kConfigPresetPreviewCmd, "aurora-shell config preview-preset", std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)});
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      if (parsed->positionals.empty()) { std::println(stderr, "error: preset file is required"); return 1; }
      aurora::config::PresetPreview preview;
      auto result = aurora::config::PresetManager::previewPreset(FileUtils::configDir(), parsed->positionals.front(), preview);
      if (!result.ok) { std::println(stderr, "error: {}", result.message); return 1; }
      std::println("name: {}", preview.metadata.name);
      std::println("version: {}", preview.metadata.version);
      std::println("schema_version: {}", preview.schemaVersion);
      std::println("needs_migration: {}", preview.needsMigration ? "yes" : "no");
      std::println("sha256: {}", preview.metadata.sha256);
      std::print("sections:");
      for (const auto& section : preview.sections) std::print(" {}", section);
      std::println();
      for (const auto& warning : preview.warnings) std::println("warning: {}", warning);
      return 0;
    }
    if (std::strcmp(argv[2], "preset-keygen") == 0) {
      auto parsed = cli::parseOrReport(cli::kConfigPresetKeygenCmd, "aurora-shell config preset-keygen", std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)});
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      auto result = aurora::config::PresetManager::presetKeygen(FileUtils::configDir());
      if (!result.ok) { std::println(stderr, "error: {}", result.message); return 1; }
      std::println("{}", result.message); return 0;
    }
    if (std::strcmp(argv[2], "preset-sign") == 0) {
      auto parsed = cli::parseOrReport(cli::kConfigPresetSignCmd, "aurora-shell config preset-sign", std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)});
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      if (parsed->positionals.empty()) { std::println(stderr, "error: preset file is required"); return 1; }
      auto result = aurora::config::PresetManager::presetSignFile(FileUtils::configDir(), parsed->positionals.front());
      if (!result.ok) { std::println(stderr, "error: {}", result.message); return 1; }
      std::println("{}", result.message); return 0;
    }
    if (std::strcmp(argv[2], "preset-verify") == 0) {
      auto parsed = cli::parseOrReport(cli::kConfigPresetVerifyCmd, "aurora-shell config preset-verify", std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)});
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      if (parsed->positionals.empty()) { std::println(stderr, "error: preset file is required"); return 1; }
      auto result = aurora::config::PresetManager::presetVerifyFile(FileUtils::configDir(), parsed->positionals.front());
      if (!result.ok) { std::println(stderr, "error: {}", result.message); return 1; }
      std::println("{}", result.message);
      for (const auto& warning : result.warnings) std::println("warning: {}", warning);
      return 0;
    }
    if (std::strcmp(argv[2], "preset-trust-add") == 0 || std::strcmp(argv[2], "preset-trust-remove") == 0) {
      const bool add = std::strcmp(argv[2], "preset-trust-add") == 0;
      auto parsed = cli::parseOrReport(
          add ? cli::kConfigPresetTrustAddCmd : cli::kConfigPresetTrustRemoveCmd,
          add ? "aurora-shell config preset-trust-add" : "aurora-shell config preset-trust-remove",
          std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)}
      );
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      if (parsed->positionals.empty()) { std::println(stderr, "error: public key is required"); return 1; }
      auto result = add
          ? aurora::config::PresetManager::presetTrustAdd(FileUtils::configDir(), parsed->positionals.front())
          : aurora::config::PresetManager::presetTrustRemove(FileUtils::configDir(), parsed->positionals.front());
      if (!result.ok) { std::println(stderr, "error: {}", result.message); return 1; }
      std::println("{}", result.message); return 0;
    }
    if (std::strcmp(argv[2], "preset-trust-list") == 0) {
      auto parsed = cli::parseOrReport(cli::kConfigPresetTrustListCmd, "aurora-shell config preset-trust-list", std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)});
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      auto result = aurora::config::PresetManager::presetTrustList(FileUtils::configDir());
      if (!result.ok) { std::println(stderr, "error: {}", result.message); return 1; }
      std::println("{}", result.message); return 0;
    }
    if (std::strcmp(argv[2], "settings-count") == 0) {
      return runSettingsCount(argc, argv);
    }
    if (std::strcmp(argv[2], "replay-report") == 0) {
      auto parsed = cli::parseOrReport(
          cli::kConfigReplayReportCmd, "aurora-shell config replay-report",
          std::span<char* const>{argv + 3, static_cast<std::size_t>(argc - 3)}
      );
      if (!parsed) {
        return 1;
      }
      if (parsed->helpRequested) {
        return 0;
      }
      ReplayOptions options{
          .reportPath = parsed->positionals.front(),
          .targetDir = parsed->value("--target"),
          .flattened = parsed->has("--flattened"),
          .force = parsed->has("--force"),
      };
      return replayReport(options, argv[0]);
    }

    std::println(stderr, "error: unknown command: {}", argv[2]);
    std::println(stderr, "Run 'aurora-shell config --help' for usage.");
    return 1;
  }

} // namespace aurora::config
