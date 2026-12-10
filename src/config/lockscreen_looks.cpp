#include "config/lockscreen_looks.h"

#include "config/atomic_file.h"
#include "config/config_export.h"
#include "config/config_service.h"
#include "config/toml.h"
#include "system/process.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

namespace aurora::config {
  namespace {

    constexpr std::array<std::string_view, 10> kLookOrder{
        "aurora", "aurora-legacy", "ubuntu", "gnome", "minimal", "glass", "split", "cinematic", "terminal", "light",
    };

    constexpr std::array<std::string_view, 5> kVisualKeys{
        "wallpaper", "blurred_desktop", "blur_intensity", "tint_intensity", "tint_color",
    };

    constexpr std::array<std::string_view, 4> kPreviewNames{
        "preview.png", "preview.jpg", "preview.jpeg", "preview.webp",
    };

    std::atomic<unsigned long long> gTempCounter{0};

    std::filesystem::path resolveAssetsDir() {
      if (const char* env = std::getenv("AURORA_ASSETS_DIR"); env != nullptr && *env != '\0') {
        return env;
      }
#ifdef AURORA_INSTALL_PREFIX
      return std::filesystem::path(AURORA_INSTALL_PREFIX) / AURORA_INSTALL_DATADIR / "aurora-shell" /
             "assets";
#else
      return std::filesystem::path("/usr/local/share/aurora-shell/assets");
#endif
    }

    bool validLookId(std::string_view id) {
      return !id.empty() && id != "." && id != ".." && id.find('/') == std::string_view::npos &&
             id.find('\\') == std::string_view::npos && id.find('\0') == std::string_view::npos;
    }

    std::string uniqueSuffix() {
      const auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
      const auto counter = gTempCounter.fetch_add(1, std::memory_order_relaxed);
      return std::format("{}-{}", ticks, counter);
    }

    bool pathHasParentSegment(const std::filesystem::path& path) {
      for (const auto& part : path) {
        if (part == std::filesystem::path("..")) {
          return true;
        }
      }
      return false;
    }

    std::optional<std::filesystem::path>
    resolveRegularFile(const std::filesystem::path& base, std::string_view value, bool requireRelative) {
      if (value.empty() || value.starts_with("color:")) {
        return std::nullopt;
      }
      const std::filesystem::path raw(value);
      if (raw.is_absolute()) {
        if (requireRelative) {
          return std::nullopt;
        }
      } else if (pathHasParentSegment(raw)) {
        return std::nullopt;
      }
      const auto path = raw.is_absolute() ? raw : base / raw;
      std::error_code ec;
      if (!std::filesystem::is_regular_file(path, ec) || ec) {
        return std::nullopt;
      }
      return path.lexically_normal();
    }

    std::filesystem::path resolvePreview(const toml::table& table, const std::filesystem::path& lookDir) {
      if (const toml::table* look = table["look"].as_table()) {
        if (const auto preview = (*look)["preview"].value<std::string>()) {
          if (auto resolved = resolveRegularFile(lookDir, *preview, true)) {
            return *resolved;
          }
        }
      }
      for (const std::string_view name : kPreviewNames) {
        std::error_code ec;
        const auto candidate = lookDir / name;
        if (std::filesystem::is_regular_file(candidate, ec) && !ec) {
          return candidate;
        }
      }
      if (const toml::table* lockscreen = table["lockscreen"].as_table()) {
        if (const auto wallpaper = (*lockscreen)["wallpaper"].value<std::string>()) {
          if (auto resolved = resolveRegularFile(lookDir, *wallpaper, false)) {
            return *resolved;
          }
        }
      }
      return {};
    }

    std::string readString(const toml::table& table, std::string_view key, std::string fallback = {}) {
      if (const toml::node* node = table.get(key)) {
        return node->value_or<std::string>(std::move(fallback));
      }
      return fallback;
    }

    float readFloat(const toml::table& table, std::string_view key, float fallback) {
      const toml::node* node = table.get(key);
      if (node == nullptr) {
        return fallback;
      }
      if (const auto value = node->value<double>()) {
        return static_cast<float>(*value);
      }
      if (const auto value = node->value<std::int64_t>()) {
        return static_cast<float>(*value);
      }
      return fallback;
    }

    bool readBool(const toml::table& table, std::string_view key, bool fallback) {
      if (const toml::node* node = table.get(key)) {
        if (const auto value = node->value<bool>()) {
          return *value;
        }
      }
      return fallback;
    }

    void readWidgetGeometry(const toml::table& widget, LockscreenLookWidgetPreview& geometry) {
      geometry.cx = readFloat(widget, "cx", geometry.cx);
      geometry.cy = readFloat(widget, "cy", geometry.cy);
      geometry.boxWidth = readFloat(widget, "box_width", geometry.boxWidth);
      geometry.boxHeight = readFloat(widget, "box_height", geometry.boxHeight);
      geometry.placementWidth = readFloat(widget, "placement_width", geometry.placementWidth);
      geometry.placementHeight = readFloat(widget, "placement_height", geometry.placementHeight);
      if (geometry.placementWidth <= 0.0F) {
        geometry.placementWidth = 1366.0F;
      }
      if (geometry.placementHeight <= 0.0F) {
        geometry.placementHeight = 768.0F;
      }
    }

    void readPreviewSpec(const toml::table& table, LockscreenLookEntry& entry) {
      if (const toml::table* lockscreen = table["lockscreen"].as_table()) {
        entry.blurredDesktop = readBool(*lockscreen, "blurred_desktop", false);
        entry.blurIntensity = readFloat(*lockscreen, "blur_intensity", 0.0F);
        entry.tintColor = readString(*lockscreen, "tint_color");
        entry.tintIntensity = readFloat(*lockscreen, "tint_intensity", 0.0F);
        const std::string wallpaper = readString(*lockscreen, "wallpaper");
        if (!wallpaper.empty()) {
          constexpr std::string_view kColorPrefix = "color:";
          if (wallpaper.starts_with(kColorPrefix)) {
            entry.wallpaperColor = wallpaper.substr(kColorPrefix.size());
          } else if (auto resolved = resolveRegularFile(entry.path, wallpaper, false)) {
            entry.background = *resolved;
          }
        }
      }
      if (entry.background.empty() && entry.wallpaperColor.empty()) {
        entry.background = entry.preview;
      }

      const toml::table* widgets = table["lockscreen_widgets"].as_table();
      if (widgets == nullptr) {
        return;
      }
      // A disabled widget set hides clocks/extras, but LockSurface still draws the
      // login panel from the login_box widget, so keep that preview in sync.
      const bool widgetsEnabled = readBool(*widgets, "enabled", true);
      const toml::table* widgetMap = (*widgets)["widget"].as_table();
      if (widgetMap == nullptr) {
        return;
      }
      std::vector<std::string> widgetOrder;
      if (const toml::array* order = (*widgets)["widget_order"].as_array()) {
        for (const auto& node : *order) {
          if (auto name = node.value<std::string>()) {
            widgetOrder.push_back(std::move(*name));
          }
        }
      }
      for (const std::string& name : widgetOrder) {
        const toml::table* widget = (*widgetMap)[name].as_table();
        if (widget == nullptr || !readBool(*widget, "enabled", true)) {
          continue;
        }
        const std::string type = readString(*widget, "type");
        if (!widgetsEnabled && type != "login_box") {
          continue;
        }
        if (type == "clock") {
          LockscreenLookClockPreview clock;
          readWidgetGeometry(*widget, clock.geometry);
          if (const toml::table* settings = (*widget)["settings"].as_table()) {
            clock.format = readString(*settings, "format");
            clock.color = readString(*settings, "color");
            clock.fontFamily = readString(*settings, "font_family");
            clock.centerText = readBool(*settings, "center_text", true);
            clock.shadow = readBool(*settings, "shadow", false);
          }
          entry.clocks.push_back(std::move(clock));
        } else if (type == "login_box") {
          LockscreenLookLoginPreview login;
          readWidgetGeometry(*widget, login.geometry);
          if (const toml::table* settings = (*widget)["settings"].as_table()) {
            login.layout = readString(*settings, "layout");
            login.backgroundColor = readString(*settings, "background_color");
            login.backgroundOpacity = readFloat(*settings, "background_opacity", login.backgroundOpacity);
            login.backgroundRadius = readFloat(*settings, "background_radius", login.backgroundRadius);
            login.inputOpacity = readFloat(*settings, "input_opacity", login.inputOpacity);
            login.inputRadius = readFloat(*settings, "input_radius", login.inputRadius);
            login.showAvatar = readBool(*settings, "show_avatar", login.showAvatar);
            login.showSessionButtons = readBool(*settings, "show_session_buttons", login.showSessionButtons);
            login.sessionButtonsRound = readBool(*settings, "session_buttons_round", login.sessionButtonsRound);
            login.sessionButtonsOnBottom =
                readString(*settings, "session_buttons_position") == "bottom";
          }
          entry.login = std::move(login);
        } else if (!type.empty()) {
          LockscreenLookExtraWidgetPreview extra;
          readWidgetGeometry(*widget, extra.geometry);
          extra.type = type;
          if (const toml::table* settings = (*widget)["settings"].as_table()) {
            extra.text = readString(*settings, "title");
            extra.color = readString(*settings, "color");
            extra.fontFamily = readString(*settings, "font_family");
            extra.shadow = readBool(*settings, "shadow", false);
            extra.opacity = readFloat(*settings, "opacity", 1.0F);
          }
          entry.extraWidgets.push_back(std::move(extra));
        }
      }
    }

    std::optional<LockscreenLookEntry>
    readLookEntry(const std::filesystem::path& lookFile, bool user) {
      toml::table table;
      try {
        table = toml::parse_file(lookFile.string());
      } catch (const toml::parse_error&) {
        return std::nullopt;
      } catch (const std::exception&) {
        return std::nullopt;
      }

      LockscreenLookEntry entry;
      entry.path = lookFile.parent_path();
      entry.manifest = lookFile;
      entry.user = user;
      if (const toml::table* look = table["look"].as_table()) {
        entry.id = (*look)["id"].value_or<std::string>("");
        entry.name = (*look)["name"].value_or<std::string>("");
        entry.description = (*look)["description"].value_or<std::string>("");
      }
      if (entry.id.empty()) {
        entry.id = entry.path.filename().string();
      }
      if (entry.name.empty()) {
        entry.name = entry.id;
      }
      if (!validLookId(entry.id)) {
        return std::nullopt;
      }
      entry.preview = resolvePreview(table, entry.path);
      readPreviewSpec(table, entry);
      return entry;
    }

    void
    scanLooks(const std::filesystem::path& dir, bool user, std::unordered_set<std::string>& seen,
              std::vector<LockscreenLookEntry>& entries) {
      if (dir.empty()) {
        return;
      }
      std::error_code ec;
      if (!std::filesystem::is_directory(dir, ec)) {
        return;
      }
      for (const auto& child : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) {
          break;
        }
        std::error_code childEc;
        if (child.is_symlink(childEc) || !child.is_directory(childEc)) {
          continue;
        }
        const std::string leaf = child.path().filename().string();
        if (leaf.empty() || leaf.front() == '.') {
          continue;
        }
        const auto lookFile = child.path() / "look.toml";
        if (!std::filesystem::is_regular_file(lookFile, childEc)) {
          continue;
        }
        auto entry = readLookEntry(lookFile, user);
        if (!entry) {
          continue;
        }
        if (!seen.insert(entry->id).second) {
          continue;
        }
        entries.push_back(std::move(*entry));
      }
    }

    std::size_t lookRank(const std::string& id) {
      const auto it = std::find(kLookOrder.begin(), kLookOrder.end(), id);
      return it == kLookOrder.end() ? kLookOrder.size() : static_cast<std::size_t>(it - kLookOrder.begin());
    }

    std::vector<std::string> splitLines(std::string_view text) {
      std::vector<std::string> lines;
      std::size_t start = 0;
      while (start <= text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
          end = text.size();
        }
        std::string line(text.substr(start, end - start));
        if (!line.empty() && line.back() == '\r') {
          line.pop_back();
        }
        if (!line.empty()) {
          lines.push_back(std::move(line));
        }
        if (end == text.size()) {
          break;
        }
        start = end + 1;
      }
      return lines;
    }

    bool safeArchiveEntry(std::string_view entry) {
      if (entry.empty()) {
        return true;
      }
      if (entry.front() == '/') {
        return false;
      }
      return !pathHasParentSegment(std::filesystem::path(entry));
    }

    bool moveDirectory(const std::filesystem::path& source, const std::filesystem::path& target, std::string& error) {
      std::error_code ec;
      std::filesystem::create_directories(target.parent_path(), ec);
      if (ec) {
        error = "failed to create the lock screen looks directory: " + ec.message();
        return false;
      }

      std::filesystem::path backup;
      if (std::filesystem::exists(target, ec) && !ec) {
        backup = target.parent_path() / (".backup-" + uniqueSuffix());
        std::filesystem::rename(target, backup, ec);
        if (ec) {
          error = "failed to replace an existing look: " + ec.message();
          return false;
        }
      }

      std::filesystem::rename(source, target, ec);
      if (ec) {
        std::error_code restoreEc;
        if (!backup.empty()) {
          std::filesystem::rename(backup, target, restoreEc);
        }
        error = "failed to move the look into place: " + ec.message();
        return false;
      }

      if (!backup.empty()) {
        std::error_code removeEc;
        std::filesystem::remove_all(backup, removeEc);
      }
      return true;
    }

    class TemporaryDirectory {
    public:
      explicit TemporaryDirectory(std::filesystem::path path) : m_path(std::move(path)) {}
      ~TemporaryDirectory() { cleanup(); }

      TemporaryDirectory(const TemporaryDirectory&) = delete;
      TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

      void release() noexcept { m_active = false; }

    private:
      void cleanup() noexcept {
        if (!m_active) {
          return;
        }
        std::error_code ec;
        std::filesystem::remove_all(m_path, ec);
      }

      std::filesystem::path m_path;
      bool m_active = true;
    };

    std::string lowercaseExtension(const std::filesystem::path& path) {
      std::string extension = path.extension().string();
      for (char& ch : extension) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
      }
      return extension;
    }

  } // namespace

  std::filesystem::path bundledLockscreenLooksDir() {
    return resolveAssetsDir() / "lockscreen-looks";
  }

  std::filesystem::path userLockscreenLooksDir() {
    const std::string configDir = FileUtils::configDir();
    if (configDir.empty()) {
      return {};
    }
    return std::filesystem::path(configDir) / "lockscreen-looks";
  }

  std::vector<LockscreenLookEntry> listLockscreenLooks() {
    std::vector<LockscreenLookEntry> entries;
    std::unordered_set<std::string> seen;
    scanLooks(userLockscreenLooksDir(), true, seen, entries);
    scanLooks(bundledLockscreenLooksDir(), false, seen, entries);
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
      const std::size_t rankA = lookRank(a.id);
      const std::size_t rankB = lookRank(b.id);
      if (rankA != rankB) {
        return rankA < rankB;
      }
      return a.name < b.name;
    });
    return entries;
  }

  std::optional<LockscreenLookEntry> findLockscreenLook(std::string_view id) {
    if (!validLookId(id)) {
      return std::nullopt;
    }
    for (auto& entry : listLockscreenLooks()) {
      if (entry.id == id) {
        return entry;
      }
    }
    return std::nullopt;
  }

  std::string currentLockscreenLook(const ConfigService& config) {
    return config.config().lockscreen.look;
  }

  std::string makeLockscreenLookId(std::string_view name) {
    std::string id;
    bool pendingDash = false;
    for (const char rawCh : name) {
      const auto ch = static_cast<unsigned char>(rawCh);
      if (std::isalnum(ch) != 0) {
        id.push_back(static_cast<char>(std::tolower(ch)));
        pendingDash = false;
      } else if (!id.empty() && !pendingDash) {
        id.push_back('-');
        pendingDash = true;
      }
    }
    while (!id.empty() && id.back() == '-') {
      id.pop_back();
    }
    if (id.size() > 64) {
      id.resize(64);
    }
    while (!id.empty() && id.back() == '-') {
      id.pop_back();
    }
    return id;
  }

  bool applyLockscreenLook(ConfigService& config, std::string_view id, std::string* error) {
    const auto entry = findLockscreenLook(id);
    if (!entry) {
      if (error != nullptr) {
        *error = "unknown lock screen look: " + std::string(id);
      }
      return false;
    }
    return config.applyLockscreenLook(entry->manifest, entry->id, error);
  }

  bool resetLockscreenLook(ConfigService& config, std::string* error) {
    return config.resetLockscreenLook(error);
  }

  LockscreenLookResult saveLockscreenLookFromCurrent(ConfigService& config, std::string_view name) {
    LockscreenLookResult result;
    const std::string trimmedName = StringUtils::trim(name);
    const std::string id = makeLockscreenLookId(trimmedName);
    if (id.empty()) {
      result.message = "look name must contain at least one letter or digit";
      return result;
    }

    const auto existing = findLockscreenLook(id);
    if (existing && !existing->user) {
      result.message = "a bundled look already uses the id '" + id + "'";
      return result;
    }

    const auto looksDir = userLockscreenLooksDir();
    if (looksDir.empty()) {
      result.message = "config directory is unavailable";
      return result;
    }

    const toml::table serialized = config_export::serialize(config.config());
    const toml::table* visual = serialized["lockscreen"].as_table();
    if (visual == nullptr) {
      result.message = "failed to read the current lock screen settings";
      return result;
    }

    std::error_code ec;
    std::filesystem::create_directories(looksDir, ec);
    if (ec) {
      result.message = "failed to create the lock screen looks directory: " + ec.message();
      return result;
    }

    const auto tempDir = looksDir / (".save-" + uniqueSuffix());
    TemporaryDirectory temp(tempDir);
    std::filesystem::create_directories(tempDir, ec);
    if (ec) {
      result.message = "failed to create a temporary look directory: " + ec.message();
      return result;
    }

    toml::table lookVisual;
    for (const std::string_view key : kVisualKeys) {
      if (const toml::node* node = visual->get(key)) {
        lookVisual.insert_or_assign(std::string(key), *node);
      }
    }

    std::string storedWallpaper;
    if (const toml::node* node = visual->get("wallpaper")) {
      storedWallpaper = node->value_or<std::string>("");
    }
    if (!storedWallpaper.empty() && !storedWallpaper.starts_with("color:")) {
      std::filesystem::path source = FileUtils::expandUserPath(FileUtils::expandEnvVars(storedWallpaper));
      if (source.is_relative()) {
        source = std::filesystem::path(config.configDirPath()) / source;
      }
      std::error_code fileEc;
      if (std::filesystem::is_regular_file(source, fileEc) && !fileEc) {
        std::string extension = lowercaseExtension(source);
        if (extension.empty()) {
          extension = ".png";
        }
        const std::string assetName = "wallpaper" + extension;
        std::filesystem::copy_file(
            source, tempDir / assetName, std::filesystem::copy_options::overwrite_existing, fileEc
        );
        if (fileEc) {
          result.message = "failed to copy the lock screen wallpaper: " + fileEc.message();
          return result;
        }
        storedWallpaper = assetName;
      }
    }
    lookVisual.insert_or_assign("wallpaper", storedWallpaper);

    toml::table look;
    look.insert_or_assign("id", id);
    look.insert_or_assign("name", trimmedName);
    look.insert_or_assign("description", std::string{});

    toml::table root;
    root.insert_or_assign("look", std::move(look));
    root.insert_or_assign("lockscreen", std::move(lookVisual));
    if (const toml::table* widgets = serialized["lockscreen_widgets"].as_table()) {
      root.insert_or_assign("lockscreen_widgets", *widgets);
    }

    std::ostringstream out;
    out << toml::toml_formatter{
        root, toml::toml_formatter::default_flags & ~toml::format_flags::allow_literal_strings
    };
    if (!writeTextFileAtomic(tempDir / "look.toml", out.str())) {
      result.message = "failed to write look.toml";
      return result;
    }

    const auto target = looksDir / id;
    std::string moveError;
    if (!moveDirectory(tempDir, target, moveError)) {
      result.message = std::move(moveError);
      return result;
    }
    temp.release();

    result.ok = true;
    result.id = id;
    result.path = target;

    std::string applyError;
    if (!config.applyLockscreenLook(target / "look.toml", id, &applyError)) {
      result.message = "saved the look but could not activate it: " + applyError;
    }
    return result;
  }

  LockscreenLookResult exportLockscreenLook(std::string_view id, const std::filesystem::path& output) {
    LockscreenLookResult result;
    const auto entry = findLockscreenLook(id);
    if (!entry) {
      result.message = "unknown lock screen look: " + std::string(id);
      return result;
    }
    if (output.empty()) {
      result.message = "export path is required";
      return result;
    }

    std::error_code ec;
    if (output.has_parent_path()) {
      std::filesystem::create_directories(output.parent_path(), ec);
      if (ec) {
        result.message = "failed to create the export directory: " + ec.message();
        return result;
      }
    }

    const auto run = process::runSync({
        "tar", "-czf", output.string(), "-C", entry->path.parent_path().string(), entry->path.filename().string(),
    });
    if (!run) {
      result.message = run.err.empty() ? run.out : run.err;
      if (result.message.empty()) {
        result.message = "failed to write the look archive";
      }
      return result;
    }

    result.ok = true;
    result.id = entry->id;
    result.path = output;
    return result;
  }

  LockscreenLookResult importLockscreenLook(const std::filesystem::path& archive) {
    LockscreenLookResult result;
    std::error_code ec;
    if (archive.empty() || !std::filesystem::is_regular_file(archive, ec) || ec) {
      result.message = "look archive not found: " + archive.string();
      return result;
    }

    const auto listing =
        process::runSync({"tar", "-tzf", archive.string()}, process::RunOptions{.maxOutputBytes = 8U * 1024U * 1024U});
    if (!listing) {
      result.message = listing.err.empty() ? listing.out : listing.err;
      if (result.message.empty()) {
        result.message = "failed to read the look archive";
      }
      return result;
    }
    if (listing.outTruncated) {
      result.message = "look archive contains too many entries";
      return result;
    }
    for (const auto& line : splitLines(listing.out)) {
      if (!safeArchiveEntry(line)) {
        result.message = "look archive contains an unsafe path: " + line;
        return result;
      }
    }

    const auto looksDir = userLockscreenLooksDir();
    if (looksDir.empty()) {
      result.message = "config directory is unavailable";
      return result;
    }
    std::filesystem::create_directories(looksDir, ec);
    if (ec) {
      result.message = "failed to create the lock screen looks directory: " + ec.message();
      return result;
    }

    const auto tempDir = looksDir / (".import-" + uniqueSuffix());
    TemporaryDirectory temp(tempDir);
    std::filesystem::create_directories(tempDir, ec);
    if (ec) {
      result.message = "failed to create a temporary directory: " + ec.message();
      return result;
    }

    const auto extract = process::runSync(
        {"tar", "-xzf", archive.string(), "-C", tempDir.string()},
        process::RunOptions{.timeout = std::chrono::seconds(30), .maxOutputBytes = 1024U * 1024U}
    );
    if (!extract) {
      result.message = extract.err.empty() ? extract.out : extract.err;
      if (result.message.empty()) {
        result.message = "failed to extract the look archive";
      }
      return result;
    }

    std::filesystem::path manifest = tempDir / "look.toml";
    if (!std::filesystem::is_regular_file(manifest, ec) || ec) {
      std::vector<std::filesystem::path> manifests;
      for (const auto& child : std::filesystem::directory_iterator(tempDir, ec)) {
        if (ec) {
          break;
        }
        std::error_code childEc;
        if (!child.is_directory(childEc)) {
          continue;
        }
        const auto candidate = child.path() / "look.toml";
        if (std::filesystem::is_regular_file(candidate, childEc) && !childEc) {
          manifests.push_back(candidate);
        }
      }
      if (manifests.size() != 1) {
        result.message = "look archive does not contain a single look.toml";
        return result;
      }
      manifest = manifests.front();
    }

    std::error_code linkEc;
    if (std::filesystem::is_symlink(manifest, linkEc)) {
      result.message = "look archive contains a symlinked look.toml";
      return result;
    }

    toml::table table;
    try {
      table = toml::parse_file(manifest.string());
    } catch (const toml::parse_error& e) {
      result.message = std::format("failed to parse look.toml: {}", e.description());
      return result;
    } catch (const std::exception& e) {
      result.message = std::format("failed to read look.toml: {}", e.what());
      return result;
    }

    std::string rawId;
    std::string name;
    std::string description;
    if (const toml::table* look = table["look"].as_table()) {
      rawId = (*look)["id"].value_or<std::string>("");
      name = (*look)["name"].value_or<std::string>("");
      description = (*look)["description"].value_or<std::string>("");
    }
    if (rawId.empty()) {
      if (manifest.parent_path() != tempDir) {
        rawId = manifest.parent_path().filename().string();
      } else {
        rawId = archive.stem().string();
      }
    }
    const std::string id = makeLockscreenLookId(rawId);
    if (id.empty()) {
      result.message = "look archive does not declare a valid id";
      return result;
    }
    if (name.empty()) {
      name = id;
    }

    toml::table look;
    if (const toml::table* existingLook = table["look"].as_table()) {
      look = *existingLook;
    }
    look.insert_or_assign("id", id);
    look.insert_or_assign("name", name);
    if (!description.empty()) {
      look.insert_or_assign("description", description);
    }
    table.insert_or_assign("look", std::move(look));

    std::ostringstream out;
    out << toml::toml_formatter{
        table, toml::toml_formatter::default_flags & ~toml::format_flags::allow_literal_strings
    };
    if (!writeTextFileAtomic(manifest, out.str())) {
      result.message = "failed to update look.toml";
      return result;
    }

    const auto sourceDir = manifest.parent_path();
    const auto target = looksDir / id;
    std::string moveError;
    if (!moveDirectory(sourceDir, target, moveError)) {
      result.message = std::move(moveError);
      return result;
    }
    if (sourceDir == tempDir) {
      temp.release();
    }

    result.ok = true;
    result.id = id;
    result.path = target;
    return result;
  }

  LockscreenLookResult deleteLockscreenLook(ConfigService& config, std::string_view id) {
    LockscreenLookResult result;
    const auto entry = findLockscreenLook(id);
    if (!entry) {
      result.message = "unknown lock screen look: " + std::string(id);
      return result;
    }
    if (!entry->user) {
      result.message = "bundled looks cannot be deleted";
      return result;
    }

    std::error_code ec;
    std::filesystem::remove_all(entry->path, ec);
    if (ec) {
      result.message = "failed to delete the look: " + ec.message();
      return result;
    }

    result.ok = true;
    result.id = entry->id;
    result.path = entry->path;

    if (currentLockscreenLook(config) == entry->id) {
      std::string resetError;
      if (!resetLockscreenLook(config, &resetError)) {
        result.message = "deleted the look but could not clear its active label: " + resetError;
      }
    }
    return result;
  }

} // namespace aurora::config
