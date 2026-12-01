#include "shell/bar/widgets/clock_widget_definition.h"

const aurora::bar::WidgetDefinition<ClockWidget::Options>& clockWidgetDefinition() {
  using aurora::bar::field;
  using Options = ClockWidget::Options;

  static const settings::WidgetSettingVisibility customFormatOnly{"display_preset", {"custom"}};

  static const aurora::bar::WidgetDefinition<Options> definition{
      .type = "clock",
      .fields = {
          field<&Options::displayPreset>({
              .key = "display_preset",
              .choices =
                  {
                      {
                          .value = ClockDisplayPreset::Hour24,
                          .configValue = "24h",
                          .labelKey = "settings.widgets.options.clock-24h",
                      },
                      {
                          .value = ClockDisplayPreset::Hour12,
                          .configValue = "12h",
                          .labelKey = "settings.widgets.options.clock-12h",
                      },
                      {
                          .value = ClockDisplayPreset::Custom,
                          .configValue = "custom",
                          .labelKey = "settings.widgets.options.clock-custom",
                      },
                  },
              .presentation = settings::WidgetSettingPresentation{.segmented = true},
          }),
          field<&Options::format>({
              .key = "format",
              .presentation =
                  settings::WidgetSettingPresentation{
                      .advanced = true,
                      .visibleWhen = customFormatOnly,
                  },
          }),
          field<&Options::verticalFormat>({
              .key = "vertical_format",
          }),
          field<&Options::tooltipFormat>({
              .key = "tooltip_format",
          }),
          field<&Options::timezone>({
              .key = "timezone",
          }),
      },
  };
  return definition;
}
