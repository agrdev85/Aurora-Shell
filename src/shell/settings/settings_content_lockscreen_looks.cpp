#include "shell/settings/settings_content_lockscreen_looks.h"

#include "config/config_service.h"
#include "config/config_types.h"
#include "config/lockscreen_looks.h"
#include "i18n/i18n.h"
#include "notification/notifications.h"
#include "render/core/color.h"
#include "shell/dialogs/file_dialog.h"
#include "shell/lockscreen/lockscreen_session_actions.h"
#include "shell/session/session_action_meta.h"
#include "shell/settings/settings_content_common.h"
#include "time/time_format.h"
#include "ui/builders.h"
#include "ui/controls/box.h"
#include "ui/controls/button.h"
#include "ui/controls/flex.h"
#include "ui/controls/glyph.h"
#include "ui/controls/image.h"
#include "ui/controls/input.h"
#include "ui/controls/label.h"
#include "ui/controls/scroll_view.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace settings {
  namespace {

    constexpr float kMinCardWidth = 200.0F;
    constexpr int kMaxColumns = 4;
    constexpr float kGridMaxHeight = 540.0F;

    bool looksLikeTimeFormat(std::string_view format) {
      return format.find("%H") != std::string_view::npos || format.find("%I") != std::string_view::npos ||
             format.find("%T") != std::string_view::npos || format.find("%R") != std::string_view::npos ||
             format.find("%r") != std::string_view::npos || format.find("%X") != std::string_view::npos;
    }

    Color lookColor(std::string_view value, Color fallback) {
      Color color = fallback;
      if (!value.empty() && tryParseHexColor(value, color)) {
        return color;
      }
      return fallback;
    }

    struct ScaledWidgetRect {
      float x = 0.0F;
      float y = 0.0F;
      float width = 0.0F;
      float height = 0.0F;
      float scaleX = 1.0F;
      float scaleY = 1.0F;
    };

    ScaledWidgetRect scaleWidgetRect(
        const aurora::config::LockscreenLookWidgetPreview& geometry, float width, float height
    ) {
      const float scaleX = width / std::max(1.0F, geometry.placementWidth);
      const float scaleY = height / std::max(1.0F, geometry.placementHeight);
      const float boxWidth = std::max(0.0F, geometry.boxWidth);
      const float boxHeight = std::max(0.0F, geometry.boxHeight);
      return ScaledWidgetRect{
          .x = (geometry.cx - boxWidth * 0.5F) * scaleX,
          .y = (geometry.cy - boxHeight * 0.5F) * scaleY,
          .width = boxWidth * scaleX,
          .height = boxHeight * scaleY,
          .scaleX = scaleX,
          .scaleY = scaleY,
      };
    }

    std::string normalizeSearchText(std::string_view value) {
      const std::string folded = StringUtils::normalizeForSearch(value);
      std::string text;
      text.reserve(folded.size());
      bool pendingSpace = false;
      for (const char rawCh : folded) {
        const auto ch = static_cast<unsigned char>(rawCh);
        if (std::isspace(ch) != 0) {
          pendingSpace = !text.empty();
          continue;
        }
        if (pendingSpace) {
          text.push_back(' ');
          pendingSpace = false;
        }
        text.push_back(static_cast<char>(ch));
      }
      return text;
    }

    std::string lookDescription(const aurora::config::LockscreenLookEntry& entry) {
      if (!entry.user) {
        const std::string translated =
            i18n::tr("settings.lockscreen.looks.descriptions." + entry.id);
        if (!translated.empty() && !translated.starts_with("!!")) {
          return translated;
        }
      }
      if (!entry.description.empty()) {
        return entry.description;
      }
      return i18n::tr("settings.lockscreen.looks.custom-description");
    }

    std::string lookSearchHaystack(const aurora::config::LockscreenLookEntry& entry) {
      std::string text = entry.name;
      text += ' ';
      text += lookDescription(entry);
      text += ' ';
      text += entry.description;
      text += ' ';
      text += entry.id;
      return normalizeSearchText(text);
    }

    struct LooksFilterState {
      Input* input = nullptr;
      Label* empty = nullptr;
      std::vector<std::pair<Node*, std::string>> cards;
    };

    void applyLooksFilter(LooksFilterState& state) {
      const std::string query =
          normalizeSearchText(state.input != nullptr ? std::string_view(state.input->value()) : std::string_view{});
      bool anyVisible = false;
      for (auto& [card, haystack] : state.cards) {
        const bool visible = query.empty() || haystack.find(query) != std::string::npos;
        card->setVisible(visible);
        anyVisible = anyVisible || visible;
      }
      if (state.empty != nullptr) {
        state.empty->setVisible(!anyVisible);
      }
    }

    std::string resolveAvatarPath(const Config* config) {
      if (config == nullptr || config->shell.avatarPath.empty()) {
        return {};
      }
      const auto expanded = FileUtils::expandUserPath(FileUtils::expandEnvVars(config->shell.avatarPath));
      std::error_code ec;
      if (expanded.empty() || !std::filesystem::is_regular_file(expanded, ec) || ec) {
        return {};
      }
      return expanded.string();
    }

    std::string sessionActionLabel(const SessionPanelActionConfig& action) {
      if (action.label.has_value() && !action.label->empty()) {
        return *action.label;
      }
      const std::string_view key = action.action == "lock_and_suspend"
          ? session_action::labelKey("suspend")
          : session_action::labelKey(action.action);
      return i18n::tr(key);
    }

    std::string sessionActionGlyph(const SessionPanelActionConfig& action) {
      if (action.glyph.has_value() && !action.glyph->empty()) {
        return *action.glyph;
      }
      return session_action::defaultGlyph(action.action);
    }

    Button::ButtonPalette previewSessionPalette() {
      Button::ButtonPalette palette = Button::defaultPalette(ButtonVariant::Ghost);
      const ColorSpec background = fixedColorSpec(rgba(1.0F, 1.0F, 1.0F, 0.16F));
      const ColorSpec hover = fixedColorSpec(rgba(1.0F, 1.0F, 1.0F, 0.28F));
      const ColorSpec pressed = fixedColorSpec(rgba(1.0F, 1.0F, 1.0F, 0.36F));
      const ColorSpec label = fixedColorSpec(rgba(1.0F, 1.0F, 1.0F, 0.92F));
      palette.normal = Button::ButtonStateColors{background, clearColorSpec(), label};
      palette.hover = Button::ButtonStateColors{hover, clearColorSpec(), label};
      palette.pressed = Button::ButtonStateColors{pressed, clearColorSpec(), label};
      palette.disabled = palette.normal;
      palette.borderWidth = 0.0F;
      return palette;
    }

    // Lightweight composition of the real lock screen widgets. It is not a live render of
    // LockSurface, but it reflects each look's wallpaper, tint, widget geometry and login style.
    class LookThumbnail final : public Node {
    public:
      LookThumbnail(
          const aurora::config::LockscreenLookEntry& entry, const Config* config, Renderer* renderer, float scale,
          std::vector<SessionPanelActionConfig> actions
      )
          : m_entry(entry), m_scale(scale), m_actions(std::move(actions)) {
        setClipChildren(true);

        const float radius = Style::radiusMd * scale;
        auto background = std::make_unique<Box>();
        background->setFill(colorSpecFromRole(ColorRole::SurfaceContainerLow));
        if (Color wallpaperColor; !m_entry.wallpaperColor.empty()
            && tryParseHexColor(m_entry.wallpaperColor, wallpaperColor)) {
          background->setFill(wallpaperColor);
        }
        background->setRadius(radius);
        m_background = static_cast<Box*>(addChild(std::move(background)));

        if (renderer != nullptr && !m_entry.background.empty()) {
          auto image = std::make_unique<Image>();
          image->setFit(ImageFit::Cover);
          image->setRadius(radius);
          ImageSourceOptions options;
          options.mipmap = true;
          options.blurRadius =
              m_entry.blurredDesktop ? std::max(0.0F, m_entry.blurIntensity) * 18.0F * scale : 0.0F;
          image->setSourceFile(*renderer, m_entry.background.string(), options);
          m_backgroundImage = static_cast<Image*>(addChild(std::move(image)));
        }

        Color tint;
        if (tryParseHexColor(m_entry.tintColor, tint) && m_entry.tintIntensity > 0.0F) {
          tint.a *= std::clamp(m_entry.tintIntensity, 0.0F, 1.0F);
          auto overlay = std::make_unique<Box>();
          overlay->setFill(tint);
          overlay->setRadius(radius);
          m_tint = static_cast<Box*>(addChild(std::move(overlay)));
        }

        for (const auto& clock : m_entry.clocks) {
          auto label = std::make_unique<Label>();
          std::string text = formatLocalTime(clock.format.c_str());
          if (text.empty()) {
            text = looksLikeTimeFormat(clock.format) ? "--:--" : "--";
          }
          label->setText(text);
          label->setFontWeight(looksLikeTimeFormat(clock.format) ? FontWeight::Bold : FontWeight::Medium);
          if (!clock.fontFamily.empty()) {
            label->setFontFamily(clock.fontFamily);
          }
          label->setColor(lookColor(clock.color, rgba(1.0F, 1.0F, 1.0F, 0.96F)));
          label->setMaxLines(1);
          label->setEllipsize(TextEllipsize::End);
          label->setTextAlign(clock.centerText ? TextAlign::Center : TextAlign::Start);
          if (clock.shadow) {
            label->setShadow(rgba(0.0F, 0.0F, 0.0F, 0.55F), 1.0F * scale, 1.0F * scale);
          }
          m_clockLabels.push_back(static_cast<Label*>(addChild(std::move(label))));
        }

        for (const auto& extra : m_entry.extraWidgets) {
          ExtraVisual visual;
          visual.media = extra.type == "media_player";
          if (visual.media) {
            auto box = std::make_unique<Box>();
            box->setRadius(Style::radiusSm * scale);
            box->setFill(rgba(1.0F, 1.0F, 1.0F, 0.10F));
            box->setBorder(rgba(1.0F, 1.0F, 1.0F, 0.18F), Style::borderWidth * scale);
            visual.box = static_cast<Box*>(addChild(std::move(box)));
            auto glyph = std::make_unique<Glyph>();
            glyph->setGlyph("disc");
            glyph->setColor(rgba(1.0F, 1.0F, 1.0F, 0.86F));
            visual.glyph = static_cast<Glyph*>(addChild(std::move(glyph)));
          } else if (!extra.text.empty()) {
            auto label = std::make_unique<Label>();
            label->setText(extra.text);
            label->setFontWeight(FontWeight::Bold);
            if (!extra.fontFamily.empty()) {
              label->setFontFamily(extra.fontFamily);
            }
            label->setColor(lookColor(extra.color, rgba(1.0F, 1.0F, 1.0F, 0.92F)));
            label->setMaxLines(1);
            label->setEllipsize(TextEllipsize::End);
            label->setOpacity(std::clamp(extra.opacity, 0.0F, 1.0F));
            if (extra.shadow) {
              label->setShadow(rgba(0.0F, 0.0F, 0.0F, 0.55F), 1.0F * scale, 1.0F * scale);
            }
            visual.label = static_cast<Label*>(addChild(std::move(label)));
          } else {
            auto box = std::make_unique<Box>();
            box->setRadius(Style::radiusSm * scale);
            box->setFill(rgba(1.0F, 1.0F, 1.0F, 0.38F));
            visual.box = static_cast<Box*>(addChild(std::move(box)));
          }
          m_extraVisuals.push_back(visual);
        }

        if (m_entry.login.has_value()) {
          const auto& login = *m_entry.login;
          Color panelColor = lookColor(login.backgroundColor, rgba(0.0F, 0.0F, 0.0F, 0.72F));
          panelColor.a *= std::clamp(login.backgroundOpacity, 0.0F, 1.0F);
          auto panel = std::make_unique<Box>();
          panel->setFill(panelColor);
          panel->setRadius(login.backgroundRadius * scale);
          m_loginPanel = static_cast<Box*>(addChild(std::move(panel)));

          auto input = std::make_unique<Box>();
          const float inputAlpha = std::clamp(0.10F + 0.18F * login.inputOpacity, 0.10F, 0.30F);
          input->setFill(rgba(1.0F, 1.0F, 1.0F, inputAlpha));
          input->setRadius(login.inputRadius * scale);
          m_loginInput = static_cast<Box*>(addChild(std::move(input)));

          if (login.showAvatar) {
            const std::string avatarPath = resolveAvatarPath(config);
            if (renderer != nullptr && !avatarPath.empty()) {
              auto avatar = std::make_unique<Image>();
              avatar->setFit(ImageFit::Cover);
              avatar->setSourceFile(
                  *renderer, avatarPath,
                  ImageSourceOptions{.targetSize = 128, .mipmap = true, .centerSquareCrop = true}
              );
              m_avatarImage = static_cast<Image*>(addChild(std::move(avatar)));
            } else {
              auto fallback = std::make_unique<Box>();
              fallback->setFill(rgba(1.0F, 1.0F, 1.0F, 0.16F));
              fallback->setBorder(rgba(1.0F, 1.0F, 1.0F, 0.26F), Style::borderWidth * scale);
              m_avatarFallback = static_cast<Box*>(addChild(std::move(fallback)));
              auto glyph = std::make_unique<Glyph>();
              glyph->setGlyph("user-circle");
              glyph->setColor(rgba(1.0F, 1.0F, 1.0F, 0.88F));
              m_avatarGlyph = static_cast<Glyph*>(addChild(std::move(glyph)));
            }
          }

          if (login.showSessionButtons && login.layout != "compact") {
            const auto palette = previewSessionPalette();
            for (const auto& action : m_actions) {
              auto button = ui::button({
                  .glyph = sessionActionGlyph(action),
                  .glyphSize = 10.0F * scale,
                  .customPalette = palette,
                  .tooltip = sessionActionLabel(action),
                  .minWidth = 12.0F * scale,
                  .minHeight = 12.0F * scale,
                  .maxWidth = 12.0F * scale,
                  .maxHeight = 12.0F * scale,
                  .padding = 0.0F,
              });
              button->setExcludeSubtreeFromTabOrder(true);
              m_sessionButtons.push_back(static_cast<Button*>(addChild(std::move(button))));
            }
          }
        }
      }

      LayoutSize doMeasure(Renderer&, const LayoutConstraints& constraints) override {
        float available = constraints.hasExactWidth() ? constraints.maxWidth
            : constraints.hasMaxWidth                                     ? constraints.maxWidth
                                                                          : std::max(width(), kMinCardWidth * m_scale);
        available = std::max(0.0F, available);
        const float previewHeight = std::clamp(available * 9.0F / 16.0F, 84.0F * m_scale, 190.0F * m_scale);
        return constraints.constrain(LayoutSize{.width = available, .height = previewHeight});
      }

      void doLayout(Renderer& renderer) override {
        const float thumbnailWidth = width();
        const float thumbnailHeight = height();
        if (thumbnailWidth <= 0.0F || thumbnailHeight <= 0.0F) {
          return;
        }

        const float radius = Style::radiusMd * m_scale;
        if (m_background != nullptr) {
          m_background->setFrameSize(thumbnailWidth, thumbnailHeight);
          m_background->setRadius(radius);
          m_background->layout(renderer);
        }
        if (m_backgroundImage != nullptr) {
          m_backgroundImage->setFrameSize(thumbnailWidth, thumbnailHeight);
          m_backgroundImage->setRadius(radius);
          m_backgroundImage->layout(renderer);
        }
        if (m_tint != nullptr) {
          m_tint->setFrameSize(thumbnailWidth, thumbnailHeight);
          m_tint->setRadius(radius);
          m_tint->layout(renderer);
        }

        for (std::size_t i = 0; i < m_clockLabels.size() && i < m_entry.clocks.size(); ++i) {
          const auto& clock = m_entry.clocks[i];
          const ScaledWidgetRect rect = scaleWidgetRect(clock.geometry, thumbnailWidth, thumbnailHeight);
          if (rect.width <= 1.0F || rect.height <= 1.0F) {
            continue;
          }
          const bool time = looksLikeTimeFormat(clock.format);
          const float fontSize = std::max(6.0F * m_scale, rect.height * (time ? 0.62F : 0.45F));
          const float lineHeight = std::ceil(fontSize * 1.35F);
          Label* label = m_clockLabels[i];
          label->setFontSize(fontSize);
          label->arrange(
              renderer,
              LayoutRect{
                  .x = rect.x,
                  .y = rect.y + (rect.height - lineHeight) * 0.5F,
                  .width = rect.width,
                  .height = lineHeight,
              }
          );
        }

        for (std::size_t i = 0; i < m_extraVisuals.size() && i < m_entry.extraWidgets.size(); ++i) {
          const ScaledWidgetRect rect =
              scaleWidgetRect(m_entry.extraWidgets[i].geometry, thumbnailWidth, thumbnailHeight);
          if (rect.width <= 1.0F || rect.height <= 1.0F) {
            continue;
          }
          ExtraVisual& visual = m_extraVisuals[i];
          if (visual.media) {
            visual.box->setFrameSize(rect.width, rect.height);
            visual.box->setRadius(Style::radiusSm * m_scale);
            visual.box->setPosition(rect.x, rect.y);
            visual.box->layout(renderer);
            const float glyphSize = std::max(7.0F * m_scale, std::min(rect.width, rect.height) * 0.36F);
            visual.glyph->setGlyphSize(glyphSize);
            visual.glyph->arrange(
                renderer,
                LayoutRect{
                    .x = rect.x + (rect.width - glyphSize) * 0.5F,
                    .y = rect.y + (rect.height - glyphSize) * 0.5F,
                    .width = glyphSize,
                    .height = glyphSize,
                }
            );
          } else if (visual.label != nullptr) {
            const float fontSize = std::max(6.0F * m_scale, rect.height * 0.36F);
            const float lineHeight = std::ceil(fontSize * 1.35F);
            visual.label->setFontSize(fontSize);
            visual.label->arrange(
                renderer,
                LayoutRect{
                    .x = rect.x,
                    .y = rect.y + (rect.height - lineHeight) * 0.5F,
                    .width = rect.width,
                    .height = lineHeight,
                }
            );
          } else if (visual.box != nullptr) {
            const float lineHeight = std::max(1.5F * m_scale, rect.height * 0.10F);
            visual.box->setFrameSize(rect.width * 0.62F, lineHeight);
            visual.box->setRadius(lineHeight * 0.5F);
            visual.box->setPosition(rect.x, rect.y + (rect.height - lineHeight) * 0.5F);
            visual.box->layout(renderer);
          }
        }

        LayoutRect panelRect{};
        bool hasPanel = false;
        if (m_entry.login.has_value() && m_loginPanel != nullptr) {
          const auto& login = *m_entry.login;
          const ScaledWidgetRect rect = scaleWidgetRect(login.geometry, thumbnailWidth, thumbnailHeight);
          if (rect.width > 2.0F && rect.height > 2.0F) {
            hasPanel = true;
            panelRect = LayoutRect{.x = rect.x, .y = rect.y, .width = rect.width, .height = rect.height};
            m_loginPanel->setFrameSize(rect.width, rect.height);
            m_loginPanel->setRadius(std::max(1.0F, login.backgroundRadius * std::min(rect.scaleX, rect.scaleY)));
            m_loginPanel->setPosition(rect.x, rect.y);
            m_loginPanel->layout(renderer);

            const bool compact = login.layout == "compact";
            const float margin = std::max(2.0F * m_scale, rect.height * 0.06F);
            const float gap = std::max(1.0F * m_scale, rect.height * 0.04F);
            const float sessionSize = std::max(7.0F * m_scale, std::min(rect.height * 0.20F, 16.0F * m_scale));
            const bool buttonsInPanel =
                !compact && login.showSessionButtons && !login.sessionButtonsOnBottom && !m_sessionButtons.empty();

            const float inputWidth = rect.width * (compact ? 0.58F : 0.62F);
            const float inputHeight = std::clamp(rect.height * 0.22F, 2.0F * m_scale, 10.0F * m_scale);
            float inputY = rect.y + (rect.height - inputHeight) * 0.5F;
            if (buttonsInPanel) {
              inputY = rect.y + rect.height - margin - sessionSize - gap - inputHeight;
              inputY = std::max(inputY, rect.y + margin);
            }
            m_loginInput->setFrameSize(inputWidth, inputHeight);
            m_loginInput->setRadius(std::max(1.0F, login.inputRadius * std::min(rect.scaleX, rect.scaleY)));
            m_loginInput->setPosition(rect.x + (rect.width - inputWidth) * 0.5F, inputY);
            m_loginInput->layout(renderer);

            if (login.showAvatar) {
              const float avatarSize = std::clamp(rect.height * 0.92F, 9.0F * m_scale, 34.0F * m_scale);
              float avatarY = rect.y - avatarSize - 2.0F * m_scale;
              if (avatarY < 0.0F) {
                avatarY = rect.y + margin;
              }
              const float avatarX = rect.x + (rect.width - avatarSize) * 0.5F;
              if (m_avatarImage != nullptr) {
                m_avatarImage->setFrameSize(avatarSize, avatarSize);
                m_avatarImage->setRadius(avatarSize * 0.5F);
                m_avatarImage->setPosition(avatarX, avatarY);
                m_avatarImage->layout(renderer);
              }
              if (m_avatarFallback != nullptr) {
                m_avatarFallback->setFrameSize(avatarSize, avatarSize);
                m_avatarFallback->setRadius(avatarSize * 0.5F);
                m_avatarFallback->setPosition(avatarX, avatarY);
                m_avatarFallback->layout(renderer);
              }
              if (m_avatarGlyph != nullptr) {
                const float glyphSize = avatarSize * 0.56F;
                m_avatarGlyph->setGlyphSize(glyphSize);
                m_avatarGlyph->arrange(
                    renderer,
                    LayoutRect{
                        .x = avatarX + (avatarSize - glyphSize) * 0.5F,
                        .y = avatarY + (avatarSize - glyphSize) * 0.5F,
                        .width = glyphSize,
                        .height = glyphSize,
                    }
                );
              }
            }
          }
        }

        if (m_loginPanel != nullptr && m_entry.login.has_value()) {
          const auto& login = *m_entry.login;
          const bool showButtons =
              login.layout != "compact" && login.showSessionButtons && !m_sessionButtons.empty() && hasPanel;
          if (!showButtons) {
            for (Button* button : m_sessionButtons) {
              button->setVisible(false);
            }
          } else {
            const float size = std::max(7.0F * m_scale, std::min(panelRect.height * 0.20F, 16.0F * m_scale));
            const float gap = std::max(1.0F * m_scale, size * 0.24F);
            const float available = login.sessionButtonsOnBottom ? thumbnailWidth : panelRect.width;
            const float maxSize =
                std::max(6.0F * m_scale, (available - gap * static_cast<float>(m_sessionButtons.size() - 1)) /
                                             static_cast<float>(m_sessionButtons.size()));
            const float buttonSize = std::min(size, maxSize);
            const float totalWidth = buttonSize * static_cast<float>(m_sessionButtons.size()) +
                                     gap * static_cast<float>(m_sessionButtons.size() - 1);
            const float rowX = login.sessionButtonsOnBottom
                ? (thumbnailWidth - totalWidth) * 0.5F
                : panelRect.x + (panelRect.width - totalWidth) * 0.5F;
            const float bottomMargin = login.sessionButtonsOnBottom
                ? std::max(3.0F * m_scale, thumbnailHeight * 0.04F)
                : std::max(2.0F * m_scale, panelRect.height * 0.06F);
            const float rowY = login.sessionButtonsOnBottom
                ? thumbnailHeight - bottomMargin - buttonSize
                : panelRect.y + panelRect.height - bottomMargin - buttonSize;
            for (std::size_t i = 0; i < m_sessionButtons.size(); ++i) {
              Button* button = m_sessionButtons[i];
              button->setVisible(true);
              button->setGlyphSize(buttonSize * 0.52F);
              button->setRadius(login.sessionButtonsRound ? buttonSize * 0.5F
                                                          : std::max(2.0F * m_scale, buttonSize * 0.22F));
              button->arrange(
                  renderer,
                  LayoutRect{
                      .x = rowX + static_cast<float>(i) * (buttonSize + gap),
                      .y = rowY,
                      .width = buttonSize,
                      .height = buttonSize,
                  }
              );
            }
          }
        }
      }

    private:
      struct ExtraVisual {
        Box* box = nullptr;
        Glyph* glyph = nullptr;
        Label* label = nullptr;
        bool media = false;
      };

      aurora::config::LockscreenLookEntry m_entry;
      float m_scale = 1.0F;
      std::vector<SessionPanelActionConfig> m_actions;
      Box* m_background = nullptr;
      Image* m_backgroundImage = nullptr;
      Box* m_tint = nullptr;
      std::vector<Label*> m_clockLabels;
      std::vector<ExtraVisual> m_extraVisuals;
      Box* m_loginPanel = nullptr;
      Box* m_loginInput = nullptr;
      Image* m_avatarImage = nullptr;
      Box* m_avatarFallback = nullptr;
      Glyph* m_avatarGlyph = nullptr;
      std::vector<Button*> m_sessionButtons;
    };

    // Column count follows the available width; Flex wrap cannot stretch cells and
    // GridView needs a fixed column count, so this small grid does both jobs.
    class ResponsiveGrid final : public Node {
    public:
      ResponsiveGrid(float gap, float minCellWidth, int maxColumns)
          : m_gap(std::max(0.0F, gap)), m_minCellWidth(std::max(1.0F, minCellWidth)),
            m_maxColumns(std::max(1, maxColumns)) {}

      LayoutSize doMeasure(Renderer& renderer, const LayoutConstraints& constraints) override {
        float available = constraints.hasExactWidth() ? constraints.maxWidth
            : constraints.hasMaxWidth                  ? constraints.maxWidth
                                                       : std::max(width(), m_minCellWidth);
        available = std::max(0.0F, available);
        const int columns = columnsFor(available);
        const float cellWidth = (available - m_gap * static_cast<float>(columns - 1)) / static_cast<float>(columns);
        const std::vector<Node*> items = visibleItems();
        float totalHeight = 0.0F;
        bool firstRow = true;
        for (std::size_t index = 0; index < items.size();) {
          const std::size_t count = std::min(static_cast<std::size_t>(columns), items.size() - index);
          float rowHeight = 0.0F;
          for (std::size_t i = 0; i < count; ++i) {
            LayoutConstraints cellConstraints;
            cellConstraints.setExactWidth(cellWidth);
            rowHeight = std::max(rowHeight, items[index + i]->measure(renderer, cellConstraints).height);
          }
          if (!firstRow) {
            totalHeight += m_gap;
          }
          totalHeight += rowHeight;
          firstRow = false;
          index += count;
        }
        return constraints.constrain(LayoutSize{.width = available, .height = totalHeight});
      }

      void doLayout(Renderer& renderer) override {
        const float available = std::max(0.0F, width());
        if (available <= 0.0F) {
          return;
        }
        const int columns = columnsFor(available);
        const float cellWidth = (available - m_gap * static_cast<float>(columns - 1)) / static_cast<float>(columns);
        const std::vector<Node*> items = visibleItems();
        float y = 0.0F;
        bool firstRow = true;
        for (std::size_t index = 0; index < items.size();) {
          const std::size_t count = std::min(static_cast<std::size_t>(columns), items.size() - index);
          std::vector<float> heights;
          heights.reserve(count);
          float rowHeight = 0.0F;
          for (std::size_t i = 0; i < count; ++i) {
            LayoutConstraints cellConstraints;
            cellConstraints.setExactWidth(cellWidth);
            const float height = items[index + i]->measure(renderer, cellConstraints).height;
            heights.push_back(height);
            rowHeight = std::max(rowHeight, height);
          }
          if (!firstRow) {
            y += m_gap;
          }
          for (std::size_t i = 0; i < count; ++i) {
            items[index + i]->arrange(
                renderer,
                LayoutRect{
                    .x = static_cast<float>(i) * (cellWidth + m_gap),
                    .y = y,
                    .width = cellWidth,
                    .height = heights[i],
                }
            );
          }
          y += rowHeight;
          firstRow = false;
          index += count;
        }
      }

    private:
      int columnsFor(float width) const {
        const float columns = (width + m_gap) / (m_minCellWidth + m_gap);
        return std::clamp(static_cast<int>(columns), 1, m_maxColumns);
      }

      std::vector<Node*> visibleItems() const {
        std::vector<Node*> items;
        items.reserve(children().size());
        for (const auto& child : children()) {
          if (child->visible() && child->participatesInLayout()) {
            items.push_back(child.get());
          }
        }
        return items;
      }

      float m_gap = 0.0F;
      float m_minCellWidth = 1.0F;
      int m_maxColumns = 1;
    };

    std::unique_ptr<Flex> makeBadge(std::string text, ColorRole role, float scale) {
      return ui::row(
          {
              .align = FlexAlign::Center,
              .paddingV = 1.0F * scale,
              .paddingH = Style::spaceSm * scale,
              .fill = colorSpecFromRole(role, 0.18F),
              .styleRadius = Style::radiusSm,
              .styleRadiusScale = scale,
          },
          ui::label({
              .text = std::move(text),
              .fontSize = Style::fontSizeMini * scale,
              .fontWeight = FontWeight::Medium,
              .color = colorSpecFromRole(role),
          })
      );
    }

    std::unique_ptr<Button> actionButton(
        float scale, std::string text, std::string glyph, ButtonVariant variant, bool enabled, float flexGrow,
        std::function<void()> onClick
    ) {
      return ui::button({
          .text = std::move(text),
          .glyph = std::move(glyph),
          .fontSize = Style::fontSizeCaption * scale,
          .enabled = enabled,
          .variant = variant,
          .minHeight = Style::controlHeightSm * scale,
          .paddingV = Style::spaceXs * scale,
          .paddingH = Style::spaceSm * scale,
          .styleRadius = Style::radiusMd,
          .styleRadiusScale = scale,
          .flexGrow = flexGrow,
          .onClick = std::move(onClick),
      });
    }

    void styleLookCard(Flex& card, bool active, float scale) {
      card.setFill(colorSpecFromRole(active ? ColorRole::Primary : ColorRole::OnSurface, active ? 0.10F : 0.04F));
      if (active) {
        card.setBorder(colorSpecFromRole(ColorRole::Primary, 0.65F), Style::borderWidth);
      } else if (Style::cardBordersEnabled()) {
        card.setBorder(colorSpecFromRole(ColorRole::OutlineVariant, 0.08F), Style::borderWidth);
      } else {
        card.clearBorder();
      }
      card.setStyleRadius(14.0F * scale, 1.0F);
      card.setSoftness(1.0F);
      card.setDirection(FlexDirection::Vertical);
      card.setAlign(FlexAlign::Stretch);
      card.setGap(Style::spaceXs * scale);
      card.setPadding(Style::spaceSm * scale);
    }

    std::unique_ptr<Flex> makeLookCard(
        const aurora::config::LockscreenLookEntry& entry, const SettingsLockscreenLooksContext& ctx, bool active,
        const std::vector<SessionPanelActionConfig>& sessionActions
    ) {
      const float scale = ctx.scale;
      auto card = ui::column({.align = FlexAlign::Stretch});
      styleLookCard(*card, active, scale);
      card->addChild(std::make_unique<LookThumbnail>(entry, ctx.config, ctx.renderer, scale, sessionActions));

      auto nameRow = ui::row({
          .align = FlexAlign::Center,
          .gap = Style::spaceXs * scale,
          .fillWidth = true,
      });
      nameRow->addChild(
          ui::label({
              .text = entry.name,
              .fontSize = Style::fontSizeBody * scale,
              .fontWeight = FontWeight::Bold,
              .color = colorSpecFromRole(ColorRole::OnSurface),
              .maxLines = 1,
              .ellipsize = TextEllipsize::End,
              .flexGrow = 1.0F,
          })
      );
      if (active) {
        nameRow->addChild(makeBadge(i18n::tr("settings.lockscreen.looks.badge-active"), ColorRole::Primary, scale));
      }
      if (entry.user) {
        nameRow->addChild(makeBadge(i18n::tr("settings.lockscreen.looks.badge-user"), ColorRole::Secondary, scale));
      } else {
        nameRow->addChild(makeBadge(i18n::tr("settings.lockscreen.looks.badge-built-in"), ColorRole::Secondary, scale));
      }
      card->addChild(std::move(nameRow));

      card->addChild(
          ui::label({
              .text = lookDescription(entry),
              .fontSize = Style::fontSizeCaption * scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .maxLines = 1,
              .ellipsize = TextEllipsize::End,
          })
      );

      ConfigService* configService = ctx.configService;
      const std::string id = entry.id;
      const std::string name = entry.name;
      const auto configDir = configService != nullptr ? std::filesystem::path(configService->configDirPath())
                                                      : std::filesystem::path{};
      const auto rebuild = ctx.requestRebuild;
      const auto requestDelete = ctx.requestDeleteLook;

      auto actions = ui::row({
          .align = FlexAlign::Center,
          .gap = Style::spaceXs * scale,
          .fillWidth = true,
      });
      actions->addChild(actionButton(
          scale, i18n::tr("settings.lockscreen.looks.apply"), "check", ButtonVariant::Primary, !active, 1.0F,
          [configService, id, name, rebuild] {
            if (configService == nullptr) {
              return;
            }
            std::string error;
            if (!aurora::config::applyLockscreenLook(*configService, id, &error)) {
              notify::error("Aurora", i18n::tr("settings.lockscreen.looks.error"), error);
              return;
            }
            notify::info("Aurora", i18n::tr("settings.lockscreen.looks.applied"), name);
            if (rebuild) {
              rebuild();
            }
          }
      ));
      actions->addChild(actionButton(
          scale, i18n::tr("settings.lockscreen.looks.export"), "download", ButtonVariant::Default, true, 1.0F,
          [id, configDir] {
            FileDialogOptions options;
            options.mode = FileDialogMode::Save;
            options.title = i18n::tr("settings.lockscreen.looks.export");
            options.extensions = {".aurora-look"};
            options.startDirectory = configDir;
            options.defaultFilename = id + ".aurora-look";
            (void)FileDialog::open(
                std::move(options),
                [id](std::optional<std::filesystem::path> picked) {
                  if (!picked.has_value()) {
                    return;
                  }
                  auto output = *picked;
                  if (!output.filename().string().ends_with(".aurora-look")) {
                    output += ".aurora-look";
                  }
                  const auto result = aurora::config::exportLockscreenLook(id, output);
                  if (!result.ok) {
                    notify::error("Aurora", i18n::tr("settings.lockscreen.looks.error"), result.message);
                    return;
                  }
                  notify::info(
                      "Aurora", i18n::tr("settings.lockscreen.looks.exported"), result.path.string()
                  );
                }
            );
          }
      ));
      if (entry.user) {
        const bool pending = ctx.pendingDeleteLookId == entry.id;
        actions->addChild(ui::button({
            .glyph = "trash",
            .variant = pending ? ButtonVariant::Destructive : ButtonVariant::Ghost,
            .tooltip = i18n::tr(
                pending ? "settings.lockscreen.looks.confirm-delete" : "settings.lockscreen.looks.delete"
            ),
            .minWidth = Style::controlHeightSm * scale,
            .minHeight = Style::controlHeightSm * scale,
            .maxWidth = Style::controlHeightSm * scale,
            .maxHeight = Style::controlHeightSm * scale,
            .padding = 0.0F,
            .onClick = [id, requestDelete] {
              if (requestDelete) {
                requestDelete(id);
              }
            },
        }));
      }
      card->addChild(std::move(actions));
      return card;
    }

  } // namespace

  void addSettingsLockscreenLooks(Flex& content, SettingsLockscreenLooksContext ctx) {
    if (!ctx.searchQuery.empty()) {
      return;
    }

    const float scale = ctx.scale;
    const auto entries = aurora::config::listLockscreenLooks();
    const std::string activeLook = ctx.config != nullptr ? ctx.config->lockscreen.look : std::string{};

    auto filterState = std::make_shared<LooksFilterState>();

    auto header = ui::row({
        .align = FlexAlign::Center,
        .wrap = true,
        .gap = Style::spaceSm * scale,
        .fillWidth = true,
    });
    header->addChild(
        ui::label({
            .text = i18n::tr("settings.lockscreen.looks.description"),
            .fontSize = Style::fontSizeCaption * scale,
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
            .maxLines = 2,
            .flexGrow = 1.0F,
        })
    );
    header->addChild(actionButton(
        scale, i18n::tr("settings.lockscreen.looks.save-current"), "device-floppy", ButtonVariant::Primary,
        ctx.configService != nullptr, 0.0F,
        [save = ctx.openSaveDialog] {
          if (save) {
            save();
          }
        }
    ));
    const auto configDir = ctx.configService != nullptr
        ? std::filesystem::path(ctx.configService->configDirPath())
        : std::filesystem::path{};
    const auto rebuild = ctx.requestRebuild;
    header->addChild(actionButton(
        scale, i18n::tr("settings.lockscreen.looks.import"), "folder-open", ButtonVariant::Default, true, 0.0F,
        [configDir, rebuild] {
          FileDialogOptions options;
          options.mode = FileDialogMode::Open;
          options.title = i18n::tr("settings.lockscreen.looks.import");
          options.extensions = {".aurora-look"};
          options.startDirectory = configDir;
          (void)FileDialog::open(
              std::move(options),
              [rebuild](std::optional<std::filesystem::path> picked) {
                if (!picked.has_value()) {
                  return;
                }
                const auto result = aurora::config::importLockscreenLook(*picked);
                if (!result.ok) {
                  notify::error("Aurora", i18n::tr("settings.lockscreen.looks.error"), result.message);
                  return;
                }
                notify::info(
                    "Aurora", i18n::tr("settings.lockscreen.looks.imported"), result.id
                );
                if (rebuild) {
                  rebuild();
                }
              }
          );
        }
    ));
    content.addChild(std::move(header));

    if (entries.empty()) {
      content.addChild(
          ui::label({
              .text = i18n::tr("settings.lockscreen.looks.empty"),
              .fontSize = Style::fontSizeBody * scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          })
      );
      return;
    }

    auto search = ui::input({
        .placeholder = i18n::tr("settings.lockscreen.looks.search-placeholder"),
        .fontSize = Style::fontSizeCaption * scale,
        .controlHeight = Style::controlHeightSm * scale,
        .clearButtonEnabled = true,
        .width = 300.0F * scale,
        .onChange = [filterState](const std::string&) { applyLooksFilter(*filterState); },
    });
    filterState->input = search.get();
    content.addChild(ui::row(
        {
            .align = FlexAlign::Center,
            .justify = FlexJustify::End,
            .gap = Style::spaceSm * scale,
            .fillWidth = true,
        },
        std::move(search)
    ));

    std::vector<SessionPanelActionConfig> sessionActions = defaultSessionPanelActions();
    if (ctx.config != nullptr) {
      sessionActions =
          lockscreen::resolveSessionActions(ctx.config->shell.session.actions, defaultSessionPanelActions());
    }

    auto grid = std::make_unique<ResponsiveGrid>(Style::spaceMd * scale, kMinCardWidth * scale, kMaxColumns);
    for (const auto& entry : entries) {
      Node* card = grid->addChild(makeLookCard(entry, ctx, entry.id == activeLook, sessionActions));
      filterState->cards.emplace_back(card, lookSearchHaystack(entry));
    }

    auto emptyResult = ui::label({
        .text = i18n::tr("settings.lockscreen.looks.no-results"),
        .fontSize = Style::fontSizeBody * scale,
        .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
        .visible = false,
    });
    filterState->empty = emptyResult.get();

    auto scroll = ui::scrollView({
        .contentScale = scale,
        .scrollbarVisible = true,
        .viewportPaddingH = 0.0F,
        .viewportPaddingV = 0.0F,
        .configure =
            [scale](ScrollView& scrollView) {
              scrollView.clearFill();
              scrollView.clearBorder();
              scrollView.setMaxHeight(kGridMaxHeight * scale);
              scrollView.setReserveScrollbarGutter(true);
              scrollView.content()->setAlign(FlexAlign::Stretch);
            },
    });
    scroll->content()->addChild(std::move(grid));
    content.addChild(std::move(scroll));
    content.addChild(std::move(emptyResult));

    applyLooksFilter(*filterState);
  }

} // namespace settings
