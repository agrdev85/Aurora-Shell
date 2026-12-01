#include "cli/schema_msg.h"
#include "tests/test_check.h"
#include "theme/builtin_palettes.h"
#include "theme/scheme.h"

#include <algorithm>
#include <cstdlib>
#include <string_view>

namespace {

  const aurora::cli::Command& child(const aurora::cli::Command& command, std::string_view name) {
    const auto it = std::ranges::find(command.subcommands, name, &aurora::cli::Command::name);
    TEST_CHECK(it != command.subcommands.end());
    return *it;
  }

} // namespace

int main() {
  const aurora::cli::Command* colorSchemeSet = aurora::cli::findMsgCommand("color-scheme-set");
  TEST_CHECK(colorSchemeSet != nullptr);

  const auto& builtin = child(*colorSchemeSet, "builtin");
  TEST_CHECK(builtin.positionals.size() == 1);
  const auto palettes = aurora::theme::builtinPalettes();
  TEST_CHECK(builtin.positionals.front().choices.size() == palettes.size());
  for (std::size_t i = 0; i < palettes.size(); ++i) {
    TEST_CHECK(builtin.positionals.front().choices[i] == palettes[i].name);
  }

  const auto& wallpaper = child(*colorSchemeSet, "wallpaper");
  TEST_CHECK(wallpaper.positionals.size() == 1);
  TEST_CHECK(wallpaper.positionals.front().choices.size() == aurora::theme::kSchemeNames.size());
  for (std::size_t i = 0; i < aurora::theme::kSchemeNames.size(); ++i) {
    const std::string_view name = aurora::theme::kSchemeNames[i];
    TEST_CHECK(wallpaper.positionals.front().choices[i] == name);
    const auto parsed = aurora::theme::schemeFromString(name);
    TEST_CHECK(parsed.has_value());
    TEST_CHECK(aurora::theme::schemeToString(*parsed) == name);
  }

  return EXIT_SUCCESS;
}
