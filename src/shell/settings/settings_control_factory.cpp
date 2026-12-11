#include "shell/settings/settings_control_factory.h"

#include "config/config_service.h"
#include "config/config_types.h"
#include "i18n/i18n.h"
#include "render/scene/input_area.h"
#include "shell/aurora_neon_style.h"
#include "shell/bar/widget_action.h"
#include "shell/control_center/control_center_panel.h"
#include "shell/dialogs/file_dialog.h"
#include "shell/dialogs/glyph_picker_dialog.h"
#include "shell/settings/color_spec_picker.h"
#include "shell/settings/path_browse.h"
#include "shell/settings/settings_content_common.h"
#include "system/desktop_entry.h"
#include "ui/builders.h"
#include "ui/controls/button.h"
#include "ui/controls/flex.h"
#include "ui/controls/input.h"
#include "ui/controls/list_editor.h"
#include "ui/controls/segmented.h"
#include "ui/controls/select.h"
#include "ui/controls/slider.h"
#include "ui/controls/stepper.h"
#include "ui/controls/toggle.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <ranges>
#include <unordered_set>
#include <utility>

namespace settings {

  namespace {
    // Fixed-width slot so unit suffixes (%, °C, MB/s, s) left-align into one column across rows,
    // keeping every slider's value box at the same right edge.
    constexpr float kSuffixSlotWidth = 36.0F;

    std::unique_ptr<Node> makeSuffixSlot(std::string suffix, float scale) {
      if (suffix.empty()) {
        return nullptr;
      }
      return ui::row(
          {.align = FlexAlign::Center, .justify = FlexJustify::Start, .width = kSuffixSlotWidth * scale},
          ui::label({
              .text = std::move(suffix),
              .fontSize = Style::fontSizeCaption * scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          })
      );
    }

    // Horizontal space the leading invert slot occupies: corner glyph + gap + a Small toggle.
    // Invertible sliders give this much (plus the row gap) back from their track so the toggle tucks
    // in on the left without widening the control cluster.
    constexpr float kInvertSlotContentWidth = Style::fontSizeBody
        + Style::spaceXs
        + Style::toggleThumbSizeSm
        + (2.0F * Style::toggleInsetSm)
        + Style::toggleTravelSm;

    // Leading slot carrying the concave-corner invert toggle: a corner glyph (labelling the toggle
    // in lieu of a text caption) plus a Small toggle. The slot sizes to its content. Reserve builds
    // the same glyph+toggle but invisible, so a slider without a toggle keeps its slider and value
    // box column-aligned with sibling sliders while showing no controls.
    std::unique_ptr<Node> makeInvertSlot(
        SliderSetting::InvertSlot slot, bool enabled, const std::shared_ptr<bool>& inverted,
        std::function<void(double)> commitValue, Slider* sliderPtr, float scale
    ) {
      if (slot == SliderSetting::InvertSlot::None) {
        return nullptr;
      }
      const bool placeholder = slot == SliderSetting::InvertSlot::Reserve;
      const std::optional<bool> hidden = placeholder ? std::optional<bool>{false} : std::nullopt;
      auto row = ui::row({.align = FlexAlign::Center, .gap = Style::spaceXs * scale});

      row->addChild(
          ui::glyph({
              .glyph = "border-corner-pill",
              .glyphSize = Style::fontSizeBody * scale,
              .color = colorSpecFromRole(enabled ? ColorRole::OnSurfaceVariant : ColorRole::OutlineVariant),
              .visible = hidden,
          })
      );
      ui::ToggleProps toggleProps{
          .checked = *inverted,
          .enabled = enabled,
          .toggleSize = ToggleSize::Small,
          .scale = scale,
          .visible = hidden,
      };
      if (!placeholder && enabled) {
        toggleProps.onChange = [inverted, commitValue = std::move(commitValue), sliderPtr](bool on) {
          *inverted = on;
          commitValue(sliderPtr->value());
        };
      }
      row->addChild(ui::toggle(std::move(toggleProps)));
      return row;
    }

    std::string joinSettingPath(const std::vector<std::string>& path) {
      std::string joined;
      joined.reserve(64);
      for (std::size_t i = 0; i < path.size(); ++i) {
        if (i > 0) {
          joined += '.';
        }
        joined += path[i];
      }
      return joined;
    }

    bool tagTabFocusKey(Node& root, const std::string& key) {
      if (auto* segmented = dynamic_cast<Segmented*>(&root)) {
        if (InputArea* area = segmented->focusArea(); area != nullptr) {
          area->setTabFocusKey(key);
          return true;
        }
      }
      if (auto* area = dynamic_cast<InputArea*>(&root); area && area->focusable() && area->tabStop()) {
        area->setTabFocusKey(key);
        return true;
      }

      for (const auto& child : root.children()) {
        if (tagTabFocusKey(*child, key)) {
          return true;
        }
      }
      return false;
    }

    // Synthetic picker entry: a grammar keyword rather than an IPC command, so it cannot collide
    // with a real command name.
    constexpr std::string_view kActionExecOption = "\x01exec";

    // Argument specs spell required arguments as <id> and optional ones as [context]. A <> nested
    // inside brackets is still optional, so only a top-level one makes the argument mandatory.
    bool specTakesArguments(std::string_view spec) { return !spec.empty(); }

    bool specRequiresArgument(std::string_view spec) {
      int optionalDepth = 0;
      for (const char c : spec) {
        if (c == '[') {
          ++optionalDepth;
        } else if (c == ']') {
          optionalDepth = std::max(0, optionalDepth - 1);
        } else if (c == '<' && optionalDepth == 0) {
          return true;
        }
      }
      return false;
    }

  } // namespace

  SettingsControlFactory::SettingsControlFactory(SettingsContentContext ctx)
      : m_ctx(std::move(ctx)), m_scale(m_ctx.scale) {}

  bool SettingsControlFactory::isTemplateEnableTogglePath(const std::vector<std::string>& path) {
    return path == std::vector<std::string>{"theme", "templates", "enable_builtin_templates"}
    || path == std::vector<std::string>{"theme", "templates", "enable_community_templates"};
  }

  std::unique_ptr<Button> SettingsControlFactory::makeResetButton(const std::vector<std::string>& path) {
    return makeGroupedResetButton(std::vector<std::vector<std::string>>{path});
  }

  std::unique_ptr<Button>
  SettingsControlFactory::makeResetButton(const std::vector<std::string>& path, std::function<void()> onConfirmed) {
    return makeGroupedResetButton(std::vector<std::vector<std::string>>{path}, std::move(onConfirmed));
  }

  std::unique_ptr<Button> SettingsControlFactory::makeGroupedResetButton(
      std::vector<std::vector<std::string>> paths, std::function<void()> onConfirmed
  ) {
    auto& ctx = m_ctx;
    const float scale = m_scale;
    const bool pendingConfirmation = ctx.isResetConfirmationPending && ctx.isResetConfirmationPending(paths);
    return ui::button({
        .text = i18n::tr(pendingConfirmation ? "settings.actions.confirm-reset" : "settings.actions.reset"),
        .fontSize = Style::fontSizeCaption * scale,
        .variant = pendingConfirmation ? ButtonVariant::Destructive : ButtonVariant::Ghost,
        .minHeight = Style::controlHeightSm * scale,
        .paddingV = Style::spaceXs * scale,
        .paddingH = Style::spaceSm * scale,
        .styleRadius = Style::radiusMd,
        .styleRadiusScale = scale,
        .onClick = [clearOverrides = ctx.clearOverrides, requestConfirmation = ctx.requestResetConfirmation,
                    requestRebuild = ctx.requestRebuild, paths = std::move(paths), onConfirmed = std::move(onConfirmed),
                    pendingConfirmation] mutable {
          if (!pendingConfirmation) {
            requestConfirmation(paths);
            requestRebuild();
            return;
          }
          if (onConfirmed) {
            onConfirmed();
            return;
          }
          clearOverrides(std::move(paths));
        },
    });
  }

  std::unique_ptr<Flex> SettingsControlFactory::makeStatusBadge(
      std::string_view label, const ColorSpec& fill, const ColorSpec& color, bool matchResetHeight
  ) {
    const float scale = m_scale;
    return ui::row(
        {.align = FlexAlign::Center,
         .paddingV = matchResetHeight ? Style::spaceXs * scale : 0.0F,
         .paddingH = matchResetHeight ? Style::spaceSm * scale : Style::spaceXs * scale,
          .fill = fill,
          .styleRadius = Style::radiusSm,
          .styleRadiusScale = scale,
           .border = aurora::neon::accentBorder(0.24F, ColorRole::Primary, aurora::neon::EffectSurface::Settings),
           .borderWidth = aurora::neon::borderWidth(scale, aurora::neon::EffectSurface::Settings),
          .minHeight = matchResetHeight ? std::optional<float>{Style::controlHeightSm * scale} : std::nullopt},
        makeLabel(label, Style::fontSizeCaption * scale, color, FontWeight::Bold)
    );
  }

  std::unique_ptr<Flex> SettingsControlFactory::makeOverrideBadge() {
    return makeStatusBadge(
        i18n::tr("settings.badges.override"), colorSpecFromRole(ColorRole::PrimaryContainer),
        colorSpecFromRole(ColorRole::OnPrimaryContainer), false
    );
  }

  std::unique_ptr<Flex> SettingsControlFactory::makeAdvancedBadge() {
    return makeStatusBadge(
        i18n::tr("settings.badges.advanced"), colorSpecFromRole(ColorRole::SurfaceContainer),
        colorSpecFromRole(ColorRole::OnSurfaceVariant), false
    );
  }

  std::unique_ptr<Flex> SettingsControlFactory::makeOverrideResetActions(const std::vector<std::string>& path) {
    const float scale = m_scale;
    return ui::row(
        {.align = FlexAlign::Center, .gap = Style::spaceSm * scale}, makeOverrideBadge(), makeResetButton(path)
    );
  }

  void SettingsControlFactory::makeRow(Flex& section, const SettingEntry& entry, std::unique_ptr<Node> control) {
    auto& ctx = m_ctx;
    const float scale = m_scale;
    const Config& cfg = m_ctx.config;
    // Range sliders own a second config path (high/critical); both reset and report "override" together.
    const auto* rangeSlider = std::get_if<RangeSliderSetting>(&entry.control);
    const auto* selectSetting = std::get_if<SelectSetting>(&entry.control);
    const bool overridden = ctx.configService != nullptr && settingEntryHasEffectiveOverride(entry, *ctx.configService);
    const bool redundantGuiOverride =
        ctx.configService != nullptr && ctx.configService->hasOverride(entry.path) && !overridden;
    const bool monitorSetting = isMonitorOverrideSettingPath(entry.path);
    const bool monitorExplicit = monitorOverrideHasExplicitValue(cfg, entry.path) && !redundantGuiOverride;
    const bool monitorInherited = monitorSetting && !monitorExplicit;

    auto titleRow = ui::row({
        .align = FlexAlign::Center,
        .gap = Style::spaceSm * scale,
        .fillWidth = true,
    });
    titleRow->addChild(
        makeLabel(entry.title, Style::fontSizeBody * scale, colorSpecFromRole(ColorRole::OnSurface), FontWeight::Bold)
    );
    if (entry.advanced) {
      titleRow->addChild(makeAdvancedBadge());
    }
    if (monitorExplicit) {
      titleRow->addChild(makeStatusBadge(
          i18n::tr("settings.badges.monitor"), colorSpecFromRole(ColorRole::SecondaryContainer),
          colorSpecFromRole(ColorRole::OnSecondaryContainer), false
      ));
    } else if (monitorInherited) {
      titleRow->addChild(makeStatusBadge(
          i18n::tr("settings.badges.inherited"), colorSpecFromRole(ColorRole::SurfaceContainer),
          colorSpecFromRole(ColorRole::OnSurfaceVariant), false
      ));
    }
    titleRow->addChild(ui::spacer());

    ui::FlexProps copyProps{.align = FlexAlign::Start, .flexGrow = 1.0F};
    if (!isTemplateEnableTogglePath(entry.path)) {
      copyProps.gap = Style::spaceXs * scale;
    }
    auto copy = ui::column(copyProps);
    copy->addChild(std::move(titleRow));

    if (!entry.subtitle.empty()) {
      copy->addChild(makeSettingSubtitleLabel(entry.subtitle, scale));
    }

    auto actions = ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm * scale});
    if (overridden) {
      const auto* textSetting = std::get_if<TextSetting>(&entry.control);
      const bool textDisabled = textSetting != nullptr && !textSetting->enabled;
      auto badge = makeOverrideBadge();
      if (textDisabled) {
        badge->setOpacity(0.5F);
      }
      actions->addChild(std::move(badge));
      std::unique_ptr<Button> resetButton;
      if (rangeSlider != nullptr) {
        resetButton =
            makeGroupedResetButton(std::vector<std::vector<std::string>>{entry.path, rangeSlider->highPath});
      } else if (selectSetting != nullptr && !selectSetting->linkedPath.empty()) {
        resetButton =
            makeGroupedResetButton(std::vector<std::vector<std::string>>{entry.path, selectSetting->linkedPath});
      } else {
        resetButton = makeResetButton(entry.path);
      }
      if (textDisabled) {
        resetButton->setEnabled(false);
      }
      actions->addChild(std::move(resetButton));
    }
    tagTabFocusKey(*control, joinSettingPath(entry.path));
    actions->addChild(std::move(control));

    const bool wrapControl = selectSetting != nullptr && selectSetting->segmented;
    auto row = ui::row(
        {.align = FlexAlign::Center,
         .justify = FlexJustify::SpaceBetween,
         .wrap = wrapControl,
         .gap = Style::spaceXs * scale,
         .paddingV = 2.0F * scale,
         .paddingH = 0.0F,
         .minHeight = Style::controlHeight * scale},
        std::move(copy), std::move(actions)
    );

    section.addChild(std::move(row));
  }

  std::unique_ptr<Toggle> SettingsControlFactory::makeToggle(
      bool checked, bool enabled, const std::vector<std::string>& path, std::optional<bool> clearWhenValue
  ) {
    auto& ctx = m_ctx;
    const float scale = m_scale;
    if (enabled) {
      return ui::toggle({
          .checked = checked,
          .enabled = enabled,
          .scale = scale,
          .onChange = [configService = ctx.configService, setOverride = ctx.setOverride,
                       clearOverride = ctx.clearOverride, requestRebuild = ctx.requestRebuild, path,
                       clearWhenValue](bool value) {
            if (clearWhenValue.has_value()
                && value == *clearWhenValue
                && configService != nullptr
                && configService->hasOverride(path)) {
              clearOverride(path);
            } else {
              setOverride(path, value);
            }
            if (requestRebuild) {
              requestRebuild();
            }
          },
      });
    }
    return ui::toggle({
        .checked = checked,
        .enabled = enabled,
        .scale = scale,
    });
  }

  std::unique_ptr<Node>
  SettingsControlFactory::makeSelect(const SelectSetting& setting, const std::vector<std::string>& path) {
    auto& ctx = m_ctx;
    const float scale = m_scale;
    if (setting.segmented) {
      std::vector<ui::SegmentedOption> segmentedOptions;
      segmentedOptions.reserve(setting.options.size());
      for (const auto& opt : setting.options) {
        segmentedOptions.push_back(ui::SegmentedOption{.label = opt.label});
      }
      auto options = setting.options;
      const SelectValueType valueType = setting.valueType;
      const auto groupedCommit = setting.groupedCommit;
      return ui::segmented({
          .options = std::move(segmentedOptions),
          .selectedIndex = optionIndex(setting.options, setting.selectedValue),
          .fontSize = Style::fontSizeCaption,
          .scale = scale,
          .compact = setting.compact,
          .onChange = [setOverride = ctx.setOverride, setOverrides = ctx.setOverrides,
                       clearOverride = ctx.clearOverride, requestRebuild = ctx.requestRebuild, path, options, valueType,
                       groupedCommit](std::size_t index) {
            if (index < options.size()) {
              if (groupedCommit) {
                setOverrides(groupedCommit(options[index].value, path));
              } else if (options[index].value.empty() && valueType == SelectValueType::Integer) {
                clearOverride(path);
              } else if (valueType == SelectValueType::Integer) {
                setOverride(path, static_cast<std::int64_t>(std::stoll(options[index].value)));
              } else if (valueType == SelectValueType::Boolean) {
                setOverride(path, options[index].value == "true");
              } else {
                setOverride(path, options[index].value);
              }
              if (requestRebuild) {
                requestRebuild();
              }
            }
          },
      });
    }

    const auto selectedIndex = optionIndex(setting.options, setting.selectedValue);
    const bool missingSelection = !selectedIndex.has_value();
    const bool unknownValue = missingSelection && !setting.selectedValue.empty();
    const bool clearSelection = unknownValue || (missingSelection && setting.allowEmptySelection);
    const float selectWidth = setting.preferredWidth > 0.0F ? setting.preferredWidth : 190.0F;
    auto options = setting.options;
    const bool clearOnEmpty = setting.clearOnEmpty;
    const SelectValueType valueType = setting.valueType;
    const auto groupedCommit = setting.groupedCommit;
    return ui::select({
        .options = optionLabels(setting.options),
        .selectedIndex = selectedIndex,
        .clearSelection = clearSelection,
        .placeholder = unknownValue ? std::optional<std::string>{i18n::tr(
                                          "settings.controls.select.unknown-value", "value", setting.selectedValue
                                      )}
                                    : std::nullopt,
        .fontSize = Style::fontSizeBody * scale,
        .controlHeight = Style::controlHeight * scale,
        .glyphSize = Style::fontSizeBody * scale,
        .colorSwatchPreviews = optionSwatchPreviews(setting.options),
        .optionPreviewImages = optionPreviewImages(setting.options),
        .width = selectWidth * scale,
        .height = Style::controlHeight * scale,
        .onSelectionChanged = [clearOverride = ctx.clearOverride, setOverride = ctx.setOverride,
                               setOverrides = ctx.setOverrides, path, options, clearOnEmpty, valueType,
                               groupedCommit](std::size_t index, std::string_view /*label*/) {
          if (index < options.size()) {
            if (groupedCommit) {
              setOverrides(groupedCommit(options[index].value, path));
              return;
            }
            if (options[index].value.empty() && (clearOnEmpty || valueType == SelectValueType::Integer)) {
              clearOverride(path);
              return;
            }
            if (valueType == SelectValueType::Integer) {
              setOverride(path, static_cast<std::int64_t>(std::stoll(options[index].value)));
            } else if (valueType == SelectValueType::Boolean) {
              setOverride(path, options[index].value == "true");
            } else {
              setOverride(path, options[index].value);
            }
          }
        },
    });
  }

  std::unique_ptr<Node> SettingsControlFactory::makeSearchPicker(
      const SearchPickerSetting& setting, std::string title, std::vector<std::string> path
  ) {
    auto& ctx = m_ctx;
    const float scale = m_scale;
    return ui::button({
        .text = optionLabel(setting.options, setting.selectedValue),
        .fontSize = Style::fontSizeBody * scale,
        .contentAlign = ButtonContentAlign::Start,
        .variant = ButtonVariant::Default,
        .minWidth = 190.0F * scale,
        .minHeight = Style::controlHeight * scale,
        .paddingV = Style::spaceSm * scale,
        .paddingH = Style::spaceMd * scale,
        .styleRadius = Style::radiusMd,
        .styleRadiusScale = scale,
        .onClick = [openPopup = ctx.openSearchPickerPopup, title = std::move(title), options = setting.options,
                    selectedValue = setting.selectedValue, placeholder = setting.placeholder,
                    emptyText = setting.emptyText, path = std::move(path), onSelect = setting.onSelect,
                    keepOpenOnSelect = setting.keepOpenOnSelect] {
          if (openPopup) {
            openPopup(
                SearchPickerOpenRequest{
                    .title = title,
                    .options = options,
                    .selectedValue = selectedValue,
                    .placeholder = placeholder,
                    .emptyText = emptyText,
                    .settingPath = path,
                    .onSelect = onSelect,
                    .keepOpenOnSelect = keepOpenOnSelect,
                }
            );
          }
        },
    });
  }

  std::unique_ptr<Flex> SettingsControlFactory::makeSlider(
      double value, double minValue, double maxValue, double step, const std::vector<std::string>& path,
      bool integerValue,
      const std::function<std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>>(double)>& linkedCommit,
      std::string valueSuffix, SliderSetting::InvertSlot invertSlot, bool invertEnabled,
      const std::function<void(double)>& preview
  ) {
    auto& ctx = m_ctx;
    const float scale = m_scale;
    auto wrap = ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm * scale});

    // Signed radius sliders show the magnitude; a leading toggle carries the sign.
    const bool invertible = invertSlot == SliderSetting::InvertSlot::Toggle;
    auto inverted = std::make_shared<bool>(value < 0.0);
    const double magnitude = std::abs(value);
    const double sliderValue = invertible ? magnitude : value;

    // Narrow the track by the leading slot so the cluster keeps its normal total width.
    const float sliderWidth = (invertSlot == SliderSetting::InvertSlot::None
                                   ? Style::sliderDefaultWidth
                                   : Style::sliderDefaultWidth - kInvertSlotContentWidth - Style::spaceSm)
        * scale;

    Input* valueInputPtr = nullptr;
    auto valueInput = ui::input({
        .out = &valueInputPtr,
        .value = formatSliderValue(sliderValue, integerValue),
        .fontSize = Style::fontSizeCaption * scale,
        .controlHeight = Style::controlHeightSm * scale,
        .horizontalPadding = Style::spaceXs * scale,
        .width = 50.0F * scale,
        .height = Style::controlHeightSm * scale,
    });

    Slider* sliderPtr = nullptr;
    auto slider = ui::slider({
        .out = &sliderPtr,
        .minValue = minValue,
        .maxValue = maxValue,
        .step = step,
        .value = sliderValue,
        .trackHeight = Style::sliderTrackHeight * scale,
        .thumbSize = Style::sliderThumbSize * scale,
        .controlHeight = Style::controlHeight * scale,
        .width = sliderWidth,
        .height = Style::controlHeight * scale,
        .onValueChanged = [valueInputPtr, integerValue, preview, invertible, inverted](double next) {
          valueInputPtr->setInvalid(false);
          valueInputPtr->setValue(formatSliderValue(next, integerValue));
          if (preview) {
            preview(invertible && *inverted ? -next : next);
          }
        },
    });
    valueInputPtr->setValue(formatSliderValue(sliderPtr->value(), integerValue));

    // Helper: commit either via single setOverride or as an atomic batch when linkedCommit
    // returns extra overrides (cross-field constraints).
    const auto commit = [setOverride = ctx.setOverride, setOverrides = ctx.setOverrides, path, integerValue,
                         linkedCommit](double v) {
      ConfigOverrideValue primary =
          integerValue ? ConfigOverrideValue{static_cast<std::int64_t>(std::lround(v))} : ConfigOverrideValue{v};
      if (linkedCommit) {
        auto extras = linkedCommit(v);
        if (!extras.empty()) {
          std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>> all;
          all.reserve(extras.size() + 1);
          all.emplace_back(path, std::move(primary));
          for (auto& e : extras) {
            all.push_back(std::move(e));
          }
          setOverrides(std::move(all));
          return;
        }
      }
      setOverride(path, std::move(primary));
    };

    // For invertible sliders the slider value is the magnitude; fold in the sign the toggle holds.
    std::function<void(double)> commitValue = commit;
    if (invertible) {
      commitValue = [commit, inverted](double magValue) { commit(*inverted ? -magValue : magValue); };
    }

    slider->setOnDragEnd([commitValue, sliderPtr] { commitValue(sliderPtr->value()); });

    const auto commitInputText = [commitValue, sliderPtr, valueInputPtr, minValue, maxValue,
                                  integerValue](const std::string& text) {
      const auto parsed = parseDoubleInput(text);
      if (!parsed.has_value() || *parsed < minValue || *parsed > maxValue) {
        valueInputPtr->setInvalid(true);
        return false;
      }
      const double v = *parsed;
      valueInputPtr->setInvalid(false);
      sliderPtr->setValue(v);
      const double snapped = sliderPtr->value();
      valueInputPtr->setValue(formatSliderValue(snapped, integerValue));
      commitValue(snapped);
      return true;
    };

    valueInput->setOnChange([valueInputPtr](const std::string& /*text*/) { valueInputPtr->setInvalid(false); });
    valueInput->setOnSubmit([commitInputText](const std::string& text) { (void)commitInputText(text); });
    valueInput->setOnFocusLoss([commitInputText, valueInputPtr] { (void)commitInputText(valueInputPtr->value()); });

    // Invert toggle leads, then slider, then the numeric value field on the right (reset from makeRow
    // stays left of this cluster).
    if (auto invert = makeInvertSlot(invertSlot, invertEnabled, inverted, commitValue, sliderPtr, scale)) {
      wrap->addChild(std::move(invert));
    }
    wrap->addChild(std::move(slider));
    wrap->addChild(std::move(valueInput));
    if (auto suffix = makeSuffixSlot(std::move(valueSuffix), scale)) {
      wrap->addChild(std::move(suffix));
    }
    return wrap;
  }

  std::unique_ptr<Flex>
  SettingsControlFactory::makeRangeSlider(const RangeSliderSetting& setting, const std::vector<std::string>& lowPath) {
    auto& ctx = m_ctx;
    const float scale = m_scale;
    const bool integerValue = setting.integerValue;
    const std::vector<std::string> highPath = setting.highPath;
    auto wrap = ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm * scale});

    auto makeValueInput = [&](double value, Input** out) {
      return ui::input({
          .out = out,
          .value = formatSliderValue(value, integerValue),
          .fontSize = Style::fontSizeCaption * scale,
          .controlHeight = Style::controlHeightSm * scale,
          .horizontalPadding = Style::spaceXs * scale,
          .width = 50.0F * scale,
          .height = Style::controlHeightSm * scale,
      });
    };

    Input* lowInputPtr = nullptr;
    Input* highInputPtr = nullptr;
    auto lowInput = makeValueInput(setting.lowValue, &lowInputPtr);
    auto highInput = makeValueInput(setting.highValue, &highInputPtr);

    RangeSlider* sliderPtr = nullptr;
    auto slider = ui::rangeSlider({
        .out = &sliderPtr,
        .minValue = setting.minValue,
        .maxValue = setting.maxValue,
        .step = setting.step,
        .lowValue = setting.lowValue,
        .highValue = setting.highValue,
        .trackHeight = Style::sliderTrackHeight * scale,
        .thumbSize = Style::sliderThumbSize * scale,
        .controlHeight = Style::controlHeight * scale,
        .width = Style::sliderDefaultWidth * scale,
        .height = Style::controlHeight * scale,
        .onLowChanged =
            [lowInputPtr, integerValue](double next) {
              lowInputPtr->setInvalid(false);
              lowInputPtr->setValue(formatSliderValue(next, integerValue));
            },
        .onHighChanged =
            [highInputPtr, integerValue](double next) {
              highInputPtr->setInvalid(false);
              highInputPtr->setValue(formatSliderValue(next, integerValue));
            },
    });
    lowInputPtr->setValue(formatSliderValue(sliderPtr->lowValue(), integerValue));
    highInputPtr->setValue(formatSliderValue(sliderPtr->highValue(), integerValue));

    const auto commitTo = [setOverride = ctx.setOverride,
                           integerValue](const std::vector<std::string>& path, double v) {
      ConfigOverrideValue value =
          integerValue ? ConfigOverrideValue{static_cast<std::int64_t>(std::lround(v))} : ConfigOverrideValue{v};
      setOverride(path, std::move(value));
    };

    // Drag commits both ends together — they are one linked pair (reset clears both).
    slider->setOnDragEnd([commitTo, sliderPtr, lowPath, highPath] {
      commitTo(lowPath, sliderPtr->lowValue());
      commitTo(highPath, sliderPtr->highValue());
    });

    const auto commitInput = [commitTo, sliderPtr, integerValue](
                                 Input* input, const std::vector<std::string>& path, double minValue, double maxValue,
                                 bool isLow
                             ) {
      const auto parsed = parseDoubleInput(input->value());
      if (!parsed.has_value() || *parsed < minValue || *parsed > maxValue) {
        input->setInvalid(true);
        return false;
      }
      input->setInvalid(false);
      if (isLow) {
        sliderPtr->setLowValue(*parsed);
        input->setValue(formatSliderValue(sliderPtr->lowValue(), integerValue));
        commitTo(path, sliderPtr->lowValue());
      } else {
        sliderPtr->setHighValue(*parsed);
        input->setValue(formatSliderValue(sliderPtr->highValue(), integerValue));
        commitTo(path, sliderPtr->highValue());
      }
      return true;
    };

    const double minValue = setting.minValue;
    const double maxValue = setting.maxValue;
    lowInput->setOnChange([lowInputPtr](const std::string& /*text*/) { lowInputPtr->setInvalid(false); });
    lowInput->setOnSubmit([commitInput, lowInputPtr, lowPath, minValue, maxValue](const std::string& /*text*/) {
      commitInput(lowInputPtr, lowPath, minValue, maxValue, true);
    });
    lowInput->setOnFocusLoss([commitInput, lowInputPtr, lowPath, minValue, maxValue] {
      commitInput(lowInputPtr, lowPath, minValue, maxValue, true);
    });
    highInput->setOnChange([highInputPtr](const std::string& /*text*/) { highInputPtr->setInvalid(false); });
    highInput->setOnSubmit([commitInput, highInputPtr, highPath, minValue, maxValue](const std::string& /*text*/) {
      commitInput(highInputPtr, highPath, minValue, maxValue, false);
    });
    highInput->setOnFocusLoss([commitInput, highInputPtr, highPath, minValue, maxValue] {
      commitInput(highInputPtr, highPath, minValue, maxValue, false);
    });

    wrap->addChild(std::move(slider));
    wrap->addChild(std::move(lowInput));
    wrap->addChild(makeLabel("–", Style::fontSizeCaption * scale, colorSpecFromRole(ColorRole::OnSurfaceVariant)));
    wrap->addChild(std::move(highInput));
    if (auto suffix = makeSuffixSlot(setting.valueSuffix, scale)) {
      wrap->addChild(std::move(suffix));
    }
    return wrap;
  }

  std::unique_ptr<Node> SettingsControlFactory::makeGestureActionRow(
      const GestureActionSetting& setting, const std::string& title, const std::vector<std::string>& path
  ) {
    auto& ctx = m_ctx;
    const float scale = m_scale;

    // Shared by value: the context is a build-pass local, but these callbacks are stored in the
    // scene and fire long after it is gone.
    const auto catalog = std::make_shared<const std::vector<GestureActionOption>>(ctx.actionCatalog);
    const auto specFor = [catalog](std::string_view verb) -> std::string {
      const auto it = std::ranges::find_if(*catalog, [verb](const GestureActionOption& action) {
        return action.option.value == verb;
      });
      return it != catalog->end() ? it->argsSpec : std::string{};
    };

    const bool isOverridden = !setting.configured.empty();
    const std::string effective = isOverridden ? setting.configured : setting.defaultAction;
    const auto parsed = aurora::bar::parseWidgetAction(effective);

    // A row holds its chosen command until the argument is typed, because committing a bare verb
    // that needs one would store a binding that silently does nothing.
    const bool pending = ctx.pendingGestureKey == setting.gestureKey;
    std::string selected;
    std::string argument = !pending && parsed.has_value() ? parsed->args : std::string{};
    if (pending) {
      selected = ctx.pendingGestureVerb;
    } else if (!isOverridden) {
      selected.clear();
    } else if (!parsed.has_value() || parsed->kind == aurora::bar::WidgetAction::Kind::None) {
      selected = std::string(aurora::bar::kNoneVerb);
    } else if (parsed->kind == aurora::bar::WidgetAction::Kind::Exec) {
      selected = std::string(kActionExecOption);
    } else {
      selected = parsed->verb;
    }

    // Keep the picker on "Default" for an inherited binding, but derive the argument editor from
    // the effective action so optional arguments such as volume/brightness step remain editable.
    std::string actionVerb = selected;
    if (!pending && parsed.has_value()) {
      if (parsed->kind == aurora::bar::WidgetAction::Kind::Exec) {
        actionVerb = std::string(kActionExecOption);
      } else if (parsed->kind == aurora::bar::WidgetAction::Kind::Ipc) {
        actionVerb = parsed->verb;
      }
    }
    const bool execMode = actionVerb == kActionExecOption;

    std::vector<SelectOption> options;
    options.reserve(ctx.actionCatalog.size() + 3);
    options.push_back(
        SelectOption{
            .value = {},
            .label = setting.defaultAction.empty()
                ? i18n::tr("settings.widgets.actions.unset")
                : std::format("{} ({})", i18n::tr("settings.widgets.actions.default"), setting.defaultAction),
        }
    );
    options.push_back(
        SelectOption{
            .value = std::string(aurora::bar::kNoneVerb),
            .label = i18n::tr("settings.widgets.actions.disabled"),
        }
    );
    options.push_back(
        SelectOption{
            .value = std::string(kActionExecOption),
            .label = i18n::tr("settings.widgets.actions.run-command"),
        }
    );
    for (const auto& action : ctx.actionCatalog) {
      options.push_back(action.option);
    }

    SearchPickerSetting picker;
    picker.options = std::move(options);
    picker.selectedValue = selected;
    picker.emptyText = i18n::tr("ui.controls.search-picker.empty");
    picker.onSelect = [setOverride = ctx.setOverride, clearOverride = ctx.clearOverride,
                       requestRebuild = ctx.requestRebuild, pendingKey = &ctx.pendingGestureKey,
                       pendingVerb = &ctx.pendingGestureVerb, specFor, path,
                       key = setting.gestureKey](const std::string& value) {
      pendingKey->clear();
      pendingVerb->clear();
      const bool needsArgument = value == kActionExecOption || (!value.empty() && specRequiresArgument(specFor(value)));
      if (needsArgument) {
        // Nothing to store yet: the value is completed by the argument field.
        *pendingKey = key;
        *pendingVerb = value;
        clearOverride(path);
      } else if (value.empty()) {
        clearOverride(path);
      } else {
        setOverride(path, value);
      }
      if (requestRebuild) {
        requestRebuild();
      }
    };

    const std::string argsSpec = execMode ? std::string{} : specFor(actionVerb);
    const bool wantsArgument = execMode || (!actionVerb.empty() && specTakesArguments(argsSpec));

    auto control = ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm * scale});
    control->addChild(makeSearchPicker(picker, title, path));
    if (wantsArgument) {
      control->addChild(
          ui::input({
              .value = argument,
              .placeholder = execMode ? i18n::tr("settings.widgets.actions.command-placeholder") : argsSpec,
              .fontSize = Style::fontSizeBody * scale,
              .controlHeight = Style::controlHeight * scale,
              .horizontalPadding = Style::spaceSm * scale,
              .width = 220.0F * scale,
              .height = Style::controlHeight * scale,
              .onSubmit =
                  [setOverride = ctx.setOverride, clearOverride = ctx.clearOverride,
                   requestRebuild = ctx.requestRebuild, pendingKey = &ctx.pendingGestureKey,
                   pendingVerb = &ctx.pendingGestureVerb, specFor, path, verb = actionVerb,
                   defaultAction = setting.defaultAction, effectiveAction = effective,
                   execMode](const std::string& text) {
                    const std::string trimmed = StringUtils::trim(text);
                    std::string commandLine;
                    bool shouldClear = false;
                    if (trimmed.empty() && (execMode || specRequiresArgument(specFor(verb)))) {
                      shouldClear = true;
                    } else {
                      if (execMode) {
                        commandLine = std::string(aurora::bar::kExecVerb) + " " + trimmed;
                      } else {
                        commandLine = verb;
                        if (!trimmed.empty()) {
                          commandLine += " " + trimmed;
                        }
                      }
                      shouldClear = commandLine == defaultAction;
                    }

                    // setOverride/clearOverride each queue a DeferredCall. Skip them
                    // when the value hasn't changed so rapid focus switches between
                    // argument text fields don't pile up deferred callbacks.
                    const bool changed = shouldClear ? !effectiveAction.empty() : commandLine != effectiveAction;
                    if (changed) {
                      if (shouldClear) {
                        clearOverride(path);
                      } else {
                        setOverride(path, commandLine);
                      }
                    }
                    pendingKey->clear();
                    pendingVerb->clear();
                    if (requestRebuild && changed) {
                      requestRebuild();
                    }
                  },
              .submitOnFocusLoss = true,
          })
      );
    }
    return control;
  }

  std::unique_ptr<Input> SettingsControlFactory::makeText(
      const std::string& value, const std::string& placeholder, const std::vector<std::string>& path, float width,
      bool enabled
  ) {
    auto& ctx = m_ctx;
    const float scale = m_scale;
    const float inputWidth = (width > 0.0F ? width : 190.0F) * scale;
    Input* inputPtr = nullptr;
    auto input = ui::input({
        .out = &inputPtr,
        .value = value,
        .placeholder = placeholder,
        .fontSize = Style::fontSizeBody * scale,
        .controlHeight = Style::controlHeight * scale,
        .horizontalPadding = Style::spaceSm * scale,
        .width = inputWidth,
        .height = Style::controlHeight * scale,
        .submitOnFocusLoss = true,
    });
    input->setOnChange([inputPtr](const std::string& /*text*/) { inputPtr->setInvalid(false); });
    if (!enabled) {
      input->setEnabled(false);
    }
    input->setOnSubmit([configService = ctx.configService, setOverride = ctx.setOverride, path, effectiveValue = value,
                        inputPtr](const std::string& text) {
      if (configService != nullptr && !configService->validateOverride(path, ConfigOverrideValue{text})) {
        inputPtr->setInvalid(true);
        // Send the rejected mutation through the normal error-reporting path so the
        // editor sheet shows the shared schema diagnostic beside this control.
        setOverride(path, text);
        return;
      }
      inputPtr->setInvalid(false);
      if (text == effectiveValue) {
        return;
      }
      setOverride(path, text);
    });
    return input;
  }

  std::unique_ptr<Node>
  SettingsControlFactory::makePathBrowse(const TextSetting& setting, std::vector<std::string> path) {
    auto input =
        makeText(setting.value, setting.placeholder, path, setting.width > 0.0F ? setting.width : 280.0F, setting.enabled);
    Input* inputPtr = input.get();
    if (!setting.enabled && !setting.disabledTooltip.empty() && inputPtr->inputArea() != nullptr) {
      inputPtr->inputArea()->setTooltip(setting.disabledTooltip);
    }
    const bool selectFolder = setting.browseMode == TextSettingBrowseMode::SelectFolder;
    const float scale = m_scale;
    auto& ctx = m_ctx;

    return ui::row(
        {.align = FlexAlign::Center, .gap = Style::spaceSm * scale}, std::move(input),
        ui::button({
            .glyph = selectFolder ? "folder" : "file-text",
            .glyphSize = Style::fontSizeBody * scale,
            .enabled = setting.enabled,
            .variant = ButtonVariant::Default,
            .minWidth = Style::controlHeight * scale,
            .minHeight = Style::controlHeight * scale,
            .paddingV = Style::spaceXs * scale,
            .paddingH = Style::spaceSm * scale,
            .styleRadius = Style::radiusMd,
            .styleRadiusScale = scale,
            .onClick = [setOverride = ctx.setOverride, requestRebuild = ctx.requestRebuild, path = std::move(path),
                        inputPtr, selectFolder, extensions = setting.browseFileExtensions,
                        fallbackDirectory = setting.browseFallbackDirectory] {
              FileDialogOptions options;
              options.mode = selectFolder ? FileDialogMode::SelectFolder : FileDialogMode::Open;
              options.defaultViewMode = FileDialogViewMode::List;
              options.title = selectFolder ? i18n::tr("settings.controls.path-browse.folder-title")
                                           : i18n::tr("settings.controls.path-browse.file-title");
              if (!selectFolder) {
                options.extensions = extensions;
              }

              const std::string currentValue = inputPtr->value();
              if (!currentValue.empty()) {
                applyPathDialogStartValue(
                    options, currentValue, selectFolder ? PathBrowseKind::Folder : PathBrowseKind::File
                );
              } else {
                applyPathDialogStartValue(options, fallbackDirectory, PathBrowseKind::Folder);
              }

              (void)FileDialog::open(
                  std::move(options), [setOverride, requestRebuild, path](std::optional<std::filesystem::path> picked) {
                    if (!picked.has_value()) {
                      return;
                    }
                    setOverride(path, picked->string());
                    if (requestRebuild) {
                      requestRebuild();
                    }
                  }
              );
            },
          })
      );
    }

    std::string stripExecFieldCodes(std::string_view exec) {
      std::string result;
      result.reserve(exec.size());
      for (std::size_t i = 0; i < exec.size(); ++i) {
        if (exec[i] == '%' && i + 1 < exec.size()) {
          const char next = exec[i + 1];
          if (next == 'f' || next == 'F' || next == 'u' || next == 'U' || next == 'd' || next == 'D' || next == 'n'
              || next == 'N' || next == 'i' || next == 'c' || next == 'k') {
            ++i;
            if (i + 1 < exec.size() && exec[i + 1] == ' ') {
              ++i;
            }
            continue;
          }
          if (next == '%') {
            result += '%';
            ++i;
            continue;
          }
        }
        result += exec[i];
      }
      return StringUtils::trim(result);
    }

    std::string normalizedNiriChordKey(std::string_view chord) {
      if (const auto parsed = parseNiriChordSpec(chord)) {
        return niriChordToString(*parsed);
      }
      return StringUtils::toLower(StringUtils::trim(chord));
    }

    bool niriChordsEqual(std::string_view lhs, std::string_view rhs) {
      const std::string left = normalizedNiriChordKey(lhs);
      return !left.empty() && left == normalizedNiriChordKey(rhs);
    }

  std::unique_ptr<Input> SettingsControlFactory::makeOptionalNumber(
      const OptionalNumberSetting& setting, const std::vector<std::string>& path
  ) {
    auto& ctx = m_ctx;
    const float scale = m_scale;
    Input* inputPtr = nullptr;
    auto input = ui::input({
        .out = &inputPtr,
        .value = setting.value.has_value() ? std::format("{}", *setting.value) : "",
        .placeholder = setting.placeholder,
        .fontSize = Style::fontSizeBody * scale,
        .controlHeight = Style::controlHeight * scale,
        .horizontalPadding = Style::spaceSm * scale,
        .width = 190.0F * scale,
        .height = Style::controlHeight * scale,
    });
    input->setOnChange([inputPtr](const std::string& /*text*/) { inputPtr->setInvalid(false); });
    input->setOnSubmit([configService = ctx.configService, clearOverride = ctx.clearOverride,
                        setOverride = ctx.setOverride, path, inputPtr, minValue = setting.minValue,
                        maxValue = setting.maxValue](const std::string& text) {
      if (isBlankInput(text)) {
        inputPtr->setInvalid(false);
        if (configService != nullptr && configService->hasOverride(path)) {
          clearOverride(path);
        }
        return;
      }

      const auto parsed = parseDoubleInput(text);
      if (!parsed.has_value() || *parsed < minValue || *parsed > maxValue) {
        inputPtr->setInvalid(true);
        return;
      }

      inputPtr->setInvalid(false);
      setOverride(path, *parsed);
    });
    return input;
  }

  std::unique_ptr<Stepper>
  SettingsControlFactory::makeStepper(const StepperSetting& setting, const std::vector<std::string>& path) {
    auto& ctx = m_ctx;
    const float scale = m_scale;
    const int minValue = std::min(setting.minValue, setting.maxValue);
    const int maxValue = std::max(setting.minValue, setting.maxValue);
    const int currentValue = std::clamp(setting.value, minValue, maxValue);

    return ui::stepper({
        .minValue = minValue,
        .maxValue = maxValue,
        .step = setting.step,
        .value = currentValue,
        .scale = scale,
        .valueSuffix = setting.valueSuffix.empty() ? std::nullopt : std::optional<std::string>{setting.valueSuffix},
        .onValueCommitted = [setOverride = ctx.setOverride, path](int value) {
          setOverride(path, static_cast<std::int64_t>(value));
        },
    });
  }

  std::unique_ptr<Flex> SettingsControlFactory::makeOptionalStepper(
      const OptionalStepperSetting& setting, const std::vector<std::string>& path
  ) {
    auto& ctx = m_ctx;
    const float scale = m_scale;
    auto wrap = ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm * scale});

    const int minValue = std::min(setting.minValue, setting.maxValue);
    const int maxValue = std::max(setting.minValue, setting.maxValue);
    const int currentValue = std::clamp(setting.value.value_or(setting.fallbackValue), minValue, maxValue);

    auto segmented = ui::segmented({
        .options =
            std::vector<ui::SegmentedOption>{
                {.label = setting.unsetLabel},
                {.label = setting.customLabel},
            },
        .selectedIndex = static_cast<std::size_t>(setting.value.has_value() ? 1 : 0),
        .scale = scale,
        .onChange = [setOverride = ctx.setOverride, path, currentValue](std::size_t index) {
          if (index == 0) {
            setOverride(path, std::string("auto"));
            return;
          }
          setOverride(path, static_cast<std::int64_t>(currentValue));
        },
    });

    auto stepper = ui::stepper({
        .minValue = minValue,
        .maxValue = maxValue,
        .step = setting.step,
        .value = currentValue,
        .enabled = setting.value.has_value(),
        .scale = scale,
        .onValueCommitted = [setOverride = ctx.setOverride, path](int value) {
          setOverride(path, static_cast<std::int64_t>(value));
        },
    });

    wrap->addChild(std::move(segmented));
    wrap->addChild(std::move(stepper));
    return wrap;
  }

  std::unique_ptr<Flex>
  SettingsControlFactory::makeLength(const LengthSetting& setting, const std::vector<std::string>& path) {
    auto& ctx = m_ctx;
    const float scale = m_scale;
    const bool percent = setting.value.unit == LengthSpec::Unit::Percent;
    const int maxPixels = std::max(0, setting.maxPixels);
    const int maxPercent = std::max(0, setting.maxPercent);
    const int currentValue = std::clamp(setting.value.value, 0, percent ? maxPercent : maxPixels);
    // Pixels commit as a TOML integer, percentages as the "N%" string the schema parses.
    const auto commit = [setOverride = ctx.setOverride, path](LengthSpec length) {
      if (length.unit == LengthSpec::Unit::Percent) {
        setOverride(path, formatLength(length));
      } else {
        setOverride(path, static_cast<std::int64_t>(length.value));
      }
    };

    auto wrap = ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm * scale});
    wrap->addChild(
        ui::stepper({
            .minValue = 0,
            .maxValue = percent ? maxPercent : maxPixels,
            .step = 1,
            .value = currentValue,
            .scale = scale,
            .valueSuffix = std::string(percent ? "%" : "px"),
            .onValueCommitted = [commit, unit = setting.value.unit](int value) {
              commit(LengthSpec{.value = value, .unit = unit});
            },
        })
    );
    wrap->addChild(
        ui::segmented({
            .options =
                std::vector<ui::SegmentedOption>{
                    {.label = "px"},
                    {.label = "%"},
                },
            .selectedIndex = static_cast<std::size_t>(percent ? 1 : 0),
            .scale = scale,
            .onChange = [commit, currentValue, maxPixels, maxPercent](std::size_t index) {
              if (index == 1) {
                commit(LengthSpec::fromPercent(std::min(currentValue, maxPercent)));
              } else {
                commit(LengthSpec::fromPixels(std::min(currentValue, maxPixels)));
              }
            },
        })
    );
    return wrap;
  }

  std::unique_ptr<Node> SettingsControlFactory::makeColorSpecPicker(
      const ColorSpecPickerSetting& setting, const std::vector<std::string>& path
  ) {
    auto& ctx = m_ctx;
    const float scale = m_scale;
    ColorSpecSelectOptions options{
        .roles = setting.roles,
        .selectedValue = setting.selectedValue,
        .allowNone = setting.allowNone,
        .allowCustomColor = setting.allowCustomColor,
        .noneLabel = setting.noneLabel,
        .fontSize = Style::fontSizeBody * scale,
        .controlHeight = Style::controlHeight * scale,
        .glyphSize = Style::fontSizeBody * scale,
        .width = 190.0F * scale,
    };
    return makeColorSpecSelect(
        std::move(options), [setOverride = ctx.setOverride, path](std::string value) { setOverride(path, value); },
        [configService = ctx.configService, clearOverride = ctx.clearOverride, requestRebuild = ctx.requestRebuild,
         path] {
          if (configService != nullptr && configService->hasOverride(path)) {
            clearOverride(path);
          } else {
            requestRebuild();
          }
        }
    );
  }

  std::unique_ptr<Flex> SettingsControlFactory::makeCollectionBlock(
      const SettingEntry& entry, bool overridden, bool reserveTitleHeight, bool titleMaxTwoLines, bool fillWidth,
      bool flexGrow, bool compactTitleDescription
  ) {
    const float scale = m_scale;
    ui::FlexProps blockProps{
        .align = FlexAlign::Stretch,
        .paddingV = Style::spaceXs * scale,
        .paddingH = 0.0F,
        .fillWidth = fillWidth ? std::optional<bool>{true} : std::nullopt,
        .flexGrow = flexGrow ? std::optional<float>{1.0F} : std::nullopt,
    };
    if (!compactTitleDescription) {
      blockProps.gap = Style::spaceXs * scale;
    }
    auto block = ui::column(blockProps);

    auto titleRow = ui::row({
        .align = FlexAlign::Center,
        .gap = Style::spaceSm * scale,
        .minHeight = reserveTitleHeight ? std::optional<float>{Style::controlHeightSm * scale} : std::nullopt,
        .fillWidth = compactTitleDescription ? std::optional<bool>{true} : std::nullopt,
    });
    titleRow->addChild(
        ui::label({
            .text = entry.title,
            .fontSize = Style::fontSizeBody * scale,
            .fontWeight = FontWeight::Bold,
            .color = colorSpecFromRole(ColorRole::OnSurface),
            .maxLines = titleMaxTwoLines ? std::optional<int>{2} : std::nullopt,
        })
    );

    std::unique_ptr<Flex> overrideActions;
    if (overridden && !compactTitleDescription) {
      overrideActions = makeOverrideResetActions(entry.path);
    }

    ui::FlexProps copyProps{.align = FlexAlign::Start, .fillWidth = true};
    if (!compactTitleDescription) {
      copyProps.gap = Style::spaceXs * scale;
      copyProps.flexGrow = 1.0F;
    }
    auto copy = ui::column(copyProps);
    copy->addChild(std::move(titleRow));
    if (!entry.subtitle.empty()) {
      auto subtitle = makeSettingSubtitleLabel(entry.subtitle, scale);
      if (compactTitleDescription) {
        subtitle->setFlexGrow(1.0F);
      }
      copy->addChild(std::move(subtitle));
    }

    if (!compactTitleDescription && overrideActions != nullptr) {
      auto header = ui::row({.align = FlexAlign::Start, .gap = Style::spaceSm * scale, .fillWidth = true});
      header->addChild(std::move(copy));
      header->addChild(std::move(overrideActions));
      block->addChild(std::move(header));
    } else {
      block->addChild(std::move(copy));
    }
    return block;
  }

  std::unique_ptr<ListEditor> SettingsControlFactory::makeListEditor(
      std::vector<std::string> items, std::vector<SelectOption> suggestedOptions, std::size_t maxItems,
      const ListChangedCallback& onChanged, const std::string& title, const std::vector<std::string>& path
  ) {
    auto listEditor = std::make_unique<ListEditor>();
    listEditor->setScale(m_scale);
    listEditor->setMaxItems(maxItems);
    listEditor->setAddPlaceholder(i18n::tr("settings.controls.list.add-entry-placeholder"));
    listEditor->setAddLabel(i18n::tr("settings.controls.list.add-entry"));
    listEditor->setDragTooltip(i18n::tr("settings.controls.list.drag"));

    std::vector<ListEditorOption> options;
    options.reserve(suggestedOptions.size());
    for (const auto& opt : suggestedOptions) {
      options.push_back(ListEditorOption{.value = opt.value, .label = opt.label, .icon = opt.icon});
    }
    const bool hasSuggestedOptions = !options.empty();
    listEditor->setSuggestedOptions(std::move(options));

    const auto binding = wireListEditor(*listEditor, std::move(items), onChanged);

    if (hasSuggestedOptions) {
      listEditor->setOnAddPickerRequested([openPopup = m_ctx.openSearchPickerPopup, list = binding.items,
                                           add = binding.add, suggestedOptions = std::move(suggestedOptions), title,
                                           path] {
        if (openPopup == nullptr) {
          return;
        }
        std::vector<SelectOption> pickerOptions;
        pickerOptions.reserve(suggestedOptions.size());
        for (const auto& opt : suggestedOptions) {
          if (!std::ranges::contains(*list, opt.value)) {
            pickerOptions.push_back(opt);
          }
        }
        if (pickerOptions.empty()) {
          return;
        }
        openPopup(
            SearchPickerOpenRequest{
                .title = title,
                .options = std::move(pickerOptions),
                .placeholder = i18n::tr("ui.controls.search-picker.placeholder"),
                .emptyText = i18n::tr("ui.controls.search-picker.empty"),
                .settingPath = path,
                .onSelect = add,
            }
        );
      });
    }

    return listEditor;
  }

  void SettingsControlFactory::makeListBlock(Flex& section, const SettingEntry& entry, const ListSetting& list) {
    const bool overridden = (m_ctx.configService != nullptr && m_ctx.configService->hasEffectiveOverride(entry.path));

    auto block = makeCollectionBlock(entry, overridden);
    block->addChild(makeListEditor(
        list.items, list.suggestedOptions, 0,
        [setOverride = m_ctx.setOverride, path = entry.path](const std::vector<std::string>& items) {
          setOverride(path, items);
        },
        entry.title, entry.path
    ));

    section.addChild(std::move(block));
  }

  void SettingsControlFactory::makeShortcutListBlock(
      Flex& section, const SettingEntry& entry, const ShortcutListSetting& shortcuts
  ) {
    const bool overridden = (m_ctx.configService != nullptr && m_ctx.configService->hasEffectiveOverride(entry.path));

    auto block = makeCollectionBlock(entry, overridden);

    std::vector<std::string> itemTypes;
    itemTypes.reserve(shortcuts.items.size());
    for (const auto& item : shortcuts.items) {
      itemTypes.push_back(item.type);
    }

    block->addChild(makeListEditor(
        std::move(itemTypes), shortcuts.suggestedOptions, shortcuts.maxItems,
        [setOverride = m_ctx.setOverride, path = entry.path](const std::vector<std::string>& items) {
          std::vector<ShortcutConfig> configs;
          configs.reserve(items.size());
          for (const auto& value : items) {
            configs.push_back(ShortcutConfig{value});
          }
          setOverride(path, configs);
        },
        entry.title, entry.path
    ));

    section.addChild(std::move(block));
  }

  void
  SettingsControlFactory::makeStringMapBlock(Flex& section, const SettingEntry& entry, const StringMapSetting& map) {
    auto& ctx = m_ctx;
    const float scale = m_scale;
    const bool overridden = (ctx.configService != nullptr && ctx.configService->hasEffectiveOverride(entry.path));

    auto block = makeCollectionBlock(entry, overridden);

    const auto setAndCommit = [setOverride = ctx.setOverride, clearOverride = ctx.clearOverride,
                               requestRebuild = ctx.requestRebuild,
                               path = entry.path](const std::string& key, const std::string& value) {
      auto entryPath = path;
      entryPath.push_back(key);
      if (value.empty()) {
        clearOverride(entryPath);
      } else {
        setOverride(entryPath, value);
      }
      if (requestRebuild) {
        requestRebuild();
      }
    };

    const auto removeAndCommit = [clearOverride = ctx.clearOverride, requestRebuild = ctx.requestRebuild,
                                  path = entry.path](const std::string& key) {
      auto entryPath = path;
      entryPath.push_back(key);
      clearOverride(entryPath);
      if (requestRebuild) {
        requestRebuild();
      }
    };

    std::unordered_set<std::string> suggestedSet(map.suggestedKeys.begin(), map.suggestedKeys.end());
    std::vector<std::string> suggested = map.suggestedKeys;
    std::ranges::sort(suggested);

    std::vector<std::string> customKeys;
    for (const auto& [key, value] : map.entries) {
      (void)value;
      if (!suggestedSet.contains(key)) {
        customKeys.push_back(key);
      }
    }
    std::ranges::sort(customKeys);

    const auto addSuggestedRow = [&](const std::string& key) {
      const auto valueIt = map.entries.find(key);
      const std::string value = valueIt != map.entries.end() ? valueIt->second : std::string{};
      auto row = ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm * scale, .fillWidth = true});
      row->addChild(
          ui::label({
              .text = key,
              .fontSize = Style::fontSizeBody * scale,
              .color = colorSpecFromRole(ColorRole::OnSurface),
              .flexGrow = 1.0F,
          })
      );
      row->addChild(
          ui::label({
              .text = "->",
              .fontSize = Style::fontSizeBody * scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          })
      );
      row->addChild(
          ui::input({
              .value = value,
              .placeholder = map.valuePlaceholder,
              .fontSize = Style::fontSizeBody * scale,
              .controlHeight = Style::controlHeight * scale,
              .horizontalPadding = Style::spaceSm * scale,
              .height = Style::controlHeight * scale,
              .flexGrow = 1.0F,
              .onSubmit = [setAndCommit, key](const std::string& newValue) { setAndCommit(key, newValue); },
              .submitOnFocusLoss = true,
          })
      );
      row->addChild(
          ui::button({
              // nullopt, not "": an empty glyph name resolves to the missing-glyph skull.
              .glyph = value.empty() ? std::nullopt : std::optional<std::string>{"close"},
              .fontSize = Style::fontSizeCaption * scale,
              .glyphSize = Style::fontSizeCaption * scale,
              .variant = ButtonVariant::Ghost,
              .minWidth = Style::controlHeight * scale,
              .minHeight = Style::controlHeight * scale,
              .onClick = [removeAndCommit, key, value] {
                if (!value.empty()) {
                  removeAndCommit(key);
                }
              },
          })
      );
      block->addChild(std::move(row));
    };

    const auto addCustomRow = [&](const std::string& key) {
      const std::string value = map.entries.at(key);
      auto row = ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm * scale, .fillWidth = true});
      row->addChild(
          ui::input({
              .value = key,
              .placeholder = map.keyPlaceholder,
              .fontSize = Style::fontSizeBody * scale,
              .controlHeight = Style::controlHeight * scale,
              .horizontalPadding = Style::spaceSm * scale,
              .height = Style::controlHeight * scale,
              .flexGrow = 1.0F,
              .onSubmit =
                  [removeAndCommit, setAndCommit, value, oldKey = key](const std::string& newKey) {
                    if (newKey.empty() || newKey == oldKey) {
                      return;
                    }
                    removeAndCommit(oldKey);
                    setAndCommit(newKey, value);
                  },
              .submitOnFocusLoss = true,
          })
      );
      row->addChild(
          ui::label({
              .text = "->",
              .fontSize = Style::fontSizeBody * scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          })
      );
      row->addChild(
          ui::input({
              .value = value,
              .placeholder = map.valuePlaceholder,
              .fontSize = Style::fontSizeBody * scale,
              .controlHeight = Style::controlHeight * scale,
              .horizontalPadding = Style::spaceSm * scale,
              .height = Style::controlHeight * scale,
              .flexGrow = 1.0F,
              .onSubmit = [setAndCommit, key](const std::string& newValue) { setAndCommit(key, newValue); },
              .submitOnFocusLoss = true,
          })
      );
      row->addChild(
          ui::button({
              .glyph = "close",
              .fontSize = Style::fontSizeCaption * scale,
              .glyphSize = Style::fontSizeCaption * scale,
              .variant = ButtonVariant::Ghost,
              .minWidth = Style::controlHeight * scale,
              .minHeight = Style::controlHeight * scale,
              .onClick = [removeAndCommit, key] { removeAndCommit(key); },
          })
      );
      block->addChild(std::move(row));
    };

    for (const auto& key : suggested) {
      addSuggestedRow(key);
    }
    for (const auto& key : customKeys) {
      addCustomRow(key);
    }

    auto addRow = ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm * scale, .fillWidth = true});
    Input* keyInput = nullptr;
    Input* valueInput = nullptr;
    addRow->addChild(
        ui::input({
            .out = &keyInput,
            .placeholder = map.keyPlaceholder,
            .fontSize = Style::fontSizeBody * scale,
            .controlHeight = Style::controlHeight * scale,
            .horizontalPadding = Style::spaceSm * scale,
            .height = Style::controlHeight * scale,
            .flexGrow = 1.0F,
        })
    );
    addRow->addChild(
        ui::label({
            .text = "->",
            .fontSize = Style::fontSizeBody * scale,
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
        })
    );
    addRow->addChild(
        ui::input({
            .out = &valueInput,
            .placeholder = map.valuePlaceholder,
            .fontSize = Style::fontSizeBody * scale,
            .controlHeight = Style::controlHeight * scale,
            .horizontalPadding = Style::spaceSm * scale,
            .height = Style::controlHeight * scale,
            .flexGrow = 1.0F,
        })
    );
    addRow->addChild(
        ui::button({
            .glyph = "add",
            .fontSize = Style::fontSizeCaption * scale,
            .glyphSize = Style::fontSizeCaption * scale,
            .variant = ButtonVariant::Ghost,
            .minWidth = Style::controlHeight * scale,
            .minHeight = Style::controlHeight * scale,
            .onClick = [keyInput, valueInput, setAndCommit] {
              if (keyInput == nullptr || valueInput == nullptr) {
                return;
              }
              const std::string key = keyInput->value();
              const std::string value = valueInput->value();
              if (!key.empty()) {
                setAndCommit(key, value);
              }
            },
        })
    );
    block->addChild(std::move(addRow));

    section.addChild(std::move(block));
  }

  void SettingsControlFactory::makeNiriBindsBlock(
      Flex& section, const SettingEntry& entry, const NiriBindsSetting& binds
  ) {
    auto& ctx = m_ctx;
    const float scale = m_scale;
    const bool overridden = (ctx.configService != nullptr && ctx.configService->hasEffectiveOverride(entry.path));

    auto block = makeCollectionBlock(entry, overridden);

    struct NiriBindRowData {
      std::string chord;
      std::string command;
    };
    std::vector<NiriBindRowData> rows;
    rows.reserve(binds.entries.size());
    for (const auto& [chord, command] : binds.entries) {
      rows.push_back({chord, command});
    }
    std::ranges::sort(rows, [](const NiriBindRowData& lhs, const NiriBindRowData& rhs) {
      const std::string left = normalizedNiriChordKey(lhs.chord);
      const std::string right = normalizedNiriChordKey(rhs.chord);
      return left != right ? left < right : lhs.chord < rhs.chord;
    });

    const auto appSnapshot = desktopEntriesSnapshot();
    std::vector<SelectOption> appOptions;
    std::unordered_map<std::string, std::string> appNameByExec;
    std::unordered_set<std::string> knownExecs;
    if (appSnapshot != nullptr) {
      appOptions.reserve(appSnapshot->size());
      for (const auto& app : *appSnapshot) {
        if (app.noDisplay || app.exec.empty()) {
          continue;
        }
        const std::string clean = stripExecFieldCodes(app.exec);
        if (clean.empty()) {
          continue;
        }
        appOptions.push_back(SelectOption{.value = clean, .label = app.name, .icon = app.icon});
        appNameByExec.emplace(StringUtils::toLower(clean), app.name);
        knownExecs.insert(StringUtils::toLower(clean));
        const std::size_t space = clean.find_first_of(" \t\"'");
        knownExecs.insert(StringUtils::toLower(clean.substr(0, space)));
      }
    }
    std::ranges::sort(appOptions, [](const SelectOption& lhs, const SelectOption& rhs) {
      return StringUtils::toLower(lhs.label) < StringUtils::toLower(rhs.label);
    });

    const auto appNameFor = [&appNameByExec](const std::string& command) {
      const auto it = appNameByExec.find(StringUtils::toLower(StringUtils::trim(command)));
      return it != appNameByExec.end() ? it->second : StringUtils::trim(command);
    };

    std::unordered_map<std::string, int> commandCounts;
    for (const auto& row : rows) {
      const std::string lowered = StringUtils::toLower(StringUtils::trim(row.command));
      if (!lowered.empty()) {
        ++commandCounts[lowered];
      }
    }

    const auto setAndCommit = [setOverride = ctx.setOverride, requestRebuild = ctx.requestRebuild,
                               path = entry.path](const std::string& key, const std::string& value) {
      auto entryPath = path;
      entryPath.push_back(key);
      setOverride(entryPath, value);
      if (requestRebuild) {
        requestRebuild();
      }
    };

    const auto removeAndCommit = [clearOverride = ctx.clearOverride, requestRebuild = ctx.requestRebuild,
                                  path = entry.path](const std::string& key) {
      auto entryPath = path;
      entryPath.push_back(key);
      clearOverride(entryPath);
      if (requestRebuild) {
        requestRebuild();
      }
    };

    const auto showError = [showStatus = ctx.showStatus](const std::string& message) {
      if (showStatus) {
        showStatus(message, true);
      }
    };

    const auto validateCommand =
        [rows, knownExecs](const std::string& selfChord, const std::string& rawCommand) -> std::optional<std::string> {
      const std::string command = StringUtils::trim(rawCommand);
      if (command.empty()) {
        return std::nullopt;
      }
      const std::string lowered = StringUtils::toLower(command);
      for (const auto& row : rows) {
        if (row.chord != selfChord && StringUtils::toLower(StringUtils::trim(row.command)) == lowered) {
          return i18n::tr("settings.errors.niri-duplicate-app", "chord", row.chord);
        }
      }
      const bool singleToken = command.find_first_of(" \t\"'") == std::string::npos;
      if (singleToken && !knownExecs.contains(lowered)) {
        return i18n::tr("settings.errors.niri-app-not-found");
      }
      return std::nullopt;
    };

    auto filterRows = std::make_shared<std::vector<Flex*>>();
    auto filterHaystacks = std::make_shared<std::vector<std::string>>();
    const auto applyFilter = [filterRows, filterHaystacks](const std::string& query) {
      const std::string needle = StringUtils::toLower(StringUtils::trim(query));
      for (std::size_t i = 0; i < filterRows->size() && i < filterHaystacks->size(); ++i) {
        (*filterRows)[i]->setVisible(needle.empty() || (*filterHaystacks)[i].contains(needle));
      }
    };

    {
      Input* searchPtr = nullptr;
      auto searchInput = ui::input({
          .out = &searchPtr,
          .placeholder = i18n::tr("settings.controls.niri-binds.search-placeholder"),
          .fontSize = Style::fontSizeBody * scale,
          .controlHeight = Style::controlHeight * scale,
          .horizontalPadding = Style::spaceSm * scale,
          .height = Style::controlHeight * scale,
          .flexGrow = 1.0F,
          .submitOnFocusLoss = true,
      });
      searchPtr->setOnChange([applyFilter](const std::string& text) { applyFilter(text); });
      searchPtr->setOnKeyEvent([searchPtr, applyFilter](std::uint32_t sym, std::uint32_t modifiers) {
        if (modifiers == 0) {
          return false;
        }
        const std::string chordText = niriChordToString(KeyChord{.sym = sym, .modifiers = modifiers});
        if (chordText.empty()) {
          return false;
        }
        searchPtr->setValue(chordText);
        applyFilter(chordText);
        return true;
      });
      block->addChild(std::move(searchInput));
    }

    auto list = ui::column({
        .align = FlexAlign::Stretch,
        .gap = Style::spaceMd * scale,
        .fillWidth = true,
    });

    for (const auto& rowData : rows) {
      const std::string& chordStr = rowData.chord;
      const std::string& command = rowData.command;
      const auto parsedChord = parseNiriChordSpec(chordStr);

      std::optional<NiriBindRowData> chordDuplicateOf;
      for (const auto& other : rows) {
        if (other.chord != chordStr && niriChordsEqual(chordStr, other.chord)) {
          chordDuplicateOf = other;
          break;
        }
      }
      const std::string loweredCommand = StringUtils::toLower(StringUtils::trim(command));
      const bool commandDuplicate = !loweredCommand.empty()
          && commandCounts.find(loweredCommand) != commandCounts.end()
          && commandCounts.at(loweredCommand) > 1;

      auto entryWrap = ui::column({
          .align = FlexAlign::Stretch,
          .gap = Style::spaceSm * scale,
          .fillWidth = true,
      });
      Flex* entryWrapPtr = entryWrap.get();
      filterRows->push_back(entryWrapPtr);
      filterHaystacks->push_back(
          StringUtils::toLower(chordStr + " " + command + " " + appNameFor(command))
      );

      auto row = ui::row({.align = FlexAlign::Center, .gap = Style::spaceMd * scale, .fillWidth = true});

      auto recorder = ui::keybindRecorder({
          .chord = parsedChord,
          .scale = scale,
          .unsetPlaceholder = parsedChord.has_value()
              ? i18n::tr("settings.controls.keybind.unset-placeholder")
              : chordStr,
          .recordingPlaceholder = i18n::tr("settings.controls.keybind.recording-placeholder"),
          .modifierPolicy = ModifierPolicy::Optional,
          .allowSuper = true,
          .width = 190.0F * scale,
          .onCommit =
              [rows, chordStr, command, setAndCommit, removeAndCommit, showError,
               requestRebuild = ctx.requestRebuild](KeyChord chord) {
                const std::string newChord = niriChordToString(chord);
                if (newChord.empty()) {
                  return;
                }
                for (const auto& other : rows) {
                  if (other.chord != chordStr && niriChordsEqual(newChord, other.chord)) {
                    showError(i18n::tr(
                        "settings.errors.niri-duplicate-chord", "command", other.command
                    ));
                    if (requestRebuild) {
                      requestRebuild();
                    }
                    return;
                  }
                }
                if (newChord != chordStr) {
                  removeAndCommit(chordStr);
                  setAndCommit(newChord, command);
                }
              },
          .configure =
              [duplicate = chordDuplicateOf.has_value()](KeybindRecorder& rec) {
                rec.setMinWidth(0.0F);
                rec.setFillWidth(true);
                rec.setClipChildren(true);
                rec.setInvalid(duplicate);
              },
      });
      row->addChild(std::move(recorder));

      row->addChild(
          ui::label({
              .text = "->",
              .fontSize = Style::fontSizeBody * scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          })
      );

      auto commandCell = ui::row({.align = FlexAlign::Center, .gap = Style::spaceXs * scale, .flexGrow = 1.0F});
      Input* commandPtr = nullptr;
      auto commandInput = ui::input({
          .out = &commandPtr,
          .value = command,
          .placeholder = i18n::tr("settings.schema.keybinds.niri.command-placeholder"),
          .fontSize = Style::fontSizeBody * scale,
          .controlHeight = Style::controlHeight * scale,
          .horizontalPadding = Style::spaceSm * scale,
          .height = Style::controlHeight * scale,
          .flexGrow = 1.0F,
          .submitOnFocusLoss = true,
      });
      if (commandDuplicate) {
        commandPtr->setInvalid(true);
      }
      commandPtr->setOnSubmit(
          [chordStr, setAndCommit, validateCommand, showError](const std::string& text) {
            if (const auto error = validateCommand(chordStr, text)) {
              showError(*error);
              return;
            }
            setAndCommit(chordStr, StringUtils::trim(text));
          }
      );
      commandPtr->setOnChange([commandPtr](const std::string& /*text*/) { commandPtr->setInvalid(false); });
      commandCell->addChild(std::move(commandInput));

      commandCell->addChild(
          ui::button({
              .glyph = "apps",
              .fontSize = Style::fontSizeBody * scale,
              .glyphSize = Style::fontSizeBody * scale,
              .variant = ButtonVariant::Ghost,
              .minWidth = Style::controlHeight * scale,
              .minHeight = Style::controlHeight * scale,
              .paddingV = Style::spaceXs * scale,
              .paddingH = Style::spaceSm * scale,
              .styleRadius = Style::radiusMd,
              .styleRadiusScale = scale,
              .onClick =
                  [openPopup = ctx.openSearchPickerPopup, appOptions, command, chordStr, entry,
                   setAndCommit, validateCommand, showError]() {
                    if (!openPopup) {
                      return;
                    }
                    openPopup(SearchPickerOpenRequest{
                        .title = entry.title,
                        .options = appOptions,
                        .selectedValue = command,
                        .placeholder = i18n::tr("settings.controls.niri-binds.search-placeholder"),
                        .emptyText = i18n::tr("settings.controls.niri-binds.search-placeholder"),
                        .settingPath = entry.path,
                        .onSelect =
                            [chordStr, setAndCommit, validateCommand, showError](const std::string& picked) {
                              if (const auto error = validateCommand(chordStr, picked)) {
                                showError(*error);
                                return;
                              }
                              setAndCommit(chordStr, StringUtils::trim(picked));
                            },
                    });
                  },
          })
      );
      row->addChild(std::move(commandCell));

      row->addChild(
          ui::button({
              .glyph = "close",
              .fontSize = Style::fontSizeCaption * scale,
              .glyphSize = Style::fontSizeCaption * scale,
              .variant = ButtonVariant::Ghost,
              .minWidth = Style::controlHeight * scale,
              .minHeight = Style::controlHeight * scale,
              .onClick = [removeAndCommit, chordStr] { removeAndCommit(chordStr); },
          })
      );
      entryWrap->addChild(std::move(row));

      if (chordDuplicateOf.has_value()) {
        entryWrap->addChild(makeLabel(
            i18n::tr(
                "settings.errors.niri-duplicate-chord", "command", appNameFor(chordDuplicateOf->command)
            ),
            Style::fontSizeCaption * scale, colorSpecFromRole(ColorRole::Error), FontWeight::Normal
        ));
      }
      if (commandDuplicate) {
        entryWrap->addChild(makeLabel(
            i18n::tr("settings.errors.niri-duplicate-app", "chord", chordStr),
            Style::fontSizeCaption * scale, colorSpecFromRole(ColorRole::Error), FontWeight::Normal
        ));
      }

      list->addChild(std::move(entryWrap));
    }

    block->addChild(std::move(list));

    {
      auto addRow = ui::row({.align = FlexAlign::Center, .gap = Style::spaceMd * scale, .fillWidth = true});
      auto addRecorder = ui::keybindRecorder({
          .scale = scale,
          .unsetPlaceholder = i18n::tr("settings.controls.niri-binds.capture-key"),
          .recordingPlaceholder = i18n::tr("settings.controls.keybind.recording-placeholder"),
          .modifierPolicy = ModifierPolicy::Optional,
          .allowSuper = true,
          .width = 190.0F * scale,
          .onCommit =
              [rows, setAndCommit, showError, requestRebuild = ctx.requestRebuild](KeyChord chord) {
                const std::string newChord = niriChordToString(chord);
                if (newChord.empty()) {
                  return;
                }
                for (const auto& other : rows) {
                  if (niriChordsEqual(newChord, other.chord)) {
                    showError(i18n::tr(
                        "settings.errors.niri-duplicate-chord", "command", other.command
                    ));
                    if (requestRebuild) {
                      requestRebuild();
                    }
                    return;
                  }
                }
                setAndCommit(newChord, "");
              },
          .configure = [](KeybindRecorder& recorder) {
            recorder.setMinWidth(0.0F);
            recorder.setFillWidth(true);
            recorder.setClipChildren(true);
          },
      });
      addRow->addChild(std::move(addRecorder));
      addRow->addChild(
          ui::label({
              .text = i18n::tr("settings.controls.niri-binds.add-command"),
              .fontSize = Style::fontSizeBody * scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .flexGrow = 1.0F,
          })
      );
      block->addChild(std::move(addRow));
    }

    if (overridden) {
      block->addChild(makeOverrideResetActions(entry.path));
    }

    section.addChild(std::move(block));
  }

  void SettingsControlFactory::makeControlCenterNavItemsBlock(
      Flex& section, const SettingEntry& entry, const ControlCenterNavItemsSetting& nav
  ) {
    auto& ctx = m_ctx;
    const float scale = m_scale;
    const bool overridden = (ctx.configService != nullptr && ctx.configService->hasEffectiveOverride(entry.path));
    auto block = makeCollectionBlock(entry, overridden);
    auto items = std::make_shared<std::vector<ControlCenterNavItemConfig>>(nav.items);

    const auto catalog = std::make_shared<const std::vector<ControlCenterPanel::TabInfo>>(
        ControlCenterPanel::tabCatalog()
    );
    const bool weatherAvailable = ctx.config.weather.enabled;
    const bool screenTimeAvailable = ctx.config.shell.screenTimeEnabled;
    const bool systemAvailable = ctx.config.system.monitor.enabled;
    const std::vector<std::string> hiddenTabs = ctx.config.controlCenter.hiddenTabs;

    auto featureAvailable = [weatherAvailable, screenTimeAvailable, systemAvailable](std::string_view key) {
      if (key == "weather") return weatherAvailable;
      if (key == "screen-time") return screenTimeAvailable;
      if (key == "system") return systemAvailable;
      return true;
    };
    auto tabLabel = [catalog](std::string_view key) -> std::string {
      for (const auto& tab : *catalog) {
        if (tab.key == key) return i18n::tr(tab.titleKey);
      }
      return std::string(key);
    };
    auto defaultGlyph = [catalog](std::string_view key) -> std::string {
      for (const auto& tab : *catalog) {
        if (tab.key == key) return std::string(tab.glyph);
      }
      return "apps";
    };

    auto sanitizeItems = [](std::vector<ControlCenterNavItemConfig>& list) {
      std::unordered_set<std::string> seen;
      std::erase_if(list, [&seen](const ControlCenterNavItemConfig& item) {
        if (item.id.empty()) return true;
        return !seen.insert(item.id).second;
      });
      if (list.empty()) return;
      auto homeIt = std::ranges::find(list, "home", &ControlCenterNavItemConfig::id);
      if (homeIt == list.end()) {
        ControlCenterNavItemConfig home;
        home.id = "home";
        home.glyph = "home";
        home.visible = true;
        list.insert(list.begin(), std::move(home));
      } else {
        homeIt->visible = true;
      }
    };
    sanitizeItems(*items);

    const bool seedMode = items->empty();

    auto commit = [ctx, entry, items, sanitizeItems]() {
      sanitizeItems(*items);
      ctx.setOverride(entry.path, *items);
      ctx.requestRebuild();
    };

    auto seedDefaults = [catalog, hiddenTabs, featureAvailable](std::vector<ControlCenterNavItemConfig>& list) {
      if (!list.empty()) return;
      for (const auto& tab : *catalog) {
        const std::string key(tab.key);
        if (key != "home" && std::ranges::contains(hiddenTabs, key)) continue;
        if (!featureAvailable(key)) continue;
        ControlCenterNavItemConfig item;
        item.id = key;
        item.glyph = std::string(tab.glyph);
        item.visible = true;
        list.push_back(std::move(item));
      }
    };

    auto commitAdd = [ctx, entry, items, hiddenTabs, sanitizeItems](const std::string& addedId) {
      sanitizeItems(*items);
      std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>> overrides;
      overrides.emplace_back(entry.path, *items);
      if (std::ranges::contains(hiddenTabs, addedId)) {
        auto nextHidden = hiddenTabs;
        std::erase(nextHidden, addedId);
        overrides.emplace_back(std::vector<std::string>{"control_center", "hidden_tabs"}, std::move(nextHidden));
      }
      if (ctx.setOverrides != nullptr) {
        ctx.setOverrides(std::move(overrides));
      } else {
        ctx.setOverride(entry.path, *items);
      }
      ctx.requestRebuild();
    };

    auto willSeed = [seedMode, hiddenTabs, featureAvailable](std::string_view key) {
      if (!seedMode) return false;
      if (key != "home" && std::ranges::contains(hiddenTabs, std::string(key))) return false;
      return featureAvailable(key);
    };

    auto makeAddOptions = [items, catalog, hiddenTabs, featureAvailable, willSeed]() {
      std::vector<SelectOption> options;
      options.reserve(catalog->size());
      for (const auto& tab : *catalog) {
        const std::string key(tab.key);
        const auto used = std::ranges::find(*items, key, &ControlCenterNavItemConfig::id);
        const bool isUsed = used != items->end();
        const bool isSeeded = !isUsed && willSeed(key);
        bool enabled = true;
        std::string description;
        if (key == "home") {
          enabled = false;
          description = i18n::tr("settings.controls.control-center-nav.home-locked");
        } else if (isUsed) {
          enabled = false;
          description = used->visible ? i18n::tr("settings.controls.control-center-nav.already-added")
                                      : i18n::tr("settings.controls.control-center-nav.already-added-hidden");
        } else if (isSeeded) {
          enabled = false;
          description = i18n::tr("settings.controls.control-center-nav.seed-already");
        } else if (std::ranges::contains(hiddenTabs, key)) {
          description = i18n::tr("settings.controls.control-center-nav.hidden-will-enable");
        } else if (!featureAvailable(key)) {
          description = i18n::tr("settings.controls.control-center-nav.unavailable-warning");
        }
        options.push_back(
            SelectOption{
                .value = key,
                .label = i18n::tr(tab.titleKey),
                .description = std::move(description),
                .icon = std::string(tab.glyph),
                .enabled = enabled,
            }
        );
      }
      return options;
    };

    const auto addOptions = makeAddOptions();
    const bool hasAddableOption =
        std::ranges::any_of(addOptions, [](const SelectOption& option) { return option.enabled; });
    const bool addEnabled = seedMode || hasAddableOption;

    const std::string chooseIconText = i18n::tr("settings.controls.control-center-nav.icon");
    const std::string chooseIconTitle = i18n::tr("settings.controls.control-center-nav.choose-icon");
    const std::string chooseTabText = i18n::tr(
        seedMode ? "settings.controls.control-center-nav.seed-pick-extra"
                 : "settings.controls.control-center-nav.choose-tab"
    );
    const std::string confirmText = i18n::tr(
        seedMode ? "settings.controls.control-center-nav.seed-confirm"
                 : "settings.controls.control-center-nav.confirm"
    );

    struct DraftState {
      std::string id;
      std::string glyph;
      bool glyphCustom = false;
      Flex* card = nullptr;
      Button* tabButton = nullptr;
      Button* iconButton = nullptr;
      Input* labelInput = nullptr;
      Button* confirmButton = nullptr;
      Label* hint = nullptr;
    };
    auto draft = std::make_shared<DraftState>();

    auto resetDraft = [draft, chooseTabText, chooseIconText, confirmText, seedMode]() {
      draft->id.clear();
      draft->glyph.clear();
      draft->glyphCustom = false;
      if (draft->card != nullptr) draft->card->setVisible(false);
      if (draft->tabButton != nullptr) {
        draft->tabButton->setText(chooseTabText);
        draft->tabButton->setGlyph("search");
      }
      if (draft->iconButton != nullptr) {
        draft->iconButton->setText(chooseIconText);
        draft->iconButton->setGlyph("apps");
      }
      if (draft->labelInput != nullptr) draft->labelInput->setValue("");
      if (draft->confirmButton != nullptr) {
        draft->confirmButton->setText(confirmText);
        draft->confirmButton->setEnabled(seedMode);
      }
      if (draft->hint != nullptr) draft->hint->setVisible(false);
    };

    auto addDraftItem = [items, draft, seedMode, seedDefaults, commit, commitAdd, defaultGlyph]() {
      const std::string label =
          draft->labelInput != nullptr ? StringUtils::trim(draft->labelInput->value()) : std::string{};
      if (seedMode) {
        seedDefaults(*items);
        if (!draft->id.empty()) {
          const bool already = std::ranges::any_of(*items, [&](const ControlCenterNavItemConfig& item) {
            return item.id == draft->id;
          });
          if (!already) {
            ControlCenterNavItemConfig item;
            item.id = draft->id;
            item.glyph = draft->glyph.empty() ? defaultGlyph(draft->id) : draft->glyph;
            item.label = label;
            item.visible = true;
            items->push_back(std::move(item));
            commitAdd(draft->id);
            return;
          }
        }
        commit();
        return;
      }
      if (draft->id.empty()) return;
      const bool already = std::ranges::any_of(*items, [&](const ControlCenterNavItemConfig& item) {
        return item.id == draft->id;
      });
      if (already) {
        if (draft->hint != nullptr) {
          draft->hint->setText(i18n::tr("settings.controls.control-center-nav.duplicate"));
          draft->hint->setVisible(true);
        }
        return;
      }
      ControlCenterNavItemConfig item;
      item.id = draft->id;
      item.glyph = draft->glyph.empty() ? defaultGlyph(draft->id) : draft->glyph;
      item.label = label;
      item.visible = true;
      items->push_back(std::move(item));
      commitAdd(draft->id);
    };

    auto openTabPicker = [ctx, draft, addOptions, catalog]() {
      if (ctx.openSearchPickerPopup == nullptr) return;
      ctx.openSearchPickerPopup(
          SearchPickerOpenRequest{
              .title = i18n::tr("settings.controls.control-center-nav.choose-tab"),
              .options = addOptions,
              .placeholder = i18n::tr("settings.controls.control-center-nav.search-tab"),
              .emptyText = i18n::tr("settings.controls.control-center-nav.none-available"),
              .onSelect = [draft, catalog](const std::string& value) {
                const auto tabIt = std::ranges::find_if(*catalog, [&](const ControlCenterPanel::TabInfo& tab) {
                  return tab.key == std::string_view(value);
                });
                if (tabIt == catalog->end()) return;
                draft->id = value;
                if (!draft->glyphCustom) {
                  draft->glyph = std::string(tabIt->glyph);
                  if (draft->iconButton != nullptr) {
                    draft->iconButton->setText(draft->glyph);
                    draft->iconButton->setGlyph(draft->glyph);
                  }
                }
                if (draft->tabButton != nullptr) {
                  draft->tabButton->setText(i18n::tr(tabIt->titleKey));
                  draft->tabButton->setGlyph(tabIt->glyph);
                }
                if (draft->confirmButton != nullptr) draft->confirmButton->setEnabled(true);
                if (draft->hint != nullptr) draft->hint->setVisible(false);
              },
          }
      );
    };

    for (std::size_t i = 0; i < items->size(); ++i) {
      auto row = ui::column({.align = FlexAlign::Stretch, .gap = Style::spaceXs * scale, .fillWidth = true});
      auto top = ui::row({.align = FlexAlign::Center, .gap = Style::spaceXs * scale, .fillWidth = true});
      const std::string currentId = (*items)[i].id;
      const bool isHome = currentId == "home";
      top->addChild(makeLabel(tabLabel(currentId.empty() ? "item" : currentId),
                              Style::fontSizeCaption * scale, colorSpecFromRole(ColorRole::OnSurfaceVariant), FontWeight::Bold));
      { auto sp = ui::spacer(); sp->setFlexGrow(1.0F); top->addChild(std::move(sp)); }
      auto mkBtn = [&](const char* glyph, std::function<void()> onClick) {
        top->addChild(ui::button({.glyph = glyph, .fontSize = Style::fontSizeCaption * scale, .glyphSize = Style::fontSizeCaption * scale,
                                  .variant = ButtonVariant::Ghost, .minWidth = Style::controlHeightSm * scale,
                                  .minHeight = Style::controlHeightSm * scale, .onClick = std::move(onClick)}));
      };
      mkBtn("arrow-up", [items, i, commit] { if (i > 0) { std::swap((*items)[i - 1], (*items)[i]); commit(); } });
      mkBtn("arrow-down", [items, i, commit] { if (i + 1 < items->size()) { std::swap((*items)[i], (*items)[i + 1]); commit(); } });
      if (!isHome) {
        mkBtn("trash", [items, i, commit] { items->erase(items->begin() + static_cast<std::ptrdiff_t>(i)); commit(); });
      }
      row->addChild(std::move(top));

      auto fields = ui::row({.align = FlexAlign::Center, .gap = Style::spaceXs * scale, .fillWidth = true});

      std::vector<SelectOption> idOptions;
      std::size_t selectedId = 0;
      bool foundSelected = false;
      for (const auto& tab : *catalog) {
        const bool usedByOther = std::ranges::any_of(*items, [&](const ControlCenterNavItemConfig& it) {
          return &it != &(*items)[i] && it.id == tab.key;
        });
        if (usedByOther) {
          continue;
        }
        if (std::string(tab.key) == currentId) {
          selectedId = idOptions.size();
          foundSelected = true;
        }
        idOptions.push_back(SelectOption{.value = std::string(tab.key), .label = i18n::tr(tab.titleKey), .icon = std::string(tab.glyph)});
      }
      if (!foundSelected && !currentId.empty()) {
        idOptions.insert(idOptions.begin(), SelectOption{.value = currentId, .label = tabLabel(currentId), .icon = defaultGlyph(currentId)});
        selectedId = 0;
      }
      auto idSelect = ui::select({
          .options = [&] { std::vector<std::string> labels; labels.reserve(idOptions.size()); for (const auto& o : idOptions) labels.push_back(o.label); return labels; }(),
          .selectedIndex = idOptions.empty() ? std::nullopt : std::optional<std::size_t>(selectedId),
          .placeholder = i18n::tr("settings.controls.control-center-nav.tab"),
          .fontSize = Style::fontSizeBody * scale,
          .controlHeight = Style::controlHeightSm * scale,
          .enabled = !isHome,
          .width = 150.0F * scale,
          .height = Style::controlHeightSm * scale,
          .onSelectionChanged = [items, i, idOptions, commit, defaultGlyph](std::size_t index, std::string_view) {
            if (index >= idOptions.size()) return;
            auto& item = (*items)[i];
            const std::string previousDefault = defaultGlyph(item.id);
            const bool glyphWasDefault = item.glyph.empty() || item.glyph == previousDefault;
            item.id = idOptions[index].value;
            if (glyphWasDefault) item.glyph = defaultGlyph(item.id);
            commit();
          },
      });
      fields->addChild(std::move(idSelect));

      const std::string currentGlyph = (*items)[i].glyph.empty() ? defaultGlyph(currentId) : (*items)[i].glyph;
      Button* glyphPickBtnPtr = nullptr;
      auto glyphPickBtn = ui::button({
          .out = &glyphPickBtnPtr,
          .text = currentGlyph,
          .glyph = currentGlyph,
          .glyphSize = Style::fontSizeBody * scale,
          .controlHeight = Style::controlHeightSm * scale,
          .contentAlign = ButtonContentAlign::Start,
          .variant = ButtonVariant::Default,
          .tooltip = chooseIconTitle,
          .minWidth = 120.0F * scale,
          .maxWidth = 200.0F * scale,
          .paddingH = Style::spaceSm * scale,
          .gap = Style::spaceXs * scale,
          .styleRadius = Style::radiusSm,
          .styleRadiusScale = scale,
      });
      glyphPickBtn->setOnClick([items, i, glyphPickBtnPtr, commit, defaultGlyph, chooseIconTitle] {
        GlyphPickerDialogOptions options;
        options.title = chooseIconTitle;
        const std::string initial = (*items)[i].glyph.empty() ? defaultGlyph((*items)[i].id) : (*items)[i].glyph;
        options.initialGlyph = initial;
        (void)GlyphPickerDialog::open(std::move(options), [items, i, glyphPickBtnPtr, commit](std::optional<GlyphPickerResult> result) {
          if (!result.has_value()) {
            return;
          }
          (*items)[i].glyph = result->name;
          glyphPickBtnPtr->setText(result->name);
          glyphPickBtnPtr->setGlyph(result->name);
          commit();
        });
      });
      fields->addChild(std::move(glyphPickBtn));

      auto labelIn = ui::input({.placeholder = i18n::tr("settings.controls.control-center-nav.label-placeholder"),
                                .fontSize = Style::fontSizeBody * scale,
                                .controlHeight = Style::controlHeightSm * scale, .horizontalPadding = Style::spaceSm * scale,
                                .height = Style::controlHeightSm * scale, .flexGrow = 1.0F});
      labelIn->setValue((*items)[i].label);
      Input* labelPtr = labelIn.get();
      auto commitLabel = [items, i, labelPtr, commit]() {
        const std::string next = StringUtils::trim(labelPtr->value());
        auto& stored = (*items)[i].label;
        if (next == stored) return;
        stored = next;
        commit();
      };
      labelIn->setOnSubmit([commitLabel](const std::string&) { commitLabel(); });
      labelIn->setOnFocusLoss(commitLabel);
      fields->addChild(std::move(labelIn));

      if (isHome) {
        fields->addChild(ui::toggle({.checked = true, .enabled = false, .scale = scale}));
      } else {
        fields->addChild(ui::toggle({.checked = (*items)[i].visible, .scale = scale,
                                     .onChange = [items, i, commit](bool v) { (*items)[i].visible = v; commit(); }}));
      }
      row->addChild(std::move(fields));
      block->addChild(std::move(row));
    }

    auto showDraft = [ctx, draft, seedMode]() {
      if (draft->card == nullptr) return;
      draft->card->setVisible(true);
      if (draft->hint != nullptr) draft->hint->setVisible(false);
      if (seedMode) {
        if (ctx.focusArea != nullptr && draft->confirmButton != nullptr) {
          ctx.focusArea(draft->confirmButton->inputArea());
        }
      }
    };

    auto addButton = ui::button({
        .text = i18n::tr(seedMode ? "settings.controls.control-center-nav.seed-action"
                                  : "settings.controls.control-center-nav.add"),
        .glyph = seedMode ? "list" : "add",
        .fontSize = Style::fontSizeCaption * scale,
        .enabled = addEnabled,
        .variant = ButtonVariant::Default,
        .tooltip = seedMode ? i18n::tr("settings.controls.control-center-nav.seed-action-tooltip")
                            : (addEnabled ? std::string{} : i18n::tr("settings.controls.control-center-nav.none-available")),
        .minHeight = Style::controlHeightSm * scale,
        .onClick = [showDraft, openTabPicker, seedMode]() {
          showDraft();
          if (!seedMode) openTabPicker();
        },
    });
    block->addChild(std::move(addButton));

    auto draftCard = ui::column({
        .out = &draft->card,
        .align = FlexAlign::Stretch,
        .gap = Style::spaceXs * scale,
        .paddingV = Style::spaceXs * scale,
        .paddingH = Style::spaceSm * scale,
        .fill = colorSpecFromRole(ColorRole::SurfaceContainer),
        .radius = Style::radiusSm * scale,
        .visible = false,
    });
    draftCard->addChild(makeLabel(
        i18n::tr(seedMode ? "settings.controls.control-center-nav.seed-title"
                          : "settings.controls.control-center-nav.add-title"),
        Style::fontSizeCaption * scale, colorSpecFromRole(ColorRole::OnSurfaceVariant), FontWeight::Bold
    ));
    if (seedMode) {
      draftCard->addChild(makeLabel(
          i18n::tr("settings.controls.control-center-nav.seed-hint"),
          Style::fontSizeCaption * scale, colorSpecFromRole(ColorRole::OnSurfaceVariant)
      ));
    }

    auto draftFields = ui::row({.align = FlexAlign::Center, .gap = Style::spaceXs * scale, .fillWidth = true});
    auto draftTabButton = ui::button({
        .out = &draft->tabButton,
        .text = chooseTabText,
        .glyph = "search",
        .fontSize = Style::fontSizeBody * scale,
        .contentAlign = ButtonContentAlign::Start,
        .variant = ButtonVariant::Default,
        .minHeight = Style::controlHeightSm * scale,
        .paddingH = Style::spaceSm * scale,
        .gap = Style::spaceXs * scale,
        .flexGrow = 1.2F,
        .onClick = openTabPicker,
    });
    draftFields->addChild(std::move(draftTabButton));

    auto draftIconButton = ui::button({
        .out = &draft->iconButton,
        .text = chooseIconText,
        .glyph = "apps",
        .glyphSize = Style::fontSizeBody * scale,
        .controlHeight = Style::controlHeightSm * scale,
        .variant = ButtonVariant::Default,
        .minWidth = 120.0F * scale,
        .maxWidth = 180.0F * scale,
        .paddingH = Style::spaceSm * scale,
        .gap = Style::spaceXs * scale,
        .onClick = [draft, chooseIconTitle] {
          GlyphPickerDialogOptions options;
          options.title = chooseIconTitle;
          options.initialGlyph = draft->glyph.empty() ? "apps" : draft->glyph;
          (void)GlyphPickerDialog::open(std::move(options), [draft](std::optional<GlyphPickerResult> result) {
            if (!result.has_value()) return;
            draft->glyph = result->name;
            draft->glyphCustom = true;
            if (draft->iconButton != nullptr) {
              draft->iconButton->setText(draft->glyph);
              draft->iconButton->setGlyph(draft->glyph);
            }
          });
        },
    });
    draftFields->addChild(std::move(draftIconButton));

    auto draftLabelInput = ui::input({
        .out = &draft->labelInput,
        .placeholder = i18n::tr("settings.controls.control-center-nav.label-placeholder"),
        .fontSize = Style::fontSizeBody * scale,
        .controlHeight = Style::controlHeightSm * scale,
        .horizontalPadding = Style::spaceSm * scale,
        .height = Style::controlHeightSm * scale,
        .flexGrow = 1.0F,
    });
    draftFields->addChild(std::move(draftLabelInput));

    draftFields->addChild(ui::button({
        .out = &draft->confirmButton,
        .text = confirmText,
        .glyph = "check",
        .fontSize = Style::fontSizeCaption * scale,
        .enabled = seedMode,
        .variant = ButtonVariant::Primary,
        .minHeight = Style::controlHeightSm * scale,
        .onClick = addDraftItem,
    }));
    draftFields->addChild(ui::button({
        .text = i18n::tr("common.actions.cancel"),
        .fontSize = Style::fontSizeCaption * scale,
        .variant = ButtonVariant::Ghost,
        .minHeight = Style::controlHeightSm * scale,
        .onClick = resetDraft,
    }));
    draftCard->addChild(std::move(draftFields));

    draftCard->addChild(ui::label({
        .out = &draft->hint,
        .text = "",
        .fontSize = Style::fontSizeCaption * scale,
        .color = colorSpecFromRole(ColorRole::Error),
        .maxLines = 2,
        .visible = false,
    }));
    block->addChild(std::move(draftCard));
    section.addChild(std::move(block));
  }

} // namespace settings
