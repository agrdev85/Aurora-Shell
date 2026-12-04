// [theme].mode is the app-facing mode: it is what the resolved callback carries to templates,
// the GTK color scheme, and theme_mode_changed hooks. [theme].shell_mode pins the palette
// Aurora itself renders with, without moving the app-facing mode.

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "net/http_client.h"
#include "tests/test_check.h"
#include "theme/theme_service.h"
#include "ui/palette.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <unistd.h>

namespace {

  struct Resolution {
    std::string appliedMode; // mode handed to the resolved callback
    std::string mode;        // ThemeService::resolvedMode()
    std::string shellMode;   // ThemeService::resolvedShellMode()
    bool shellLight = false; // ThemeService::isLightMode()
    Color surface;
  };

  Resolution resolve(const std::filesystem::path& overridesPath, std::string_view themeToml) {
    {
      std::ofstream out(overridesPath, std::ios::trunc);
      out << themeToml;
    }

    ConfigService config;
    HttpClient http;
    aurora::theme::ThemeService theme(config, http);

    Resolution result;
    theme.setResolvedCallback([&result](const aurora::theme::GeneratedPalette&, std::string_view mode) {
      result.appliedMode = std::string(mode);
    });
    theme.apply();
    for (auto& call : DeferredCall::takePending()) {
      call();
    }

    result.mode = std::string(theme.resolvedMode());
    result.shellMode = std::string(theme.resolvedShellMode());
    result.shellLight = theme.isLightMode();
    result.surface = palette.surface;
    return result;
  }

} // namespace

int main() {
  const std::filesystem::path root =
      std::filesystem::temp_directory_path() / ("aurora-theme-shell-mode-" + std::to_string(::getpid()));
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root / "config" / "aurora-shell");
  std::filesystem::create_directories(root / "state" / "aurora-shell");
  std::filesystem::create_directories(root / "data");
  ::setenv("AURORA_CONFIG_HOME", (root / "config").c_str(), 1);
  ::setenv("AURORA_STATE_HOME", (root / "state").c_str(), 1);
  ::setenv("AURORA_DATA_HOME", (root / "data").c_str(), 1);

  // ConfigService reads its persisted overrides from <state dir>/settings.toml, the same file
  // the settings GUI writes.
  const std::filesystem::path overrides = root / "state" / "aurora-shell" / "settings.toml";
  // follow: one mode drives Aurora and apps together.
  {
    const Resolution r = resolve(overrides, "[theme]\nmode = \"light\"\nshell_mode = \"follow\"\n");
    TEST_CHECK(r.mode == "light");
    TEST_CHECK(r.shellMode == "light");
    TEST_CHECK(r.shellLight);
    TEST_CHECK(r.appliedMode == "light");
  }

  // Pinned dark shell, light apps: only the shell palette is held back.
  {
    const Resolution r = resolve(overrides, "[theme]\nmode = \"light\"\nshell_mode = \"dark\"\n");
    TEST_CHECK(r.mode == "light");
    TEST_CHECK(r.shellMode == "dark");
    TEST_CHECK(!r.shellLight);
    TEST_CHECK(r.appliedMode == "light");
  }

  // The inverse pinning, so a light shell cannot leak into what apps are told.
  {
    const Resolution r = resolve(overrides, "[theme]\nmode = \"dark\"\nshell_mode = \"light\"\n");
    TEST_CHECK(r.mode == "dark");
    TEST_CHECK(r.shellMode == "light");
    TEST_CHECK(r.shellLight);
    TEST_CHECK(r.appliedMode == "dark");
  }

  // An unset shell_mode behaves like follow.
  {
    const Resolution r = resolve(overrides, "[theme]\nmode = \"dark\"\n");
    TEST_CHECK(r.mode == "dark");
    TEST_CHECK(r.shellMode == "dark");
    TEST_CHECK(!r.shellLight);
    TEST_CHECK(r.appliedMode == "dark");
  }

  // Legacy palette_edits are dark-mode overrides and must not pin the light shell.
  {
    const Resolution r = resolve(
        overrides, "[theme]\nmode = \"light\"\nsource = \"builtin\"\nbuiltin = \"Aurora\"\n"
                   "[theme.palette_edits]\nsurface = \"#1e1e2e\"\n"
    );
    TEST_CHECK(r.shellLight);
    TEST_CHECK(r.surface != hex("#1e1e2e"));
  }

  // Explicit light edits apply only to the light palette.
  {
    const Resolution r = resolve(
        overrides, "[theme]\nmode = \"light\"\nsource = \"builtin\"\nbuiltin = \"Aurora\"\n"
                   "[theme.palette_edits]\nsurface = \"#1e1e2e\"\n"
                   "[theme.palette_edits_light]\nsurface = \"#f5f5f5\"\n"
    );
    TEST_CHECK(r.surface == hex("#f5f5f5"));
  }

  // Dark edits apply to the dark shell, and light edits do not leak into it.
  {
    const Resolution dark = resolve(
        overrides, "[theme]\nmode = \"dark\"\nsource = \"builtin\"\nbuiltin = \"Aurora\"\n"
                   "[theme.palette_edits]\nsurface = \"#101010\"\n"
    );
    TEST_CHECK(dark.surface == hex("#101010"));

    const Resolution lightOnly = resolve(
        overrides, "[theme]\nmode = \"dark\"\nsource = \"builtin\"\nbuiltin = \"Aurora\"\n"
                   "[theme.palette_edits_light]\nsurface = \"#f5f5f5\"\n"
    );
    TEST_CHECK(lightOnly.surface != hex("#f5f5f5"));
  }

  std::filesystem::remove_all(root);
  return 0;
}
