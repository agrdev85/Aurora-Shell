#include "shell/profile/avatar_path.h"

#include "config/config_service.h"
#include "config/config_types.h"
#include "core/log.h"
#include "dbus/accounts/accounts_service.h"
#include "render/codecs/image_encoder.h"
#include "render/core/image_decoder.h"
#include "util/file_utils.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace {

  constexpr Logger kLog("avatar");
  constexpr int kAccountsAvatarMaxSize = 512;
  constexpr int kDynamicAvatarMaxSize = 256;

  std::filesystem::path avatarCacheDirectory() {
    const char* cacheHome = std::getenv("XDG_CACHE_HOME");
    const char* home = std::getenv("HOME");
    if (cacheHome != nullptr && cacheHome[0] != '\0') {
      return std::filesystem::path(cacheHome) / "aurora-shell";
    }
    if (home != nullptr && home[0] != '\0') {
      return std::filesystem::path(home) / ".cache" / "aurora-shell";
    }
    return {};
  }

  std::filesystem::path faceSymlinkPath() {
    const char* home = std::getenv("HOME");
    if (home == nullptr || home[0] == '\0') {
      return {};
    }
    return std::filesystem::path(home) / ".face";
  }

  void linkFaceToCachedAvatar(const std::filesystem::path& cachedAvatar) {
    const auto face = faceSymlinkPath();
    if (face.empty()) {
      return;
    }
    std::error_code ec;
    if (std::filesystem::is_symlink(face, ec)) {
      std::filesystem::remove(face, ec);
    } else if (std::filesystem::exists(face, ec)) {
      return;
    }
    std::filesystem::create_symlink(cachedAvatar, face, ec);
    if (ec) {
      kLog.warn("failed to link ~/.face to dynamic avatar: {}", ec.message());
    }
  }

  enum class AvatarPrepareError {
    LoadFailed,
    WriteFailed,
  };

  [[nodiscard]] std::optional<std::filesystem::path> prepareAvatarForAccounts(
      const std::filesystem::path& sourcePath, std::string_view destinationName, int maxSize,
      AvatarPrepareError& errorOut, std::string* logDetail
  ) {
    const auto loaded = loadImageFile(sourcePath.string(), maxSize, true);
    if (!loaded) {
      errorOut = AvatarPrepareError::LoadFailed;
      if (logDetail != nullptr) {
        *logDetail = loaded.error();
      }
      return std::nullopt;
    }

    if (std::max(loaded->sourceWidth, loaded->sourceHeight) > 4 * maxSize) {
      kLog.warn(
          "avatar source '{}' is {}x{}, much larger than needed; large images decode slowly", sourcePath.string(),
          loaded->sourceWidth, loaded->sourceHeight
      );
    }

    std::string encodeError;
    const std::vector<std::uint8_t> png = encodePng(loaded->rgba.data(), loaded->width, loaded->height, &encodeError);
    if (png.empty()) {
      errorOut = AvatarPrepareError::WriteFailed;
      if (logDetail != nullptr) {
        *logDetail = encodeError.empty() ? "failed to encode avatar image" : encodeError;
      }
      return std::nullopt;
    }

    const auto cacheDir = avatarCacheDirectory();
    if (cacheDir.empty()) {
      errorOut = AvatarPrepareError::WriteFailed;
      if (logDetail != nullptr) {
        *logDetail = "avatar cache directory is unavailable";
      }
      return std::nullopt;
    }

    std::error_code ec;
    std::filesystem::create_directories(cacheDir, ec);
    if (ec) {
      errorOut = AvatarPrepareError::WriteFailed;
      if (logDetail != nullptr) {
        *logDetail = ec.message();
      }
      return std::nullopt;
    }

    const auto destination = cacheDir / std::filesystem::path(destinationName);
    const auto tempPath = cacheDir / std::filesystem::path(std::string(destinationName) + ".tmp");
    {
      std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
      if (!out.is_open()) {
        errorOut = AvatarPrepareError::WriteFailed;
        if (logDetail != nullptr) {
          *logDetail = "failed to open avatar cache file";
        }
        return std::nullopt;
      }
      out.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
      if (!out) {
        errorOut = AvatarPrepareError::WriteFailed;
        if (logDetail != nullptr) {
          *logDetail = "failed to write avatar cache file";
        }
        std::filesystem::remove(tempPath, ec);
        return std::nullopt;
      }
    }

    ec.clear();
    std::filesystem::rename(tempPath, destination, ec);
    if (ec) {
      errorOut = AvatarPrepareError::WriteFailed;
      if (logDetail != nullptr) {
        *logDetail = ec.message();
      }
      std::filesystem::remove(tempPath, ec);
      return std::nullopt;
    }

    std::filesystem::permissions(
        destination, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
        std::filesystem::perm_options::replace, ec
    );

    return destination;
  }

} // namespace

namespace shell {

  std::string resolvedAvatarPath(const AccountsService* accounts, const Config& config, std::string_view wallpaperPath) {
    if (config.shell.useWallpaperAsAvatar) {
      const auto cacheDir = avatarCacheDirectory();
      if (!cacheDir.empty()) {
        const auto cached = cacheDir / "avatar_dynamic.png";
        std::error_code ec;
        if (std::filesystem::is_regular_file(cached, ec) && !ec) {
          return cached.string();
        }
      }
      if (!wallpaperPath.empty() && !wallpaperPath.starts_with("color:")) {
        return std::string(wallpaperPath);
      }
    }
    if (!config.shell.avatarPath.empty()) {
      return config.shell.avatarPath;
    }
    if (accounts != nullptr) {
      const std::string& iconFile = accounts->iconFile();
      if (!iconFile.empty()) {
        return iconFile;
      }
    }
    return {};
  }

  std::string avatarDisplayPath(const AccountsService* accounts, const Config& config, std::string_view wallpaperPath) {
    return resolvedAvatarPath(accounts, config, wallpaperPath);
  }

  AvatarApplyResult applyAvatarPath(AccountsService* accounts, ConfigService* config, std::string_view path) {
    if (config == nullptr) {
      return {.error = AvatarApplyError::ConfigFailed};
    }

    const std::string normalizedPath = path.empty() ? std::string{} : FileUtils::normalizeWallpaperPath(path);
    if (!normalizedPath.empty()) {
      std::error_code ec;
      if (!std::filesystem::is_regular_file(FileUtils::expandUserPath(normalizedPath), ec) || ec) {
        kLog.warn("avatar path is not a regular file: {}", normalizedPath);
        return {.error = AvatarApplyError::InvalidPath};
      }
    }

    std::string accountsPath = normalizedPath;
    if (accounts != nullptr && !normalizedPath.empty()) {
      const auto sourcePath = FileUtils::expandUserPath(normalizedPath);
      AvatarPrepareError prepareError = AvatarPrepareError::LoadFailed;
      std::string prepareDetail;
      const auto prepared =
          prepareAvatarForAccounts(sourcePath, "avatar.png", kAccountsAvatarMaxSize, prepareError, &prepareDetail);
      if (!prepared.has_value()) {
        kLog.warn("failed to prepare avatar from '{}': {}", normalizedPath, prepareDetail);
        return {
            .error = prepareError == AvatarPrepareError::WriteFailed ? AvatarApplyError::WriteFailed
                                                                     : AvatarApplyError::LoadFailed
        };
      }
      accountsPath = prepared->string();
      if (!accounts->setIconFile(accountsPath)) {
        kLog.warn("AccountsService SetIconFile failed for '{}', falling back to config override", accountsPath);
      }
    }

    if (!config->setOverride({"shell", "avatar_path"}, normalizedPath)) {
      kLog.warn("failed to persist shell.avatar_path");
      return {.error = AvatarApplyError::ConfigFailed};
    }

    return {};
  }

  AvatarApplyResult syncDynamicAvatar(AccountsService* accounts, ConfigService* config) {
    if (config == nullptr) {
      return {.error = AvatarApplyError::ConfigFailed};
    }
    const Config& cfg = config->config();
    const auto cacheDir = avatarCacheDirectory();
    if (cacheDir.empty()) {
      return {.error = AvatarApplyError::WriteFailed};
    }
    const auto dynamicPath = cacheDir / "avatar_dynamic.png";

    if (!cfg.shell.useWallpaperAsAvatar) {
      if (!cfg.shell.avatarPath.empty()) {
        return applyAvatarPath(accounts, config, cfg.shell.avatarPath);
      }
      const auto face = faceSymlinkPath();
      if (!face.empty()) {
        std::error_code ec;
        if (std::filesystem::is_symlink(face, ec)
            && std::filesystem::read_symlink(face, ec) == dynamicPath) {
          std::filesystem::remove(face, ec);
        }
      }
      return {};
    }

    const std::string wallpaper = config->getPaletteWallpaperPath();
    if (wallpaper.empty() || wallpaper.starts_with("color:")) {
      return {.error = AvatarApplyError::InvalidPath};
    }
    const auto sourcePath = FileUtils::expandUserPath(wallpaper);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(sourcePath, ec) || ec) {
      kLog.warn("dynamic avatar wallpaper is not a regular file: {}", wallpaper);
      return {.error = AvatarApplyError::InvalidPath};
    }

    AvatarPrepareError prepareError = AvatarPrepareError::LoadFailed;
    std::string prepareDetail;
    const auto prepared =
        prepareAvatarForAccounts(sourcePath, "avatar_dynamic.png", kDynamicAvatarMaxSize, prepareError, &prepareDetail);
    if (!prepared.has_value()) {
      kLog.warn("failed to prepare dynamic avatar from '{}': {}", wallpaper, prepareDetail);
      return {
          .error = prepareError == AvatarPrepareError::WriteFailed ? AvatarApplyError::WriteFailed
                                                                    : AvatarApplyError::LoadFailed
      };
    }

    if (accounts == nullptr || !accounts->setIconFile(prepared->string())) {
      linkFaceToCachedAvatar(*prepared);
    }
    return {};
  }

  const char* avatarApplyErrorTranslationKey(AvatarApplyError error) noexcept {
    switch (error) {
    case AvatarApplyError::None:
      return "";
    case AvatarApplyError::InvalidPath:
      return "settings.errors.avatar-invalid-path";
    case AvatarApplyError::LoadFailed:
      return "settings.errors.avatar-load";
    case AvatarApplyError::WriteFailed:
      return "settings.errors.avatar-write";
    case AvatarApplyError::AccountsFailed:
      return "settings.errors.avatar-accounts";
    case AvatarApplyError::ConfigFailed:
      return "settings.errors.write";
    }
    return "settings.errors.write";
  }

} // namespace shell
