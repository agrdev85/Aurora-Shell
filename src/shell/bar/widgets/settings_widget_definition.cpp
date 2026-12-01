#include "shell/bar/widgets/settings_widget_definition.h"

#include "shell/bar/glyph_button_definition.h"

const aurora::bar::WidgetDefinition<SettingsWidget::Options>& settingsWidgetDefinition() {
  using Options = SettingsWidget::Options;

  static const aurora::bar::WidgetDefinition<Options> definition{
      .type = "settings",
      .fields = aurora::bar::glyphButtonFields<Options>(),
      .glyph = [](const Options& options) { return options.glyph; },
  };
  return definition;
}
