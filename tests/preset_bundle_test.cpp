#include "config/config_service.h"
#include "config/config_types.h"
#include "config/preset_manager.h"
#include "tests/test_check.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <unistd.h>

namespace {

  class TestRoot {
  public:
    explicit TestRoot(const std::string_view name)
        : m_root(std::filesystem::temp_directory_path() / (std::string(name) + "-" + std::to_string(::getpid()))) {
      std::filesystem::remove_all(m_root);
      std::filesystem::create_directories(userDir());
      std::filesystem::create_directories(m_root / "state" / "aurora-shell");
      std::filesystem::create_directories(m_root / "data");
      ::setenv("AURORA_CONFIG_HOME", (m_root / "config").c_str(), 1);
      ::setenv("AURORA_STATE_HOME", (m_root / "state").c_str(), 1);
      ::setenv("AURORA_DATA_HOME", (m_root / "data").c_str(), 1);
      ::unsetenv("XDG_CONFIG_DIRS");
    }

    ~TestRoot() {
      ::unsetenv("AURORA_CONFIG_HOME");
      ::unsetenv("AURORA_STATE_HOME");
      ::unsetenv("AURORA_DATA_HOME");
      std::filesystem::remove_all(m_root);
    }

    [[nodiscard]] std::filesystem::path userDir() const { return m_root / "config" / "aurora-shell"; }
    [[nodiscard]] std::filesystem::path settingsPath() const { return m_root / "state" / "aurora-shell" / "settings.toml"; }

  private:
    std::filesystem::path m_root;
  };

  void writeFile(const std::filesystem::path& path, const std::string_view content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::trunc);
    out << content;
  }

  void checkBundleExportAndImport() {
    const TestRoot root("aurora-bundle-roundtrip");
    writeFile(root.userDir() / "theme.toml", "[theme]\nsource = \"builtin\"\nbuiltin = \"Catppuccin Mocha\"\n");
    writeFile(root.userDir() / "bar.toml", "[bar.default]\nposition = \"top\"\n");

    const auto bundleDir = root.userDir() / "presets" / "test-bundle";
    auto exportRes = aurora::config::PresetManager::exportBundle(
        root.userDir(), root.settingsPath(), bundleDir, {}, aurora::config::CredentialExportMode::Omit, false
    );
    TEST_CHECK(exportRes.ok);
    TEST_CHECK(std::filesystem::is_regular_file(bundleDir / "preset.toml"));
    TEST_CHECK(std::filesystem::is_regular_file(bundleDir / "theme.toml"));
    TEST_CHECK(std::filesystem::is_regular_file(bundleDir / "bar.toml"));

    auto importRes = aurora::config::PresetManager::importBundle(root.userDir(), bundleDir);
    TEST_CHECK(importRes.ok);

    const auto activePresetPath = root.userDir() / ".aurora-preset";
    TEST_CHECK(std::filesystem::is_regular_file(activePresetPath));

    const ConfigService config;
    TEST_CHECK(config.config().theme.builtinPalette == "Catppuccin Mocha");
  }

  void checkApplyClearsCoveredOverrides() {
    const TestRoot root("aurora-bundle-clear-overrides");
    const auto bundleDir = root.userDir() / "presets" / "override-bundle";
    writeFile(
        bundleDir / "preset.toml",
        "[aurora_preset]\nid = \"override-bundle\"\n[include]\nfiles = [\"theme.toml\", \"bar.toml\"]\n"
    );
    writeFile(bundleDir / "theme.toml", "[theme]\nsource = \"builtin\"\nbuiltin = \"Catppuccin Mocha\"\n");
    writeFile(bundleDir / "bar.toml", "[bar.main]\nthickness = 44\n");
    writeFile(
        root.settingsPath(),
        "[theme]\nbuiltin = \"Cristal-Neon\"\nmode = \"light\"\n[bar.main]\nthickness = 36\n"
    );

    auto importRes = aurora::config::PresetManager::importBundle(root.userDir(), bundleDir);
    TEST_CHECK(importRes.ok);

    ConfigService config;
    TEST_CHECK(config.config().theme.builtinPalette == "Cristal-Neon");

    bool changed = false;
    TEST_CHECK(config.clearOverridesForPreset(bundleDir, &changed));
    TEST_CHECK(changed);
    TEST_CHECK(config.config().theme.builtinPalette == "Catppuccin Mocha");
    TEST_CHECK(config.config().theme.mode == ThemeMode::Light);
  }

  void checkListBundles() {
    const TestRoot root("aurora-bundle-list");
    writeFile(root.userDir() / "presets" / "bundle1" / "preset.toml", "[aurora_preset]\nid = \"bundle1\"\n[include]\nfiles = [\"theme.toml\"]\n");
    writeFile(root.userDir() / "presets" / "bundle1" / "theme.toml", "[theme]\nbuiltin = \"Nord\"\n");
    writeFile(root.userDir() / "presets" / "single.toml", "[aurora_preset]\nid = \"single\"\n");

    auto bundles = aurora::config::PresetManager::listBundles(root.userDir());
    TEST_CHECK(bundles.size() >= 2);
  }

  void checkBundleRejectsTraversal() {
    const TestRoot root("aurora-bundle-traversal");
    const auto badBundle = root.userDir() / "presets" / "bad-bundle";
    std::filesystem::create_directories(badBundle);
    writeFile(badBundle / "preset.toml", "[aurora_preset]\nid = \"bad\"\n[include]\nfiles = [\"../../evil.toml\"]\n");

    auto result = aurora::config::PresetManager::importBundle(root.userDir(), badBundle);
    TEST_CHECK(!result.ok);
  }

} // namespace

int main(int argc, char** argv) {
  if (argc >= 2) {
    ::setenv("AURORA_ASSETS_DIR", argv[1], 1);
  }
  checkBundleExportAndImport();
  checkApplyClearsCoveredOverrides();
  checkListBundles();
  checkBundleRejectsTraversal();
  return 0;
}
