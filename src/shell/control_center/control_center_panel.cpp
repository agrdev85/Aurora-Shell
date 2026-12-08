#include "shell/control_center/control_center_panel.h"

#include "compositors/compositor_platform.h"
#include "config/config_service.h"
#include "config/ordering.h"
#include "core/deferred_call.h"
#include "core/input/keybind_matcher.h"
#include "dbus/mpris/mpris_service.h"
#include "i18n/i18n.h"
#include "notification/notification_manager.h"
#include "render/core/renderer.h"
#include "render/scene/input_area.h"
#include "render/scene/node.h"
#include "shell/aurora_neon_style.h"
#include "shell/control_center/tabs/screen_time_tab.h"
#include "shell/panel/panel_button_style.h"
#include "shell/panel/panel_manager.h"
#include "system/dependency_service.h"
#include "system/easyeffects_service.h"
#include "system/screen_time_service.h"
#include "ui/builders.h"
#include "ui/controls/roving_list_nav.h"
#include "ui/controls/scroll_view.h"
#include "ui/scroll_into_view.h"
#include "ui/split_pane_focus.h"
#include "ui/style.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <wayland-client-protocol.h>
#include <toml++/toml.hpp>
#include "util/file_utils.h"

using namespace control_center;

namespace {

  constexpr auto kMprisRefreshMinInterval = std::chrono::milliseconds(750);
  // Full-height cards need room for rounded-rect AA before the tab viewport clips them.
  constexpr float kTabViewportClipInset = 1.0F;

  float tabContentHeight(float viewportHeight) {
    return std::max(1.0F, std::floor(viewportHeight - kTabViewportClipInset));
  }

} // namespace

ControlCenterPanel::ControlCenterPanel(const ControlCenterServices& services) {
  m_hasPowerServices = services.upower != nullptr || services.powerProfiles != nullptr;
  WaylandConnection* wayland = services.platform != nullptr ? &services.platform->wayland() : nullptr;
  m_config = services.config;
  m_mpris = services.mpris;
  m_notificationManager = services.notifications;
  m_dependencies = services.dependencies;
  m_tabs[tabIndex(TabId::Home)] = std::make_unique<HomeTab>(services);
  m_tabs[tabIndex(TabId::Media)] = std::make_unique<MediaTab>(
      services.mpris, services.httpClient, services.spectrum, services.config, wayland,
      PanelManager::instance().renderContext()
  );
  m_tabs[tabIndex(TabId::Audio)] = std::make_unique<AudioTab>(
      services.audio, services.easyEffects, services.mpris, services.config, wayland,
      PanelManager::instance().renderContext()
  );
  m_tabs[tabIndex(TabId::Weather)] = std::make_unique<WeatherTab>(services.weather, services.config);
  m_tabs[tabIndex(TabId::Calendar)] =
      std::make_unique<CalendarTab>(services.config, services.calendar, services.platform);
  m_tabs[tabIndex(TabId::Notifications)] =
      std::make_unique<NotificationsTab>(services.notifications, services.platform, services.config);
  m_tabs[tabIndex(TabId::Network)] =
      std::make_unique<NetworkTab>(services.network, services.networkSecrets, services.externalIp, services.modem);
  m_tabs[tabIndex(TabId::Bluetooth)] = std::make_unique<BluetoothTab>(services.bluetooth, services.bluetoothAgent);
  m_tabs[tabIndex(TabId::Monitor)] = std::make_unique<MonitorTab>(services.brightness, services.config);
  m_tabs[tabIndex(TabId::System)] = std::make_unique<SystemTab>(services.sysmon);
  m_tabs[tabIndex(TabId::ScreenTime)] = std::make_unique<ScreenTimeTab>(services.screenTime, services.config);
  m_tabs[tabIndex(TabId::Power)] = std::make_unique<PowerTab>(services.upower, services.powerProfiles);
  m_tabButtons.fill(nullptr);
  m_tabContainers.fill(nullptr);
  m_tabHeaderActions.fill(nullptr);
}

float ControlCenterPanel::preferredWidth() const {
  const float fullSize = m_config != nullptr ? static_cast<float>(m_config->config().controlCenter.width)
                                             : static_cast<float>(ControlCenterConfig::kDefaultWidth);
  const bool verticalNav = m_config == nullptr
      || m_config->config().controlCenter.navigation.position == ControlCenterNavPosition::Left
      || m_config->config().controlCenter.navigation.position == ControlCenterNavPosition::Right;
  if (!verticalNav) {
    return fullSize * m_contentScale;
  }
  switch (sidebarModeForOpen(pendingOpenContext())) {
  case ControlCenterSidebarMode::Full:
    return fullSize * m_contentScale;
  case ControlCenterSidebarMode::None:
    return fullSize * 0.75F * m_contentScale;
  default:
  case ControlCenterSidebarMode::Compact:
    return fullSize * 0.85F * m_contentScale;
  }
}

PanelPlacement ControlCenterPanel::panelPlacement() const noexcept {
  return m_config == nullptr ? PanelPlacement::Attached : m_config->config().shell.panel.controlCenterPlacement;
}

bool ControlCenterPanel::dismissTransientUi() {
  const std::size_t activeIdx = tabIndex(m_activeTab);
  return m_tabs[activeIdx] != nullptr && m_tabs[activeIdx]->dismissTransientUi();
}

void ControlCenterPanel::create() {
  const float scale = contentScale();
  const auto& cc = m_config != nullptr ? m_config->config().controlCenter : Config{}.controlCenter;
  const auto& navCfg = cc.navigation;
  const ControlCenterSidebarMode sidebarMode = sidebarModeForOpen(pendingOpenContext());
  m_compact = sidebarMode == ControlCenterSidebarMode::Compact;
  m_showSidebar = sidebarMode != ControlCenterSidebarMode::None && navCfg.enabled;
  m_navPosition = navCfg.position;
  m_showNavLabels = navCfg.showLabels;
  m_navButtonMaxWidth = 0.0F;
  m_navLabelsFit = true;
  m_lastNavigationConfig = navCfg;
  m_lastHiddenTabs = cc.hiddenTabs;
  m_navConfigSnapshotValid = true;
  const bool verticalNav =
      m_navPosition == ControlCenterNavPosition::Left || m_navPosition == ControlCenterNavPosition::Right;

  for (auto& tab : m_tabs) {
    tab->setContentScale(scale);
    tab->setPanelCardOpacity(panelCardOpacity());
  }

  auto rootLayout = ui::row({
      .out = &m_rootLayout,
      .align = FlexAlign::Stretch,
      .gap = (Style::panelPadding - Style::spaceXs * 0.5F) * scale,
      .padding = 0.0F,
      .configure = [scale, opacity = panelCardOpacity(), verticalNav](Flex& root) {
        root.setDirection(verticalNav ? FlexDirection::Horizontal : FlexDirection::Vertical);
        aurora::neon::applyPanelGlass(root, scale, opacity);
      },
  });

  std::unique_ptr<Flex> navWidget;
  if (m_showSidebar) {
    const bool vertical = verticalNav;
    auto navContainer = ui::row({
        .out = &m_sidebar,
        .align = vertical ? FlexAlign::Start : FlexAlign::Center,
        .gap = 0.0F,
        .padding = Style::spaceSm * scale,
        .fillWidth = !vertical,
        .fillHeight = vertical,
        .configure = [scale, opacity = panelCardOpacity(), vertical](Flex& column) {
          column.setDirection(vertical ? FlexDirection::Vertical : FlexDirection::Horizontal);
          aurora::neon::applySidebarGlass(column, scale, opacity);
        },
    });

    auto sidebarScrollArea = ui::inputArea({});
    sidebarScrollArea->setParticipatesInLayout(false);
    sidebarScrollArea->setZIndex(-1);
    m_sidebarScrollArea = sidebarScrollArea.get();
    wireSidebarScroll(m_sidebarScrollArea);
    navContainer->addChild(std::move(sidebarScrollArea));

    const std::optional<float> sidebarScrollWidth =
        (vertical && m_compact) ? std::optional<float>{Style::controlHeightSm * scale} : std::nullopt;

    auto sidebarScroll = ui::scrollView({
        .out = &m_sidebarScrollView,
        .state = &m_sidebarScrollState,
        .contentScale = scale,
        .orientation = vertical ? ScrollOrientation::Vertical : ScrollOrientation::Horizontal,
        .scrollbarVisible = true,
        .viewportPaddingH = 0.0F,
        .viewportPaddingV = 0.0F,
        .fillWidth = !vertical,
        .fillHeight = vertical,
        .width = sidebarScrollWidth,
        .configure = [](ScrollView& scrollView) {
          scrollView.clearFill();
          scrollView.clearBorder();
        },
    });

    auto sidebarNav = std::make_unique<RovingListNavHost>(RovingListNavController::Options{
        .axis = vertical ? RovingListNavAxis::Vertical : RovingListNavAxis::Horizontal,
        .mode = RovingListNavMode::FollowFocus,
        .keepItemsInTabOrder = false,
        .wrap = true,
        .scrollIntoView = [this](const Node* node) { scrollSidebarNodeIntoView(node); },
        .syncIndexFromSelection = {},
    });
    sidebarNav->setTabFocusKey("control-center.sidebar");
    if (!m_compact || !vertical) {
      sidebarNav->setAlign(vertical ? FlexAlign::Stretch : FlexAlign::Center);
      sidebarNav->setFillWidth(true);
    } else {
      sidebarNav->setAlign(FlexAlign::Start);
    }
    sidebarNav->setGap(vertical ? (Style::spaceXs * scale) : (Style::spaceMd * scale));
    if (!vertical) {
      sidebarNav->setDirection(FlexDirection::Horizontal);
      sidebarNav->setJustify(FlexJustify::Center);
    }
    m_sidebarNav = sidebarNav.get();

    const std::vector<const TabMeta*> orderedTabs = effectiveTabs();
    const bool showLabels = m_showNavLabels && !m_compact;
    auto resolveGlyph = [&](const std::string& tabId, const std::string& fallback) -> std::string {
      if (navCfg.iconPack.empty() || m_config == nullptr) return fallback;
      const auto dir = FileUtils::resolvePath("~/.config/aurora-shell/icon-packs");
      const auto file = std::filesystem::path(dir) / (navCfg.iconPack + ".toml");
      std::error_code ec;
      if (!std::filesystem::exists(file, ec)) return fallback;
      try {
        auto tbl = toml::parse_file(file.string());
        if (auto v = tbl[tabId].value<std::string>()) return *v;
        if (auto* g = tbl["glyphs"].as_table()) if (auto v = (*g)[tabId].value<std::string>()) return *v;
      } catch (...) {}
      return fallback;
    };
    for (const auto& tab : orderedTabs) {
      const std::size_t idx = tabIndex(tab->id);
      const auto navItemIt = std::ranges::find_if(navCfg.items, [&](const auto& i) { return i.id == tab->key; });
      const ControlCenterNavItemConfig* navItem = navItemIt != navCfg.items.end() ? &(*navItemIt) : nullptr;
      std::string glyph = (navItem != nullptr && !navItem->glyph.empty()) ? navItem->glyph : std::string(tab->glyph);
      glyph = resolveGlyph(std::string(tab->key), glyph);
      const std::string label = (navItem != nullptr && !navItem->label.empty()) ? navItem->label : i18n::tr(tab->titleKey);
      const float iconSize = navItem != nullptr && navItem->iconSize > 0.0F ? navItem->iconSize * scale : (navCfg.iconSize > 0.0F ? navCfg.iconSize * scale : 21.0F * scale);
      const auto onClick = [this, id = tab->id] {
        selectTab(id, true);
        PanelManager::instance().refresh();
      };
      sidebarNav->addChild(
          ui::button({
              .out = &m_tabButtons[idx],
              .text = label,
              .glyph = glyph,
              .glyphSize = iconSize,
              .contentAlign = (showLabels && vertical) ? ButtonContentAlign::Start : ButtonContentAlign::Center,
              .variant = ButtonVariant::Tab,
              .tooltip = showLabels ? std::string{} : label,
              .minWidth = (!showLabels || !vertical) ? std::optional<float>{Style::controlHeightSm * scale} : std::optional<float>{},
              .minHeight = Style::controlHeightSm * scale,
              .paddingV = Style::spaceXs * scale,
              .paddingH = (showLabels && vertical ? Style::spaceSm : Style::spaceXs) * scale,
              .gap = Style::spaceSm * scale,
              .styleRadius = Style::radiusLg,
              .styleRadiusScale = scale,
              .flexGrow = 0.0F,
              .onClick = onClick,
              .configure = [this, scale, showLabels, vertical](Button& button) {
                if (button.label() != nullptr) {
                  button.label()->setFontWeight(FontWeight::Bold);
                  button.label()->setFontSize(Style::fontSizeBody * scale);
                  button.label()->setVisible(showLabels);
                }
                aurora::neon::applyNavButton(button, scale, false, !showLabels);
                if (!vertical) {
                  button.setDirection(FlexDirection::Vertical);
                  button.setMaxWidth(96.0F * scale);
                }
                wireSidebarScroll(button.inputArea());
              },
          })
      );
      sidebarNav->registerItem(m_tabButtons[idx], onClick);
    }

    if (sidebarScroll->content() != nullptr) {
      if (!m_compact || !vertical) {
        sidebarScroll->content()->setAlign(vertical ? FlexAlign::Stretch : FlexAlign::Center);
      }
      sidebarScroll->content()->setFillWidth(vertical);
      sidebarScroll->content()->addChild(std::move(sidebarNav));
    }
    navContainer->addChild(std::move(sidebarScroll));
    navWidget = std::move(navContainer);
  }

  auto content = ui::column({
      .out = &m_content,
      .align = FlexAlign::Stretch,
      .gap = Style::spaceMd * scale,
      .clipChildren = true,
      .flexGrow = 4.0F,
  });

  auto dismissArea = ui::inputArea({});
  dismissArea->setParticipatesInLayout(false);
  dismissArea->setZIndex(-1);
  dismissArea->setFocusable(false);
  dismissArea->setTabStop(false);
  dismissArea->setOnPress([this](const InputArea::PointerData&) {
    const std::size_t activeIdx = tabIndex(m_activeTab);
    if (m_tabs[activeIdx] != nullptr && m_tabs[activeIdx]->dismissTransientUi()) {
      PanelManager::instance().refresh();
    }
  });
  m_contentDismissArea = static_cast<InputArea*>(content->addChild(std::move(dismissArea)));

  auto header = ui::row({
      .out = &m_contentHeader,
      .align = FlexAlign::Center,
      .justify = FlexJustify::SpaceBetween,
      .gap = Style::spaceSm * scale,
      .minHeight = 60.0F * scale,
      .maxHeight = 60.0F * scale,
  });

  header->addChild(
      ui::label({
          .out = &m_contentTitle,
          .text = i18n::tr("control-center.tabs.home"),
          .fontSize = Style::fontSizeTitle * scale,
          .fontWeight = FontWeight::Bold,
          .color = colorSpecFromRole(ColorRole::OnSurface),
          .flexGrow = 1.0F,
          .configure = [scale](Label& label) {
            aurora::neon::applyTextGlow(label, scale, ColorRole::Primary, 0.58F);
          },
      })
  );

  auto headerActions = ui::row({
      .out = &m_contentHeaderActions,
      .align = FlexAlign::Center,
      .gap = Style::spaceSm * scale,
  });

  for (std::size_t i = 0; i < kTabCount; ++i) {
    auto actions = m_tabs[i]->createHeaderActions();
    m_tabHeaderActions[i] = actions.get();
    if (actions != nullptr) {
      actions->setVisible(false);
      m_contentHeaderActions->addChild(std::move(actions));
    }
  }

  if (Style::closeButtonsEnabled()) {
    m_contentHeaderActions->addChild(
        ui::button({
            .out = &m_closeButton,
            .glyph = "close",
            .onClick = [] { PanelManager::instance().close(); },
            .configure = [scale](Button& button) { panel_button_style::configureHeaderIconButton(button, scale); },
        })
    );
  }
  header->addChild(std::move(headerActions));

  content->addChild(std::move(header));

  auto bodies = ui::column({
      .out = &m_tabBodies,
      .align = FlexAlign::Stretch,
      .gap = 0.0F,
      .clipChildren = true,
      .flexGrow = 1.0F,
  });

  for (std::size_t i = 0; i < kTabCount; ++i) {
    auto container = m_tabs[i]->create();
    container->setFlexGrow(1.0F);
    container->setParticipatesInLayout(false);
    container->setVisible(false);
    m_tabContainers[i] = container.get();
    m_tabBodies->addChild(std::move(container));
  }

  content->addChild(std::move(bodies));
  if (navWidget) {
    const bool navFirst =
        m_navPosition == ControlCenterNavPosition::Left || m_navPosition == ControlCenterNavPosition::Top;
    if (navFirst) {
      rootLayout->addChild(std::move(navWidget));
      rootLayout->addChild(std::move(content));
    } else {
      rootLayout->addChild(std::move(content));
      rootLayout->addChild(std::move(navWidget));
    }
  } else {
    rootLayout->addChild(std::move(content));
  }
  setRoot(std::move(rootLayout));

  if (m_animations != nullptr) {
    root()->setAnimationManager(m_animations);
  }

  syncTabVisibility();
  m_firstOpenAfterCreate = true;
  selectTab(m_activeTab);
}

void ControlCenterPanel::onPanelCardOpacityChanged(float opacity) {
  for (auto& tab : m_tabs) {
    if (tab != nullptr) {
      tab->setPanelCardOpacity(opacity);
    }
  }
  if (m_sidebar != nullptr) {
    aurora::neon::applySidebarGlass(*m_sidebar, contentScale(), opacity);
  }
  if (m_rootLayout != nullptr) {
    aurora::neon::applyPanelGlass(*m_rootLayout, contentScale(), opacity);
  }
}

void ControlCenterPanel::doLayout(Renderer& renderer, float width, float height) {
  if (m_rootLayout == nullptr || m_content == nullptr || m_tabBodies == nullptr) {
    return;
  }

  const bool verticalNav =
      m_navPosition == ControlCenterNavPosition::Left || m_navPosition == ControlCenterNavPosition::Right;
  if (!m_compact && m_showSidebar && verticalNav) {
    layoutFullSidebarWidth(renderer);
  }

  m_rootLayout->setSize(width, height);
  m_rootLayout->layout(renderer);

  const float contentInnerWidth =
      std::max(0.0F, m_content->width() - (m_content->paddingLeft() + m_content->paddingRight()));
  const float bodyWidth = m_tabBodies->width();
  const float bodyHeight = m_tabBodies->height();
  const float bodyContentHeight = tabContentHeight(bodyHeight);

  if (m_sidebarScrollArea != nullptr && m_sidebar != nullptr) {
    m_sidebarScrollArea->setPosition(0.0F, 0.0F);
    m_sidebarScrollArea->setSize(m_sidebar->width(), m_sidebar->height());
  }

  if (!verticalNav && m_showSidebar) {
    updateHorizontalNavMetrics(renderer);
  }

  if (m_contentDismissArea != nullptr) {
    m_contentDismissArea->setPosition(0.0F, 0.0F);
    m_contentDismissArea->setFrameSize(m_content->width(), m_content->height());
  }

  if (m_contentHeader != nullptr) {
    const float headerHeight = 60.0F * contentScale();
    m_contentHeader->setSize(contentInnerWidth, headerHeight);
    m_contentHeader->layout(renderer);
  }

  if (m_contentTitle != nullptr) {
    const float actionsWidth = m_contentHeaderActions != nullptr ? m_contentHeaderActions->width() : 0.0F;
    const float headerGap = m_contentHeader != nullptr ? m_contentHeader->gap() : 0.0F;
    const float titleWidth = std::max(0.0F, contentInnerWidth - actionsWidth - headerGap);
    m_contentTitle->setMaxWidth(titleWidth);
  }

  for (auto* container : m_tabContainers) {
    if (container != nullptr && container->visible()) {
      container->setSize(bodyWidth, bodyContentHeight);
    }
  }

  layoutTabContainers(bodyWidth, bodyHeight);

  const auto layoutTab = [this, bodyWidth, bodyContentHeight, &renderer](TabId tabId) {
    const std::size_t idx = tabIndex(tabId);
    if (m_tabs[idx] == nullptr || m_tabContainers[idx] == nullptr || !m_tabContainers[idx]->visible()) {
      return;
    }
    m_tabs[idx]->layout(renderer, bodyWidth, bodyContentHeight);
  };

  if (m_tabTransitionActive) {
    layoutTab(m_tabTransitionOutgoing);
  }
  layoutTab(m_activeTab);
}

void ControlCenterPanel::syncNavConfigSnapshot() {
  if (m_config == nullptr) {
    return;
  }
  const auto& cc = m_config->config().controlCenter;
  if (m_navConfigSnapshotValid && cc.navigation == m_lastNavigationConfig && cc.hiddenTabs == m_lastHiddenTabs) {
    return;
  }
  m_lastNavigationConfig = cc.navigation;
  m_lastHiddenTabs = cc.hiddenTabs;
  m_navConfigSnapshotValid = true;
  if (m_navRebuildScheduled) {
    return;
  }
  m_navRebuildScheduled = true;
  DeferredCall::callLater([this] {
    m_navRebuildScheduled = false;
    if (m_config == nullptr || !PanelManager::instance().isOpenPanel("control-center")) {
      return;
    }
    if (m_tabTransitionAnimId != 0 && m_animations != nullptr) {
      m_animations->cancel(m_tabTransitionAnimId);
      m_tabTransitionAnimId = 0;
    }
    m_tabTransitionActive = false;
    create();
    PanelManager::instance().requestLayout();
    PanelManager::instance().requestRedraw();
  });
}

void ControlCenterPanel::doUpdate(Renderer& renderer) {
  syncNavConfigSnapshot();
  if ((!isTabFeatureAvailable(m_activeTab) && !isExplicitNavItem(m_activeTab))
      || (!m_activeTabForced && !isTabVisible(m_activeTab))) {
    selectTab(firstVisibleTab());
  } else {
    syncTabVisibility();
  }
  const std::size_t activeIdx = tabIndex(m_activeTab);
  if (m_tabs[activeIdx] != nullptr) {
    m_tabs[activeIdx]->update(renderer);
  }
}

void ControlCenterPanel::onFrameTick(float deltaMs, Renderer& renderer) {
  const std::size_t activeIdx = tabIndex(m_activeTab);
  if (m_tabs[activeIdx] != nullptr) {
    m_tabs[activeIdx]->onFrameTick(deltaMs, renderer);
  }
}

void ControlCenterPanel::onOpen(std::string_view context) {
  if (m_dependencies != nullptr) {
    m_dependencies->rescan();
  }
  const bool animateTabSwitch = !m_firstOpenAfterCreate;
  m_firstOpenAfterCreate = false;
  selectTab(tabFromContext(context), animateTabSwitch);
}

void ControlCenterPanel::onThemeChanged(bool /*settled*/) {
  const float scale = contentScale();
  const float opacity = panelCardOpacity();
  if (m_rootLayout != nullptr) {
    aurora::neon::applyPanelGlass(*m_rootLayout, scale, opacity);
  }
  if (m_sidebar != nullptr) {
    aurora::neon::applySidebarGlass(*m_sidebar, scale, opacity);
  }
  if (m_contentTitle != nullptr) {
    aurora::neon::applyTextGlow(*m_contentTitle, scale, ColorRole::Primary, 0.58F);
  }
  updateTabChrome(m_activeTab);
  const bool showLabels = m_showNavLabels && !m_compact;
  for (std::size_t i = 0; i < kTabCount; ++i) {
    if (m_tabButtons[i] != nullptr) {
      const bool selected = m_tabs[i] != nullptr && m_activeTab == kTabs[i].id;
      aurora::neon::applyNavButton(*m_tabButtons[i], scale, selected, !showLabels);
    }
  }
  if (m_closeButton != nullptr) {
    panel_button_style::configureHeaderIconButton(*m_closeButton, scale);
  }
}

bool ControlCenterPanel::isContextActive(std::string_view context) const {
  return m_activeTab == tabFromContext(context);
}

bool ControlCenterPanel::handleGlobalKey(
    std::uint32_t sym, std::uint32_t modifiers, bool pressed, bool preedit, bool /*repeat*/
) {
  if (pressed && !preedit) {
    if (KeybindMatcher::matches(KeybindAction::CategoryPrevious, sym, modifiers)) {
      cycleVisibleTabs(-1);
      return true;
    }
    if (KeybindMatcher::matches(KeybindAction::CategoryNext, sym, modifiers)) {
      cycleVisibleTabs(1);
      return true;
    }
  }
  if (auto& tab = m_tabs[tabIndex(m_activeTab)]; tab != nullptr && tab->handleKey(sym, modifiers, pressed, preedit)) {
    return true;
  }
  if (!m_showSidebar || m_sidebarNav == nullptr || m_sidebarScrollView == nullptr || m_content == nullptr) {
    return false;
  }

  const SplitPaneFocusConfig panes{
      .sidebarFocus = m_sidebarNav->focusArea(),
      .sidebarRoot = m_sidebarScrollView,
      .contentRoot = m_content,
      .headerFocus = nullptr,
  };
  auto& dispatcher = PanelManager::instance().inputDispatcher();
  const SplitPaneFocusResult splitResult =
      handleSplitPaneFocusNavigation(dispatcher, panes, sym, modifiers, pressed, preedit);
  return splitResult == SplitPaneFocusResult::Consumed;
}

void ControlCenterPanel::onClose() {
  if (m_tabTransitionAnimId != 0 && m_animations != nullptr) {
    m_animations->cancel(m_tabTransitionAnimId);
    m_tabTransitionAnimId = 0;
  }
  m_tabTransitionActive = false;
  m_activeTab = TabId::Home;
  for (auto& tab : m_tabs) {
    tab->setActive(false);
    tab->onClose();
  }
  m_rootLayout = nullptr;
  m_sidebar = nullptr;
  m_sidebarScrollView = nullptr;
  m_sidebarScrollState = {};
  m_sidebarNav = nullptr;
  m_sidebarScrollArea = nullptr;
  m_content = nullptr;
  m_contentDismissArea = nullptr;
  m_contentHeader = nullptr;
  m_contentHeaderActions = nullptr;
  m_contentTitle = nullptr;
  m_closeButton = nullptr;
  m_tabBodies = nullptr;
  m_tabButtons.fill(nullptr);
  m_tabContainers.fill(nullptr);
  m_tabHeaderActions.fill(nullptr);
  clearReleasedRoot();
}

bool ControlCenterPanel::deferExternalRefresh() const {
  if (m_activeTab != TabId::Audio) {
    return false;
  }
  const auto* audioTab = dynamic_cast<const AudioTab*>(m_tabs[tabIndex(TabId::Audio)].get());
  return audioTab != nullptr && audioTab->dragging();
}

bool ControlCenterPanel::deferPointerRelayout() const { return deferExternalRefresh(); }

bool ControlCenterPanel::isTabFeatureAvailable(TabId tab) const {
  if (m_config == nullptr) {
    switch (tab) {
    case TabId::ScreenTime:
      return false;
    case TabId::Power:
      return m_hasPowerServices;
    default:
      return true;
    }
  }
  const auto& cfg = m_config->config();
  switch (tab) {
  case TabId::Weather:
    return cfg.weather.enabled;
  case TabId::ScreenTime:
    return cfg.shell.screenTimeEnabled;
  case TabId::System:
    return cfg.system.monitor.enabled;
  case TabId::Power:
    return m_hasPowerServices;
  default:
    return true;
  }
}

std::vector<const ControlCenterPanel::TabMeta*> ControlCenterPanel::effectiveTabs() const {
  std::vector<const TabMeta*> all;
  all.reserve(kTabs.size());
  for (const auto& tab : kTabs) {
    all.push_back(&tab);
  }

  const ControlCenterNavigationConfig nav =
      m_config != nullptr ? m_config->config().controlCenter.navigation : ControlCenterNavigationConfig{};
  const std::vector<std::string> hidden =
      m_config != nullptr ? m_config->config().controlCenter.hiddenTabs : std::vector<std::string>{};

  std::vector<const TabMeta*> ordered;
  ordered.reserve(all.size());
  if (!nav.items.empty()) {
    // navigation.items is authoritative once the user has materialized a list.
    for (const auto& item : nav.items) {
      if (!item.visible) continue;
      const auto it = std::ranges::find_if(all, [&](const TabMeta* tab) { return tab->key == item.id; });
      if (it == all.end()) continue;
      if (std::ranges::find(ordered, *it) != ordered.end()) continue;
      ordered.push_back(*it);
    }
  } else {
    // Legacy default: every tab minus hidden_tabs, optionally reordered by the visual pack.
    ordered = all;
    std::erase_if(ordered, [&](const TabMeta* tab) {
      return tab->id != TabId::Home && std::ranges::contains(hidden, tab->key);
    });
    if (m_config != nullptr) {
      const auto* pack = activeVisualPack(m_config->config());
      if (pack != nullptr && pack->layout.controlCenter.tabOrder.has_value()
          && !pack->layout.controlCenter.tabOrder->empty()) {
        ordered = aurora::config::applyPreferredOrder(
            std::move(ordered), *pack->layout.controlCenter.tabOrder,
            [](const TabMeta* tab) { return tab->key; }
        );
      }
    }
    std::erase_if(ordered, [&](const TabMeta* tab) { return !isTabFeatureAvailable(tab->id); });
  }

  // Home is the panel's only way back: always present, first when missing.
  const auto homeIt = std::ranges::find_if(ordered, [](const TabMeta* tab) { return tab->id == TabId::Home; });
  if (homeIt == ordered.end()) {
    const auto allHome = std::ranges::find_if(all, [](const TabMeta* tab) { return tab->id == TabId::Home; });
    if (allHome != all.end()) {
      ordered.insert(ordered.begin(), *allHome);
    }
  }
  return ordered;
}

bool ControlCenterPanel::isExplicitNavItem(TabId tab) const {
  if (m_config == nullptr) {
    return false;
  }
  const std::string_view key = kTabs[tabIndex(tab)].key;
  return std::ranges::any_of(
      m_config->config().controlCenter.navigation.items,
      [key](const ControlCenterNavItemConfig& item) {
        return item.visible && std::string_view(item.id) == key;
      }
  );
}

bool ControlCenterPanel::isTabVisible(TabId tab) const {
  // Home is always shown so the panel never opens to an empty surface.
  if (tab == TabId::Home) {
    return true;
  }
  const auto tabs = effectiveTabs();
  if (!std::ranges::any_of(tabs, [tab](const TabMeta* meta) { return meta->id == tab; })) {
    return false;
  }
  // An explicitly listed tab stays reachable even when its feature is off: the
  // tab itself renders its disabled/empty state instead of silently vanishing.
  return isTabFeatureAvailable(tab) || isExplicitNavItem(tab);
}

bool ControlCenterPanel::isTabShown(TabId tab) const {
  if (tab == m_activeTab && m_activeTabForced) {
    return isTabFeatureAvailable(tab);
  }
  return isTabVisible(tab);
}

std::vector<ControlCenterPanel::TabInfo> ControlCenterPanel::tabCatalog() {
  std::vector<TabInfo> out;
  out.reserve(kTabs.size());
  for (const auto& meta : kTabs) {
    out.push_back({.key = meta.key, .titleKey = meta.titleKey, .glyph = meta.glyph});
  }
  return out;
}

std::vector<ControlCenterPanel::LauncherTabEntry> ControlCenterPanel::visibleTabsForLauncher() const {
  std::vector<LauncherTabEntry> out;
  out.reserve(kTabCount - 1);
  for (const TabMeta* meta : effectiveTabs()) {
    if (meta->id == TabId::Home) {
      continue;
    }
    out.push_back({.key = meta->key, .titleKey = meta->titleKey, .glyph = meta->glyph});
  }
  return out;
}

ControlCenterPanel::TabId ControlCenterPanel::firstVisibleTab() const {
  const auto tabs = effectiveTabs();
  return tabs.empty() ? TabId::Home : tabs.front()->id;
}

void ControlCenterPanel::syncTabVisibility() {
  const auto tabs = effectiveTabs();
  for (const auto& meta : kTabs) {
    const std::size_t idx = tabIndex(meta.id);
    const bool listed = std::ranges::any_of(tabs, [&](const TabMeta* tab) { return tab->id == meta.id; });
    const bool shown = isTabShown(meta.id);
    if (m_tabButtons[idx] != nullptr) {
      m_tabButtons[idx]->setVisible(listed);
    }
    if (!shown) {
      if (m_tabContainers[idx] != nullptr) {
        m_tabContainers[idx]->setVisible(false);
      }
      if (m_tabHeaderActions[idx] != nullptr) {
        m_tabHeaderActions[idx]->setVisible(false);
      }
    }
  }
}

void ControlCenterPanel::updateTabChrome(TabId tab) {
  const auto tabs = effectiveTabs();
  for (const auto& meta : kTabs) {
    const std::size_t idx = tabIndex(meta.id);
    const bool shown = isTabShown(meta.id);
    const bool listed = std::ranges::any_of(tabs, [&](const TabMeta* meta2) { return meta2->id == meta.id; });
    if (m_tabs[idx] != nullptr) {
      m_tabs[idx]->setActive(shown && meta.id == tab);
    }
    if (m_tabButtons[idx] != nullptr) {
      m_tabButtons[idx]->setVisible(listed);
      const bool selected = meta.id == tab;
      m_tabButtons[idx]->setVariant(selected ? ButtonVariant::TabActive : ButtonVariant::Tab);
      const bool showLabels = m_showNavLabels && !m_compact;
      aurora::neon::applyNavButton(*m_tabButtons[idx], contentScale(), selected, !showLabels);
    }
    if (meta.id == tab && m_contentTitle != nullptr) {
      m_contentTitle->setText(i18n::tr(meta.titleKey));
    }
    if (m_tabHeaderActions[idx] != nullptr) {
      m_tabHeaderActions[idx]->setVisible(shown && meta.id == tab);
    }
  }

  if (m_contentTitle != nullptr) {
    m_contentTitle->setVisible(true);
  }
  if (m_contentHeaderActions != nullptr) {
    m_contentHeaderActions->setVisible(true);
  }
  if (m_sidebarNav != nullptr) {
    m_sidebarNav->notifyExternalSelectionChanged();
  }
}

void ControlCenterPanel::applyTabContainerVisibility(TabId activeTab) {
  for (const auto& meta : kTabs) {
    const std::size_t idx = tabIndex(meta.id);
    const bool tabEnabled = isTabShown(meta.id);
    if (m_tabContainers[idx] != nullptr) {
      m_tabContainers[idx]->setVisible(tabEnabled && meta.id == activeTab);
    }
  }
}

void ControlCenterPanel::layoutTabContainers(float bodyWidth, float bodyHeight) {
  const float travel = bodyHeight > 0.0F ? bodyHeight : 0.0F;
  const float contentHeight = tabContentHeight(bodyHeight);
  for (std::size_t i = 0; i < kTabCount; ++i) {
    auto* container = m_tabContainers[i];
    if (container == nullptr || !container->visible()) {
      continue;
    }

    container->setSize(bodyWidth, contentHeight);

    float offsetY = 0.0F;
    float opacity = 1.0F;
    const auto tabId = static_cast<TabId>(i);
    if (m_tabTransitionActive && travel > 0.0F) {
      const auto direction = static_cast<float>(m_tabTransitionDirection);
      if (tabId == m_tabTransitionOutgoing) {
        offsetY = -direction * travel * m_tabTransitionProgress;
        opacity = 1.0F - 0.3F * m_tabTransitionProgress;
      } else if (tabId == m_activeTab) {
        offsetY = direction * travel * (1.0F - m_tabTransitionProgress);
        opacity = 0.7F + 0.3F * m_tabTransitionProgress;
      }
    }

    container->setPosition(0.0F, offsetY);
    container->setOpacity(opacity);
    if (m_tabTransitionActive) {
      container->setZIndex(tabId == m_activeTab ? 1 : 0);
    } else {
      container->setZIndex(0);
    }
  }
}

void ControlCenterPanel::resetTabContainerTransforms() {
  for (auto* container : m_tabContainers) {
    if (container == nullptr) {
      continue;
    }
    container->setPosition(0.0F, 0.0F);
    container->setOpacity(1.0F);
    container->setZIndex(0);
  }
}

int ControlCenterPanel::visibleTabOrdinal(TabId tab) const {
  int ordinal = 0;
  for (const TabMeta* meta : effectiveTabs()) {
    if (meta->id == tab) {
      return ordinal;
    }
    ++ordinal;
  }
  return 0;
}

void ControlCenterPanel::applyTabTransitionLayout() {
  if (m_tabBodies == nullptr) {
    return;
  }
  layoutTabContainers(m_tabBodies->width(), m_tabBodies->height());
}

void ControlCenterPanel::startTabTransition(TabId from, TabId to) {
  if (m_animations == nullptr || m_tabBodies == nullptr) {
    applyTabContainerVisibility(to);
    resetTabContainerTransforms();
    return;
  }

  m_tabTransitionActive = true;
  m_tabTransitionOutgoing = from;
  m_tabTransitionProgress = 0.0F;

  const int fromOrdinal = visibleTabOrdinal(from);
  const int toOrdinal = visibleTabOrdinal(to);
  m_tabTransitionDirection = toOrdinal >= fromOrdinal ? 1 : -1;

  for (const auto& meta : kTabs) {
    const std::size_t idx = tabIndex(meta.id);
    if (m_tabContainers[idx] == nullptr || !isTabShown(meta.id)) {
      continue;
    }
    const bool show = meta.id == from || meta.id == to;
    m_tabContainers[idx]->setVisible(show);
  }

  applyTabTransitionLayout();
  PanelManager::instance().requestLayout();
  PanelManager::instance().requestRedraw();
  PanelManager::instance().requestFrameTick();

  m_tabTransitionAnimId = m_animations->animate(
      0.0F, 1.0F, static_cast<float>(Style::animNormal), Easing::EaseOutCubic,
      [this](float progress) {
        m_tabTransitionProgress = progress;
        applyTabTransitionLayout();
        PanelManager::instance().requestRedraw();
      },
      [this] {
        m_tabTransitionAnimId = 0;
        finishTabTransition();
        PanelManager::instance().requestLayout();
        PanelManager::instance().requestRedraw();
      },
      m_tabBodies
  );
}

void ControlCenterPanel::finishTabTransition() {
  m_tabTransitionActive = false;
  resetTabContainerTransforms();
  applyTabContainerVisibility(m_activeTab);
}

void ControlCenterPanel::wireSidebarScroll(InputArea* area) {
  if (area == nullptr) {
    return;
  }
  area->setOnAxis([this](const InputArea::PointerData& data) {
    // Vertical wheel always changes the central region; horizontal wheel pans a
    // horizontal bar. This keeps both orientations behaving the same way.
    if (data.axis == WL_POINTER_AXIS_VERTICAL_SCROLL) {
      const float steps = data.scrollSteps();
      if (steps == 0.0F) {
        return;
      }
      selectAdjacentVisibleTab(steps > 0.0F ? 1 : -1);
      return;
    }
    const bool verticalNav =
        m_navPosition == ControlCenterNavPosition::Left || m_navPosition == ControlCenterNavPosition::Right;
    if (verticalNav || m_sidebarScrollView == nullptr || data.axis != WL_POINTER_AXIS_HORIZONTAL_SCROLL) {
      return;
    }
    const float delta = data.scrollDelta(Style::scrollWheelStep * contentScale());
    if (delta != 0.0F) {
      m_sidebarScrollView->scrollBy(delta);
    }
  });
}

void ControlCenterPanel::selectAdjacentVisibleTab(int direction) {
  if (direction == 0) {
    return;
  }

  const int activeOrdinal = visibleTabOrdinal(m_activeTab);
  const int targetOrdinal = activeOrdinal + direction;

  int ordinal = 0;
  for (const TabMeta* meta : effectiveTabs()) {
    if (ordinal == targetOrdinal) {
      if (meta->id != m_activeTab) {
        selectTab(meta->id, true);
        PanelManager::instance().refresh();
      }
      return;
    }
    ++ordinal;
  }
}

void ControlCenterPanel::cycleVisibleTabs(int direction) {
  const int visibleCount = static_cast<int>(effectiveTabs().size());
  if (direction == 0 || visibleCount <= 1) {
    return;
  }

  const int activeOrdinal = visibleTabOrdinal(m_activeTab);
  int targetOrdinal = (activeOrdinal + direction) % visibleCount;
  if (targetOrdinal < 0) {
    targetOrdinal += visibleCount;
  }
  selectAdjacentVisibleTab(targetOrdinal - activeOrdinal);
}

void ControlCenterPanel::selectTab(TabId tab, bool animated) {
  if (!isTabFeatureAvailable(tab) && !isExplicitNavItem(tab)) {
    tab = firstVisibleTab();
  }
  m_activeTabForced = !isTabVisible(tab);

  const TabId previousTab = m_activeTab;
  const bool tabChanged = tab != previousTab;

  if (m_tabTransitionAnimId != 0 && m_animations != nullptr) {
    m_animations->cancel(m_tabTransitionAnimId);
    m_tabTransitionAnimId = 0;
    finishTabTransition();
  }

  m_activeTab = tab;
  if (tab == TabId::Notifications && m_notificationManager != nullptr) {
    m_notificationManager->markNotificationHistorySeen();
  }

  updateTabChrome(tab);

  const bool verticalNav =
      m_navPosition == ControlCenterNavPosition::Left || m_navPosition == ControlCenterNavPosition::Right;
  if (!verticalNav && m_sidebarScrollView != nullptr && m_sidebarScrollView->width() > 0.0F
      && m_tabButtons[tabIndex(tab)] != nullptr) {
    scrollSidebarNodeIntoView(m_tabButtons[tabIndex(tab)]);
  }

  if (tabChanged && animated && m_animations != nullptr && m_tabBodies != nullptr) {
    startTabTransition(previousTab, tab);
  } else {
    m_tabTransitionActive = false;
    applyTabContainerVisibility(tab);
    resetTabContainerTransforms();
  }

  scheduleMprisRefreshFor(tab);
}

void ControlCenterPanel::scheduleMprisRefreshFor(TabId tab) {
  if (m_mpris == nullptr || m_mprisRefreshScheduled || (tab != TabId::Home && tab != TabId::Media)) {
    return;
  }

  const auto now = std::chrono::steady_clock::now();
  if (m_lastMprisRefreshAt.time_since_epoch().count() != 0 && now - m_lastMprisRefreshAt < kMprisRefreshMinInterval) {
    return;
  }

  m_lastMprisRefreshAt = now;
  m_mprisRefreshScheduled = true;
  DeferredCall::callLater([this] {
    m_mprisRefreshScheduled = false;
    if (m_mpris == nullptr || !PanelManager::instance().isOpenPanel("control-center")) {
      return;
    }
    m_mpris->refreshPlayers();
    PanelManager::instance().requestUpdateOnly();
    PanelManager::instance().requestRedraw();
  });
}

bool ControlCenterPanel::isDirectSectionOpenContext(std::string_view context) const {
  if (context.empty() || context == "home") {
    return false;
  }
  return std::ranges::any_of(kTabs, [&](const auto& tab) { return tab.id != TabId::Home && context == tab.key; });
}

ControlCenterSidebarMode ControlCenterPanel::sidebarModeForOpen(std::string_view context) const {
  if (m_config == nullptr) {
    return ControlCenterSidebarMode::Compact;
  }
  const auto& cc = m_config->config().controlCenter;
  if (!cc.navigation.enabled) {
    return ControlCenterSidebarMode::None;
  }
  return cc.navigation.mode;
}

ControlCenterPanel::TabId ControlCenterPanel::tabFromContext(std::string_view context) const {
  for (const auto& tab : kTabs) {
    if (context == tab.key) {
      return tab.id;
    }
  }
  return TabId::Home;
}

std::size_t ControlCenterPanel::tabIndex(TabId id) { return static_cast<std::size_t>(id); }

void ControlCenterPanel::layoutFullSidebarWidth(Renderer& renderer) {
  if (m_sidebarScrollView == nullptr || m_sidebarNav == nullptr) {
    return;
  }

  const float scale = contentScale();
  const float fontSize = Style::fontSizeBody * scale;
  const float paddingH = Style::spaceSm * scale * 2.0F;
  const float gap = Style::spaceSm * scale;
  const float glyphW = 21.0F * scale;

  float maxTabWidth = 0.0F;
  for (const auto& meta : kTabs) {
    if (!isTabVisible(meta.id)) {
      continue;
    }
    const TextMetrics text = renderer.measureText(i18n::tr(meta.titleKey), fontSize, {FontWeight::Bold});
    maxTabWidth = std::max(maxTabWidth, paddingH + glyphW + gap + text.width);
  }

  const float minWidth = Style::controlHeightSm * scale;
  const float contentWidth = std::max(minWidth, std::ceil(maxTabWidth));

  // Scrollbar gutter lives inside the scroll viewport; reserve it only when the nav overflows.
  float targetWidth = contentWidth;
  const float scrollHeight = m_sidebarScrollView->height();
  if (scrollHeight > 0.0F) {
    LayoutConstraints navConstraints;
    navConstraints.setExactWidth(contentWidth);
    const float navHeight = m_sidebarNav->measure(renderer, navConstraints).height;
    if (navHeight > scrollHeight + 0.5F) {
      targetWidth = contentWidth + m_sidebarScrollView->scrollbarGutter();
    }
  }

  if (std::abs(m_sidebarScrollView->width() - targetWidth) > 0.5F) {
    m_sidebarScrollView->setSize(targetWidth, m_sidebarScrollView->height());
  }
}

void ControlCenterPanel::updateHorizontalNavMetrics(Renderer& renderer) {
  if (m_sidebarNav == nullptr || m_sidebarScrollView == nullptr) {
    return;
  }

  const float scale = contentScale();
  const float minWidth = Style::controlHeightSm * scale;
  const float viewport = std::max(0.0F, m_sidebarScrollView->contentViewportWidth());
  int count = 0;
  float widestLabel = 0.0F;
  for (const Button* button : m_tabButtons) {
    if (button == nullptr || !button->visible()) {
      continue;
    }
    ++count;
    if (const Label* label = button->label(); label != nullptr) {
      const TextMetrics text = renderer.measureText(label->text(), Style::fontSizeBody * scale, {FontWeight::Bold});
      widestLabel = std::max(widestLabel, text.width);
    }
  }
  if (count == 0 || viewport <= 0.0F) {
    return;
  }

  const float gap = m_sidebarNav->gap();
  const float available = std::max(0.0F, viewport - gap * static_cast<float>(count - 1));
  const float perButton = available / static_cast<float>(count);
  const float maxWidth = std::max(minWidth, perButton);
  const float glyphWidth = 21.0F * scale;
  const float labelGap = Style::spaceSm * scale;
  const float paddingH = Style::spaceXs * scale;
  const bool labelsWanted = m_showNavLabels && !m_compact;
  const bool labelsFit =
      labelsWanted && (glyphWidth + labelGap + widestLabel + paddingH * 2.0F <= maxWidth);
  const bool overflow = perButton < minWidth;
  if (std::abs(maxWidth - m_navButtonMaxWidth) <= 0.5F && labelsFit == m_navLabelsFit) {
    m_sidebarNav->setJustify(overflow ? FlexJustify::Start : FlexJustify::Center);
    return;
  }

  m_navButtonMaxWidth = maxWidth;
  m_navLabelsFit = labelsFit;
  for (Button* button : m_tabButtons) {
    if (button == nullptr) {
      continue;
    }
    button->setMaxWidth(maxWidth);
    if (Label* label = button->label(); label != nullptr) {
      label->setVisible(labelsFit);
      button->setTooltip(labelsFit ? "" : label->text());
    }
  }
  m_sidebarNav->setJustify(overflow ? FlexJustify::Start : FlexJustify::Center);
}

void ControlCenterPanel::scrollSidebarNodeIntoView(const Node* node) {
  if (node == nullptr || m_sidebarScrollView == nullptr) {
    return;
  }
  scrollNodeIntoScrollView(*m_sidebarScrollView, &m_sidebarScrollState, *node, Style::spaceXs * contentScale());
  PanelManager::instance().requestLayout();
}

void ControlCenterPanel::scrollFocusedInputIntoView(InputArea* area) {
  if (area == nullptr) {
    return;
  }

  if (m_sidebarScrollView != nullptr && m_sidebarScrollView->content() != nullptr) {
    for (const Node* node = area; node != nullptr; node = node->parent()) {
      if (node == m_sidebarScrollView->content()) {
        scrollNodeIntoScrollView(*m_sidebarScrollView, &m_sidebarScrollState, *area, Style::spaceXs * contentScale());
        PanelManager::instance().requestLayout();
        return;
      }
    }
  }

  if (ScrollView* scrollView = findEnclosingScrollView(area)) {
    scrollNodeIntoScrollView(*scrollView, nullptr, *area, Style::spaceMd * contentScale());
    PanelManager::instance().requestLayout();
  }
}
