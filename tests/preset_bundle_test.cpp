#include "config/config_service.h"
#include "config/config_types.h"
#include "config/preset_manager.h"
#include "tests/test_check.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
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

    auto importRes = aurora::config::PresetManager::importBundle(root.userDir(), bundleDir, root.settingsPath().parent_path());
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

  void checkAutoBackupCreatedOnApply() {
    const TestRoot root("aurora-auto-backup");
    writeFile(root.userDir() / "theme.toml", "[theme]\nsource = \"builtin\"\nbuiltin = \"Cristal-Neon\"\n");
    const auto bundleDir = root.userDir() / "presets" / "bak-bundle";
    writeFile(bundleDir / "preset.toml", "[aurora_preset]\nid = \"bak-bundle\"\n[include]\nfiles = [\"theme.toml\"]\n");
    writeFile(bundleDir / "theme.toml", "[theme]\nsource = \"builtin\"\nbuiltin = \"Catppuccin Mocha\"\n");
    auto res = aurora::config::PresetManager::importBundle(root.userDir(), bundleDir, root.settingsPath().parent_path());
    TEST_CHECK(res.ok);
    std::error_code ec;
    bool found = false;
    for (const auto& it : std::filesystem::directory_iterator(root.userDir() / "presets" / "backups" / "auto", ec)) {
      if (it.is_directory(ec)) found = true;
    }
    TEST_CHECK(found);
  }

  void checkBundleRoundtripCustomPaletteAndWallpaper() {
    const TestRoot root("aurora-bundle-assets");
    writeFile(root.userDir() / "palettes" / "MyPalette.json", "{\"name\":\"MyPalette\",\"colors\":{}}\n");
    const auto wp = root.userDir() / "wall.png";
    writeFile(wp, "fakepng");
    writeFile(root.userDir() / "theme.toml",
              "[theme]\nsource = \"custom\"\ncustom_palette = \"MyPalette\"\n");
    writeFile(root.userDir() / "wallpaper.toml",
              "[wallpaper.default]\npath = \"" + wp.string() + "\"\nmode = \"fill\"\n"
              "[wallpaper.last]\npath = \"" + wp.string() + "\"\nmode = \"fill\"\n");

    const auto bundleDir = root.userDir() / "presets" / "asset-bundle";
    auto exportRes = aurora::config::PresetManager::exportBundle(
        root.userDir(), root.settingsPath(), bundleDir, {}, aurora::config::CredentialExportMode::Omit, false);
    TEST_CHECK(exportRes.ok);
    TEST_CHECK(std::filesystem::is_regular_file(bundleDir / "assets.toml"));
    TEST_CHECK(std::filesystem::is_regular_file(bundleDir / "assets" / "palettes" / "MyPalette.json"));
    TEST_CHECK(std::filesystem::is_regular_file(bundleDir / "assets" / "wallpaper" / "active.png"));

    // Import into a fresh config dir.
    const TestRoot target("aurora-bundle-assets-target");
    auto importRes = aurora::config::PresetManager::importBundle(target.userDir(), bundleDir, target.settingsPath().parent_path());
    TEST_CHECK(importRes.ok);
    TEST_CHECK(std::filesystem::is_regular_file(target.userDir() / "palettes" / "MyPalette.json"));
    const auto importedTheme = target.userDir() / "presets" / "asset-bundle" / "theme.toml";
    TEST_CHECK(std::filesystem::is_regular_file(importedTheme));
    std::ifstream in(importedTheme);
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    TEST_CHECK(content.find("MyPalette") != std::string::npos);
  }

  void checkSaveCurrentCapturesSettingsOverrides() {
    const TestRoot root("aurora-save-current-overrides");
    writeFile(root.userDir() / "theme.toml", "[theme]\nsource = \"builtin\"\nbuiltin = \"Cristal-Neon\"\n");
    writeFile(root.userDir() / "config.toml", "[bar.main]\nposition = \"top\"\nthickness = 34\n[control_center]\nwidth = 420\n");
    writeFile(
        root.settingsPath(),
        "[theme]\nsource = \"builtin\"\nbuiltin = \"Catppuccin Mocha\"\nmode = \"dark\"\n"
        "[bar.main]\nposition = \"bottom\"\nthickness = 48\nbackground_opacity = 0.77\n"
        "[control_center]\nwidth = 520\nshow_system_row = false\n"
        "[wallpaper.default]\npath = \"/tmp/wall-saved.jpg\"\n"
        "[[wallpaper.favorite]]\npath = \"/tmp/wall-saved.jpg\"\n"
    );

    const auto bundleDir = root.userDir() / "presets" / "saved-current";
    auto exportRes = aurora::config::PresetManager::exportBundle(
        root.userDir(), root.settingsPath(), bundleDir, {}, aurora::config::CredentialExportMode::Omit, false
    );
    TEST_CHECK(exportRes.ok);

    const TestRoot target("aurora-save-current-apply");
    auto importRes = aurora::config::PresetManager::importBundle(
        target.userDir(), bundleDir, target.settingsPath().parent_path()
    );
    TEST_CHECK(importRes.ok);

    ConfigService config;
    TEST_CHECK(config.config().theme.builtinPalette == "Catppuccin Mocha");
    TEST_CHECK(config.config().bars.size() == 1);
    TEST_CHECK(config.config().bars.front().position == "bottom");
    TEST_CHECK(config.config().bars.front().thickness == 48);
    TEST_CHECK(config.config().controlCenter.width == 520);
    TEST_CHECK(!config.config().controlCenter.showSystemRow);
    TEST_CHECK(config.defaultWallpaperPath() == "/tmp/wall-saved.jpg");
  }

  void checkBundlePreservesWallpaperState() {
    const TestRoot root("aurora-bundle-wallpaper");
    writeFile(
        root.settingsPath(),
        "[wallpaper]\nfill_mode = \"fit\"\ntransition_duration = 1200\n"
        "[wallpaper.default]\npath = \"/tmp/wall-a.jpg\"\n"
        "[wallpaper.last]\npath = \"/tmp/wall-b.jpg\"\n"
        "[wallpaper.monitors.DP-1]\npath = \"/tmp/wall-c.jpg\"\n"
        "[[wallpaper.favorite]]\npath = \"/tmp/wall-a.jpg\"\n"
    );
    const auto bundleDir = root.userDir() / "presets" / "wall-bundle";
    auto exportRes = aurora::config::PresetManager::exportBundle(
        root.userDir(), root.settingsPath(), bundleDir, {}, aurora::config::CredentialExportMode::Omit, false
    );
    TEST_CHECK(exportRes.ok);

    std::ifstream in(bundleDir / "wallpaper.toml");
    const std::string wallpaper((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    TEST_CHECK(wallpaper.find("/tmp/wall-a.jpg") != std::string::npos);
    TEST_CHECK(wallpaper.find("/tmp/wall-c.jpg") != std::string::npos);
    TEST_CHECK(wallpaper.find("favorite") != std::string::npos);

    const TestRoot target("aurora-bundle-wallpaper-apply");
    auto importRes = aurora::config::PresetManager::importBundle(target.userDir(), bundleDir, target.settingsPath().parent_path());
    TEST_CHECK(importRes.ok);
    ConfigService config;
    TEST_CHECK(config.defaultWallpaperPath() == "/tmp/wall-a.jpg");
    TEST_CHECK(config.lastWallpaperPath() == "/tmp/wall-b.jpg");
    TEST_CHECK(config.monitorWallpaperPaths().at("DP-1") == "/tmp/wall-c.jpg");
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
  checkBundlePreservesWallpaperState();
  checkSaveCurrentCapturesSettingsOverrides();
  checkAutoBackupCreatedOnApply();
  checkBundleRoundtripCustomPaletteAndWallpaper();
  return 0;
}
