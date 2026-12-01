#pragma once

#include "shell/bar/widget.h"

#include <cstdint>
#include <ctime>
#include <string>

class Label;
struct wl_output;

enum class ClockDisplayPreset : std::uint8_t { Custom, Hour24, Hour12 };

std::string formatClockPresetText(ClockDisplayPreset preset, const std::tm& tm);

class ClockWidget : public Widget {
public:
  struct Options {
    ClockDisplayPreset displayPreset = ClockDisplayPreset::Custom;
    std::string format = "{:%H:%M}";
    std::string verticalFormat;
    std::string tooltipFormat;
    std::string timezone;
  };

  ClockWidget(wl_output* output, Options options);

  void create() override;
  bool wantsSecondTicks() const override;

private:
  std::string formatTimeText() const;
  std::string formatTooltipText() const;
  void doLayout(Renderer& renderer, float containerWidth, float containerHeight) override;
  void doUpdate(Renderer& renderer) override;
  ClockDisplayPreset m_displayPreset;
  std::string m_format;
  std::string m_verticalFormat;
  std::string m_tooltipFormat;
  std::string m_timezone;
  // Classified once at construction: wantsSecondTicks() runs on every poll
  // preparation, and the formats never change after the widget is built.
  bool m_labelShowsSeconds = false;
  bool m_tooltipShowsSeconds = false;
  bool m_isVertical = false;
  Label* m_label = nullptr;
  Label* m_secondaryLabel = nullptr;
  std::string m_lastText;
  std::string m_lastPrimaryText;
  std::string m_lastSecondaryText;
  std::string m_lastTooltipText;
};
