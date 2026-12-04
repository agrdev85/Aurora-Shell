#include "shell/settings/settings_content_home.h"

#include "config/config_types.h"
#include "dbus/network/inetwork_service.h"
#include "i18n/i18n.h"
#include "shell/aurora_neon_style.h"
#include "shell/settings/settings_content_common.h"
#include "system/system_monitor_service.h"
#include "ui/builders.h"
#include "ui/controls/box.h"
#include "ui/controls/button.h"
#include "ui/controls/flex.h"
#include "ui/controls/glyph.h"
#include "ui/controls/label.h"
#include "ui/controls/ring.h"
#include "ui/controls/toggle.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace settings {
  namespace {

    std::unique_ptr<Label> makeText(std::string_view text, float fontSize, ColorRole role, FontWeight weight) {
      return makeLabel(text, fontSize, colorSpecFromRole(role), weight);
    }

    void styleGlassCard(Flex& card, float scale, ColorRole accent = ColorRole::Primary) {
      (void)accent;
      card.setFill(colorSpecFromRole(ColorRole::OnSurface, 0.04F));
      if (Style::cardBordersEnabled()) {
        card.setBorder(colorSpecFromRole(ColorRole::OutlineVariant, 0.08F), Style::borderWidth);
      } else {
        card.clearBorder();
      }
      card.setStyleRadius(16.0F * scale, 1.0F);
      card.setSoftness(1.0F);
      card.setDirection(FlexDirection::Vertical);
      card.setAlign(FlexAlign::Stretch);
      card.setGap(Style::spaceSm * scale);
      card.setPadding(Style::spaceMd * scale);
    }

    std::unique_ptr<Button> makeAccessCard(
        SettingsHomeContext& ctx, std::string sectionId, std::string glyphKey, std::string title
    ) {
      const float scale = ctx.scale;
      return ui::button({
          .text = std::move(title),
          .glyph = std::move(glyphKey),
          .fontSize = Style::fontSizeCaption * scale,
          .glyphSize = Style::fontSizeHeader * scale,
          .contentAlign = ButtonContentAlign::Center,
          .minHeight = 116.0F * scale,
          .padding = Style::spaceMd * scale,
          .gap = Style::spaceSm * scale,
          .styleRadius = Style::radiusXl,
          .styleRadiusScale = scale,
          .flexGrow = 1.0F,
          .onClick =
              [select = ctx.selectSection, id = std::move(sectionId)] {
                if (select) {
                  select(id);
                }
              },
          .configure = [scale](Button& button) {
            button.setDirection(FlexDirection::Vertical);
            button.setJustify(FlexJustify::Center);
            button.setAlign(FlexAlign::Center);
            button.setFillWidth(true);
            aurora::neon::applyNavButton(button, scale, false, false, aurora::neon::EffectSurface::Settings);
            button.setFill(colorSpecFromRole(ColorRole::OnSurface, 0.04F));
            if (Style::cardBordersEnabled()) {
              button.setBorder(colorSpecFromRole(ColorRole::OutlineVariant, 0.08F), Style::borderWidth);
            } else {
              button.clearBorder();
            }
            button.setStyleRadius(16.0F * scale, 1.0F);
          },
      });
    }

    std::unique_ptr<Ring> makeUsageRing(float scale, float percent, ColorRole accent) {
      auto ring = std::make_unique<Ring>();
      ring->setProgress(std::clamp(percent, 0.0F, 100.0F) / 100.0F);
      ring->setThickness(7.0F * scale);
      ring->setSize(72.0F * scale, 72.0F * scale);
      ring->setFill(colorSpecFromRole(accent));
      ring->setTrack(colorSpecFromRole(ColorRole::OnSurface, 0.08F));
      return ring;
    }

    std::unique_ptr<Flex>
    makeGauge(float scale, std::string title, std::string valueText, float percent, ColorRole accent) {
      return ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceSm * scale, .fillWidth = true},
          makeUsageRing(scale, percent, accent),
          ui::column(
              {.align = FlexAlign::Start, .gap = Style::spaceXs * scale, .flexGrow = 1.0F},
              makeText(std::move(title), Style::fontSizeCaption * scale, ColorRole::OnSurfaceVariant, FontWeight::Bold),
              makeText(std::move(valueText), Style::fontSizeBody * scale, ColorRole::OnSurface, FontWeight::Bold)
          )
      );
    }

  } // namespace

  void addSettingsHome(Flex& content, SettingsHomeContext ctx) {
    if (ctx.selectedSection != "home") {
      return;
    }
    if (!ctx.searchQuery.empty()) {
      return;
    }
    const float scale = ctx.scale;
    const auto* pack = ctx.config != nullptr ? activeVisualPack(*ctx.config) : nullptr;
    const VisualPackConfig::LayoutSettings defaultLayout;
    const auto& layout = pack != nullptr ? pack->layout.settings : defaultLayout;
    const bool showStats = layout.showStatsRow.value_or(true);
    const bool showActions = layout.showActionGrid.value_or(true);

    auto section = ui::column(
        {.align = FlexAlign::Stretch,
         .gap = Style::spaceMd * scale,
         .padding = Style::spaceLg * scale,
         .fill = clearColorSpec(),
         .fillWidth = true}
    );
    Flex* root = section.get();

    {
      auto titleRow = ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceSm * scale, .fillWidth = true},
          ui::glyph({
              .glyph = "home",
              .glyphSize = Style::fontSizeHeader * scale,
              .color = colorSpecFromRole(ColorRole::Primary),
          }),
          makeText(
              i18n::tr("settings.navigation.sections.home"), Style::fontSizeHeader * scale, ColorRole::Primary,
              FontWeight::Bold
          )
      );
      if (ctx.pageTitleRow != nullptr && ctx.pageTitleRow->children().empty()) {
        ctx.pageTitleRow->addChild(std::move(titleRow));
      } else {
        root->addChild(std::move(titleRow));
      }
    }

    auto hero = ui::row(
        {.align = FlexAlign::Center,
         .gap = Style::spaceLg * scale,
         .padding = Style::spaceLg * scale,
         .minHeight = 120.0F * scale,
         .maxHeight = 120.0F * scale,
         .fillWidth = true,
         .configure = [scale](Flex& flex) {
           flex.setFill(colorSpecFromRole(ColorRole::OnSurface, 0.04F));
           if (Style::cardBordersEnabled()) {
             flex.setBorder(colorSpecFromRole(ColorRole::OutlineVariant, 0.08F), Style::borderWidth);
           } else {
             flex.clearBorder();
           }
           flex.setStyleRadius(16.0F * scale, 1.0F);
           flex.setSoftness(1.0F);
           flex.setDirection(FlexDirection::Horizontal);
           flex.setAlign(FlexAlign::Center);
           flex.setJustify(FlexJustify::SpaceBetween);
         }},
        ui::row(
            {.align = FlexAlign::Center, .gap = Style::spaceMd * scale},
            ui::glyph({
                .glyph = "aurora",
                .glyphSize = Style::fontSizeHeader * 2.2F * scale,
                .color = colorSpecFromRole(ColorRole::Primary),
                .configure = [scale](Glyph& glyph) {
                  glyph.setShadow(
                      fixedColorSpec(aurora::neon::neonAccentColor(ColorRole::Tertiary, 0.40F, 0.0F, aurora::neon::EffectSurface::Settings)), 0.0F, 1.4F * scale
                  );
                },
            }),
            ui::column(
                {.align = FlexAlign::Stretch, .gap = Style::spaceXs * scale},
                makeText(
                    i18n::tr("settings.home.welcome"), Style::fontSizeTitle * scale, ColorRole::OnSurface,
                    FontWeight::Bold
                ),
                makeText(
                    i18n::tr("settings.home.subtitle"), Style::fontSizeBody * scale, ColorRole::OnSurfaceVariant,
                    FontWeight::Normal
                )
            )
        ),
        ui::row(
            {.align = FlexAlign::Center, .gap = Style::spaceSm * scale},
            makeText(
                i18n::tr("settings.home.dashboard.advanced"), Style::fontSizeCaption * scale,
                ColorRole::OnSurfaceVariant, FontWeight::Normal
            ),
            ui::toggle({
                .checked = ctx.showAdvanced,
                .scale = scale,
                .onChange = [set = std::move(ctx.setShowAdvanced)](bool value) {
                  if (set) {
                    set(value);
                  }
                },
            })
        )
    );
    root->addChild(std::move(hero));

    auto cardsRow = ui::row(
        {.align = FlexAlign::Stretch,
         .gap = Style::spaceMd * scale,
         .minHeight = 124.0F * scale,
         .fillWidth = true},
        makeAccessCard(ctx, "appearance", "palette", i18n::tr("settings.home.cards.appearance")),
        makeAccessCard(ctx, "desktop", "layout-board", i18n::tr("settings.home.cards.desktop")),
        makeAccessCard(ctx, "niri", "app-window", i18n::tr("settings.home.cards.windows")),
        makeAccessCard(ctx, "system", "activity-heartbeat", i18n::tr("settings.home.cards.performance")),
        makeAccessCard(ctx, "security", "shield-lock", i18n::tr("settings.home.cards.security"))
    );
    root->addChild(std::move(cardsRow));

    auto dashRow = ui::row(
        {.align = FlexAlign::Stretch, .gap = Style::spaceSm * scale, .fillWidth = true}
    );

    double cpu = 0.0;
    double ram = 0.0;
    float disk = 0.0F;
    if (ctx.systemMonitor != nullptr) {
      const SystemStats stats = ctx.systemMonitor->latest();
      cpu = stats.cpuUsagePercent;
      ram = stats.ramUsagePercent;
      ctx.systemMonitor->retainDiskPath("/");
      disk = ctx.systemMonitor->diskUsagePercent("/");
    }

    const auto addStatCard = [&](std::string label, std::string valueText, float percent, ColorRole accent) {
      auto card = ui::column(
          {.align = FlexAlign::Stretch,
           .gap = Style::spaceSm * scale,
           .fillWidth = true,
           .flexGrow = 1.0F,
           .configure = [scale, accent](Flex& flex) { styleGlassCard(flex, scale, accent); }}
      );
      card->addChild(makeGauge(scale, std::move(label), std::move(valueText), percent, accent));
      dashRow->addChild(std::move(card));
    };
    addStatCard(
        i18n::tr("settings.home.dashboard.cpu"), std::format("{:.0f}%", cpu), static_cast<float>(cpu),
        ColorRole::Primary
    );
    addStatCard(
        i18n::tr("settings.home.dashboard.ram"), std::format("{:.0f}%", ram), static_cast<float>(ram),
        ColorRole::Tertiary
    );
    addStatCard(
        i18n::tr("settings.home.dashboard.disk"), std::format("{:.0f}%", disk), disk, ColorRole::Secondary
    );

    bool connected = false;
    std::string detail;
    if (ctx.network != nullptr) {
      const NetworkState& state = ctx.network->state();
      connected = state.connected;
      if (!state.ssid.empty()) {
        detail = state.ssid;
      } else if (!state.interfaceName.empty()) {
        detail = state.interfaceName;
      }
      if (!state.ipv4.empty()) {
        if (!detail.empty()) {
          detail += " · ";
        }
        detail += state.ipv4;
      }
    }
    std::string statusText = connected ? i18n::tr("settings.home.dashboard.connected")
                                       : i18n::tr("settings.home.dashboard.disconnected");
    if (connected && !detail.empty()) {
      statusText += " · " + detail;
    }
    {
      auto card = ui::column(
          {.align = FlexAlign::Stretch,
           .gap = Style::spaceSm * scale,
           .fillWidth = true,
           .flexGrow = 1.0F,
           .configure = [scale](Flex& flex) { styleGlassCard(flex, scale, ColorRole::Tertiary); }}
      );
      card->addChild(makeText(
          i18n::tr("settings.home.dashboard.network"), Style::fontSizeCaption * scale, ColorRole::OnSurfaceVariant,
          FontWeight::Bold
      ));
      card->addChild(ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceSm * scale},
          ui::glyph({
              .glyph = connected ? "wifi" : "wifi-off",
              .glyphSize = Style::fontSizeHeader * scale,
              .color = connected ? colorSpecFromRole(ColorRole::Primary) : colorSpecFromRole(ColorRole::OnSurfaceVariant),
          }),
          makeText(
              statusText, Style::fontSizeCaption * scale,
              connected ? ColorRole::Primary : ColorRole::OnSurfaceVariant, FontWeight::Bold
          )
      ));
      card->addChild(ui::button({
          .text = i18n::tr("settings.home.dashboard.network"),
          .fontSize = Style::fontSizeCaption * scale,
          .variant = ButtonVariant::Default,
          .styleRadius = Style::radiusMd,
          .styleRadiusScale = scale,
          .onClick =
              [select = ctx.selectSection] {
                if (select) {
                  select("network");
                }
              },
          .configure = [scale](Button& button) { button.setFillWidth(true); },
      }));
      dashRow->addChild(std::move(card));
    }
    if (showStats) {
      root->addChild(std::move(dashRow));
    }

    if (showActions) {
      auto card = ui::column(
          {.align = FlexAlign::Stretch,
           .gap = Style::spaceSm * scale,
           .fillWidth = true,
           .configure = [scale](Flex& flex) { styleGlassCard(flex, scale, ColorRole::Secondary); }}
      );
      card->addChild(makeText(
          i18n::tr("settings.home.dashboard.quick"), Style::fontSizeBody * scale, ColorRole::OnSurface,
          FontWeight::Bold
      ));

      const std::vector<std::pair<std::string, std::string>> quick{
          {"appearance", i18n::tr("settings.home.cards.appearance")},
          {"panels",     i18n::tr("settings.entities.bar.label", "name", "bar")},
          {"widgets",    i18n::tr("settings.navigation.sections.widgets")},
          {"niri",       i18n::tr("settings.navigation.sections.niri")},
          {"network",    i18n::tr("settings.navigation.sections.network")},
      };
      auto quickGrid = ui::column(
          {.align = FlexAlign::Stretch, .gap = Style::spaceXs * scale, .fillWidth = true}
      );
      std::unique_ptr<Flex> currentRow;
      for (std::size_t i = 0; i < quick.size(); ++i) {
        if (i % 2 == 0) {
          if (currentRow != nullptr) {
            quickGrid->addChild(std::move(currentRow));
          }
          currentRow = ui::row({.align = FlexAlign::Stretch, .gap = Style::spaceXs * scale, .fillWidth = true});
        }
        currentRow->addChild(ui::button({
            .text = quick[i].second,
            .fontSize = Style::fontSizeMini * scale,
            .variant = ButtonVariant::Default,
            .styleRadius = Style::radiusMd,
            .styleRadiusScale = scale,
            .flexGrow = 1.0F,
            .onClick =
                [select = ctx.selectSection, id = quick[i].first] {
                  if (select) {
                    select(id);
                  }
                },
            .configure = [scale](Button& button) { button.setFillWidth(true); },
        }));
      }
      if (currentRow != nullptr) {
        quickGrid->addChild(std::move(currentRow));
      }
      card->addChild(std::move(quickGrid));
      root->addChild(std::move(card));
    }
    content.addChild(std::move(section));
  }

} // namespace settings
