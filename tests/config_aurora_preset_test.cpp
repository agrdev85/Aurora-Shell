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

  void checkPresetDefaultsAndUserWins() {
    const TestRoot root("aurora-preset-precedence");
    writeFile(root.userDir() / ".aurora-preset", R"(
[aurora_preset]
id = "demo"
name = "Demo"

[theme]
source = "builtin"
builtin = "Catppuccin Mocha"

[visual_pack.effect_overrides]
master_intensity = 0.5
glow_size = 1.1
)");
    writeFile(root.userDir() / "config.toml", R"(
[visual_pack.effect_overrides]
glow_size = 2.0
)");

    const ConfigService config;
    TEST_CHECK(config.config().theme.source == PaletteSource::Builtin);
    TEST_CHECK(config.config().theme.builtinPalette == "Catppuccin Mocha");
    TEST_CHECK(config.config().visualPack.effectOverrides.masterIntensity == 0.5F);
    TEST_CHECK(config.config().visualPack.effectOverrides.glowSize == 2.0F);
  }

  void checkSettingsSidecarWinsOverPreset() {
    const TestRoot root("aurora-preset-sidecar");
    writeFile(root.userDir() / ".aurora-preset", R"(
[theme]
source = "builtin"
builtin = "Catppuccin Mocha"

[visual_pack.effect_overrides]
glow_size = 1.1
)");
    writeFile(root.settingsPath(), R"(
[visual_pack.effect_overrides]
glow_size = 3.0
)");

    const ConfigService config;
    TEST_CHECK(config.config().visualPack.effectOverrides.glowSize == 3.0F);
  }

  void checkResetKeepsThemeMode() {
    const TestRoot root("aurora-preset-reset");
    writeFile(root.userDir() / ".aurora-preset", R"(
[theme]
source = "builtin"
builtin = "Catppuccin Mocha"
)");
    writeFile(root.settingsPath(), R"(
[theme]
mode = "light"
)");

    ConfigService config;
    TEST_CHECK(config.config().theme.mode == ThemeMode::Light);
    TEST_CHECK(config.config().theme.builtinPalette == "Catppuccin Mocha");
    std::filesystem::remove(root.userDir() / ".aurora-preset");
    config.forceReload();
    TEST_CHECK(config.config().theme.mode == ThemeMode::Light);
    TEST_CHECK(config.config().theme.builtinPalette == "Cristal-Neon");
  }

} // namespace


  void checkPresetImportRejectsTraversal() {
    const TestRoot root("aurora-preset-traversal");
    auto result = aurora::config::PresetManager::importPreset(root.userDir(), "../evil.toml");
    TEST_CHECK(!result.ok);
  }

  void checkPresetBackupRestore() {
    const TestRoot root("aurora-preset-backup");
    writeFile(root.userDir() / "theme.toml", "[theme]\nmode = \"dark\"\n");
    const auto backup = root.userDir() / "backups" / "b1";
    auto b = aurora::config::PresetManager::backupConfig(root.userDir(), backup);
    TEST_CHECK(b.ok);
    writeFile(root.userDir() / "theme.toml", "[theme]\nmode = \"light\"\n");
    auto r = aurora::config::PresetManager::restoreBackup(root.userDir(), backup);
    TEST_CHECK(r.ok);
    const auto restored = std::filesystem::exists(root.userDir() / "theme.toml");
    TEST_CHECK(restored);
  }

int main(int argc, char** argv) {
  TEST_CHECK(argc == 2);
  ::setenv("AURORA_ASSETS_DIR", argv[1], 1);
  checkPresetDefaultsAndUserWins();
  checkSettingsSidecarWinsOverPreset();
  checkResetKeepsThemeMode();
  checkPresetImportRejectsTraversal();
  checkPresetBackupRestore();
  {
    const TestRoot root("aurora-preset-import-size");
    const auto file = root.userDir() / "big.toml";
    std::ofstream out(file, std::ios::binary);
    out << "theme.mode = \"dark\"\n" << std::string(600 * 1024, 'a');
    out.close();
    auto result = aurora::config::PresetManager::importPreset(root.userDir(), file);
    TEST_CHECK(!result.ok);
  }
  return 0;
}

