#include "shell/settings/settings_sidebar.h"

#include "app/build_info.h"
#include "config/ordering.h"
#include "i18n/i18n.h"
#include "render/core/renderer.h"
#include "shell/aurora_neon_style.h"
#include "shell/settings/settings_registry.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/controls/roving_list_nav.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <functional>
#include <string_view>
#include <utility>
#include <vector>

namespace settings {
  namespace {

    constexpr float kSidebarPadding = 6.0F;
    constexpr float kSidebarGap = 2.0F;
    constexpr float kPrimaryNavGlyphSize = 18.0F;
    constexpr float kPrimaryNavGap = 6.0F;
    constexpr float kPrimaryNavPaddingH = 10.0F;

    void addNavButton(RovingListNavHost& nav, std::unique_ptr<Button> button, std::function<void()> onClick) {
      Button* raw = button.get();
      nav.registerItem(raw, std::move(onClick));
      nav.addChild(std::move(button));
    }

    void applyActiveNavStyle(Button& button, float scale) {
    (void)scale;
    const ColorSpec fill = colorSpecFromRole(ColorRole::PrimaryContainer, 0.88F);
    const ColorSpec hover = colorSpecFromRole(ColorRole::PrimaryContainer, 1.0F);
    const ColorSpec border = colorSpecFromRole(ColorRole::Primary, 0.55F);
    const ColorSpec label = colorSpecFromRole(ColorRole::OnPrimaryContainer);
    Button::ButtonPalette palette;
    palette.borderWidth = Style::buttonBordersEnabled() ? Style::borderWidth : 0.0F;
    palette.normal = {fill, border, label};
    palette.hover = {hover, border, label};
    palette.pressed = {hover, border, label};
    palette.disabled = {fill, border, colorSpecFromRole(ColorRole::OnSurface, Style::disabledAlpha)};
    palette.selected = {fill, border, label};
    button.setCustomPalette(std::move(palette));
    button.setGradientFill(fill, hover, GradientDirection::Horizontal);
  }

    void addStyledNavButton(
        RovingListNavHost& nav, std::unique_ptr<Button> button, std::function<void()> onClick, float scale, bool selected
    ) {
      Button* raw = button.get();
      nav.registerItem(raw, std::move(onClick));
      if (!selected) {
        nav.addChild(std::move(button));
        return;
      }
      auto item = ui::row({.align = FlexAlign::Stretch, .gap = 0.0F, .fillWidth = true});
      item->addChild(ui::box({
          .fill = colorSpecFromRole(ColorRole::Primary),
          .width = 3.0F * scale,
      }));
      button->setFlexGrow(1.0F);
      item->addChild(std::move(button));
      nav.addChild(std::move(item));
    }

    std::string normalizedConfigId(std::string_view text) { return StringUtils::trim(text); }

    bool isValidConfigId(std::string_view text) {
      const auto trimmed = StringUtils::trim(text);
      if (trimmed.empty()) {
        return false;
      }
      return std::ranges::all_of(trimmed, [](unsigned char c) { return std::isalnum(c) != 0 || c == '_' || c == '-'; });
    }

    bool barNameExists(const std::vector<std::string>& barNames, std::string_view name) {
      return std::ranges::contains(barNames, name);
    }

    std::string nextAvailableBarName(const std::vector<std::string>& barNames) {
      for (std::size_t i = 1;; ++i) {
        const std::string candidate = i == 1 ? "bar" : std::format("bar_{}", i);
        if (!barNameExists(barNames, candidate)) {
          return candidate;
        }
      }
    }

    void makeButtonLabelBold(Button& button) {
      if (button.label() != nullptr) {
        button.label()->setFontWeight(FontWeight::Bold);
      }
    }


    // Primary sidebar nav style: top-level section rows with a bolder label.
    std::unique_ptr<Button> makePrimaryNavButton(
        std::string_view glyph, std::string text, float scale, bool selected, std::function<void()> onClick
    ) {
      return ui::button({
          .text = std::move(text),
          .glyph = std::string(glyph),
          .fontSize = Style::fontSizeCaption * scale,
          .glyphSize = kPrimaryNavGlyphSize * scale,
          .contentAlign = ButtonContentAlign::Start,
          .variant = selected ? ButtonVariant::TabActive : ButtonVariant::Tab,
          .minHeight = Style::controlHeightSm * scale,
          .paddingV = Style::spaceXs * scale,
          .paddingH = kPrimaryNavPaddingH * scale,
          .gap = kPrimaryNavGap * scale,
          .styleRadius = Style::radiusMd,
          .styleRadiusScale = scale,
          .onClick = std::move(onClick),
          .configure = [scale, selected](Button& button) {
            makeButtonLabelBold(button);
            aurora::neon::applyNavButton(button, scale, selected, false, aurora::neon::EffectSurface::Settings);
            if (selected) {
              applyActiveNavStyle(button, scale);
            } else {
              Button::ButtonPalette palette;
              palette.normal = {
                  clearColorSpec(), clearColorSpec(), colorSpecFromRole(ColorRole::OnSurface, 0.85F)};
              palette.hover = {
                  colorSpecFromRole(ColorRole::OnSurface, 0.05F), clearColorSpec(), colorSpecFromRole(ColorRole::OnSurface)};
              palette.pressed = {
                  colorSpecFromRole(ColorRole::OnSurface, 0.08F), clearColorSpec(), colorSpecFromRole(ColorRole::OnSurface)};
              palette.disabled = {
                  clearColorSpec(), clearColorSpec(), colorSpecFromRole(ColorRole::OnSurface, Style::disabledAlpha)};
              palette.selected = palette.normal;
              button.setCustomPalette(std::move(palette));
            }
            button.setTabStop(false);
          },
      });
    }

    // Secondary sidebar nav style: indented compact rows for bars and monitors.
    std::unique_ptr<Button> makeSecondaryNavButton(
        std::string_view glyph, std::string text, float scale, bool selected, std::function<void()> onClick
    ) {
      return ui::button({
          .text = std::move(text),
          .glyph = std::string(glyph),
          .fontSize = Style::fontSizeCaption * scale,
          .glyphSize = Style::fontSizeCaption * scale,
          .contentAlign = ButtonContentAlign::Start,
          .variant = selected ? ButtonVariant::TabActive : ButtonVariant::Tab,
          .minHeight = Style::controlHeightSm * scale,
          .paddingTop = Style::spaceXs * scale,
          .paddingRight = Style::spaceMd * scale,
          .paddingBottom = Style::spaceXs * scale,
          .paddingLeft = Style::spaceLg * scale,
          .gap = Style::spaceXs * scale,
          .styleRadius = Style::radiusMd,
          .styleRadiusScale = scale,
          .onClick = std::move(onClick),
          .configure = [scale, selected](Button& button) {
            aurora::neon::applyNavButton(button, scale, selected, false, aurora::neon::EffectSurface::Settings);
            if (selected) {
              applyActiveNavStyle(button, scale);
            }
            button.setTabStop(false);
          },
      });
    }

    std::unique_ptr<Button> makeCreateButton(std::string text, float scale, std::function<void()> onClick) {
      return ui::button({
          .text = std::move(text),
          .fontSize = Style::fontSizeCaption * scale,
          .variant = ButtonVariant::Default,
          .minHeight = Style::controlHeightSm * scale,
          .paddingV = Style::spaceXs * scale,
          .paddingH = Style::spaceSm * scale,
          .styleRadius = Style::radiusSm,
          .styleRadiusScale = scale,
          .onClick = std::move(onClick),
      });
    }

    std::unique_ptr<Button> makeCreateCancelButton(float scale, std::function<void()> onClick) {
      return ui::button({
          .glyph = "close",
          .glyphSize = Style::fontSizeCaption * scale,
          .variant = ButtonVariant::Ghost,
          .minWidth = Style::controlHeightSm * scale,
          .minHeight = Style::controlHeightSm * scale,
          .padding = Style::spaceXs * scale,
          .styleRadius = Style::radiusSm,
          .styleRadiusScale = scale,
          .onClick = std::move(onClick),
      });
    }

  } // namespace

  std::unique_ptr<Flex> buildSettingsSidebar(SettingsSidebarContext ctx) {
    const Config& cfg = ctx.config;
    std::vector<std::string> existingBarNames = ctx.availableBars;
    const std::string nextBarName = nextAvailableBarName(existingBarNames);

    auto* scroll = &ctx.contentScrollState;
    auto* selectedSection = &ctx.selectedSection;
    auto* selectedBarName = &ctx.selectedBarName;
    auto* selectedMonitorOverride = &ctx.selectedMonitorOverride;
    auto* creatingBarName = &ctx.creatingBarName;

    const auto clearTransientState = std::move(ctx.clearTransientState);
    const auto clearSearchQuery = std::move(ctx.clearSearchQuery);
    const auto requestRebuild = std::move(ctx.requestRebuild);
    const auto createBar = std::move(ctx.createBar);
    const auto openMonitorOverrideCreate = std::move(ctx.openMonitorOverrideCreate);
    const auto openDockMonitorOverrideCreate = std::move(ctx.openDockMonitorOverrideCreate);
    const float scale = ctx.scale;
    const bool searchActive = ctx.globalSearchActive;
    const bool showActiveTab = !searchActive;

    auto sidebarScroll = ui::scrollView({
        .state = &ctx.sidebarScrollState,
        .contentScale = scale,
        .scrollbarVisible = true,
        .viewportPaddingH = 0.0F,
        .viewportPaddingV = 0.0F,
        .styleRadius = Style::radiusXl,
        .styleRadiusScale = scale,
        .minWidth = ctx.width * scale,
        .fillHeight = true,
        .width = ctx.width * scale,
        .height = 0.0F,
        .configure = [scale](ScrollView& scrollView) {
          scrollView.setFill(colorSpecFromRole(ColorRole::SurfaceContainer, 0.45F));
          if (Style::cardBordersEnabled()) {
            scrollView.setBorder(colorSpecFromRole(ColorRole::OutlineVariant, 0.08F), Style::borderWidth);
          } else {
            scrollView.clearBorder();
          }
          scrollView.setStyleRadius(16.0F * scale, 1.0F);
          scrollView.setSoftness(1.0F);
        },
    });

    auto sidebarNav = std::make_unique<RovingListNavHost>(RovingListNavController::Options{
        .axis = RovingListNavAxis::Vertical,
        .mode = RovingListNavMode::FollowFocus,
        .keepItemsInTabOrder = false,
        .scrollIntoView = std::move(ctx.scrollSidebarNodeIntoView),
        .syncIndexFromSelection = {},
    });
    sidebarNav->setTabFocusKey("settings.sidebar");
    sidebarNav->setGap(kSidebarGap * scale);
    sidebarNav->setPadding(kSidebarPadding * scale);
    RovingListNavHost* nav = sidebarNav.get();

    std::vector<SettingsSection> orderedSections = ctx.sections;
    if (const auto* pack = activeVisualPack(cfg); pack != nullptr && pack->layout.settings.sidebarOrder.has_value()
        && !pack->layout.settings.sidebarOrder->empty()) {
      orderedSections = aurora::config::applyPreferredOrder(
          std::move(orderedSections), *pack->layout.settings.sidebarOrder,
          [](SettingsSection section) { return std::string(settingsSectionId(section)); }
      );
    } else {
      const std::vector<std::string> defaultSidebarOrder{
          "home", "appearance", "desktop", "niri", "dock", "panels", "bar", "display", "keyboard"};
      std::vector<SettingsSection> filtered;
      for (const auto& section : orderedSections) {
        const std::string id(settingsSectionId(section));
        if (std::ranges::contains(defaultSidebarOrder, id)) {
          filtered.push_back(section);
        }
      }
      if (!filtered.empty()) {
        orderedSections = aurora::config::applyPreferredOrder(
            std::move(filtered), defaultSidebarOrder,
            [](SettingsSection section) { return std::string(settingsSectionId(section)); }
        );
      }
    }
    // --- filter to only the sections we want in the sidebar ---
    // (the rest remain reachable via search or “Modo Avanzado”)
    const std::vector<std::string_view> desiredIds = {
        "home",
        "appearance",
        "desktop",
        "niri",
        "keyboard",
        "plugins",
    };
    std::vector<SettingsSection> filtered;
    for (const auto& s : orderedSections) {
        if (std::find(desiredIds.begin(), desiredIds.end(), settingsSectionId(s)) != desiredIds.end())
            filtered.push_back(s);
    }
    const auto& sectionsToShow = filtered;
    for (const auto& section : sectionsToShow) {
      const std::string sectionId(settingsSectionId(section));
      const bool selected = showActiveTab
          && sectionId == *selectedSection
          && (section != SettingsSection::Dock || selectedMonitorOverride->empty());
      const auto onClick = [selectedSection, scroll, sectionId, searchActive, clearTransientState, clearSearchQuery,
                            requestRebuild, selectedMonitorOverride] {
        if (searchActive || *selectedSection != sectionId) {
          scroll->offset = 0.0F;
        }
        *selectedSection = sectionId;
        selectedMonitorOverride->clear();
        clearSearchQuery();
        clearTransientState();
        requestRebuild();
      };
      addStyledNavButton(
          *nav,
          makePrimaryNavButton(
              sectionGlyph(section), i18n::tr(settingsSectionLabelKey(section)), scale, selected, onClick
          ),
          onClick, scale, selected
      );

      if (section != SettingsSection::Dock) {
        continue;
      }
      for (const auto& override : cfg.dock.monitorOverrides) {
        const bool overrideSelected =
            showActiveTab && *selectedSection == "dock" && *selectedMonitorOverride == override.tableName;
        const std::string tableName = override.tableName;
        const std::string label = override.match;
        const auto onMonitorClick = [selectedSection, selectedMonitorOverride, scroll, tableName, searchActive,
                                     clearTransientState, clearSearchQuery, requestRebuild] {
          if (searchActive || *selectedSection != "dock" || *selectedMonitorOverride != tableName) {
            scroll->offset = 0.0F;
          }
          *selectedSection = "dock";
          *selectedMonitorOverride = tableName;
          clearSearchQuery();
          clearTransientState();
          requestRebuild();
        };
        addStyledNavButton(
            *nav,
            makeSecondaryNavButton(
                "device-desktop", i18n::tr("settings.entities.monitor-override.label", "name", label), scale,
                overrideSelected, onMonitorClick
            ),
            onMonitorClick, scale, overrideSelected
        );
      }
      if (*selectedSection == "dock") {
        const auto onNewDockMonitorClick = [openDockMonitorOverrideCreate, clearTransientState] {
          clearTransientState();
          if (openDockMonitorOverrideCreate) {
            openDockMonitorOverrideCreate();
          }
        };
        addNavButton(
            *nav,
            ui::button({
                .text = i18n::tr("settings.entities.monitor-override.new"),
                .glyph = "add",
                .fontSize = Style::fontSizeCaption * scale,
                .glyphSize = Style::fontSizeCaption * scale,
                .contentAlign = ButtonContentAlign::Start,
                .variant = ButtonVariant::Ghost,
                .minHeight = Style::controlHeightSm * scale,
                .paddingTop = Style::spaceXs * scale,
                .paddingRight = Style::spaceMd * scale,
                .paddingBottom = Style::spaceXs * scale,
                .paddingLeft = Style::spaceLg * scale,
                .gap = Style::spaceXs * scale,
                .styleRadius = Style::radiusMd,
                .styleRadiusScale = scale,
                .onClick = onNewDockMonitorClick,
                .configure = [](Button& button) { button.setTabStop(false); },
            }),
            onNewDockMonitorClick
        );
      }
    }

    for (const auto& barName : ctx.availableBars) {
      const bool barSelected =
          showActiveTab && *selectedSection == "bar" && *selectedBarName == barName && selectedMonitorOverride->empty();
      const auto onBarClick = [selectedSection, selectedBarName, selectedMonitorOverride, scroll, barName, searchActive,
                               clearTransientState, clearSearchQuery, requestRebuild] {
        if (searchActive
            || *selectedSection != "bar"
            || *selectedBarName != barName
            || !selectedMonitorOverride->empty()) {
          scroll->offset = 0.0F;
        }
        *selectedSection = "bar";
        *selectedBarName = barName;
        selectedMonitorOverride->clear();
        clearSearchQuery();
        clearTransientState();
        requestRebuild();
      };
      addStyledNavButton(
          *nav,
          makePrimaryNavButton(
              sectionGlyph(SettingsSection::Bar), i18n::tr("settings.entities.bar.label", "name", barName), scale,
              barSelected, onBarClick
          ),
          onBarClick, scale, barSelected
      );

      const auto* bar = settings::findBar(cfg, barName);
      if (bar == nullptr) {
        continue;
      }

      for (const auto& ovr : bar->monitorOverrides) {
        const bool ovrSelected = showActiveTab
            && *selectedSection == "bar"
            && *selectedBarName == barName
            && *selectedMonitorOverride == ovr.match;
        auto match = ovr.match;
        const auto onMonitorClick = [selectedSection, selectedBarName, selectedMonitorOverride, scroll, barName, match,
                                     searchActive, clearTransientState, clearSearchQuery, requestRebuild] {
          if (searchActive
              || *selectedSection != "bar"
              || *selectedBarName != barName
              || *selectedMonitorOverride != match) {
            scroll->offset = 0.0F;
          }
          *selectedSection = "bar";
          *selectedBarName = barName;
          *selectedMonitorOverride = match;
          clearSearchQuery();
          clearTransientState();
          requestRebuild();
        };
        addStyledNavButton(
            *nav,
            makeSecondaryNavButton(
                "device-desktop", i18n::tr("settings.entities.monitor-override.label", "name", ovr.match), scale,
                ovrSelected, onMonitorClick
            ),
            onMonitorClick, scale, ovrSelected
        );
      }

      if (*selectedSection != "bar" || *selectedBarName != barName) {
        continue;
      }

      // Secondary sidebar action style: same compact indentation as monitor rows. Opens the create
      // flow in a modal (wide enough for the output picker) rather than expanding it inline here.
      const auto onNewMonitorClick = [openMonitorOverrideCreate, barName, clearTransientState] {
        clearTransientState();
        if (openMonitorOverrideCreate) {
          openMonitorOverrideCreate(barName);
        }
      };
      addNavButton(
          *nav,
          ui::button({
              .text = i18n::tr("settings.entities.monitor-override.new"),
              .glyph = "add",
              .fontSize = Style::fontSizeCaption * scale,
              .glyphSize = Style::fontSizeCaption * scale,
              .contentAlign = ButtonContentAlign::Start,
              .variant = ButtonVariant::Ghost,
              .minHeight = Style::controlHeightSm * scale,
              .paddingTop = Style::spaceXs * scale,
              .paddingRight = Style::spaceMd * scale,
              .paddingBottom = Style::spaceXs * scale,
              .paddingLeft = Style::spaceLg * scale,
              .gap = Style::spaceXs * scale,
              .styleRadius = Style::radiusMd,
              .styleRadiusScale = scale,
              .onClick = onNewMonitorClick,
              .configure = [](Button& button) { button.setTabStop(false); },
          }),
          onNewMonitorClick
      );
    }

    // Primary sidebar action style: same scale as top-level section rows.
    const auto onNewBarClick = [creatingBarName, nextBarName, clearTransientState, requestRebuild] {
      clearTransientState();
      *creatingBarName = nextBarName;
      requestRebuild();
    };
    addNavButton(
        *nav,
        ui::button({
            .text = i18n::tr("settings.entities.bar.new"),
            .glyph = "add",
            .fontSize = Style::fontSizeCaption * scale,
            .glyphSize = kPrimaryNavGlyphSize * scale,
            .contentAlign = ButtonContentAlign::Start,
            .variant = ButtonVariant::Ghost,
            .minHeight = Style::controlHeightSm * scale,
            .paddingV = Style::spaceXs * scale,
            .paddingH = kPrimaryNavPaddingH * scale,
            .gap = kPrimaryNavGap * scale,
            .styleRadius = Style::radiusMd,
            .styleRadiusScale = scale,
            .onClick = onNewBarClick,
            .configure =
                [](Button& button) {
                  makeButtonLabelBold(button);
                  button.setTabStop(false);
                },
        }),
        onNewBarClick
    );

    if (!creatingBarName->empty()) {
      auto createPanel = ui::column({
          .align = FlexAlign::Stretch,
          .gap = Style::spaceXs * scale,
          .configure = [scale](Flex& panel) { panel.setPadding(0.0F, Style::spaceXs * scale); },
      });

      Input* inputPtr = nullptr;
      auto input = ui::input({
          .out = &inputPtr,
          .value = *creatingBarName,
          .placeholder = i18n::tr("settings.entities.bar.id-placeholder"),
          .fontSize = Style::fontSizeCaption * scale,
          .controlHeight = Style::controlHeightSm * scale,
          .horizontalPadding = Style::spaceXs * scale,
          .width = 120.0F * scale,
          .height = Style::controlHeightSm * scale,
      });

      auto doCreate = [existingBarNames, createBar, inputPtr](const std::string& rawName) {
        const std::string name = normalizedConfigId(rawName);
        if (!isValidConfigId(name) || barNameExists(existingBarNames, name)) {
          inputPtr->setInvalid(true);
          return;
        }
        inputPtr->setInvalid(false);
        createBar(name);
      };

      inputPtr->setOnChange([creatingBarName, inputPtr](const std::string& value) {
        *creatingBarName = value;
        inputPtr->setInvalid(false);
      });
      inputPtr->setOnSubmit([doCreate](const std::string& text) mutable { doCreate(text); });

      createPanel->addChild(std::move(input));
      createPanel->addChild(
          ui::row(
              {
                  .align = FlexAlign::Center,
                  .gap = Style::spaceXs * scale,
              },
              makeCreateButton(
                  i18n::tr("settings.entities.bar.create"), scale,
                  [doCreate, inputPtr] mutable { doCreate(inputPtr->value()); }
              ),
              makeCreateCancelButton(scale, [creatingBarName, requestRebuild] {
                creatingBarName->clear();
                requestRebuild();
              })
          )
      );
      sidebarNav->addChild(std::move(createPanel));
    }

    auto* sidebar = sidebarScroll->content();
    sidebar->setDirection(FlexDirection::Vertical);
    sidebar->setAlign(FlexAlign::Stretch);

    Image* logo = nullptr;
    auto logoRow = ui::row({
        .align = FlexAlign::Center,
        .gap = Style::spaceXs * scale,
        .configure = [scale](Flex& flex) {
          flex.setPadding(Style::spaceMd * scale, 0.0F, Style::spaceXs * scale, 0.0F);
        },
    });
    logoRow->addChild(ui::image({
        .out = &logo,
        .fit = ImageFit::Contain,
        .width = 44.0F * scale,
        .height = 44.0F * scale,
    }));
    auto brandColumn = ui::column({
        .align = FlexAlign::Start,
        .gap = 0.0F,
    });
    brandColumn->addChild(ui::label({
        .text = "Aurora",
        .fontSize = 12.0F * scale,
        .fontWeight = FontWeight::SemiBold,
        .color = colorSpecFromRole(ColorRole::OnSurface),
        .configure = [scale](Label& label) {
          aurora::neon::applyTextGlow(
              label, scale, ColorRole::Primary, 0.52F, aurora::neon::EffectSurface::Settings
          );
        },
    }));
    brandColumn->addChild(ui::label({
        .text = std::format("v{}", aurora::build_info::displayVersion()),
        .fontSize = 10.0F * scale,
        .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
    }));
    logoRow->addChild(std::move(brandColumn));
    sidebar->addChild(std::move(logoRow));
    sidebar->addChild(std::move(sidebarNav));

    if (ctx.outNav != nullptr) {
      *ctx.outNav = nav;
    }
    if (ctx.outLogo != nullptr) {
      *ctx.outLogo = logo;
    }

    return sidebarScroll;
  }

} // namespace settings
