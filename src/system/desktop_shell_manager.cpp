#include "system/desktop_shell_manager.h"

#include "config/atomic_file.h"
#include "system/freedesktop_key_file.h"
#include "system/process.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

  struct LineRange {
    std::size_t begin = 0;
    std::size_t end = 0;
    bool found = false;
  };

  std::string_view trimView(std::string_view value) {
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())) != 0) {
      value.remove_prefix(1);
    }
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())) != 0) {
      value.remove_suffix(1);
    }
    return value;
  }

  std::string lowerAscii(std::string_view value) {
    std::string out;
    out.reserve(value.size());
    for (const char c : value) {
      out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
  }

  std::string indentOf(std::string_view line) {
    std::size_t count = 0;
    while (count < line.size() && (line[count] == ' ' || line[count] == '\t')) {
      ++count;
    }
    return std::string(line.substr(0, count));
  }

  std::vector<std::string> splitLines(std::string_view text) {
    std::vector<std::string> lines;
    std::istringstream stream{std::string(text)};
    std::string line;
    while (std::getline(stream, line)) {
      lines.push_back(line);
    }
    return lines;
  }

  std::string joinLines(const std::vector<std::string>& lines) {
    std::string out;
    for (const auto& line : lines) {
      out += line;
      out += '\n';
    }
    return out;
  }

  int braceDelta(std::string_view line) {
    int delta = 0;
    bool inString = false;
    bool escaped = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
      const char c = line[i];
      if (inString) {
        if (escaped) {
          escaped = false;
        } else if (c == '\\') {
          escaped = true;
        } else if (c == '"') {
          inString = false;
        }
        continue;
      }
      if (c == '"') {
        inString = true;
        continue;
      }
      if (c == '/' && i + 1 < line.size() && line[i + 1] == '/') {
        break;
      }
      if (c == '{') {
        ++delta;
      } else if (c == '}') {
        --delta;
      }
    }
    return delta;
  }

  bool isBlockHeader(std::string_view line, std::string_view name) {
    const std::string_view trimmed = trimView(line);
    if (!trimmed.starts_with(name)) {
      return false;
    }
    const std::string_view rest = trimmed.substr(name.size());
    if (!rest.empty() && std::isspace(static_cast<unsigned char>(rest.front())) == 0) {
      return false;
    }
    return rest.find('{') != std::string_view::npos;
  }

  bool isKeyLine(std::string_view line, std::string_view key) {
    const std::string_view trimmed = trimView(line);
    if (!trimmed.starts_with(key)) {
      return false;
    }
    if (trimmed.size() == key.size()) {
      return true;
    }
    const char next = trimmed[key.size()];
    return std::isspace(static_cast<unsigned char>(next)) != 0 || next == '=';
  }

  LineRange findBlock(
      const std::vector<std::string>& lines, std::string_view name, std::size_t from, std::size_t to
  ) {
    for (std::size_t i = from; i < to && i < lines.size(); ++i) {
      if (!isBlockHeader(lines[i], name)) {
        continue;
      }
      int depth = braceDelta(lines[i]);
      if (depth <= 0) {
        continue;
      }
      for (std::size_t j = i + 1; j < to && j < lines.size(); ++j) {
        depth += braceDelta(lines[j]);
        if (depth == 0) {
          return LineRange{.begin = i, .end = j, .found = true};
        }
      }
    }
    return {};
  }

  bool outputHeaderMatches(std::string_view line, const std::string& output) {
    if (!isBlockHeader(line, "output")) {
      return false;
    }
    const std::string needle = "\"" + output + "\"";
    return trimView(line).find(needle) != std::string_view::npos;
  }

  std::string kdlQuote(std::string_view value) {
    std::string out = "\"";
    for (const char c : value) {
      if (c == '\\' || c == '"') {
        out += '\\';
      }
      out += c;
    }
    out += '"';
    return out;
  }

  std::string extractQuoted(std::string_view line) {
    const std::size_t start = line.find('"');
    if (start == std::string_view::npos) {
      return {};
    }
    const std::size_t end = line.find('"', start + 1);
    if (end == std::string_view::npos) {
      return {};
    }
    return std::string(line.substr(start + 1, end - start - 1));
  }

  std::vector<std::string> splitCommaList(std::string_view value) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= value.size()) {
      const std::size_t comma = value.find(',', start);
      const std::string entry = std::string(trimView(value.substr(start, comma == std::string_view::npos
                                                                         ? std::string_view::npos
                                                                         : comma - start)));
      if (!entry.empty()) {
        out.push_back(entry);
      }
      if (comma == std::string_view::npos) {
        break;
      }
      start = comma + 1;
    }
    return out;
  }

  std::filesystem::path homePath() {
    if (const char* home = std::getenv("HOME")) {
      return std::filesystem::path(home);
    }
    return std::filesystem::path("/home/metatron");
  }

  std::filesystem::path xdgPath(const char* variable, const std::filesystem::path& fallback) {
    if (const char* value = std::getenv(variable)) {
      const std::filesystem::path candidate(value);
      if (candidate.is_absolute()) {
        return candidate;
      }
    }
    return fallback;
  }

  std::vector<std::filesystem::path> themeRoots(std::string_view category) {
    const auto dataHome = xdgPath("XDG_DATA_HOME", homePath() / ".local" / "share");
    if (category == "gtk") {
      return {"/usr/share/themes", "/usr/local/share/themes", homePath() / ".themes", dataHome / "themes"};
    }
    if (category == "qt") {
      return {
          "/usr/share/qt6ct/styles",
          "/usr/share/qt5ct/styles",
          "/usr/share/color-schemes",
          dataHome / "qt6ct" / "styles",
          dataHome / "qt5ct" / "styles",
          dataHome / "color-schemes",
      };
    }
    if (category == "icons" || category == "cursors") {
      return {"/usr/share/icons", "/usr/local/share/icons", homePath() / ".icons", dataHome / "icons"};
    }
    return {};
  }

  std::filesystem::path findThemePath(std::string_view category, const std::string& theme) {
    for (const auto& root : themeRoots(category)) {
      std::error_code ec;
      if (!std::filesystem::is_directory(root, ec)) {
        continue;
      }
      const auto candidate = root / theme;
      if (std::filesystem::exists(candidate, ec)) {
        return candidate;
      }
      for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
        const std::string name = entry.path().filename().string();
        if (entry.is_regular_file(ec) && entry.path().stem().string() == theme) {
          return entry.path();
        }
        if (entry.is_directory(ec) && name == theme) {
          return entry.path();
        }
      }
    }
    return {};
  }

  std::string svgDataUri(std::string_view svg) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out = "data:image/svg+xml,";
    for (const char raw : svg) {
      const auto c = static_cast<unsigned char>(raw);
      if (std::isalnum(c) != 0 || c == '-' || c == '_' || c == '.' || c == '~') {
        out += raw;
      } else {
        out += '%';
        out += kHex[c >> 4];
        out += kHex[c & 0x0F];
      }
    }
    return out;
  }

  std::string safeSvgColor(std::string_view raw, std::string_view fallback) {
    const auto value = trimView(raw);
    if (value.empty()) {
      return std::string(fallback);
    }
    if (value.front() == '#') {
      const bool hexOnly = std::all_of(value.begin() + 1, value.end(), [](unsigned char c) {
        return std::isxdigit(c) != 0;
      });
      if (hexOnly && (value.size() == 4 || value.size() == 5 || value.size() == 7 || value.size() == 9)) {
        return std::string(value);
      }
      return std::string(fallback);
    }
    if ((value.starts_with("rgb(") || value.starts_with("rgba(")) && value.ends_with(')')) {
      return std::string(value);
    }
    const bool named = std::all_of(value.begin(), value.end(), [](unsigned char c) {
      return std::isalpha(c) != 0;
    });
    if (named && value.size() <= 24) {
      return std::string(value);
    }
    return std::string(fallback);
  }

  std::map<std::string, std::string> readThemeCssColors(const std::filesystem::path& themePath) {
    std::map<std::string, std::string> colors;
    const std::filesystem::path files[]{
        themePath / "gtk-3.0" / "gtk.css",
        themePath / "gtk-4.0" / "gtk.css",
        themePath / "gtk-2.0" / "gtk.rc",
        themePath / "settings.ini",
    };
    for (const auto& file : files) {
      std::ifstream stream(file);
      if (!stream.good()) {
        continue;
      }
      std::string line;
      while (std::getline(stream, line)) {
        const auto trimmed = trimView(line);
        const std::string_view define = "@define-color ";
        if (!trimmed.starts_with(define)) {
          continue;
        }
        const auto rest = trimmed.substr(define.size());
        const auto split = rest.find_first_of(" \t");
        if (split == std::string_view::npos) {
          continue;
        }
        const std::string name(trimView(rest.substr(0, split)));
        const std::string value(trimView(rest.substr(split + 1)));
        if (!name.empty() && !value.empty()) {
          colors[name] = value;
        }
      }
    }
    return colors;
  }

  std::string themeCssColor(
      const std::map<std::string, std::string>& colors, std::string_view needle, std::string_view fallback
  ) {
    for (const auto& [name, value] : colors) {
      if (name.find(needle) != std::string::npos) {
        return safeSvgColor(value, fallback);
      }
    }
    return std::string(fallback);
  }

  std::string themeWindowSvg(std::string_view category, const std::string& theme) {
    const auto path = findThemePath(category, theme);
    const auto colors = readThemeCssColors(path);
    const std::size_t seed = std::hash<std::string>{}(theme);
    const std::string bg = themeCssColor(colors, "theme_bg_color", (seed & 1U) != 0 ? "#2b2b2b" : "#f6f5f4");
    const std::string base = themeCssColor(colors, "theme_base_color", (seed & 1U) != 0 ? "#1d1d1d" : "#ffffff");
    const std::string fg = themeCssColor(colors, "theme_fg_color", (seed & 1U) != 0 ? "#f2f2f2" : "#2c2c2c");
    const std::string accent = themeCssColor(colors, "theme_selected_bg_color", "#3daee9");
    const std::string border = themeCssColor(colors, "borders", (seed & 1U) != 0 ? "#444444" : "#c8c8c8");
    const std::string button = themeCssColor(colors, "theme_button_background_normal", base);
    return std::format(
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 64 40'>"
        "<rect width='64' height='40' rx='4' fill='{}'/>"
        "<rect x='0' y='0' width='64' height='8' rx='4' fill='{}'/>"
        "<circle cx='7' cy='4' r='2' fill='#ef5350'/>"
        "<circle cx='14' cy='4' r='2' fill='#ffca28'/>"
        "<circle cx='21' cy='4' r='2' fill='#66bb6a'/>"
        "<rect x='4' y='11' width='16' height='25' rx='2' fill='{}'/>"
        "<rect x='23' y='11' width='37' height='9' rx='2' fill='{}'/>"
        "<rect x='23' y='23' width='25' height='3' rx='1.5' fill='{}' opacity='0.7'/>"
        "<rect x='23' y='29' width='17' height='3' rx='1.5' fill='{}' opacity='0.35'/>"
        "<rect x='45' y='31' width='15' height='5' rx='2.5' fill='{}'/>"
        "<rect x='0.5' y='0.5' width='63' height='39' rx='4' fill='none' stroke='{}'/>"
        "</svg>",
        bg, bg, base, accent, fg, fg, accent, border
    );
  }

  std::vector<std::string> indexThemeDirectories(const std::filesystem::path& themePath) {
    std::vector<std::string> directories;
    std::ifstream stream(themePath / "index.theme");
    if (!stream.good()) {
      return directories;
    }
    std::string line;
    while (std::getline(stream, line)) {
      const auto trimmed = trimView(line);
      if (!trimmed.starts_with("Directories=")) {
        continue;
      }
      for (const auto& value : splitCommaList(trimmed.substr(std::string_view("Directories=").size()))) {
        const auto directory = trimView(value);
        if (!directory.empty()) {
          directories.emplace_back(directory);
        }
      }
      break;
    }
    return directories;
  }

  std::string iconPreviewFile(const std::string& theme) {
    static constexpr std::string_view kNames[]{
        "folder", "user-home", "document-open", "preferences-system", "system-file-manager",
        "applications-internet", "utilities-terminal", "accessories-text-editor", "firefox", "code",
    };
    for (const auto& root : themeRoots("icons")) {
      std::error_code ec;
      if (!std::filesystem::is_directory(root, ec)) {
        continue;
      }
      const auto themePath = root / theme;
      if (!std::filesystem::is_directory(themePath, ec)) {
        continue;
      }
      for (const auto& directory : indexThemeDirectories(themePath)) {
        for (const auto name : kNames) {
          for (const auto extension : {".svg", ".png"}) {
            const auto candidate = themePath / directory / (std::string(name) + std::string(extension));
            if (std::filesystem::is_regular_file(candidate, ec)) {
              return candidate.string();
            }
          }
        }
      }
      std::filesystem::recursive_directory_iterator it(themePath, ec);
      std::filesystem::recursive_directory_iterator end;
      for (; it != end; it.increment(ec)) {
        if (ec || !it->is_regular_file(ec)) {
          continue;
        }
        const auto stem = it->path().stem().string();
        const auto extension = it->path().extension().string();
        if ((extension != ".svg" && extension != ".png") || stem.empty()) {
          continue;
        }
        if (std::ranges::find(kNames, std::string_view(stem)) != std::ranges::end(kNames)) {
          return it->path().string();
        }
      }
    }
    return {};
  }

  std::string iconFallbackSvg(const std::string& theme) {
    const std::size_t seed = std::hash<std::string>{}(theme);
    const std::string accent = (seed % 3U) == 0 ? "#4f9d69" : ((seed % 3U) == 1 ? "#3daee9" : "#b07cdb");
    return std::format(
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 64 40'>"
        "<rect width='64' height='40' rx='4' fill='#f5f6f8'/>"
        "<path d='M8 12h17l4 5h27v15a3 3 0 0 1-3 3H11a3 3 0 0 1-3-3z' fill='{}'/>"
        "<path d='M8 17h48l-4 18H12z' fill='#ffffff' opacity='0.82'/>"
        "</svg>",
        accent
    );
  }

  std::string cursorPreviewSvg(const std::string& theme) {
    const std::size_t seed = std::hash<std::string>{}(theme);
    const std::string accent = (seed % 2U) == 0 ? "#1f2933" : "#263238";
    return std::format(
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 64 40'>"
        "<rect width='64' height='40' rx='4' fill='#eef3f8'/>"
        "<path d='M25 6l20 16-9 1 5 10-5 2-5-10-6 7z' fill='#ffffff' stroke='{}' stroke-width='2' "
        "stroke-linejoin='round'/>"
        "</svg>",
        accent
    );
  }

  bool pathExists(const std::filesystem::path& path) {
    std::error_code ec;
    return std::filesystem::exists(path, ec);
  }

  bool directoryHasVisibleEntry(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::is_directory(path, ec)) {
      return false;
    }
    for (const auto& entry : std::filesystem::directory_iterator(path, ec)) {
      const std::string name = entry.path().filename().string();
      if (!name.empty() && name.front() != '.') {
        return true;
      }
    }
    return false;
  }

  std::optional<std::string> iconThemeDirectories(const std::filesystem::path& path) {
    const auto parsed = freedesktop::parseKeyFile(path / "index.theme");
    if (!parsed) {
      return std::nullopt;
    }
    const auto value = parsed->file.value("Icon Theme", "Directories");
    if (!value.has_value() || value->empty()) {
      return std::nullopt;
    }
    return std::string(*value);
  }

  bool isGtkThemeDirectory(const std::filesystem::path& path) {
    return pathExists(path / "gtk-2.0") || pathExists(path / "gtk-3.0") || pathExists(path / "gtk-4.0")
        || pathExists(path / "gtk.css");
  }

  bool isIconThemeDirectory(const std::filesystem::path& path) {
    const std::string name = path.filename().string();
    if (name.empty() || name.front() == '.' || name == "hicolor" || name == "default") {
      return false;
    }
    const auto directories = iconThemeDirectories(path);
    if (!directories.has_value()) {
      return false;
    }
    for (const auto& directory : splitCommaList(*directories)) {
      if (pathExists(path / directory)) {
        return true;
      }
    }
    return false;
  }

  bool isCursorThemeDirectory(const std::filesystem::path& path) {
    const auto directories = iconThemeDirectories(path);
    if (directories.has_value()) {
      for (const auto& directory : splitCommaList(*directories)) {
        if (directory != "cursors") {
          return false;
        }
      }
    }
    return directoryHasVisibleEntry(path / "cursors");
  }

  std::string sanitizeIniValue(std::string_view value) {
    std::string out;
    for (char c : value) {
      if (c == '\n' || c == '\r') {
        out += '_';
      } else {
        out += c;
      }
    }
    return out;
  }

  std::string normalizeNiriChord(std::string_view chord) {
    std::string out;
    std::size_t start = 0;
    while (start <= chord.size()) {
      const std::size_t end = chord.find('+', start);
      std::string token(trimView(chord.substr(start, end == std::string_view::npos
                                                      ? std::string_view::npos
                                                      : end - start)));
      if (!token.empty()) {
        std::string lowered;
        lowered.reserve(token.size());
        for (const char c : token) {
          lowered += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (lowered == "super" || lowered == "meta" || lowered == "mod4" || lowered == "win"
            || lowered == "windows" || lowered == "logo" || lowered == "primary") {
          token = "Mod";
        } else if (lowered == "control" || lowered == "ctrl") {
          token = "Ctrl";
        }
        if (token.size() == 1 && std::isalpha(static_cast<unsigned char>(token.front())) != 0) {
          token[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(token[0])));
        }
        if (!out.empty()) {
          out += '+';
        }
        out += token;
      }
      if (end == std::string_view::npos) {
        break;
      }
      start = end + 1;
    }
    return out;
  }

  void ensureParentDirectory(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
  }

  bool writeIniFile(const std::filesystem::path& path, const std::string& contents) {
    ensureParentDirectory(path);
    return writeTextFileAtomic(path, contents);
  }

  std::optional<std::string> readTextFileIfExists(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || ec) {
      return std::nullopt;
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
      return std::nullopt;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
  }

  bool mergeIniFile(const std::filesystem::path& path, const std::map<std::string, std::string>& updates) {
    if (updates.empty()) {
      return true;
    }
    std::vector<std::string> lines = splitLines(readTextFileIfExists(path).value_or(""));
    std::string section;
    std::set<std::string> seen;
    std::size_t insertAt = lines.size();
    for (std::size_t i = 0; i < lines.size(); ++i) {
      const std::string_view trimmed = trimView(lines[i]);
      if (trimmed.starts_with('[') && trimmed.ends_with(']')) {
        section = std::string(trimmed.substr(1, trimmed.size() - 2));
        if (section == "Settings") {
          insertAt = i + 1;
        }
        continue;
      }
      if (section != "Settings") {
        continue;
      }
      const std::size_t equals = trimmed.find('=');
      if (equals == std::string_view::npos) {
        continue;
      }
      const std::string key = std::string(trimView(trimmed.substr(0, equals)));
      const auto update = updates.find(key);
      if (update == updates.end()) {
        continue;
      }
      if (seen.contains(key)) {
        lines[i].clear();
        continue;
      }
      seen.insert(key);
      lines[i] = update->second.empty() ? std::string{} : key + "=" + update->second;
    }
    std::vector<std::string> missing;
    for (const auto& [key, value] : updates) {
      if (!seen.contains(key) && !value.empty()) {
        missing.push_back(key + "=" + value);
      }
    }
    if (!missing.empty()) {
      if (insertAt >= lines.size()) {
        if (section != "Settings") {
          lines.push_back("[Settings]");
        }
        lines.insert(lines.end(), missing.begin(), missing.end());
      } else {
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(insertAt), missing.begin(), missing.end());
      }
    }
    std::vector<std::string> compacted;
    compacted.reserve(lines.size());
    for (const std::string& line : lines) {
      if (!line.empty() || compacted.empty() || !compacted.back().empty()) {
        compacted.push_back(line);
      }
    }
    while (!compacted.empty() && compacted.back().empty()) {
      compacted.pop_back();
    }
    return writeIniFile(path, joinLines(compacted));
  }

  bool mergeXSettingsFile(const std::filesystem::path& path, const std::map<std::string, std::string>& updates) {
    if (!std::filesystem::exists(path) || updates.empty()) {
      return true;
    }
    std::vector<std::string> lines = splitLines(readTextFileIfExists(path).value_or(""));
    std::set<std::string> seen;
    for (std::string& line : lines) {
      const std::string_view trimmed = trimView(line);
      const std::size_t space = trimmed.find_first_of(" \t");
      if (space == std::string_view::npos) {
        continue;
      }
      const std::string key = std::string(trimmed.substr(0, space));
      const auto update = updates.find(key);
      if (update == updates.end()) {
        continue;
      }
      if (seen.contains(key)) {
        line.clear();
        continue;
      }
      seen.insert(key);
      line = update->second.empty() ? std::string{} : key + " \"" + sanitizeIniValue(update->second) + "\"";
    }
    std::vector<std::string> missing;
    for (const auto& [key, value] : updates) {
      if (!seen.contains(key) && !value.empty()) {
        missing.push_back(key + " \"" + sanitizeIniValue(value) + "\"");
      }
    }
    lines.insert(lines.end(), missing.begin(), missing.end());
    std::vector<std::string> compacted;
    compacted.reserve(lines.size());
    for (const std::string& line : lines) {
      if (!line.empty() || compacted.empty() || !compacted.back().empty()) {
        compacted.push_back(line);
      }
    }
    while (!compacted.empty() && compacted.back().empty()) {
      compacted.pop_back();
    }
    return writeIniFile(path, joinLines(compacted));
  }

  bool gsettingsKeyAvailable(std::string_view schema, std::string_view key) {
    if (!process::commandExists("gsettings")) {
      return false;
    }
    const auto schemas = process::runSync({"gsettings", "list-schemas"});
    if (!schemas || schemas.out.find(std::string(schema)) == std::string::npos) {
      return false;
    }
    const auto keys = process::runSync({"gsettings", "list-keys", std::string(schema)});
    return keys && keys.out.find(std::string(key)) != std::string::npos;
  }

  bool setGsettings(std::string_view schema, std::string_view key, const std::string& value) {
    if (!gsettingsKeyAvailable(schema, key)) {
      return true;
    }
    return static_cast<bool>(process::runSync(
        {"gsettings", "set", std::string(schema), std::string(key), value}
    ));
  }

  bool resetGsettings(std::string_view schema, std::string_view key) {
    if (!gsettingsKeyAvailable(schema, key)) {
      return true;
    }
    return static_cast<bool>(process::runSync({"gsettings", "reset", std::string(schema), std::string(key)}));
  }

  std::string colorSchemeSetting(std::string_view mode) {
    return mode == "light" ? "prefer-light" : "prefer-dark";
  }

  std::vector<std::string> niriOutputSection(const std::string& output) {
    std::vector<std::string> section;
    if (!process::commandExists("niri")) {
      return section;
    }
    const auto result = process::runSync({"niri", "msg", "outputs"});
    if (!result) {
      return section;
    }
    const std::string needle = "(" + output + ")";
    bool inside = false;
    for (const std::string& raw : splitLines(result.out)) {
      const std::string_view line = trimView(raw);
      if (line.starts_with("Output ")) {
        if (inside) {
          break;
        }
        inside = line.find(needle) != std::string_view::npos;
        continue;
      }
      if (inside) {
        section.push_back(raw);
      }
    }
    return section;
  }

  std::string valueAfterMarker(std::string_view line, std::string_view marker) {
    const std::size_t pos = line.find(marker);
    if (pos == std::string_view::npos) {
      return {};
    }
    return std::string(trimView(line.substr(pos + marker.size())));
  }

  std::string replaceText(std::string value, std::string_view from, std::string_view to);

  std::string normalizeModeValue(std::string value) {
    value = replaceText(value, " @ ", "@");
    value = replaceText(value, "@ ", "@");
    value = replaceText(value, " @", "@");
    value = replaceText(value, " Hz", "");
    value = replaceText(value, "Hz", "");
    const std::size_t pos = value.find(' ');
    if (pos != std::string::npos) {
      value.resize(pos);
    }
    return value;
  }

  std::string replaceText(std::string value, std::string_view from, std::string_view to) {
    if (from.empty()) {
      return value;
    }
    std::size_t pos = 0;
    while ((pos = value.find(from, pos)) != std::string::npos) {
      value.replace(pos, from.size(), to);
      pos += to.size();
    }
    return value;
  }

}

DesktopShellManager& DesktopShellManager::instance() {
  static DesktopShellManager manager;
  return manager;
}

bool DesktopShellManager::toolAvailable(std::string_view tool) const {
  const std::string name(tool);
  return process::commandExists(name.c_str());
}

std::filesystem::path DesktopShellManager::niriConfigPath() const {
  return xdgPath("XDG_CONFIG_HOME", homePath() / ".config") / "niri" / "config.kdl";
}

std::string DesktopShellManager::readNiriConfig() const {
  const auto path = niriConfigPath();
  std::ifstream file(path);
  if (!file) {
    return {};
  }
  std::ostringstream contents;
  contents << file.rdbuf();
  return contents.str();
}

bool DesktopShellManager::writeNiriConfig(const std::string& contents) const {
  const auto path = niriConfigPath();
  ensureParentDirectory(path);
  return writeTextFileAtomic(path, contents);
}

bool DesktopShellManager::reloadNiri() const {
  if (!toolAvailable("niri")) {
    return false;
  }
  return static_cast<bool>(process::runSync({"niri", "msg", "action", "load-config-file", "--path", niriConfigPath().string()}));
}

std::vector<XkbLayoutOption> DesktopShellManager::availableXkbLayouts() const {
  std::vector<XkbLayoutOption> options;
  const std::vector<std::filesystem::path> candidates{
      "/usr/share/X11/xkb/rules/evdev.lst", "/usr/share/X11/xkb/rules/base.lst"};
  std::ifstream file;
  for (const auto& candidate : candidates) {
    file.open(candidate);
    if (file) {
      break;
    }
  }
  if (!file) {
    return options;
  }
  enum class Section { None, Layout, Variant };
  Section section = Section::None;
  std::set<std::string> seenLayouts;
  std::set<std::string> seenVariants;
  std::string line;
  while (std::getline(file, line)) {
    const std::string_view trimmed = trimView(line);
    if (trimmed.starts_with('!')) {
      if (trimmed.find("layout") != std::string_view::npos) {
        section = Section::Layout;
      } else if (trimmed.find("variant") != std::string_view::npos) {
        section = Section::Variant;
      } else {
        section = Section::None;
      }
      continue;
    }
    if (section == Section::None || trimmed.empty()) {
      continue;
    }
    std::istringstream parts{std::string(trimmed)};
    std::string first;
    std::string second;
    std::string rest;
    parts >> first;
    if (section == Section::Layout) {
      std::getline(parts, rest);
      const std::string value = first;
      if (value.empty() || !seenLayouts.insert(value).second) {
        continue;
      }
      options.push_back(XkbLayoutOption{
          .value = value,
          .label = std::string(trimView(rest)).empty() ? value : std::string(trimView(rest)),
          .variant = {},
      });
    } else {
      parts >> second;
      std::getline(parts, rest);
      if (second.empty() || !seenVariants.insert(second).second) {
        continue;
      }
      options.push_back(XkbLayoutOption{
          .value = second,
          .label = std::string(trimView(rest)).empty() ? second : std::string(trimView(rest)),
          .variant = first,
      });
    }
  }
  std::sort(options.begin(), options.end(), [](const XkbLayoutOption& a, const XkbLayoutOption& b) {
    if (a.value == b.value) {
      return a.variant < b.variant;
    }
    return a.value < b.value;
  });
  return options;
}

std::vector<std::string> DesktopShellManager::configuredXkbLayouts() const {
  const std::string contents = readNiriConfig();
  if (contents.empty()) {
    return {};
  }
  const auto lines = splitLines(contents);
  const auto input = findBlock(lines, "input", 0, lines.size());
  if (!input.found) {
    return {};
  }
  const auto keyboard = findBlock(lines, "keyboard", input.begin + 1, input.end);
  if (!keyboard.found) {
    return {};
  }
  const auto xkb = findBlock(lines, "xkb", keyboard.begin + 1, keyboard.end);
  if (!xkb.found) {
    return {};
  }
  for (std::size_t i = xkb.begin + 1; i < xkb.end; ++i) {
    if (isKeyLine(lines[i], "layout")) {
      return splitCommaList(extractQuoted(lines[i]));
    }
  }
  return {};
}

std::string DesktopShellManager::configuredXkbSwitchKey() const {
  const std::string contents = readNiriConfig();
  if (contents.empty()) {
    return {};
  }
  const auto lines = splitLines(contents);
  const auto input = findBlock(lines, "input", 0, lines.size());
  if (!input.found) {
    return {};
  }
  const auto keyboard = findBlock(lines, "keyboard", input.begin + 1, input.end);
  if (!keyboard.found) {
    return {};
  }
  const auto xkb = findBlock(lines, "xkb", keyboard.begin + 1, keyboard.end);
  if (!xkb.found) {
    return {};
  }
  for (std::size_t i = xkb.begin + 1; i < xkb.end; ++i) {
    if (isKeyLine(lines[i], "options")) {
      return extractQuoted(lines[i]);
    }
  }
  return {};
}

bool DesktopShellManager::applyXkbLayouts(
    const std::vector<std::string>& layouts, const std::string& switchKey
) const {
  std::vector<std::string> lines = splitLines(readNiriConfig());
  std::string joined;
  for (const auto& layout : layouts) {
    if (layout.empty()) {
      continue;
    }
    if (!joined.empty()) {
      joined += ',';
    }
    joined += layout;
  }
  if (joined.empty()) {
    return false;
  }

  const auto input = findBlock(lines, "input", 0, lines.size());
  if (!input.found) {
    std::vector<std::string> out;
    std::size_t insertAt = lines.size();
    for (std::size_t i = 0; i < lines.size(); ++i) {
      if (isBlockHeader(lines[i], "binds")) {
        insertAt = i;
        break;
      }
    }
    out.insert(out.end(), lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(insertAt));
    out.push_back("input {");
    out.push_back("    keyboard {");
    out.push_back("        xkb {");
    out.push_back("            layout " + kdlQuote(joined));
    if (!switchKey.empty()) {
      out.push_back("            options " + kdlQuote(switchKey));
    }
    out.push_back("        }");
    out.push_back("    }");
    out.push_back("}");
    out.insert(out.end(), lines.begin() + static_cast<std::ptrdiff_t>(insertAt), lines.end());
    lines = std::move(out);
  } else {
    auto keyboard = findBlock(lines, "keyboard", input.begin + 1, input.end);
    if (!keyboard.found) {
      const std::string indent = indentOf(lines[input.end]) + "    ";
      std::vector<std::string> out;
      out.insert(out.end(), lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(input.end));
      out.push_back(indent + "keyboard {");
      out.push_back(indent + "    xkb {");
      out.push_back(indent + "        layout " + kdlQuote(joined));
      if (!switchKey.empty()) {
        out.push_back(indent + "        options " + kdlQuote(switchKey));
      }
      out.push_back(indent + "    }");
      out.push_back(indent + "}");
      out.insert(out.end(), lines.begin() + static_cast<std::ptrdiff_t>(input.end), lines.end());
      lines = std::move(out);
    } else {
      auto xkb = findBlock(lines, "xkb", keyboard.begin + 1, keyboard.end);
      if (!xkb.found) {
        const std::string indent = indentOf(lines[keyboard.end]) + "    ";
        std::vector<std::string> out;
        out.insert(out.end(), lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(keyboard.end));
        out.push_back(indent + "xkb {");
        out.push_back(indent + "    layout " + kdlQuote(joined));
        if (!switchKey.empty()) {
          out.push_back(indent + "    options " + kdlQuote(switchKey));
        }
        out.push_back(indent + "}");
        out.insert(out.end(), lines.begin() + static_cast<std::ptrdiff_t>(keyboard.end), lines.end());
        lines = std::move(out);
      } else {
        const std::string indent = indentOf(lines[xkb.begin]) + "    ";
        std::vector<std::string> out;
        out.insert(out.end(), lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(xkb.begin + 1));
        out.push_back(indent + "layout " + kdlQuote(joined));
        if (!switchKey.empty()) {
          out.push_back(indent + "options " + kdlQuote(switchKey));
        }
        for (std::size_t i = xkb.begin + 1; i < xkb.end; ++i) {
          if (isKeyLine(lines[i], "layout") || isKeyLine(lines[i], "options")) {
            continue;
          }
          out.push_back(lines[i]);
        }
        out.insert(out.end(), lines.begin() + static_cast<std::ptrdiff_t>(xkb.end), lines.end());
        lines = std::move(out);
      }
    }
  }

  if (!writeNiriConfig(joinLines(lines))) {
    return false;
  }
  return reloadNiri();
}

std::vector<std::string> DesktopShellManager::availableThemeNames(std::string_view category) const {
  const auto roots = themeRoots(category);
  std::set<std::string> names;
  for (const auto& root : roots) {
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec)) {
      continue;
    }
    for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
      if (entry.is_directory(ec)) {
        bool accepted = false;
        if (category == "gtk") {
          accepted = isGtkThemeDirectory(entry.path());
        } else if (category == "icons") {
          accepted = isIconThemeDirectory(entry.path());
        } else if (category == "cursors") {
          accepted = isCursorThemeDirectory(entry.path());
        }
        if (accepted) {
          names.insert(entry.path().filename().string());
        }
        continue;
      }
      if (category == "qt" && entry.is_regular_file(ec)) {
        const auto extension = entry.path().extension().string();
        if (extension == ".theme" || extension == ".conf") {
          names.insert(entry.path().stem().string());
        }
      }
    }
  }
  if (category == "qt") {
    if (toolAvailable("qt6ct")) {
      names.insert("qt6ct");
    }
    if (toolAvailable("qt5ct")) {
      names.insert("qt5ct");
    }
  }
  return std::vector<std::string>(names.begin(), names.end());
}

std::string DesktopShellManager::themePreviewSource(std::string_view category, const std::string& theme) const {
  if (theme.empty()) {
    return {};
  }
  if (category == "icons") {
    const auto file = iconPreviewFile(theme);
    return file.empty() ? svgDataUri(iconFallbackSvg(theme)) : file;
  }
  if (category == "cursors") {
    return svgDataUri(cursorPreviewSvg(theme));
  }
  if (category == "gtk" || category == "qt") {
    return svgDataUri(themeWindowSvg(category, theme));
  }
  return {};
}

bool DesktopShellManager::applyGtkAppearance(
    const std::string& gtkTheme, const std::string& iconTheme, const std::string& cursorTheme,
    std::string_view colorScheme
) const {
  bool ok = true;
  constexpr std::string_view schema = "org.gnome.desktop.interface";
  auto applyKey = [&ok, schema](std::string_view key, const std::string& value) {
    if (value.empty()) {
      ok = resetGsettings(schema, key) && ok;
    } else {
      ok = setGsettings(schema, key, value) && ok;
    }
  };
  applyKey("gtk-theme", gtkTheme);
  applyKey("icon-theme", iconTheme);
  applyKey("cursor-theme", cursorTheme);
  if (!colorScheme.empty()) {
    applyKey("color-scheme", colorSchemeSetting(colorScheme));
  }

  const std::map<std::string, std::string> gtkUpdates{
      {"gtk-theme-name", sanitizeIniValue(gtkTheme)},
      {"gtk-icon-theme-name", sanitizeIniValue(iconTheme)},
      {"gtk-cursor-theme-name", sanitizeIniValue(cursorTheme)},
  };
  const auto configHome = xdgPath("XDG_CONFIG_HOME", homePath() / ".config");
  ok = mergeIniFile(configHome / "gtk-3.0" / "settings.ini", gtkUpdates) && ok;
  ok = mergeIniFile(configHome / "gtk-4.0" / "settings.ini", gtkUpdates) && ok;

  const std::map<std::string, std::string> xSettingsUpdates{
      {"Net/ThemeName", sanitizeIniValue(gtkTheme)},
      {"Net/IconThemeName", sanitizeIniValue(iconTheme)},
      {"Net/CursorThemeName", sanitizeIniValue(cursorTheme)},
  };
  ok = mergeXSettingsFile(configHome / "xsettingsd" / "xsettingsd.conf", xSettingsUpdates) && ok;

  m_lastError = ok ? std::string{} : "No se pudo aplicar el tema GTK";
  return ok;
}

bool DesktopShellManager::applyNiriCursorTheme(const std::string& cursorTheme) const {
  if (cursorTheme.empty()) {
    return true;
  }
  bool ok = true;
  const std::string envValue = sanitizeIniValue(cursorTheme);
  const auto configHome = xdgPath("XDG_CONFIG_HOME", homePath() / ".config");
  ok = writeIniFile(
           configHome / "environment.d" / "aurora-cursor.conf",
           "[Environment]\nXCURSOR_THEME=" + envValue + "\n"
       ) && ok;
  if (toolAvailable("systemctl")) {
    ok = static_cast<bool>(process::runSync(
             {"systemctl", "--user", "set-environment", "XCURSOR_THEME=" + envValue}
         )) && ok;
  }

  std::vector<std::string> lines = splitLines(readNiriConfig());
  const auto cursor = findBlock(lines, "cursor", 0, lines.size());
  std::vector<std::string> out;
  constexpr std::string_view key = "xcursor-theme";
  if (!cursor.found) {
    std::size_t insertAt = lines.size();
    for (std::size_t i = 0; i < lines.size(); ++i) {
      if (isBlockHeader(lines[i], "binds")) {
        insertAt = i;
        break;
      }
    }
    out.insert(out.end(), lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(insertAt));
    out.push_back("cursor {");
    out.push_back("    " + std::string(key) + " " + kdlQuote(cursorTheme));
    out.push_back("}");
    out.insert(out.end(), lines.begin() + static_cast<std::ptrdiff_t>(insertAt), lines.end());
  } else {
    const std::string indent = indentOf(lines[cursor.begin]) + "    ";
    out.insert(out.end(), lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(cursor.begin + 1));
    out.push_back(indent + std::string(key) + " " + kdlQuote(cursorTheme));
    for (std::size_t i = cursor.begin + 1; i < cursor.end; ++i) {
      if (isKeyLine(lines[i], key)) {
        continue;
      }
      out.push_back(lines[i]);
    }
    out.insert(out.end(), lines.begin() + static_cast<std::ptrdiff_t>(cursor.end), lines.end());
  }
  ok = writeNiriConfig(joinLines(out)) && ok;
  ok = reloadNiri() && ok;
  m_lastError = ok ? std::string{} : "No se pudo aplicar el tema de cursor";
  return ok;
}

bool DesktopShellManager::applyNiriBinds(const std::unordered_map<std::string, std::string>& binds) const {
  constexpr std::string_view beginMarker = "aurora-shell:binds-begin";
  constexpr std::string_view endMarker = "aurora-shell:binds-end";
  const auto isMarker = [](std::string_view line, std::string_view marker) {
    return trimView(line) == std::string("// ") + std::string(marker);
  };

  std::map<std::string, std::string> sorted;
  std::unordered_set<std::string> managedKeys;
  for (const auto& [chord, command] : binds) {
    const std::string normalized = normalizeNiriChord(chord);
    const std::string value(trimView(command));
    if (!normalized.empty() && !value.empty()) {
      sorted[normalized] = value;
      managedKeys.insert(lowerAscii(normalized));
    }
  }

  std::vector<std::string> managed;
  managed.reserve(sorted.size());
  for (const auto& [chord, command] : sorted) {
    managed.push_back(chord + " { spawn-sh " + kdlQuote(command) + "; }");
  }

  const auto bindChordKey = [&](std::string_view line) {
    const std::string_view trimmed = trimView(line);
    if (trimmed.empty() || trimmed.starts_with("//")) {
      return std::string{};
    }
    const std::size_t brace = trimmed.find('{');
    if (brace == std::string_view::npos) {
      return std::string{};
    }
    return lowerAscii(normalizeNiriChord(trimmed.substr(0, brace)));
  };

  const std::vector<std::string> lines = splitLines(readNiriConfig());
  const auto block = findBlock(lines, "binds", 0, lines.size());

  std::size_t firstBegin = lines.size();
  std::size_t lastEnd = lines.size();
  for (std::size_t i = 0; i < lines.size(); ++i) {
    if (isMarker(lines[i], beginMarker)) {
      firstBegin = std::min(firstBegin, i);
    }
    if (isMarker(lines[i], endMarker)) {
      lastEnd = i;
    }
  }

  const auto emitBlock = [&](std::vector<std::string>& out, const std::string& indent) {
    out.push_back(indent + "// " + std::string(beginMarker));
    for (const auto& line : managed) {
      out.push_back(indent + line);
    }
    out.push_back(indent + "// " + std::string(endMarker));
  };

  std::vector<std::string> out;
  out.reserve(lines.size() + managed.size() + 2);
  bool inserted = false;
  for (std::size_t i = 0; i < lines.size();) {
    const bool begin = isMarker(lines[i], beginMarker);
    const bool end = isMarker(lines[i], endMarker);
    if (!inserted && begin && i == firstBegin && lastEnd != lines.size() && lastEnd > i) {
      emitBlock(out, indentOf(lines[i]));
      inserted = true;
      i = lastEnd + 1;
      continue;
    }
    if (begin || end) {
      ++i;
      continue;
    }
    if (!inserted && block.found && i == block.end) {
      emitBlock(out, indentOf(lines[block.begin]) + "    ");
      inserted = true;
    }
    const std::string key = bindChordKey(lines[i]);
    if (!key.empty() && managedKeys.contains(key)) {
      ++i;
      continue;
    }
    out.push_back(lines[i]);
    ++i;
  }

  if (!inserted) {
    if (block.found) {
      emitBlock(out, "    ");
    } else {
      out.push_back("binds {");
      emitBlock(out, "    ");
      out.push_back("}");
    }
  }

  if (!writeNiriConfig(joinLines(out))) {
    m_lastError = "No se pudo escribir los atajos de Niri";
    return false;
  }
  if (!reloadNiri()) {
    m_lastError = "No se pudo recargar los atajos de Niri";
    return false;
  }
  m_lastError.clear();
  return true;
}

bool DesktopShellManager::applyQtAppearance(const std::string& qtTheme) const {
  m_lastError.clear();
  if (qtTheme.empty()) {
    return true;
  }
  const auto configHome = xdgPath("XDG_CONFIG_HOME", homePath() / ".config");
  const std::string styleIni = "[Appearance]\nstyle=" + sanitizeIniValue(qtTheme) + "\n";
  bool ok = true;
  if (toolAvailable("qt6ct")) {
    ok = writeIniFile(configHome / "qt6ct" / "qt6ct.conf", styleIni) && ok;
  }
  if (toolAvailable("qt5ct")) {
    ok = writeIniFile(configHome / "qt5ct" / "qt5ct.conf", styleIni) && ok;
  }
  if (!toolAvailable("qt6ct") && !toolAvailable("qt5ct")) {
    m_lastError = "qt5ct/qt6ct no está instalado";
    return false;
  }
  const std::string platform =
      qtTheme == "qt5ct" ? "qt5ct" : (toolAvailable("qt6ct") ? "qt6ct" : "qt5ct");
  const std::string envIni = "[Environment]\nQT_QPA_PLATFORMTHEME=" + platform + "\n";
  ok = writeIniFile(configHome / "environment.d" / "aurora-qt.conf", envIni) && ok;
  m_lastError = ok ? std::string{} : "No se pudo aplicar el tema Qt";
  return ok;
}

std::string DesktopShellManager::lastError() const {
  return m_lastError;
}

std::vector<DisplayModeOption> DesktopShellManager::availableDisplayModes(const std::string& output) const {
  std::vector<DisplayModeOption> modes;
  bool inModes = false;
  for (const std::string& raw : niriOutputSection(output)) {
    const std::string_view line = trimView(raw);
    if (line == "Available modes:") {
      inModes = true;
      continue;
    }
    if (!inModes || line.empty()) {
      continue;
    }
    const std::size_t end = line.find_first_of(" \t");
    const std::string value = normalizeModeValue(std::string(line.substr(0, end)));
    if (value.empty()) {
      continue;
    }
    const std::string flags = end == std::string_view::npos ? std::string{} : std::string(trimView(line.substr(end)));
    modes.push_back(DisplayModeOption{
        .value = value,
        .label = flags.empty() ? value : value + " (" + flags + ")",
    });
  }
  return modes;
}

std::string DesktopShellManager::currentDisplayMode(const std::string& output) const {
  for (const std::string& raw : niriOutputSection(output)) {
    const std::string_view line = trimView(raw);
    if (line.starts_with("Current mode:")) {
      return normalizeModeValue(replaceText(valueAfterMarker(line, "Current mode:"), " Hz", ""));
    }
  }
  return {};
}

float DesktopShellManager::currentDisplayScale(const std::string& output) const {
  for (const std::string& raw : niriOutputSection(output)) {
    const std::string_view line = trimView(raw);
    if (line.starts_with("Scale:")) {
      try {
        return std::stof(valueAfterMarker(line, "Scale:"));
      } catch (...) {
        return 1.0F;
      }
    }
  }
  return 1.0F;
}

std::string DesktopShellManager::currentDisplayTransform(const std::string& output) const {
  for (const std::string& raw : niriOutputSection(output)) {
    const std::string_view line = trimView(raw);
    if (line.starts_with("Transform:")) {
      return valueAfterMarker(line, "Transform:");
    }
  }
  return "normal";
}

bool DesktopShellManager::applyDisplay(const DisplayApplySpec& spec) const {
  if (spec.output.empty()) {
    return false;
  }
  std::vector<std::string> lines = splitLines(readNiriConfig());
  for (std::size_t i = 0; i < lines.size();) {
    if (!outputHeaderMatches(lines[i], spec.output)) {
      ++i;
      continue;
    }
    const auto block = findBlock(lines, "output", i, lines.size());
    if (!block.found || block.begin != i) {
      ++i;
      continue;
    }
    lines.erase(
        lines.begin() + static_cast<std::ptrdiff_t>(block.begin),
        lines.begin() + static_cast<std::ptrdiff_t>(block.end + 1)
    );
  }

  std::vector<std::string> block;
  block.push_back("output " + kdlQuote(spec.output) + " {");
  if (!spec.enabled) {
    block.push_back("    disabled");
  } else {
    if (!spec.mode.empty()) {
      block.push_back("    mode " + kdlQuote(spec.mode));
    }
    block.push_back("    scale " + std::format("{:.2f}", spec.scale));
    if (!spec.transform.empty()) {
      block.push_back("    transform " + kdlQuote(spec.transform));
    }
  }
  block.push_back("}");

  std::size_t insertAt = lines.size();
  for (std::size_t i = 0; i < lines.size(); ++i) {
    if (isBlockHeader(lines[i], "output") || isBlockHeader(lines[i], "binds")) {
      insertAt = i;
      break;
    }
  }
  std::vector<std::string> out;
  out.insert(out.end(), lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(insertAt));
  out.insert(out.end(), block.begin(), block.end());
  out.insert(out.end(), lines.begin() + static_cast<std::ptrdiff_t>(insertAt), lines.end());

  if (!writeNiriConfig(joinLines(out))) {
    return false;
  }
  return reloadNiri();
}

bool DesktopShellManager::applyPowerProfile(const std::string& profile) const {
  if (profile.empty() || !toolAvailable("powerprofilesctl")) {
    return false;
  }
  return static_cast<bool>(process::runSync({"powerprofilesctl", "set", profile}));
}

std::vector<std::string> DesktopShellManager::availableDisks() const {
  std::vector<std::string> devices;
  std::error_code ec;
  const std::filesystem::path root("/sys/block");
  if (!std::filesystem::is_directory(root, ec)) {
    return devices;
  }
  for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
    const std::string name = entry.path().filename().string();
    if (name.starts_with("sd") || name.starts_with("hd")) {
      devices.push_back("/dev/" + name);
    }
  }
  std::sort(devices.begin(), devices.end());
  return devices;
}

bool DesktopShellManager::preventDiskSpindown(
    bool prevent, const std::vector<std::string>& devices
) const {
  m_lastError.clear();
  if (!toolAvailable("hdparm")) {
    m_lastError = "hdparm no está instalado";
    return false;
  }
  std::vector<std::string> targets = devices;
  if (targets.empty()) {
    targets = availableDisks();
  }
  targets.erase(
      std::remove_if(
          targets.begin(), targets.end(),
          [](const std::string& device) {
            return !(device.starts_with("/dev/sd") || device.starts_with("/dev/hd"));
          }
      ),
      targets.end()
  );
  if (targets.empty()) {
    m_lastError = "No hay discos ATA compatibles con hdparm";
    return false;
  }
  const auto escalator = process::resolvePrivilegeEscalator();
  if (!escalator.has_value()) {
    m_lastError = "No hay run0/pkexec disponible para aplicar la política de disco";
    return false;
  }
  bool ok = true;
  std::string error;
  for (const auto& device : targets) {
    const process::RunResult result = process::runSync(
        {*escalator, "hdparm", "-B", prevent ? "255" : "128", device}
    );
    if (!result) {
      ok = false;
      if (error.empty()) {
        error = std::string(trimView(result.err.empty() ? result.out : result.err));
      }
    }
  }
  m_lastError = ok ? std::string{} : ("hdparm: " + (error.empty() ? "falló" : error));
  return ok;
}

bool DesktopShellManager::applyVolume(double volume) const {
  if (!toolAvailable("wpctl")) {
    return false;
  }
  const double clamped = std::clamp(volume, 0.0, 1.0);
  return static_cast<bool>(process::runSync({"wpctl", "set-volume", "@DEFAULT_AUDIO_SINK@", std::format("{:.2f}", clamped)}));
}

std::vector<std::string> DesktopShellManager::availableWifiNetworks() const {
  std::vector<std::string> networks;
  if (!toolAvailable("nmcli")) {
    return networks;
  }
  const auto result = process::runSync({"nmcli", "-t", "-f", "SSID", "device", "wifi", "list"});
  if (!result) {
    return networks;
  }
  std::set<std::string> seen;
  std::istringstream stream(result.out);
  std::string line;
  while (std::getline(stream, line)) {
    const std::string ssid = std::string(trimView(line));
    if (!ssid.empty() && seen.insert(ssid).second) {
      networks.push_back(ssid);
    }
  }
  return networks;
}

bool DesktopShellManager::scanWifi() const {
  if (!toolAvailable("nmcli")) {
    return false;
  }
  return static_cast<bool>(process::runSync({"nmcli", "device", "wifi", "rescan"}));
}

bool DesktopShellManager::connectWifi(const std::string& ssid) const {
  if (ssid.empty() || !toolAvailable("nmcli")) {
    return false;
  }
  return static_cast<bool>(process::runSync({"nmcli", "device", "wifi", "connect", ssid}));
}

bool DesktopShellManager::notify(std::string_view summary, std::string_view body) const {
  if (!toolAvailable("notify-send")) {
    return false;
  }
  return static_cast<bool>(process::runSync({"notify-send", std::string(summary), std::string(body)}));
}
