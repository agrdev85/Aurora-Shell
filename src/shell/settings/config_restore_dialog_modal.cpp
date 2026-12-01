#include "shell/settings/config_restore_dialog_modal.h"

#include "core/deferred_call.h"
#include "i18n/i18n.h"
#include "render/core/renderer.h"
#include "ui/builders.h"
#include "ui/controls/flex.h"
#include "ui/style.h"

#include <algorithm>
#include <array>
#include <string>
#include <utility>
#include <vector>

namespace settings {
  namespace {

    constexpr float kDialogWidth = 560.0F;

    constexpr std::array kScopes{
        ConfigRestoreScope::ConfigOnly,
        ConfigRestoreScope::ConfigAndSettings,
    };

  } // namespace

  ConfigRestoreDialogModal::~ConfigRestoreDialogModal() {
    if (m_open) {
      close();
    }
    m_aliveGuard.reset();
  }

  void ConfigRestoreDialogModal::initialize(SettingsModalHost& host, std::function<void()> dismissSelectDropdown) {
    m_host = &host;
    m_dismissSelectDropdown = std::move(dismissSelectDropdown);
  }

  void ConfigRestoreDialogModal::open(ConfigRestoreDialogRequest request) {
    if (m_host == nullptr) {
      return;
    }
    if (m_open) {
      close();
    }
    if (m_dismissSelectDropdown) {
      m_dismissSelectDropdown();
    }

    m_scale = std::max(0.1F, request.scale);
    m_backupPath = std::move(request.backupPath);
    m_callback = std::move(request.callback);
    resetState();
    clearNodePointers();

    const float padding = 12.0F * m_scale;
    const std::weak_ptr<void> aliveGuard = m_aliveGuard;
    m_modalId = m_host->push(
        SettingsModalRequest{
            .build = [this, aliveGuard] -> std::unique_ptr<Node> { return aliveGuard.expired() ? nullptr : build(); },
            .measure =
                [this](Renderer& renderer, const SettingsModalLayoutSpace& space) { return measure(renderer, space); },
            .arrange = [this](Renderer& renderer, float width, float height) { arrange(renderer, width, height); },
            .initialFocusArea = [this] { return m_restoreButton != nullptr ? m_restoreButton->inputArea() : nullptr; },
            .requestClose =
                [this, aliveGuard] {
                  if (!aliveGuard.expired()) {
                    close();
                  }
                },
            .onClosed =
                [this, aliveGuard] {
                  if (!aliveGuard.expired()) {
                    m_open = false;
                    m_modalId.reset();
                    m_callback = nullptr;
                    resetState();
                    clearNodePointers();
                  }
                },
            .contentPadding = padding,
            .windowMargin = 24.0F * m_scale,
        }
    );
    m_open = m_modalId.has_value();
    if (!m_open) {
      m_callback = nullptr;
      clearNodePointers();
    }
  }

  void ConfigRestoreDialogModal::close() {
    if (!m_open || m_host == nullptr || !m_modalId.has_value()) {
      return;
    }
    if (m_dismissSelectDropdown) {
      m_dismissSelectDropdown();
    }
    (void)m_host->pop(*m_modalId);
  }

  std::unique_ptr<Node> ConfigRestoreDialogModal::build() {
    clearNodePointers();
    const float gap = Style::spaceMd * m_scale;
    auto root = ui::column({
        .out = &m_root,
        .align = FlexAlign::Stretch,
        .gap = gap,
        .padding = gap,
    });

    auto header = ui::row({
        .align = FlexAlign::Center,
        .gap = Style::spaceSm * m_scale,
    });
    header->addChild(
        ui::label({
            .text = i18n::tr("settings.restore-config.title"),
            .fontSize = Style::fontSizeTitle * m_scale,
            .fontWeight = FontWeight::Bold,
            .color = colorSpecFromRole(ColorRole::OnSurface),
            .flexGrow = 1.0F,
        })
    );
    if (Style::closeButtonsEnabled()) {
      header->addChild(
          ui::button({
              .glyph = "close",
              .glyphSize = Style::fontSizeBody * m_scale,
              .variant = ButtonVariant::Default,
              .minWidth = Style::controlHeightSm * m_scale,
              .minHeight = Style::controlHeightSm * m_scale,
              .padding = Style::spaceXs * m_scale,
              .styleRadius = Style::radiusMd,
              .styleRadiusScale = m_scale,
              .onClick = [this] {
                const std::weak_ptr<void> aliveGuard = m_aliveGuard;
                DeferredCall::callLater([this, aliveGuard] {
                  if (!aliveGuard.expired()) {
                    close();
                  }
                });
              },
          })
      );
    }
    root->addChild(std::move(header));

    root->addChild(
        ui::label({
            .text = i18n::tr("settings.restore-config.description", "path", m_backupPath),
            .fontSize = Style::fontSizeBody * m_scale,
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
            .maxLines = 0,
        })
    );

    root->addChild(
        ui::segmented({
            .options =
                std::vector<ui::SegmentedOption>{
                    {.label = i18n::tr("settings.restore-config.scope-config")},
                    {.label = i18n::tr("settings.restore-config.scope-all")},
                },
            .selectedIndex = static_cast<std::size_t>(
                std::ranges::find(kScopes, m_scope) - kScopes.begin()
            ),
            .fontSize = Style::fontSizeBody,
            .scale = m_scale,
            .equalSegmentWidths = true,
            .onChange =
                [this](std::size_t index) {
                  if (index < kScopes.size()) {
                    setScope(kScopes[index]);
                  }
                },
        })
    );

    root->addChild(
        ui::column(
            {
                .align = FlexAlign::Stretch,
                .gap = Style::spaceXs * m_scale,
                .padding = Style::spaceSm * m_scale,
                .configure =
                    [this](Flex& warning) {
                      warning.setStyleRadius(Style::radiusMd, m_scale);
                      warning.setFill(colorSpecFromRole(ColorRole::SecondaryContainer));
                      warning.setBorder(colorSpecFromRole(ColorRole::Secondary), Style::borderWidth);
                    },
            },
            ui::label({
                .out = &m_warning,
                .text = i18n::tr("settings.restore-config.warning"),
                .fontSize = Style::fontSizeCaption * m_scale,
                .color = colorSpecFromRole(ColorRole::OnSecondaryContainer),
                .maxLines = 0,
            })
        )
    );

    root->addChild(
        ui::row(
            {
                .align = FlexAlign::Center,
                .justify = FlexJustify::End,
                .gap = Style::spaceSm * m_scale,
            },
            ui::button({
                .text = i18n::tr("common.actions.cancel"),
                .fontSize = Style::fontSizeBody * m_scale,
                .variant = ButtonVariant::Ghost,
                .minHeight = Style::controlHeight * m_scale,
                .paddingV = Style::spaceXs * m_scale,
                .paddingH = Style::spaceMd * m_scale,
                .styleRadius = Style::radiusMd,
                .styleRadiusScale = m_scale,
                .onClick = [this] {
                  const std::weak_ptr<void> aliveGuard = m_aliveGuard;
                  DeferredCall::callLater([this, aliveGuard] {
                    if (!aliveGuard.expired()) {
                      close();
                    }
                  });
                },
            }),
            ui::button({
                .out = &m_restoreButton,
                .text = i18n::tr("settings.restore-config.restore"),
                .fontSize = Style::fontSizeBody * m_scale,
                .variant = ButtonVariant::Destructive,
                .minHeight = Style::controlHeight * m_scale,
                .paddingV = Style::spaceXs * m_scale,
                .paddingH = Style::spaceMd * m_scale,
                .styleRadius = Style::radiusMd,
                .styleRadiusScale = m_scale,
                .onClick = [this] {
                  const std::weak_ptr<void> aliveGuard = m_aliveGuard;
                  DeferredCall::callLater([this, aliveGuard] {
                    if (!aliveGuard.expired()) {
                      m_armed ? accept() : arm();
                    }
                  });
                },
            })
        )
    );

    return root;
  }

  LayoutSize ConfigRestoreDialogModal::measure(Renderer& renderer, const SettingsModalLayoutSpace& space) {
    if (m_root == nullptr) {
      return {.width = 1.0F, .height = 1.0F};
    }
    const float width = std::min(kDialogWidth * m_scale, space.maxContentWidth);
    LayoutConstraints constraints;
    constraints.setExactWidth(width);
    const float height = std::min(m_root->measure(renderer, constraints).height, space.maxContentHeight);
    return {.width = width, .height = height};
  }

  void ConfigRestoreDialogModal::arrange(Renderer& renderer, float width, float height) {
    if (m_root != nullptr) {
      m_root->arrange(renderer, {.x = 0.0F, .y = 0.0F, .width = width, .height = height});
    }
  }

  void ConfigRestoreDialogModal::setScope(ConfigRestoreScope scope) {
    m_scope = scope;
    resetState();
    requestRedraw();
  }

  void ConfigRestoreDialogModal::arm() {
    m_armed = true;
    if (m_warning != nullptr) {
      m_warning->setText(i18n::tr("settings.restore-config.confirm-warning"));
    }
    if (m_restoreButton != nullptr) {
      m_restoreButton->setText(i18n::tr("settings.restore-config.confirm"));
    }
    requestLayout();
  }

  void ConfigRestoreDialogModal::accept() {
    if (!m_open || m_host == nullptr || !m_modalId.has_value() || !m_armed) {
      return;
    }
    const ConfigRestoreScope scope = m_scope;
    auto callback = std::move(m_callback);
    if (!m_host->pop(*m_modalId)) {
      m_callback = std::move(callback);
      return;
    }
    if (callback) {
      callback(scope);
    }
  }

  void ConfigRestoreDialogModal::resetState() {
    m_armed = false;
    if (m_warning != nullptr) {
      m_warning->setText(i18n::tr("settings.restore-config.warning"));
    }
    if (m_restoreButton != nullptr) {
      m_restoreButton->setText(i18n::tr("settings.restore-config.restore"));
    }
  }

  void ConfigRestoreDialogModal::requestLayout() {
    if (m_open && m_host != nullptr) {
      m_host->requestLayout();
    }
  }

  void ConfigRestoreDialogModal::requestRedraw() { requestLayout(); }

  void ConfigRestoreDialogModal::clearNodePointers() {
    m_root = nullptr;
    m_warning = nullptr;
    m_restoreButton = nullptr;
  }

} // namespace settings
