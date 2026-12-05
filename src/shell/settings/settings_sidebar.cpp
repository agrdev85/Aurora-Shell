#include "shell/settings/settings_sidebar.h"

#include "app/build_info.h"
#include "i18n/i18n.h"
#include "render/core/renderer.h"
#include "shell/aurora_neon_style.h"
#include "shell/settings/settings_navigation.h"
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
#include <memory>
#include <string>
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
        RovingListNavHost& nav, std::unique_ptr<Button> button, std::function<void()> onClick, float scale,
        bool selected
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
                  colorSpecFromRole(ColorRole::OnSurface, 0.05F), clearColorSpec(),
                  colorSpecFromRole(ColorRole::OnSurface)};
              palette.pressed = {
                  colorSpecFromRole(ColorRole::OnSurface, 0.08F), clearColorSpec(),
                  colorSpecFromRole(ColorRole::OnSurface)};
              palette.disabled = {
                  clearColorSpec(), clearColorSpec(), colorSpecFromRole(ColorRole::OnSurface, Style::disabledAlpha)};
              palette.selected = palette.normal;
              button.setCustomPalette(std::move(palette));
            }
            button.setTabStop(false);
          },
      });
    }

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

    void addGroupHeader(RovingListNavHost& nav, std::string text, float scale) {
      auto header = ui::row({
          .align = FlexAlign::Center,
          .fillWidth = true,
          .configure = [scale](Flex& flex) {
            flex.setPadding(
                Style::spaceMd * scale, kPrimaryNavPaddingH * scale, Style::spaceXs * scale,
                kPrimaryNavPaddingH * scale
            );
          },
      });
      header->addChild(ui::label({
          .text = std::move(text),
          .fontSize = Style::fontSizeMini * scale,
          .fontWeight = FontWeight::Bold,
          .color = colorSpecFromRole(ColorRole::OnSurfaceVariant, 0.7F),
      }));
      nav.addChild(std::move(header));
    }

    std::unique_ptr<Flex> makeSidebarToggleRow(
        std::string text, bool checked, float scale, std::function<void(bool)> onChange
    ) {
      return ui::row(
          {
              .align = FlexAlign::Center,
              .justify = FlexJustify::SpaceBetween,
              .gap = Style::spaceSm * scale,
              .fillWidth = true,
              .configure = [scale](Flex& flex) {
                flex.setPadding(
                    Style::spaceXs * scale, kPrimaryNavPaddingH * scale, Style::spaceXs * scale,
                    kPrimaryNavPaddingH * scale
                );
              },
          },
          ui::label({
              .text = std::move(text),
              .fontSize = Style::fontSizeCaption * scale,
              .fontWeight = FontWeight::Normal,
              .color = colorSpecFromRole(ColorRole::OnSurface, 0.85F),
          }),
          ui::toggle({
              .checked = checked,
              .scale = scale,
              .onChange = std::move(onChange),
          })
      );
    }

    std::unique_ptr<Flex> makeSidebarActionRow(
        std::string text, ButtonVariant variant, float scale, std::function<void()> onClick
    ) {
      auto row = ui::row({
          .align = FlexAlign::Center,
          .fillWidth = true,
          .configure = [scale](Flex& flex) {
            flex.setPadding(
                Style::spaceXs * scale, kPrimaryNavPaddingH * scale, Style::spaceXs * scale,
                kPrimaryNavPaddingH * scale
            );
          },
      });
      row->addChild(ui::button({
          .text = std::move(text),
          .fontSize = Style::fontSizeCaption * scale,
          .variant = variant,
          .minHeight = Style::controlHeightSm * scale,
          .paddingV = Style::spaceXs * scale,
          .paddingH = Style::spaceSm * scale,
          .styleRadius = Style::radiusMd,
          .styleRadiusScale = scale,
          .flexGrow = 1.0F,
          .onClick = std::move(onClick),
      }));
      return row;
    }

  } // namespace

  std::unique_ptr<Flex> buildSettingsSidebar(SettingsSidebarContext ctx) {
    const Config& cfg = ctx.config;
    std::vector<std::string> existingBarNames = ctx.availableBars;
    const std::string nextBarName = nextAvailableBarName(existingBarNames);
    const NavigationModel navigation = buildSettingsNavigation(cfg, ctx.sections);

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

    const auto addMonitorItem = [&](
                                    SettingsSection section, std::string_view label, std::string context,
                                    const std::string& barName, bool selected
                                ) {
      const std::string contextCopy = context;
      const std::string sectionId(settingsSectionId(section));
      const auto onClick = [selectedSection, selectedBarName, selectedMonitorOverride, scroll, section, sectionId,
                            barName, contextCopy, searchActive, clearTransientState, clearSearchQuery, requestRebuild] {
        if (searchActive
            || *selectedSection != sectionId
            || (section == SettingsSection::Bar && *selectedBarName != barName)
            || *selectedMonitorOverride != contextCopy) {
          scroll->offset = 0.0F;
        }
        *selectedSection = sectionId;
        if (section == SettingsSection::Bar) {
          *selectedBarName = barName;
        }
        *selectedMonitorOverride = contextCopy;
        clearSearchQuery();
        clearTransientState();
        requestRebuild();
      };
      addStyledNavButton(
          *nav,
          makeSecondaryNavButton(
              "device-desktop", i18n::tr("settings.entities.monitor-override.label", "name", label), scale, selected,
              onClick
          ),
          onClick, scale, selected
      );
    };

    const auto addNewMonitorAction = [&](SettingsSection section, const std::string& barName) {
      const auto onNewMonitorClick = [openMonitorOverrideCreate, openDockMonitorOverrideCreate, section, barName,
                                      clearTransientState] {
        clearTransientState();
        if (section == SettingsSection::Dock) {
          if (openDockMonitorOverrideCreate) {
            openDockMonitorOverrideCreate();
          }
        } else if (openMonitorOverrideCreate) {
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
    };

    const auto addStaticItem = [&](const NavItem& item) {
      const std::string sectionId(settingsSectionId(item.section));
      const bool selected = showActiveTab
          && sectionId == *selectedSection
          && (item.section != SettingsSection::Dock || selectedMonitorOverride->empty());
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
          makePrimaryNavButton(item.glyph, i18n::tr(item.labelKey), scale, selected, onClick),
          onClick, scale, selected
      );
    };

    const auto addBarItem = [&](const NavItem& item) {
      const std::string barName = item.context;
      const bool selected = showActiveTab && *selectedSection == "bar" && *selectedBarName == barName
          && selectedMonitorOverride->empty();
      const auto onClick = [selectedSection, selectedBarName, selectedMonitorOverride, scroll, barName, searchActive,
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
              item.glyph, i18n::tr(item.labelKey, "name", item.labelArgument), scale, selected, onClick
          ),
          onClick, scale, selected
      );
      for (const auto& child : item.children) {
        const bool childSelected = showActiveTab && *selectedSection == "bar" && *selectedBarName == barName
            && *selectedMonitorOverride == child.context;
        addMonitorItem(SettingsSection::Bar, child.labelArgument, child.context, barName, childSelected);
      }
      if (*selectedSection == "bar" && *selectedBarName == barName) {
        addNewMonitorAction(SettingsSection::Bar, barName);
      }
    };

    for (const auto& item : navigation.pinned) {
      addStaticItem(item);
    }

    for (const auto& group : navigation.groups) {
      if (group.advanced && !ctx.showAdvanced) {
        continue;
      }
      addGroupHeader(*nav, i18n::tr(group.labelKey), scale);
      for (const auto& item : group.items) {
        if (item.section == SettingsSection::Bar) {
          addBarItem(item);
          continue;
        }
        addStaticItem(item);
        if (item.section != SettingsSection::Dock) {
          continue;
        }
        for (const auto& child : item.children) {
          const bool childSelected = showActiveTab && *selectedSection == "dock"
              && *selectedMonitorOverride == child.context;
          addMonitorItem(SettingsSection::Dock, child.labelArgument, child.context, {}, childSelected);
        }
        if (*selectedSection == "dock") {
          addNewMonitorAction(SettingsSection::Dock, {});
        }
      }
    }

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
          flex.setPadding(
              Style::spaceMd * scale, kPrimaryNavPaddingH * scale, Style::spaceXs * scale,
              kPrimaryNavPaddingH * scale
          );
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

    Input* searchInput = nullptr;
    auto searchRow = ui::row({
        .align = FlexAlign::Center,
        .fillWidth = true,
        .configure = [scale](Flex& flex) {
          flex.setPadding(
              Style::spaceMd * scale, kPrimaryNavPaddingH * scale, Style::spaceXs * scale,
              kPrimaryNavPaddingH * scale
          );
        },
    });
    searchRow->addChild(ui::input({
        .out = &searchInput,
        .value = ctx.searchQuery,
        .placeholder = i18n::tr("settings.window.search-placeholder"),
        .fontSize = Style::fontSizeCaption * scale,
        .controlHeight = Style::controlHeightSm * scale,
        .horizontalPadding = Style::spaceSm * scale,
        .clearButtonEnabled = true,
        .height = Style::controlHeightSm * scale,
        .flexGrow = 1.0F,
        .onChange = ctx.onSearchChange,
    }));
    if (searchInput != nullptr && searchInput->inputArea() != nullptr) {
      searchInput->inputArea()->setTabFocusKey("settings.search");
    }
    sidebar->addChild(std::move(searchRow));
    sidebar->addChild(std::move(sidebarNav));

    auto footer = ui::column({
        .align = FlexAlign::Stretch,
        .gap = 0.0F,
        .fillWidth = true,
        .configure = [scale](Flex& flex) {
          flex.setPadding(Style::spaceSm * scale, 0.0F, Style::spaceSm * scale, 0.0F);
        },
    });
    footer->addChild(ui::separator());
    footer->addChild(makeSidebarToggleRow(
        i18n::tr("settings.home.dashboard.advanced"), ctx.showAdvanced, scale, ctx.setShowAdvanced
    ));
    footer->addChild(makeSidebarToggleRow(
        i18n::tr("settings.window.filter-overridden"), ctx.showOverriddenOnly, scale, ctx.setShowOverriddenOnly
    ));
    if (ctx.translatorMode) {
      footer->addChild(
          makeSidebarToggleRow("en", ctx.forceEnTranslation, scale, ctx.setForceEnTranslation)
      );
    }
    if (!ctx.resetPagePaths.empty()) {
      footer->addChild(makeSidebarActionRow(
          ctx.resetPagePending ? i18n::tr("settings.window.reset-page-confirm")
                               : i18n::tr("settings.window.reset-page"),
          ctx.resetPagePending ? ButtonVariant::Destructive : ButtonVariant::Ghost, scale, ctx.resetPage
      ));
    }
    sidebar->addChild(std::move(footer));

    if (ctx.outNav != nullptr) {
      *ctx.outNav = nav;
    }
    if (ctx.outLogo != nullptr) {
      *ctx.outLogo = logo;
    }
    if (ctx.outSearchInput != nullptr) {
      *ctx.outSearchInput = searchInput;
    }

    return sidebarScroll;
  }

} // namespace settings
