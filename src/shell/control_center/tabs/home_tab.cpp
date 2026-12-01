#include "shell/control_center/tabs/home_tab.h"

#include "app/build_info.h"
#include "config/config_service.h"
#include "core/deferred_call.h"
#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "cursor-shape-v1-client-protocol.h"
#include "dbus/accounts/accounts_service.h"
#include "dbus/network/inetwork_service.h"
#include "dbus/mpris/mpris_art.h"
#include "dbus/mpris/mpris_service.h"
#include "i18n/i18n.h"
#include "notification/notifications.h"
#include "render/animation/animation_manager.h"
#include "render/scene/input_area.h"
#include "render/scene/node.h"
#include "scripting/plugin_id.h"
#include "shell/aurora_neon_style.h"
#include "shell/control_center/shortcut_registry.h"
#include "shell/panel/panel_button_style.h"
#include "shell/panel/panel_manager.h"
#include "shell/profile/avatar_path.h"
#include "shell/wallpaper/wallpaper.h"
#include "system/distro_info.h"
#include "system/hardware_info.h"
#include "system/system_monitor_service.h"
#include "system/weather_service.h"
#include "time/time_format.h"
#include "ui/builders.h"
#include "ui/controls/grid_view.h"
#include "ui/controls/image.h"
#include "ui/controls/ring.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <memory>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>

using namespace control_center;

namespace {

  constexpr Logger kLog("control-center");

  constexpr float kHomeAvatarScale = 2.25F;
  // Avatar sources above this size decode noticeably slowly; warn so users understand why.
  constexpr std::uintmax_t kHomeAvatarSourceWarnBytes = 8ULL * 1024ULL * 1024ULL;
  constexpr float kHomeProfileCardHeight = 236.0F;
  constexpr float kHomeInfoRowHeight = 64.0F;
  constexpr float kHomeShortcutGridColumnsCount = 5.0F;
  constexpr std::size_t kHomeShortcutGridColumns = 5;
  constexpr std::size_t kHomeStackedShortcutMax = 2;
  constexpr float kHomeShortcutSquareTrim = 0.72F;
  constexpr float kHomeShortcutGridHeight = 68.0F;
  constexpr float kHomeSystemRowHeight = 88.0F;
  constexpr float kHomeBottomNavHeight = 64.0F;
  constexpr float kHomeFooterHeight = 28.0F;
  constexpr auto kHomeTransientPositionRegressionWindow = std::chrono::milliseconds(1500);
  constexpr std::int64_t kHomeTransientPositionRegressionFloorUs = 5'000'000;
  constexpr std::int64_t kHomeTransientPositionRegressionCeilingUs = 1'500'000;
  constexpr std::int64_t kHomeTransientPositionRegressionDeltaUs = 5'000'000;
  constexpr int kHomeMediaArtLayoutPassLimit = 8;

  float homeAvatarSize(float scale) { return Style::controlHeightLg * kHomeAvatarScale * scale; }

  std::filesystem::path avatarStartDirectory(const AccountsService* accounts, const ConfigService* config) {
    const std::string currentPath =
        config != nullptr ? shell::resolvedAvatarPath(accounts, config->config()) : std::string{};
    const std::filesystem::path current(currentPath);
    std::error_code ec;
    if (!current.empty() && std::filesystem::exists(current, ec) && current.has_parent_path()) {
      return current.parent_path();
    }
    if (const char* home = std::getenv("HOME"); home != nullptr && home[0] != '\0') {
      return std::filesystem::path(home) / "Pictures";
    }
    return {};
  }

  void openControlCenterTab(std::string_view tab) {
    PanelManager::instance().togglePanel("control-center", PanelOpenRequest{.context = tab});
  }

  std::string formatShellTime(const ConfigService* config) {
    const char* format = config != nullptr ? config->config().shell.timeFormat.c_str() : "{:%H:%M}";
    return formatLocalTime(format);
  }

  std::string formatShellDate(const ConfigService* config) {
    const char* format = config != nullptr ? config->config().shell.dateFormat.c_str() : "%A, %x";
    return formatLocalTime(format);
  }

  std::string userHostLine() { return std::format("{}@{}", sessionUserName(), hostName()); }

  std::string identityUserLine() { return std::format("{} · {}", sessionDisplayName(), userHostLine()); }

  std::string versionOnlyLine() { return std::format("v{}", aurora::build_info::displayVersion()); }

  std::string auroraVersionLine() { return std::format("Aurora {}", aurora::build_info::displayVersion()); }

  std::string studioLine() { return i18n::tr("control-center.home.studio-line"); }

  // The compositor's own version line already names it; fall back to the detected name.
  std::string compositorLine(const std::optional<std::string>& versionLine) {
    return versionLine.has_value() && !versionLine->empty() ? *versionLine : compositorLabel();
  }

  void applyHomeCardStyle(Flex& card, float scale, float fillOpacity, ColorRole accent = ColorRole::Primary) {
    aurora::neon::applyGlassCard(card, scale, fillOpacity, accent, 0.32F);
    card.setDirection(FlexDirection::Vertical);
    card.setAlign(FlexAlign::Stretch);
    card.setGap(Style::spaceXs * 1.5F * scale);
    card.setPadding((Style::spaceSm + Style::spaceXs * 0.5F) * scale);
  }

  void applyShortcutButtonStyle(Button& button, bool enabled, bool active, float fillOpacity, float scale) {
    const bool on = enabled && active;
    button.setVariant(on ? ButtonVariant::TabActive : ButtonVariant::Default);
    button.setSurfaceOpacity(fillOpacity);
    button.setEnabled(enabled);
    aurora::neon::applyNavButton(button, scale, on);
  }

  // The whole home cards are clickable; on hover swap the card outline to the hover colour. No fill
  // change: the user card's fill sits behind the wallpaper, so a thin hover border is the one hover
  // signal that reads consistently across all three cards.
  void applyHomeCardHover(Flex& card, bool hovered, float scale) {
    if (hovered) {
      card.setBorder(
          aurora::neon::accentBorder(0.85F, ColorRole::Hover), aurora::neon::borderWidth(scale)
      );
    } else if (Style::cardBordersEnabled()) {
      card.setBorder(aurora::neon::accentBorder(0.32F), aurora::neon::borderWidth(scale));
    } else {
      card.clearBorder();
    }
  }

  bool avatarBorderEnabled(const ConfigService* config) {
    return config == nullptr || config->config().controlCenter.showAvatarBorder;
  }

  void applyAvatarChrome(Image* avatar, bool highlighted, bool showBorder) {
    if (avatar == nullptr) {
      return;
    }
    if (!showBorder) {
      avatar->setBorder(colorSpecFromRole(ColorRole::Primary), 0.0F);
      return;
    }
    const float borderWidth = Style::borderWidth * 3.0F;
    if (highlighted) {
      avatar->setBorder(colorSpecFromRole(ColorRole::Hover), borderWidth);
      return;
    }
    avatar->setBorder(colorSpecFromRole(ColorRole::Primary), borderWidth);
  }

} // namespace

HomeTab::HomeTab(const ControlCenterServices& services)
    : m_mpris(services.mpris), m_httpClient(services.httpClient), m_sysmon(services.sysmon),
      m_weather(services.weather), m_config(services.config), m_accounts(services.accounts),
      m_wallpaper(services.wallpaper),
      m_thumbnails(services.thumbnails), m_services(services.shortcutServices()) {
  if (m_thumbnails != nullptr) {
    m_thumbnailPendingSub = m_thumbnails->subscribePendingUpload([this] {
      if (m_wallpaperBg == nullptr) {
        return;
      }
      PanelManager::instance().requestUpdateOnly();
    });
  }

  // Pre-warm the wallpaper preview thumbnail as soon as the wallpaper changes,
  // even while the control center is closed, so it is already decoded by the
  // time the panel opens. Uses the last preview size the home card requested.
  if (m_wallpaper != nullptr) {
    m_wallpaperChangedConn = m_wallpaper->changed().connect([this] {
      if (m_thumbnails != nullptr && m_loadedWallpaperSize > 0) {
        ensureWallpaperThumbnail(m_wallpaper->currentPath(), m_loadedWallpaperSize);
      }
      if (m_wallpaperBg != nullptr) {
        PanelManager::instance().requestUpdateOnly();
      }
    });
  }
}

HomeTab::~HomeTab() {
  if (m_thumbnails != nullptr && !m_loadedWallpaperPath.empty()) {
    m_thumbnails->release(m_loadedWallpaperPath, m_loadedWallpaperSize);
  }
}

std::unique_ptr<Flex> HomeTab::create() {
  const float scale = contentScale();
  const Config defaultCfg{};
  const Config& cfg = m_config != nullptr ? m_config->config() : defaultCfg;
  const auto* pack = activeVisualPack(cfg);
  const VisualPackConfig::LayoutControlCenter defaultLayout;
  const auto& layout = pack != nullptr ? pack->layout.controlCenter : defaultLayout;
  const bool showShortcuts = layout.showShortcuts.value_or(true);
  const bool showSystemRow = layout.showSystemRow.value_or(true);
  const bool showBottomNav = layout.showBottomNav.value_or(true);
  const bool showFooter = layout.showFooter.value_or(true);

  auto tab = ui::column({
      .out = &m_rootLayout,
      .align = FlexAlign::Stretch,
      .gap = Style::spaceMd * scale,
  });

  // --- User card ---
  auto userCard = ui::column({
      .out = &m_userCard,
      .justify = FlexJustify::Center,
      .minHeight = kHomeProfileCardHeight * scale,
      .maxHeight = kHomeProfileCardHeight * scale,
      .height = kHomeProfileCardHeight * scale,
      .configure = [scale, opacity = panelCardOpacity()](Flex& card) { applyHomeCardStyle(card, scale, opacity); },
  });

  {
    const float wallpaperRadius = std::max(0.0F, Style::scaledRadiusXl(scale) - Style::borderWidth);
    userCard->addChild(
        ui::image({
            .out = &m_wallpaperPlaceholder,
            .fit = ImageFit::Cover,
            .radius = wallpaperRadius,
            .participatesInLayout = false,
            .configure = [](Image& image) { image.setZIndex(-2); },
        })
    );

    userCard->addChild(
        ui::image({
            .out = &m_wallpaperBg,
            .fit = ImageFit::Cover,
            .radius = wallpaperRadius,
            .participatesInLayout = false,
            .configure = [](Image& image) {
              image.setZIndex(-1);
              image.setOpacity(0.0F);
            },
        })
    );
  }

  const float washAvatarSize = homeAvatarSize(scale);
  const auto& effects = aurora::neon::effectsRuntime();
  const float washWidth = washAvatarSize * 6.0F;
  const float washHeight = washAvatarSize * 2.6F;
  std::unique_ptr<Box> identityWash;
  if (effects.washColor.has_value()) {
    identityWash = aurora::neon::makeAmbientWash(washWidth, washHeight, *effects.washColor, 0.10F);
  } else {
    identityWash = aurora::neon::makeAmbientWash(washWidth, washHeight, ColorRole::Primary, 0.10F);
  }
  identityWash->setZIndex(-1);
  identityWash->setPosition(-washAvatarSize * 1.2F, -washAvatarSize * 0.4F);
  userCard->addChild(std::move(identityWash));
  buildHazeLayer(*userCard, scale);

  m_radiusChangedConn = Style::cornerRadiusChanged().connect([this] {
    if (m_wallpaperBg == nullptr) {
      return;
    }
    const float radius = std::max(0.0F, Style::scaledRadiusXl(contentScale()) - Style::borderWidth);
    for (Image* layer : {m_wallpaperPlaceholder, m_wallpaperBg}) {
      if (layer != nullptr) {
        layer->setRadius(radius);
      }
    }
  });

  const float avatarSize = homeAvatarSize(scale);
  const bool circularAvatar = m_config == nullptr || m_config->config().shell.circularAvatar;
  m_avatarBorderShown = avatarBorderEnabled(m_config);
  const bool showAvatarBorder = m_avatarBorderShown;
  const auto openUserSettings = [] {
    PanelManager::instance().closeSettingsWindow();
    PanelManager::instance().openSettingsWindow("shell");
  };

  auto avatarArea = ui::inputArea({});
  avatarArea->setSize(avatarSize, avatarSize);
  avatarArea->setHitShape(circularAvatar ? InputArea::HitShape::Circle : InputArea::HitShape::Rect);
  avatarArea->setFocusable(true);
  avatarArea->setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER);
  avatarArea->setOnClick([openUserSettings](const InputArea::PointerData&) { openUserSettings(); });
  avatarArea->setOnKeyDown([openUserSettings](const InputArea::KeyData& key) {
    if (key.pressed && KeybindMatcher::matches(KeybindAction::Validate, key.sym, key.modifiers)) {
      openUserSettings();
    }
  });
  m_userAvatarArea = avatarArea.get();
  const float glowSize = avatarSize * 1.9F;
  std::unique_ptr<Box> avatarGlow;
  if (effects.glowColor.has_value()) {
    avatarGlow = aurora::neon::makeGlowOrb(glowSize, *effects.glowColor, 0.26F);
  } else {
    avatarGlow = aurora::neon::makeGlowOrb(glowSize, ColorRole::Tertiary, 0.26F);
  }
  avatarGlow->setPosition((avatarSize - glowSize) * 0.5F, (avatarSize - glowSize) * 0.5F);
  avatarArea->addChild(std::move(avatarGlow));
  avatarArea->addChild(
      ui::image({
          .out = &m_userAvatar,
          .fit = ImageFit::Cover,
          .radius = circularAvatar ? avatarSize * 0.5F : Style::scaledRadiusLg(scale),
          .padding = 1.0F * scale,
          .width = avatarSize,
          .height = avatarSize,
          .configure = [showAvatarBorder](Image& image) {
            applyAvatarChrome(&image, false, showAvatarBorder);
            image.setHitTestVisible(false);
            image.setAsyncReadyCallback([] { PanelManager::instance().refresh(); });
          },
      })
  );
  avatarArea->setOnEnter([this](const InputArea::PointerData&) { syncAvatarChrome(); });
  avatarArea->setOnLeave([this] { syncAvatarChrome(); });
  avatarArea->setOnFocusGain([this] { syncAvatarChrome(); });
  avatarArea->setOnFocusLoss([this] { syncAvatarChrome(); });
  const auto configureUserDetailLabel = [scale](Label& label) {
    label.setShadow(colorSpecFromRole(ColorRole::Shadow, 0.36F), 0.0F, 1.0F * scale);
  };
  auto userRow = ui::row(
      {.align = FlexAlign::Center, .gap = Style::spaceMd * scale}, std::move(avatarArea),
      ui::column(
          {.out = &m_userMain,
           .align = FlexAlign::Stretch,
           .justify = FlexJustify::Center,
           .gap = Style::spaceXs * 0.5F * scale,
           .minHeight = avatarSize,
           .width = 0.0F,
           .height = avatarSize,
           .flexGrow = 1.0F},
          ui::label({
              .text = "Aurora",
              .fontSize = Style::fontSizeTitle * 1.12F * scale,
              .fontWeight = FontWeight::Bold,
              .color = colorSpecFromRole(ColorRole::OnSurface),
              .configure = [scale](Label& label) { aurora::neon::applyTextGlow(label, scale); },
          }),
          ui::label({
              .text = versionOnlyLine(),
              .fontSize = Style::fontSizeCaption * scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .configure = configureUserDetailLabel,
          }),
          ui::label({
              .text = studioLine(),
              .fontSize = Style::fontSizeCaption * scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .configure = configureUserDetailLabel,
          }),
          ui::label({
              .out = &m_userHost,
              .text = identityUserLine(),
              .fontSize = Style::fontSizeCaption * scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .configure = configureUserDetailLabel,
          }),
          ui::label({
              .out = &m_userUptime,
              .text = "…",
              .fontSize = Style::fontSizeCaption * scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .configure = configureUserDetailLabel,
          }),
          ui::label({
              .out = &m_userVersion,
              .text = auroraVersionLine(),
              .fontSize = Style::fontSizeCaption * scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .configure = configureUserDetailLabel,
          }),
          ui::label({
              .out = &m_userCompositor,
              .text = compositorLine(std::nullopt),
              .fontSize = Style::fontSizeCaption * scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .configure = configureUserDetailLabel,
          })
      )
  );
  userCard->addChild(std::move(userRow));

  // Wallpaper panel: full-card keyboard target; carved pointer target leaves the avatar clickable.
  const auto openWallpaperPanel = [] { PanelManager::instance().togglePanel("wallpaper"); };
  m_userCardKeyboardArea =
      addCardOverlay(*m_userCard, openWallpaperPanel, {.keyboardFocus = true, .pointerHitTest = false});
  m_userCardArea = addCardOverlay(*m_userCard, openWallpaperPanel, {.keyboardFocus = false, .pointerHitTest = true});

  tab->addChild(std::move(userCard));

  auto bottomRow = ui::row({
      .out = &m_bottomRow,
      .align = FlexAlign::Stretch,
      .gap = Style::spaceMd * scale,
      .minHeight = kHomeInfoRowHeight * scale,
      .maxHeight = kHomeInfoRowHeight * scale,
      .fillWidth = true,
      .height = kHomeInfoRowHeight * scale,
  });

  // --- Media ---
  auto mediaCard = ui::column({
      .out = &m_mediaCard,
      .justify = FlexJustify::Center,
      .gap = Style::spaceXs * scale,
      .fillWidth = true,
      .fillHeight = true,
      .flexGrow = 1.6F,
      .configure = [scale, opacity = panelCardOpacity()](Flex& card) {
        applyHomeCardStyle(card, scale, opacity, ColorRole::Secondary);
      },
  });

  const float artSize = Style::controlHeightLg * 1.22F * scale;
  auto mediaContent = ui::row(
      {.align = FlexAlign::Center, .gap = Style::spaceSm * scale},
      ui::column(
          {.out = &m_mediaArtSlot,
           .align = FlexAlign::Center,
           .justify = FlexJustify::Center,
           .width = artSize,
           .height = artSize},
          ui::glyph({
              .out = &m_mediaArtFallback,
              .glyph = "ban",
              .glyphSize = artSize * 0.55F,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          }),
          ui::image({
              .out = &m_mediaArt,
              .fit = ImageFit::Cover,
              .styleRadius = Style::radiusLg,
              .styleRadiusScale = scale,
              .width = artSize,
              .height = artSize,
              .participatesInLayout = false,
              .configure =
                  [](Image& image) {
                    image.setZIndex(1);
                    image.setAsyncReadyCallback([] { PanelManager::instance().refresh(); });
                  },
          })
      ),
      ui::column(
          {.out = &m_mediaText, .align = FlexAlign::Stretch, .gap = Style::spaceXs * 0.5F * scale, .flexGrow = 1.0F},
          ui::label({
              .out = &m_mediaTrack,
              .text = "...",
              .fontSize = Style::fontSizeBody * 0.95F * scale,
              .color = colorSpecFromRole(ColorRole::OnSurface),
              .maxLines = 1,
              .ellipsize = TextEllipsize::End,
          }),
          ui::label({
              .out = &m_mediaArtist,
              .text = i18n::tr("control-center.home.media.no-active-player"),
              .fontSize = Style::fontSizeCaption * scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .maxLines = 1,
              .ellipsize = TextEllipsize::End,
          }),
          ui::label({
              .out = &m_mediaStatus,
              .text = i18n::tr("control-center.home.media.idle"),
              .fontSize = Style::fontSizeCaption * scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .maxLines = 1,
              .ellipsize = TextEllipsize::End,
          }),
          ui::label({
              .out = &m_mediaProgress,
              .text = " ",
              .fontSize = Style::fontSizeCaption * scale,
              .color = colorSpecFromRole(ColorRole::Secondary),
              .maxLines = 1,
              .ellipsize = TextEllipsize::End,
              .visible = false,
          })
      )
  );
  mediaCard->addChild(std::move(mediaContent));

  // Clicking anywhere on the media card opens the media tab.
  m_mediaCardArea = addCardOverlay(*m_mediaCard, [] { openControlCenterTab("media"); });

  // --- Date/Time + Weather (below media) ---
  auto dateTimeCard = ui::row(
      {.out = &m_dateTimeCard,
       .align = FlexAlign::Center,
       .justify = FlexJustify::Center,
        .gap = Style::spaceLg * scale,
        .minHeight = kHomeInfoRowHeight * scale,
        .maxHeight = kHomeInfoRowHeight * scale,
        .fillWidth = true,
        .height = kHomeInfoRowHeight * scale,
        .flexGrow = 1.0F,
        .configure =
            [scale, opacity = panelCardOpacity()](Flex& card) {
              applyHomeCardStyle(card, scale, opacity, ColorRole::Tertiary);
              card.setDirection(FlexDirection::Horizontal);
             card.setAlign(FlexAlign::Center);
             card.setJustify(FlexJustify::Center);
             card.setGap(Style::spaceLg * scale);
           }},
      ui::label({
          .out = &m_timeLabel,
          .text = formatShellTime(m_config),
          .fontSize = Style::fontSizeTitle * 1.7F * scale,
          .fontWeight = FontWeight::Bold,
          .color = colorSpecFromRole(ColorRole::Primary),
          .configure = [scale](Label& label) { aurora::neon::applyTextGlow(label, scale, ColorRole::Primary, 0.4F); },
      }),
      ui::column(
          {.align = FlexAlign::Start, .justify = FlexJustify::Center, .gap = Style::spaceXs * 0.5F * scale},
          ui::label({
              .out = &m_dateLabel,
              .text = formatShellDate(m_config),
              .fontSize = Style::fontSizeBody * 0.9F * scale,
              .color = colorSpecFromRole(ColorRole::OnSurface),
          }),
          ui::row(
              {.out = &m_weatherRow, .align = FlexAlign::Center, .gap = Style::spaceXs * scale},
              ui::glyph({
                  .out = &m_weatherGlyph,
                  .glyph = "weather-cloud-sun",
                  .glyphSize = Style::fontSizeCaption * 1.12F * scale,
                  .color = colorSpecFromRole(ColorRole::Primary),
              }),
              ui::label({
                  .out = &m_weatherLine,
                  .text = "--",
                  .fontSize = Style::fontSizeCaption * scale,
                  .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              })
          )
      )
  );

  // Opens Weather when weather is enabled, otherwise Calendar.
  m_dateTimeCardArea = addCardOverlay(*m_dateTimeCard, [this] {
    openControlCenterTab(m_weather != nullptr && m_weather->enabled() ? "weather" : "calendar");
  });

  bottomRow->addChild(std::move(mediaCard));
  bottomRow->addChild(std::move(dateTimeCard));

  // --- Shortcuts (right of media + clock) ---
  const auto& shortcuts = cfg.controlCenter.shortcuts;
  std::size_t count = std::min(shortcuts.size(), std::size_t{5});
  if (layout.quickActions.has_value() && *layout.quickActions > 0) {
    count = std::min(count, static_cast<std::size_t>(*layout.quickActions));
  }
  if (!showShortcuts) {
    count = 0;
  }

  auto grid = std::make_unique<GridView>();
  grid->setColumns(kHomeShortcutGridColumns);
  grid->setColumnGap(Style::spaceSm * scale);
  grid->setRowGap(Style::spaceSm * scale);
  grid->setPadding(0.0F);
  grid->setUniformCellSize(true);
  grid->setStretchItems(true);
  grid->setSquareCells(false);
  grid->setMinCellHeight(0.0F);
  grid->setSpanLastItem(true);
  grid->setFlexGrow(0.0F);
  m_shortcutsGrid = grid.get();

  // Keep Shortcut instances across open/close so plugin file watches and runtimes
  // are not recreated on every Control Center open. Match by id/type from config.
  std::vector<std::unique_ptr<Shortcut>> previous;
  previous.reserve(m_shortcutPads.size());
  for (auto& pad : m_shortcutPads) {
    previous.push_back(std::move(pad.shortcut));
  }
  m_shortcutPads.clear();

  auto takeReusable = [&previous](std::string_view type) -> std::unique_ptr<Shortcut> {
    for (auto it = previous.begin(); it != previous.end(); ++it) {
      if (*it != nullptr && (*it)->id() == type) {
        auto found = std::move(*it);
        previous.erase(it);
        return found;
      }
    }
    return nullptr;
  };

  // A plugin shortcut seeds its Luau runtime once, at construction. Plugin settings changed
  // since the last build means every reusable plugin instance is stale, so drop it and let
  // ShortcutRegistry::create() re-seed from the current config. Match on the id syntax, not
  // the registry: a disabled plugin has already left the registry and must not be reused.
  const bool pluginsChanged = m_config != nullptr && !(m_config->config().plugins == m_lastPlugins);
  if (m_config != nullptr) {
    m_lastPlugins = m_config->config().plugins;
  }

  for (std::size_t i = 0; i < count; ++i) {
    const auto& sc = shortcuts[i];
    auto shortcut = takeReusable(sc.type);
    if (shortcut != nullptr && pluginsChanged && scripting::isValidPluginEntryId(sc.type)) {
      shortcut.reset();
    }
    const bool reused = shortcut != nullptr;
    if (!reused) {
      shortcut = ShortcutRegistry::create(sc.type, m_services);
    }
    if (shortcut == nullptr) {
      continue;
    }
    if (reused) {
      shortcut->onPanelOpen();
    }

    const bool showLabels = layout.showShortcutLabels.value_or(cfg.controlCenter.showShortcutLabels);
    const std::string label = shortcut->displayLabel();
    const bool enabled = shortcut->enabled();
    const bool isActive = shortcut->isToggle() && shortcut->active();

    const std::size_t padIdx = m_shortcutPads.size();
    auto btn = ui::button({
        .text = showLabels ? std::optional<std::string>{label} : std::nullopt,
        .glyph = shortcut->displayIcon(),
        .glyphSize = Style::fontSizeTitle * 1.35F * scale,
        .contentAlign = showLabels ? ButtonContentAlign::Start : ButtonContentAlign::Center,
        .minHeight = 0.0F,
        .padding = Style::spaceSm * scale,
        .gap = Style::spaceXs * scale,
        .styleRadius = Style::radiusXl,
        .styleRadiusScale = scale,
        .onClick =
            [this, padIdx] {
              if (padIdx < m_shortcutPads.size()) {
                m_shortcutPads[padIdx].shortcut->onClick();
              }
            },
        .onRightClick =
            [this, padIdx] {
              if (padIdx < m_shortcutPads.size()) {
                m_shortcutPads[padIdx].shortcut->onRightClick();
              }
            },
        .configure =
            [enabled, isActive, showLabels, fillOpacity = panelCardOpacity(), scale](Button& button) {
              button.setDirection(FlexDirection::Vertical);
              button.setJustify(FlexJustify::Center);
              if (showLabels) {
                // Stretch so the label width follows the cell; Center uses intrinsic text
                // width and fights setMaxWidth.
                button.setAlign(FlexAlign::Stretch);
                if (button.label() != nullptr) {
                  button.label()->setFontSize(Style::fontSizeMini * scale);
                  button.label()->setMaxLines(1);
                  button.label()->setTextAlign(TextAlign::Center);
                }
              } else {
                button.setAlign(FlexAlign::Center);
              }
              applyShortcutButtonStyle(button, enabled, isActive, fillOpacity, scale);
            },
    });

    Button* btnPtr = btn.get();
    if (auto* ia = btnPtr->inputArea(); ia != nullptr) {
      ia->setOnAxisHandler([this, padIdx](const InputArea::PointerData& data) -> bool {
        if (data.axis != WL_POINTER_AXIS_VERTICAL_SCROLL || padIdx >= m_shortcutPads.size()) {
          return false;
        }
        const float steps = data.scrollSteps();
        if (steps == 0.0F) {
          return false;
        }
        // Scroll up moves forward (toward performance); Wayland reports up as a negative delta.
        m_shortcutPads[padIdx].shortcut->onScroll(steps > 0.0F ? -1 : 1);
        return true;
      });
    }
    ShortcutPad pad;
    pad.shortcut = std::move(shortcut);
    pad.button = btnPtr;
    pad.glyph = btnPtr->glyph();
    pad.label = btnPtr->label();
    m_shortcutPads.push_back(std::move(pad));
    grid->addChild(std::move(btn));
  }

  if (m_shortcutPads.size() <= kHomeStackedShortcutMax) {
    grid->setColumns(1);
    grid->setFlexGrow(0.0F);
  }

  if (!m_shortcutPads.empty()) {
    tab->addChild(std::move(grid));
  } else {
    m_shortcutsGrid = nullptr;
  }
  tab->addChild(std::move(bottomRow));

  auto systemRow = ui::row({
      .align = FlexAlign::Stretch,
      .gap = Style::spaceSm * scale,
      .minHeight = kHomeSystemRowHeight * scale,
      .maxHeight = kHomeSystemRowHeight * scale,
      .fillWidth = true,
      .height = kHomeSystemRowHeight * scale,
  });

  const auto addSystemRingCard = [this, scale, opacity = panelCardOpacity(), &systemRow](
                                     std::string_view title, ColorRole role, HomeSystemRing& slot
                                 ) {
    auto card = ui::column({
        .align = FlexAlign::Center,
        .justify = FlexJustify::Center,
        .gap = Style::spaceXs * 0.5F * scale,
        .minHeight = kHomeSystemRowHeight * scale,
        .maxHeight = kHomeSystemRowHeight * scale,
        .height = kHomeSystemRowHeight * scale,
        .flexGrow = 1.0F,
        .configure = [scale, opacity, role](Flex& section) {
          applyHomeCardStyle(section, scale, opacity, role);
          section.setAlign(FlexAlign::Center);
          section.setJustify(FlexJustify::Center);
          section.setGap(Style::spaceXs * 0.5F * scale);
          section.setPadding(Style::spaceSm * scale);
        },
    });

    const float ringSize = 48.0F * scale;
    auto ring = std::make_unique<Ring>();
    ring->setThickness(5.0F * scale);
    ring->setSize(ringSize, ringSize);
    ring->setFill(colorSpecFromRole(role));
    ring->setTrack(colorSpecFromRole(ColorRole::SurfaceContainer));
    slot.ring = ring.get();
    card->addChild(std::move(ring));

    card->addChild(
        ui::label({
            .out = &slot.value,
            .text = "--",
            .fontSize = Style::fontSizeBody * scale,
            .fontWeight = FontWeight::Bold,
            .color = colorSpecFromRole(role),
            .maxLines = 1,
            .ellipsize = TextEllipsize::End,
        })
    );
    card->addChild(
        ui::label({
            .text = std::string(title),
            .fontSize = Style::fontSizeMini * scale,
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
            .maxLines = 1,
            .ellipsize = TextEllipsize::End,
        })
    );
    systemRow->addChild(std::move(card));
  };

  addSystemRingCard(i18n::tr("control-center.system.titles.cpu"), ColorRole::Primary, m_systemRings[0]);
  addSystemRingCard(i18n::tr("control-center.system.titles.memory"), ColorRole::Secondary, m_systemRings[1]);
  addSystemRingCard(i18n::tr("control-center.home.desktop-usage"), ColorRole::Tertiary, m_systemRings[2]);
  addSystemRingCard(i18n::tr("control-center.system.titles.network"), ColorRole::Primary, m_systemRings[3]);
  if (showSystemRow) {
    tab->addChild(std::move(systemRow));
  } else {
    m_systemRings = {};
  }

  struct HomeNavEntry {
    std::string id;
    std::string glyph;
    std::string label;
    std::function<void()> onClick;
  };
  std::vector<HomeNavEntry> navEntries{
      {"appearance", "adjustments-horizontal", i18n::tr("control-center.home.bottom-nav.appearance"),
       [] { PanelManager::instance().openSettingsWindow("appearance"); }},
      {"panels", "layout-bottombar", i18n::tr("control-center.home.bottom-nav.panels-dock"),
       [] { PanelManager::instance().openSettingsWindow("panels"); }},
      {"widgets", "layout-board", i18n::tr("control-center.home.bottom-nav.widgets"),
       [] { PanelManager::instance().openSettingsWindow("desktop"); }},
      {"niri", "niri", i18n::tr("control-center.home.bottom-nav.niri"),
       [] { PanelManager::instance().openSettingsWindow("niri"); }},
      {"network", "wifi", i18n::tr("control-center.home.bottom-nav.network"),
       [] { PanelManager::instance().openSettingsWindow("network"); }},
  };
  if (layout.bottomNavOrder.has_value() && !layout.bottomNavOrder->empty()) {
    std::vector<HomeNavEntry> reordered;
    for (const auto& id : *layout.bottomNavOrder) {
      const auto it = std::ranges::find(navEntries, id, &HomeNavEntry::id);
      if (it != navEntries.end()) {
        reordered.push_back(*it);
      }
    }
    for (const auto& entry : navEntries) {
      if (!std::ranges::any_of(reordered, [&entry](const HomeNavEntry& item) { return item.id == entry.id; })) {
        reordered.push_back(entry);
      }
    }
    navEntries = std::move(reordered);
  }

  auto bottomNav = ui::row({
      .align = FlexAlign::Stretch,
      .gap = Style::spaceXs * scale,
      .minHeight = kHomeBottomNavHeight * scale,
      .maxHeight = kHomeBottomNavHeight * scale,
      .fillWidth = true,
      .height = kHomeBottomNavHeight * scale,
  });
  for (const auto& entry : navEntries) {
    bottomNav->addChild(
        ui::button({
            .text = entry.label,
            .glyph = entry.glyph,
            .fontSize = Style::fontSizeMini * scale,
            .glyphSize = Style::fontSizeBody * scale,
            .contentAlign = ButtonContentAlign::Center,
            .minHeight = kHomeBottomNavHeight * scale,
            .maxHeight = kHomeBottomNavHeight * scale,
            .flexGrow = 1.0F,
            .onClick = entry.onClick,
            .configure = [scale, opacity = panelCardOpacity()](Button& button) {
              applyHomeCardStyle(button, scale, opacity);
              button.setDirection(FlexDirection::Vertical);
              button.setAlign(FlexAlign::Center);
              button.setJustify(FlexJustify::Center);
              button.setGap(Style::spaceXs * 0.5F * scale);
              if (button.label() != nullptr) {
                button.label()->setFontWeight(FontWeight::Bold);
                button.label()->setMaxLines(1);
                button.label()->setTextAlign(TextAlign::Center);
              }
            },
        })
    );
  }
  if (showBottomNav) {
    tab->addChild(std::move(bottomNav));
  }

  if (showFooter) {
    tab->addChild(ui::row(
        {
            .align = FlexAlign::Center,
            .justify = FlexJustify::Center,
            .minHeight = kHomeFooterHeight * scale,
        },
        ui::label({
            .text = studioLine(),
            .fontSize = Style::fontSizeCaption * 0.85F * scale,
            .color = colorSpecFromRole(ColorRole::Secondary, 0.9F),
            .opacity = 0.75F,
            .configure = [scale](Label& label) {
              aurora::neon::applyTextGlow(label, scale, ColorRole::Secondary, 0.26F);
            },
        })
    ));
  }

  syncSystemRings();
  return tab;
}

std::unique_ptr<Flex> HomeTab::createHeaderActions() {
  const float scale = contentScale();
  auto row = ui::row(
      {.align = FlexAlign::Center, .gap = Style::spaceSm * scale},
      ui::button({
          .out = &m_settingsButton,
          .glyph = "settings",
          .onClick = [] { PanelManager::instance().openSettingsWindow(); },
          .configure = [scale](Button& button) { panel_button_style::configureHeaderIconButton(button, scale); },
      }),
      ui::button({
          .out = &m_sessionButton,
          .glyph = "shutdown",
          .onClick = [] { PanelManager::instance().togglePanel("session"); },
          .configure = [scale](Button& button) { panel_button_style::configureHeaderIconButton(button, scale); },
      })
  );
  syncHeaderActions();
  return row;
}

void HomeTab::doLayout(Renderer& renderer, float contentWidth, float bodyHeight) {
  if (m_rootLayout == nullptr) {
    return;
  }

  (void)bodyHeight;
  const float homeScale = contentScale();
  const float infoRowHeight = kHomeInfoRowHeight * homeScale;
  if (m_mediaCard != nullptr) {
    m_mediaCard->setMinHeight(infoRowHeight);
    m_mediaCard->setMaxHeight(infoRowHeight);
  }
  if (m_dateTimeCard != nullptr) {
    m_dateTimeCard->setMinHeight(infoRowHeight);
    m_dateTimeCard->setMaxHeight(infoRowHeight);
  }
  if (m_bottomRow != nullptr) {
    m_bottomRow->setMinHeight(infoRowHeight);
    m_bottomRow->setMaxHeight(infoRowHeight);
  }
  if (m_userCard != nullptr) {
    const float cardHeight = kHomeProfileCardHeight * homeScale;
    m_userCard->setMinHeight(cardHeight);
    m_userCard->setMaxHeight(cardHeight);
    m_userCard->setSize(m_userCard->width(), cardHeight);
  }
  if (m_userAvatar != nullptr && m_userMain != nullptr) {
    const float userMainHeight = std::max(1.0F, m_userAvatar->height());
    m_userMain->setMinHeight(userMainHeight);
    m_userMain->setSize(m_userMain->width(), userMainHeight);
  }
  if (m_shortcutsGrid != nullptr && !m_shortcutPads.empty()) {
    const float gridHeight = std::round(kHomeShortcutGridHeight * homeScale);
    const bool stacked = m_shortcutPads.size() <= kHomeStackedShortcutMax;
    const float gridWidth = stacked ? std::min(contentWidth, kHomeShortcutGridColumnsCount * gridHeight)
                                    : contentWidth;
    m_shortcutsGrid->setFlexGrow(0.0F);
    m_shortcutsGrid->setSize(gridWidth, gridHeight);
  }
  m_rootLayout->setSize(contentWidth, bodyHeight);
  m_rootLayout->layout(renderer);

  // Cap shortcut labels to the button's content width after cells are sized (avoids elide from grid math mismatch).
  if (!m_shortcutPads.empty() && m_shortcutsGrid != nullptr) {
    const float scale = contentScale();
    for (auto& pad : m_shortcutPads) {
      if (pad.label == nullptr) {
        continue;
      }
      float inner = 1.0F;
      if (pad.button != nullptr && pad.button->width() > 1.0F) {
        inner = std::max(1.0F, pad.button->width() - pad.button->paddingLeft() - pad.button->paddingRight());
      } else {
        const float gridW = m_shortcutsGrid->width();
        const float innerGrid =
            std::max(1.0F, gridW - m_shortcutsGrid->paddingLeft() - m_shortcutsGrid->paddingRight());
        const std::size_t cols = std::max<std::size_t>(1, std::min(m_shortcutsGrid->columns(), m_shortcutPads.size()));
        const float cellWidth =
            (innerGrid - static_cast<float>(cols - 1) * m_shortcutsGrid->columnGap()) / static_cast<float>(cols);
        inner = std::max(1.0F, cellWidth - 2.0F * Style::spaceSm * scale);
      }
      pad.label->setMaxWidth(inner);
    }
  }

  const auto innerWidth = [](Flex* card) {
    if (card == nullptr) {
      return 1.0F;
    }
    return std::max(1.0F, card->width() - (card->paddingLeft() + card->paddingRight()));
  };
  const float dateTimeWrap = innerWidth(m_dateTimeCard);
  if (m_timeLabel != nullptr) {
    m_timeLabel->setMaxWidth(dateTimeWrap);
    m_timeLabel->setMaxLines(1);
  }

  float dateTimeRightWrap = dateTimeWrap;
  if (m_timeLabel != nullptr && m_dateTimeCard != nullptr) {
    dateTimeRightWrap = std::max(1.0F, dateTimeWrap - m_timeLabel->width() - m_dateTimeCard->gap());
  }
  if (m_dateLabel != nullptr) {
    m_dateLabel->setMaxWidth(dateTimeRightWrap);
    m_dateLabel->setMaxLines(1);
  }
  if (m_weatherLine != nullptr) {
    const float weatherTextWrap = std::max(
        1.0F,
        dateTimeRightWrap
            - (m_weatherGlyph != nullptr ? m_weatherGlyph->width() : 0.0F)
            - Style::spaceXs * contentScale()
    );
    m_weatherLine->setMaxWidth(weatherTextWrap);
    m_weatherLine->setMaxLines(1);
    m_weatherLine->setEllipsize(TextEllipsize::End);
  }
  // Grow the album art square to fill the media card height so the row feels balanced
  // when the card flex-grows. A later bottom-row min-height pass can change the card
  // height, so this runs again after that final layout pass below.
  resizeMediaArtToCard();

  // Keep the media card height stable: one ellipsized line each, capped to the
  // text column width. Wrapping a long title used to grow this card and stretch
  // the adjacent shortcut buttons (same bottom-row height).
  const float mediaTextWrap = m_mediaText != nullptr ? innerWidth(m_mediaText) : 1.0F;
  for (Label* label : {m_mediaTrack, m_mediaArtist, m_mediaStatus, m_mediaProgress}) {
    if (label != nullptr) {
      label->setMaxWidth(mediaTextWrap);
      label->setMaxLines(1);
      label->setEllipsize(TextEllipsize::End);
    }
  }

  if (m_userCard != nullptr) {
    const float userWrap = innerWidth(m_userCard);
    for (Label* label : {m_userHost, m_userUptime, m_userVersion, m_userCompositor}) {
      if (label != nullptr) {
        label->setMaxWidth(userWrap);
        label->setMaxLines(1);
      }
    }
  }

  if (m_userAvatar != nullptr && m_userMain != nullptr) {
    const float scale = contentScale();
    const float minAvatar = homeAvatarSize(scale);
    const float desiredAvatar = std::max(minAvatar, m_userMain->height());
    if (std::abs(m_userAvatar->width() - desiredAvatar) > 0.5F) {
      m_userAvatar->setSize(desiredAvatar, desiredAvatar);
      m_userAvatar->setPadding(1.0F * scale);
    }
    const bool circularAvatar = m_config == nullptr || m_config->config().shell.circularAvatar;
    if (circularAvatar) {
      m_userAvatar->setRadius(desiredAvatar * 0.5F);
    } else {
      m_userAvatar->setStyleRadius(Style::radiusLg, scale);
    }
    if (m_userAvatarArea != nullptr) {
      m_userAvatarArea->setHitShape(circularAvatar ? InputArea::HitShape::Circle : InputArea::HitShape::Rect);
    }
    m_userMain->setMinHeight(desiredAvatar);
    m_userMain->setSize(m_userMain->width(), desiredAvatar);
  }

  if (m_shortcutsGrid != nullptr && !m_shortcutPads.empty()) {
    const float scale = contentScale();
    const float gridW = m_shortcutsGrid->width();
    const float innerGridW = std::max(1.0F, gridW - m_shortcutsGrid->paddingLeft() - m_shortcutsGrid->paddingRight());
    const std::size_t cols = std::max<std::size_t>(1, std::min(m_shortcutsGrid->columns(), m_shortcutPads.size()));
    const float cellWidth = std::max(
        1.0F, (innerGridW - static_cast<float>(cols - 1) * m_shortcutsGrid->columnGap()) / static_cast<float>(cols)
    );
    const float cellSide = cellWidth * kHomeShortcutSquareTrim;
    const bool showLabels = m_config != nullptr ? m_config->config().controlCenter.showShortcutLabels : true;
    for (auto& pad : m_shortcutPads) {
      if (pad.glyph == nullptr) {
        continue;
      }
      if (showLabels) {
        pad.glyph->setGlyphSize(Style::fontSizeTitle * 1.35F * scale);
      } else {
        const float dynamicGlyphSize = std::clamp(cellSide * 0.28F, 22.0F * scale, 44.0F * scale);
        pad.glyph->setGlyphSize(dynamicGlyphSize);
      }
    }
    m_shortcutsGrid->setSize(gridW, std::round(kHomeShortcutGridHeight * scale));
  }

  bool artSizeChanged = false;
  for (int pass = 0; pass < kHomeMediaArtLayoutPassLimit; ++pass) {
    m_rootLayout->layout(renderer);
    artSizeChanged = resizeMediaArtToCard();
    if (!artSizeChanged) {
      break;
    }
  }
  if (artSizeChanged) {
    // Keep the final tree consistent even if an unusual layout combination hits the pass cap.
    m_rootLayout->layout(renderer);
  }
  layoutWallpaperBackground(renderer);
  layoutCardOverlays();
  if (m_weatherGlyph != nullptr) {
    m_weatherGlyph->measure(renderer);
  }
}

InputArea* HomeTab::addCardOverlay(Flex& card, std::function<void()> onActivate) {
  return addCardOverlay(card, std::move(onActivate), CardOverlayOptions{});
}

InputArea* HomeTab::addCardOverlay(Flex& card, std::function<void()> onActivate, CardOverlayOptions options) {
  auto area = ui::inputArea({});
  area->setParticipatesInLayout(false);
  area->setZIndex(3);
  area->setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER);
  if (!options.pointerHitTest) {
    area->setHitTestVisible(false);
  }
  if (options.keyboardFocus) {
    area->setFocusable(true);
  } else {
    area->setFocusable(false);
    area->setTabStop(false);
  }

  Flex* cardPtr = &card;
  InputArea* areaPtr = area.get();
  std::function<void()> activate = std::move(onActivate);

  const float scale = contentScale();
  const auto setHovered = [cardPtr, scale](bool hovered) {
    applyHomeCardHover(*cardPtr, hovered, scale);
    PanelManager::instance().requestRedraw();
  };

  if (options.pointerHitTest) {
    area->setOnEnter([setHovered](const InputArea::PointerData&) { setHovered(true); });
    area->setOnLeave([setHovered, areaPtr] {
      if (areaPtr->focused()) {
        return;
      }
      setHovered(false);
    });
    area->setOnClick([activate](const InputArea::PointerData&) { activate(); });
  }
  if (options.keyboardFocus) {
    area->setOnFocusGain([setHovered] { setHovered(true); });
    area->setOnFocusLoss([setHovered, areaPtr] {
      if (areaPtr->hovered()) {
        return;
      }
      setHovered(false);
    });
    area->setOnKeyDown([activate](const InputArea::KeyData& key) {
      if (key.pressed && KeybindMatcher::matches(KeybindAction::Validate, key.sym, key.modifiers)) {
        activate();
      }
    });
  }

  return static_cast<InputArea*>(card.addChild(std::move(area)));
}

void HomeTab::layoutCardOverlays() {
  const auto cover = [](Flex* card, InputArea* area) {
    if (card == nullptr || area == nullptr) {
      return;
    }
    area->setPosition(0.0F, 0.0F);
    area->setSize(card->width(), card->height());
  };
  cover(m_mediaCard, m_mediaCardArea);
  cover(m_dateTimeCard, m_dateTimeCardArea);
  cover(m_userCard, m_userCardKeyboardArea);

  // The pointer overlay must not swallow the avatar's own click, so start it just past the
  // avatar's right edge; the avatar (a nested InputArea) keeps the carved-out left region.
  if (m_userCard != nullptr && m_userCardArea != nullptr) {
    float left = 0.0F;
    if (m_userAvatar != nullptr) {
      float ax = 0.0F, ay = 0.0F, cx = 0.0F, cy = 0.0F;
      Node::absolutePosition(m_userAvatar, ax, ay);
      Node::absolutePosition(m_userCard, cx, cy);
      left = std::max(0.0F, (ax - cx) + m_userAvatar->width() + Style::spaceMd * contentScale());
    }
    m_userCardArea->setPosition(left, 0.0F);
    m_userCardArea->setSize(std::max(0.0F, m_userCard->width() - left), m_userCard->height());
  }
}

bool HomeTab::resizeMediaArtToCard() {
  if (m_mediaCard == nullptr || m_mediaArt == nullptr || m_mediaArtSlot == nullptr) {
    return false;
  }

  const float scale = contentScale();
  const float minArt = Style::controlHeightLg * 1.22F * scale;
  const float maxArt = Style::controlHeightLg * 2.6F * scale;
  const float available =
      std::max(0.0F, m_mediaCard->height() - m_mediaCard->paddingTop() - m_mediaCard->paddingBottom());
  const float desired = std::clamp(available, minArt, maxArt);
  if (std::abs(m_mediaArtSlot->width() - desired) <= 0.5F) {
    return false;
  }

  m_mediaArtSlot->setSize(desired, desired);
  m_mediaArt->setSize(desired, desired);
  m_mediaArt->setStyleRadius(Style::radiusLg, scale);
  if (m_mediaArtFallback != nullptr) {
    m_mediaArtFallback->setGlyphSize(desired * 0.55F);
  }
  return true;
}

void HomeTab::layoutWallpaperBackground(Renderer& renderer) {
  if (m_userCard == nullptr || m_wallpaperBg == nullptr) {
    return;
  }

  // The wallpaper sits one border width inside the card so a hover or focus stroke has a gap of
  // its own to fill; the card fill is cleared behind it, so that gap reads as panel background.
  const float bw = Style::borderWidth;
  const float cw = std::max(0.0F, m_userCard->width() - bw * 2.0F);
  const float ch = std::max(0.0F, m_userCard->height() - bw * 2.0F);
  const float radius = std::max(0.0F, Style::scaledRadiusXl(contentScale()) - bw);

  const Color surface = colorForRole(ColorRole::Surface);
  const Color translucentSurface = rgba(surface.r, surface.g, surface.b, surface.a * 0.9F);
  const Color transparentSurface = rgba(surface.r, surface.g, surface.b, 0.0F);
  const ImageScrim scrim{
      .direction = GradientDirection::Horizontal,
      .stops =
          {GradientStop{0.0F, translucentSurface}, GradientStop{0.25F, translucentSurface},
           GradientStop{0.9F, transparentSurface}, GradientStop{1.0F, transparentSurface}},
      .enabled = true,
  };

  for (Image* layer : {m_wallpaperPlaceholder, m_wallpaperBg}) {
    if (layer == nullptr) {
      continue;
    }
    layer->setPosition(bw, bw);
    layer->setSize(cw, ch);
    layer->setRadius(radius);
    layer->setScrim(scrim);
  }

  syncWallpaperBackground(renderer);
}

void HomeTab::syncUserCardFill() {
  if (m_userCard == nullptr) {
    return;
  }
  // Only a fully opaque layer counts: keeping the fill through a crossfade avoids a flash of
  // panel background under a half-faded wallpaper.
  const bool wallpaperCovers = m_placeholderReady || m_crispOpaque;
  if (wallpaperCovers) {
    m_userCard->clearFill();
    return;
  }
  m_userCard->setFill(aurora::neon::glassElevatedFill(panelCardOpacity()));
}

void HomeTab::syncWallpaperLayerVisibility() {
  if (m_wallpaperPlaceholder != nullptr) {
    m_wallpaperPlaceholder->setVisible(m_placeholderReady && !m_crispOpaque);
  }
  syncUserCardFill();
}

void HomeTab::ensureWallpaperThumbnail(const std::string& path, int targetPx) {
  if (m_thumbnails == nullptr) {
    return;
  }
  if (path == m_loadedWallpaperPath && targetPx == m_loadedWallpaperSize) {
    return;
  }
  if (!m_loadedWallpaperPath.empty() && m_loadedWallpaperSize > 0) {
    m_thumbnails->release(m_loadedWallpaperPath, m_loadedWallpaperSize);
  }
  if (!path.empty() && targetPx > 0) {
    m_thumbnails->acquire(path, targetPx);
  }
  m_loadedWallpaperPath = path;
  m_loadedWallpaperSize = targetPx;
}

void HomeTab::syncWallpaperBackground(Renderer& renderer) {
  if (m_wallpaperBg == nullptr || m_wallpaperPlaceholder == nullptr) {
    return;
  }

  const std::string path = m_wallpaper != nullptr ? m_wallpaper->currentPath() : std::string{};
  const float renderScale = std::max(1.0F, renderer.renderScale());
  const int targetPx =
      static_cast<int>(std::lround(std::max(m_wallpaperBg->width(), m_wallpaperBg->height()) * renderScale));

  ensureWallpaperThumbnail(path, targetPx);

  if (path.empty()) {
    m_placeholderReady = false;
    m_crispOpaque = false;
    m_wallpaperBg->setVisible(false);
    cancelCrispFade();
    m_wallpaperBg->setOpacity(0.0F);
    m_crispWorkingPath.clear();
    m_crispWorkingSize = 0;
    m_crispShown = false;
    m_crispNeedsFade = false;
    syncWallpaperLayerVisibility();
    return;
  }

  // Instant placeholder: show the resident full-screen wallpaper texture (already
  // in VRAM, mipmapped) so the correct wallpaper appears with no decode wait.
  const TextureHandle resident = m_wallpaper != nullptr ? m_wallpaper->currentTexture() : TextureHandle{};
  m_placeholderReady = resident.valid();
  if (m_placeholderReady) {
    m_wallpaperPlaceholder->setExternalTexture(renderer, resident);
  }

  // Reset the crisp layer when the wallpaper identity or target size changes; the
  // placeholder carries the view until the new card-sized thumbnail is decoded.
  if (path != m_crispWorkingPath || targetPx != m_crispWorkingSize) {
    m_crispWorkingPath = path;
    m_crispWorkingSize = targetPx;
    m_crispShown = false;
    m_crispNeedsFade = false;
    m_crispOpaque = false;
    cancelCrispFade();
    m_wallpaperBg->setOpacity(0.0F);
    m_wallpaperBg->setVisible(false);
  }

  if (m_thumbnails == nullptr || targetPx <= 0 || m_crispShown) {
    syncWallpaperLayerVisibility();
    return;
  }

  m_thumbnails->uploadPending(renderer.textureManager());
  const TextureHandle crisp = m_thumbnails->peek(path, targetPx);
  if (!crisp.valid()) {
    // Still decoding: keep the placeholder; fade the crisp layer in once it lands.
    m_crispNeedsFade = true;
    syncWallpaperLayerVisibility();
    return;
  }

  m_wallpaperBg->setExternalTexture(renderer, crisp);
  m_wallpaperBg->setVisible(true);
  m_crispShown = true;
  if (m_crispNeedsFade) {
    startCrispFade();
  } else {
    // Ready on the first look (cached), so snap in without a crossfade.
    cancelCrispFade();
    m_wallpaperBg->setOpacity(1.0F);
    m_crispOpaque = true;
  }
  syncWallpaperLayerVisibility();
}

void HomeTab::startCrispFade() {
  if (m_wallpaperBg == nullptr) {
    return;
  }
  AnimationManager* animations = m_wallpaperBg->animationManager();
  if (animations == nullptr) {
    m_wallpaperBg->setOpacity(1.0F);
    m_crispOpaque = true;
    syncWallpaperLayerVisibility();
    return;
  }
  cancelCrispFade();
  Image* crisp = m_wallpaperBg;
  m_wallpaperCrispAnimId = animations->animate(
      0.0F, 1.0F, static_cast<float>(Style::animNormal), Easing::EaseOutCubic,
      [crisp](float v) { crisp->setOpacity(v); },
      [this] {
        m_wallpaperCrispAnimId = 0;
        m_crispOpaque = true;
        syncWallpaperLayerVisibility();
        PanelManager::instance().requestRedraw();
      },
      crisp
  );
}

void HomeTab::cancelCrispFade() {
  if (m_wallpaperCrispAnimId != 0 && m_wallpaperBg != nullptr) {
    if (AnimationManager* animations = m_wallpaperBg->animationManager()) {
      animations->cancel(m_wallpaperCrispAnimId);
    }
  }
  m_wallpaperCrispAnimId = 0;
}

void HomeTab::syncHeaderActions() {
  if (m_sessionButton != nullptr) {
    m_sessionButton->setVisible(m_config == nullptr || m_config->config().controlCenter.showSessionButton);
  }
}

void HomeTab::syncAvatarChrome() {
  m_avatarBorderShown = avatarBorderEnabled(m_config);
  const bool highlighted = m_userAvatarArea != nullptr && (m_userAvatarArea->focused() || m_userAvatarArea->hovered());
  applyAvatarChrome(m_userAvatar, highlighted, m_avatarBorderShown);
  PanelManager::instance().requestRedraw();
}

void HomeTab::buildHazeLayer(Flex& card, float scale) {
  m_hazeTimer.stop();
  m_hazeNodes.clear();
  if (m_config == nullptr) {
    return;
  }
  const Config& cfg = m_config->config();
  const auto* pack = activeVisualPack(cfg);
  if (pack == nullptr) {
    return;
  }
  const auto requested = pack->layout.controlCenter.hazeParticles.value_or(0);
  const auto count = std::clamp<std::int32_t>(requested, 0, 6);
  if (count <= 0) {
    return;
  }
  const auto& runtime = aurora::neon::effectsRuntime();
  if (!runtime.enabled || !aurora::neon::effectsSurfaceRuntime(aurora::neon::EffectSurface::ControlCenter).enabled) {
    return;
  }
  for (std::int32_t i = 0; i < count; ++i) {
    const auto role = i % 2 == 0 ? ColorRole::Secondary : ColorRole::Primary;
    const float size = (140.0F + static_cast<float>(i) * 48.0F) * scale;
    auto orb = aurora::neon::makeGlowOrb(size, role, 0.14F, aurora::neon::EffectSurface::ControlCenter);
    Node* node = orb.get();
    const float column = static_cast<float>(i % 3) / 2.0F;
    node->setPosition(scale * (180.0F + 520.0F * column), scale * (28.0F + 96.0F * static_cast<float>(i / 3)));
    node->setOpacity(0.12F);
    node->setHitTestVisible(false);
    m_hazeNodes.push_back(card.addChild(std::move(orb)));
  }
  m_hazeTimer.startRepeating(std::chrono::milliseconds(120), [this] {
    if (!m_active || m_hazeNodes.empty()) {
      return;
    }
    const float elapsed = std::chrono::duration<float>(std::chrono::steady_clock::now().time_since_epoch()).count();
    for (std::size_t i = 0; i < m_hazeNodes.size(); ++i) {
      const float phase = elapsed / 6.0F + static_cast<float>(i) * 1.7F;
      m_hazeNodes[i]->setOpacity(0.10F + 0.08F * (0.5F + 0.5F * std::sin(phase)));
    }
    PanelManager::instance().requestRedraw();
  });
}

void HomeTab::syncDiskRetention(bool active) {
  if (m_sysmon == nullptr || active == m_diskRetained) {
    return;
  }
  m_diskRetained = active;
  if (active) {
    m_sysmon->retainDiskPath("/");
  } else {
    m_sysmon->releaseDiskPath("/");
  }
}

void HomeTab::syncSystemRings() {
  const auto setRing = [](HomeSystemRing& slot, float progress, std::string_view text) {
    if (slot.ring != nullptr) {
      slot.ring->setProgress(std::clamp(progress, 0.0F, 1.0F));
    }
    if (slot.value != nullptr) {
      slot.value->setText(text);
    }
  };

  const SystemStats stats = m_sysmon != nullptr && m_sysmon->isRunning() ? m_sysmon->latest() : SystemStats{};
  const double cpu = std::clamp(stats.cpuUsagePercent / 100.0, 0.0, 1.0);
  const double ram = std::clamp(stats.ramUsagePercent / 100.0, 0.0, 1.0);
  const double disk = m_sysmon != nullptr
                          ? std::clamp(static_cast<double>(m_sysmon->diskUsagePercent("/")) / 100.0, 0.0, 1.0)
                          : 0.0;
  setRing(m_systemRings[0], static_cast<float>(cpu), std::format("{:.0f}%", cpu * 100.0));
  setRing(m_systemRings[1], static_cast<float>(ram), std::format("{:.0f}%", ram * 100.0));
  setRing(m_systemRings[2], static_cast<float>(disk), std::format("{:.0f}%", disk * 100.0));

  const bool connected =
      (m_services.network != nullptr && m_services.network->state().connected)
      || (stats.netRxBytesPerSec + stats.netTxBytesPerSec) > 0.0;
  setRing(
      m_systemRings[3], connected ? 1.0F : 0.0F,
      connected ? i18n::tr("control-center.bluetooth.sections.connected")
                : i18n::tr("control-center.network.not-connected")
  );
}

void HomeTab::doUpdate(Renderer& renderer) {
  syncHeaderActions();
  if (m_avatarBorderShown != avatarBorderEnabled(m_config)) {
    syncAvatarChrome();
  }
  if (!m_active) {
    m_progressTimer.stop();
    return;
  }

  const bool playing =
      m_mpris != nullptr && m_mpris->activePlayer().has_value() && m_mpris->activePlayer()->playbackStatus == "Playing";
  if (playing) {
    if (!m_progressTimer.active()) {
      m_progressTimer.startRepeating(std::chrono::milliseconds(1000), [this] {
        if (!m_active) {
          return;
        }
        // refresh() schedules update+layout (Surface::requestUpdate); update-only ticks skipped
        // HomeTab::doLayout so album art never picked up the final media card height.
        PanelManager::instance().refresh();
        PanelManager::instance().requestRedraw();
      });
    }
  } else {
    m_progressTimer.stop();
  }
  sync(renderer);
  syncSystemRings();
}

void HomeTab::setActive(bool active) {
  const bool becameActive = active && !m_active;
  m_active = active;
  syncDiskRetention(active);
  if (!active) {
    m_progressTimer.stop();
    m_clockTimer.stop();
    m_nextRealtimeUpdateAt = {};
    m_lastRealtimeMprisPollAt = {};
    m_mediaPositionBusName.clear();
    m_mediaPositionTrackId.clear();
    m_mediaPositionTrackSignature.clear();
    m_mediaLastPlaybackStatus.clear();
    m_mediaPositionUs = 0;
    m_mediaPositionSampleAt = {};
    return;
  }

  if (becameActive) {
    // Other tabs were laid out while this body was hidden; flex sizes for the media row can be stale.
    // Defer so the tab container receives its configure size before HomeTab::doLayout runs.
    DeferredCall::callLater([] {
      PanelManager::instance().requestLayout();
      PanelManager::instance().requestUpdateOnly();
    });

    // Tick the clock once per second so the time/date labels keep moving while the panel is
    // open and idle. Without this, the clock only refreshes when an unrelated service happens
    // to force a redraw (see issue #4046). setText() is a no-op when the text is unchanged, so
    // formats without seconds cost nothing beyond the cheap format + comparison each second.
    m_clockTimer.startRepeating(std::chrono::milliseconds(1000), [this] {
      if (!m_active) {
        return;
      }
      bool changed = false;
      if (m_timeLabel != nullptr) {
        changed = m_timeLabel->setText(formatShellTime(m_config)) || changed;
      }
      if (m_dateLabel != nullptr) {
        changed = m_dateLabel->setText(formatShellDate(m_config)) || changed;
      }
      if (changed) {
        PanelManager::instance().requestLayout();
        PanelManager::instance().requestRedraw();
      }
    });
  }
}

void HomeTab::onClose() {
  syncDiskRetention(false);
  m_progressTimer.stop();
  m_clockTimer.stop();
  m_hazeTimer.stop();
  m_hazeNodes.clear();
  m_rootLayout = nullptr;
  m_bottomRow = nullptr;
  m_dateTimeCard = nullptr;
  m_mediaCard = nullptr;
  m_mediaText = nullptr;
  m_userCard = nullptr;
  m_userMain = nullptr;
  m_userAvatar = nullptr;
  m_timeLabel = nullptr;
  m_dateLabel = nullptr;
  m_weatherRow = nullptr;
  m_weatherGlyph = nullptr;
  m_weatherLine = nullptr;
  m_userHost = nullptr;
  m_userUptime = nullptr;
  m_userVersion = nullptr;
  m_userCompositor = nullptr;
  m_settingsButton = nullptr;
  m_sessionButton = nullptr;
  m_userCardKeyboardArea = nullptr;
  m_userCardArea = nullptr;
  m_mediaCardArea = nullptr;
  m_dateTimeCardArea = nullptr;
  // The crisp fade animation is tagged with the m_wallpaperBg node as owner, so
  // it is cancelled automatically when the node tree is destroyed on close.
  m_wallpaperCrispAnimId = 0;
  m_crispWorkingPath.clear();
  m_crispWorkingSize = 0;
  m_crispShown = false;
  m_crispNeedsFade = false;
  m_crispOpaque = false;
  m_placeholderReady = false;
  m_wallpaperPlaceholder = nullptr;
  m_wallpaperBg = nullptr;
  m_radiusChangedConn.disconnect();
  m_mediaTrack = nullptr;
  m_mediaArtist = nullptr;
  m_mediaStatus = nullptr;
  m_mediaProgress = nullptr;
  m_mediaArt = nullptr;
  m_mediaArtSlot = nullptr;
  m_mediaArtFallback = nullptr;
  m_loadedMediaArtUrl.clear();
  m_mediaPositionBusName.clear();
  m_mediaPositionTrackId.clear();
  m_mediaPositionTrackSignature.clear();
  m_mediaLastPlaybackStatus.clear();
  m_mediaPositionUs = 0;
  m_mediaPositionSampleAt = {};
  m_nextRealtimeUpdateAt = {};
  m_lastRealtimeMprisPollAt = {};
  m_shortcutsGrid = nullptr;
  for (auto& slot : m_systemRings) {
    slot.ring = nullptr;
    slot.value = nullptr;
  }
  // Keep Shortcut instances alive; drop only the UI pointers destroyed with the scene.
  for (auto& pad : m_shortcutPads) {
    if (pad.shortcut != nullptr) {
      pad.shortcut->onPanelClose();
    }
    pad.button = nullptr;
    pad.glyph = nullptr;
    pad.label = nullptr;
  }
}

void HomeTab::onPanelCardOpacityChanged(float opacity) {
  (void)opacity;
  syncShortcuts();
}

void HomeTab::syncScaledFonts() {
  const float s = contentScale();
  if (m_timeLabel != nullptr) {
    m_timeLabel->setFontSize(Style::fontSizeTitle * 1.7F * s);
  }
  if (m_dateLabel != nullptr) {
    m_dateLabel->setFontSize(Style::fontSizeBody * 0.9F * s);
  }
  if (m_weatherGlyph != nullptr) {
    m_weatherGlyph->setGlyphSize(Style::fontSizeCaption * 1.12F * s);
  }
  if (m_weatherLine != nullptr) {
    m_weatherLine->setFontSize(Style::fontSizeCaption * s);
  }
  for (Label* label : {m_userHost, m_userUptime, m_userVersion, m_userCompositor}) {
    if (label != nullptr) {
      label->setFontSize(Style::fontSizeCaption * s);
    }
  }
  if (m_mediaTrack != nullptr) {
    m_mediaTrack->setFontSize(Style::fontSizeBody * 0.95F * s);
  }
  if (m_mediaArtist != nullptr) {
    m_mediaArtist->setFontSize(Style::fontSizeCaption * s);
  }
  if (m_mediaStatus != nullptr) {
    m_mediaStatus->setFontSize(Style::fontSizeCaption * s);
  }
  if (m_mediaProgress != nullptr) {
    m_mediaProgress->setFontSize(Style::fontSizeCaption * s);
  }
  for (auto& pad : m_shortcutPads) {
    if (pad.label != nullptr) {
      pad.label->setFontSize(Style::fontSizeMini * s);
    }
    // Icon-only glyphs are sized from cell side in doLayout.
    if (pad.glyph != nullptr && (m_config == nullptr || m_config->config().controlCenter.showShortcutLabels)) {
      pad.glyph->setGlyphSize(Style::fontSizeTitle * 1.35F * s);
    }
  }
}

void HomeTab::sync(Renderer& renderer) {
  syncScaledFonts();
  syncShortcuts();

  if (m_timeLabel != nullptr) {
    m_timeLabel->setText(formatShellTime(m_config));
  }
  if (m_dateLabel != nullptr) {
    m_dateLabel->setText(formatShellDate(m_config));
  }

  syncWallpaperBackground(renderer);

  if (m_userAvatar != nullptr && m_config != nullptr) {
    const std::string displayPath = shell::avatarDisplayPath(m_accounts, m_config->config());
    if (displayPath.empty()) {
      m_userAvatar->clear(renderer);
    } else {
      warnOnOversizedAvatarSource(displayPath);
      // Decode the centered square with no mipmaps and draw it pixel-aligned: a non-square source bounded by its long
      // edge, a texture rescaled to a slightly different frame, or a fractional origin all resample the image and make
      // it look blurry. The decode runs on the async cache workers so a large source never stalls the panel open.
      const int avatarSize = static_cast<int>(std::round(m_userAvatar->width()));
      m_userAvatar->setSourceFile(renderer, displayPath, {.targetSize = avatarSize, .centerSquareCrop = true});
    }
  }

  if (m_userHost != nullptr) {
    m_userHost->setText(identityUserLine());
  }
  if (m_userUptime != nullptr) {
    const auto uptime = systemUptime();
    const std::string uptimeText =
        uptime.has_value() ? formatDuration(*uptime) : i18n::tr("control-center.home.unknown");
    m_userUptime->setText(i18n::tr("control-center.home.uptime", "uptime", uptimeText));
  }
  if (m_userVersion != nullptr) {
    m_userVersion->setText(auroraVersionLine());
  }
  if (m_userCompositor != nullptr) {
    const std::weak_ptr<void> aliveGuard = m_aliveGuard;
    const auto versionLine = compositorVersionLine([this, aliveGuard] {
      if (aliveGuard.expired() || m_userCompositor == nullptr) {
        return;
      }
      m_userCompositor->setText(compositorLine(compositorVersionLine({})));
      PanelManager::instance().requestLayout();
    });
    m_userCompositor->setText(compositorLine(versionLine));
  }

  const bool weatherEnabled = m_weather != nullptr && m_weather->enabled();
  if (m_weatherRow != nullptr) {
    // Always visible: the date card subtitle reads "Utilización de escritorio" until real
    // weather data arrives; weather remains reachable via the card's weather/calendar open.
    m_weatherRow->setVisible(true);
    m_weatherRow->setParticipatesInLayout(true);
  }
  if (m_weatherGlyph != nullptr && m_weatherLine != nullptr) {
    if (!weatherEnabled || !m_weather->locationConfigured()) {
      m_weatherGlyph->setGlyph("device-desktop");
      m_weatherGlyph->setColor(colorSpecFromRole(ColorRole::OnSurfaceVariant));
      m_weatherLine->setText(i18n::tr("control-center.home.desktop-usage"));
    } else {
      const auto& snapshot = m_weather->snapshot();
      if (!snapshot.valid) {
        m_weatherGlyph->setGlyph("device-desktop");
        m_weatherGlyph->setColor(colorSpecFromRole(ColorRole::OnSurfaceVariant));
        m_weatherLine->setText(i18n::tr("control-center.home.desktop-usage"));
      } else {
        m_weatherGlyph->setGlyph(WeatherService::glyphForCode(snapshot.current.weatherCode, snapshot.current.isDay));
        m_weatherGlyph->setColor(colorSpecFromRole(ColorRole::Primary));
        const int t = static_cast<int>(std::lround(m_weather->displayTemperature(snapshot.current.temperatureC)));
        m_weatherLine->setText(
            std::format(
                "{}{} · {}", t, m_weather->displayTemperatureUnit(),
                WeatherService::descriptionForCode(snapshot.current.weatherCode)
            )
        );
      }
    }
  }

  if (m_mediaTrack != nullptr && m_mediaArtist != nullptr && m_mediaStatus != nullptr && m_mediaProgress != nullptr) {
    if (m_mpris == nullptr) {
      m_mediaTrack->setText(i18n::tr("control-center.home.media.playback-unavailable"));
      m_mediaArtist->setText("");
      m_mediaArtist->setVisible(false);
      m_mediaStatus->setText(i18n::tr("control-center.home.media.unavailable"));
      m_mediaProgress->setText(" ");
      m_mediaProgress->setVisible(false);
      m_mediaStatus->setColor(colorSpecFromRole(ColorRole::OnSurfaceVariant));
      if (m_mediaArt != nullptr) {
        m_mediaArt->clear(renderer);
        m_mediaArt->setVisible(false);
      }
      m_loadedMediaArtUrl.clear();
      PanelManager::instance().requestLayout();
    } else {
      const auto active = m_mpris->activePlayer();
      if (!active.has_value()) {
        m_mediaPositionBusName.clear();
        m_mediaPositionTrackId.clear();
        m_mediaPositionTrackSignature.clear();
        m_mediaLastPlaybackStatus.clear();
        m_mediaPositionUs = 0;
        m_mediaPositionSampleAt = {};
        m_mediaTrack->setText(i18n::tr("control-center.home.media.nothing-playing"));
        m_mediaArtist->setText("");
        m_mediaArtist->setVisible(false);
        m_mediaStatus->setText(i18n::tr("control-center.home.media.idle"));
        m_mediaProgress->setText(" ");
        m_mediaProgress->setVisible(false);
        m_mediaStatus->setColor(colorSpecFromRole(ColorRole::OnSurfaceVariant));
        if (m_mediaArt != nullptr) {
          m_mediaArt->clear(renderer);
          m_mediaArt->setVisible(false);
        }
        m_loadedMediaArtUrl.clear();
        PanelManager::instance().requestLayout();
      } else {
        const std::string trackText =
            active->title.empty() ? i18n::tr("control-center.home.media.unknown-track") : active->title;
        const std::string artists = mpris::joinArtists(active->artists);
        const std::string artistText = artists.empty() ? i18n::tr("control-center.home.media.unknown-artist") : artists;
        if (m_mediaTrack->text() != trackText || m_mediaArtist->text() != artistText) {
          m_mediaTrack->setText(trackText);
          m_mediaArtist->setText(artistText);
          PanelManager::instance().requestLayout();
        }
        m_mediaArtist->setVisible(true);
        const std::string trackSignature = std::format(
            "{}\n{}\n{}\n{}\n{}", active->trackId, active->title, artists, active->album, active->sourceUrl
        );
        std::string progressText;
        if (active->lengthUs > 0) {
          const auto now = std::chrono::steady_clock::now();
          std::int64_t livePositionUs = std::max<std::int64_t>(0, active->positionUs);
          livePositionUs = std::clamp<std::int64_t>(livePositionUs, 0, active->lengthUs);
          const bool sameDisplayedTrack =
              m_mediaPositionBusName == active->busName && m_mediaPositionTrackSignature == trackSignature;
          const bool withinTransientRegressionWindow =
              m_mediaPositionSampleAt != std::chrono::steady_clock::time_point{}
              && now - m_mediaPositionSampleAt <= kHomeTransientPositionRegressionWindow;
          const bool preserveDisplayedPosition = sameDisplayedTrack
              && m_mediaLastPlaybackStatus == "Playing"
              && active->playbackStatus == "Playing"
              && m_mediaPositionUs >= kHomeTransientPositionRegressionFloorUs
              && livePositionUs <= kHomeTransientPositionRegressionCeilingUs
              && livePositionUs + kHomeTransientPositionRegressionDeltaUs < m_mediaPositionUs
              && withinTransientRegressionWindow;
          if (preserveDisplayedPosition) {
            livePositionUs = m_mediaPositionUs;
          }

          m_mediaPositionBusName = active->busName;
          m_mediaPositionTrackId = active->trackId;
          m_mediaPositionTrackSignature = trackSignature;
          m_mediaLastPlaybackStatus = active->playbackStatus;
          if (!preserveDisplayedPosition) {
            m_mediaPositionUs = livePositionUs;
            m_mediaPositionSampleAt = now;
          }

          const std::int64_t positionSec = std::max<std::int64_t>(0, livePositionUs / 1000000);
          const std::int64_t lengthSec = std::max<std::int64_t>(1, active->lengthUs / 1000000);
          progressText = std::format("{} / {}", formatClockTime(positionSec), formatClockTime(lengthSec));
        } else {
          m_mediaPositionBusName.clear();
          m_mediaPositionTrackId.clear();
          m_mediaPositionTrackSignature.clear();
          m_mediaLastPlaybackStatus.clear();
          m_mediaPositionUs = 0;
          m_mediaPositionSampleAt = {};
        }
        m_mediaProgress->setText(" ");
        m_mediaProgress->setVisible(false);
        if (m_mediaArt != nullptr) {
          const std::string artUrl = mpris::effectiveArtUrl(*active);
          if (artUrl != m_loadedMediaArtUrl) {
            const std::string artPath = mpris::resolveArtworkSource(
                m_httpClient, m_pendingArtDownloads, artUrl,
                [this] {
                  m_loadedMediaArtUrl.clear();
                  PanelManager::instance().refresh();
                },
                m_aliveGuard
            );
            if (!artPath.empty()) {
              const int decodeSize = static_cast<int>(std::round(Style::controlHeightLg * 2.6F * contentScale()));
              m_mediaArt->setSourceFile(
                  renderer, artPath, {.targetSize = decodeSize, .mipmap = true, .centerSquareCrop = true}
              );
            } else {
              m_mediaArt->clear(renderer);
            }
            m_loadedMediaArtUrl = artPath.empty() ? std::string{} : artUrl;
            PanelManager::instance().requestLayout();
          }
          // The disc fallback stands in only when there is no art or its decode failed, not while it loads.
          const ImageLoadState artState = m_mediaArt->loadState();
          const bool showArt = artState == ImageLoadState::Loading || artState == ImageLoadState::Ready;
          if (m_mediaArt->visible() != showArt || m_mediaArtFallback->visible() == showArt) {
            m_mediaArt->setVisible(showArt);
            m_mediaArtFallback->setVisible(!showArt);
            PanelManager::instance().requestLayout();
          }
        }
        std::string statusText;
        if (active->playbackStatus == "Playing") {
          statusText = i18n::tr("control-center.home.media.playing");
          m_mediaStatus->setColor(colorSpecFromRole(ColorRole::Primary));
        } else if (active->playbackStatus == "Paused") {
          statusText = i18n::tr("control-center.home.media.paused");
          m_mediaStatus->setColor(colorSpecFromRole(ColorRole::OnSurfaceVariant));
        } else if (active->playbackStatus == "Stopped") {
          statusText = i18n::tr("control-center.home.media.stopped");
          m_mediaStatus->setColor(colorSpecFromRole(ColorRole::OnSurfaceVariant));
        } else if (active->playbackStatus == "Transitioning") {
          statusText = i18n::tr("control-center.home.media.transitioning");
          m_mediaStatus->setColor(colorSpecFromRole(ColorRole::OnSurfaceVariant));
        } else {
          statusText = active->playbackStatus;
          m_mediaStatus->setColor(colorSpecFromRole(ColorRole::OnSurfaceVariant));
        }
        if (!progressText.empty()) {
          statusText = std::format("{} · {}", statusText, progressText);
        }
        if (m_mediaStatus->text() != statusText) {
          m_mediaStatus->setText(statusText);
          PanelManager::instance().requestLayout();
        }
      }
    }
  }
}

void HomeTab::warnOnOversizedAvatarSource(const std::string& path) {
  if (path == m_sizeCheckedAvatarPath) {
    return;
  }
  m_sizeCheckedAvatarPath = path;

  std::error_code ec;
  const std::uintmax_t bytes = std::filesystem::file_size(path, ec);
  if (ec || bytes <= kHomeAvatarSourceWarnBytes) {
    return;
  }
  kLog.warn(
      "avatar source '{}' is {} MiB; large images decode slowly, consider a smaller image", path,
      bytes / (1024ULL * 1024ULL)
  );
}

void HomeTab::syncShortcuts() {
  for (auto& pad : m_shortcutPads) {
    auto& sc = *pad.shortcut;
    const bool enabled = sc.enabled();
    const bool on = sc.isToggle() && sc.active();

    if (pad.button != nullptr) {
      applyShortcutButtonStyle(*pad.button, enabled, on, panelCardOpacity(), contentScale());
    }
    if (pad.glyph != nullptr) {
      pad.glyph->setGlyph(sc.displayIcon());
    }
    if (pad.button != nullptr && pad.label != nullptr) {
      const std::string label = sc.displayLabel();
      if (pad.label->text() != label) {
        pad.button->setText(label);
      }
    }
  }
}
