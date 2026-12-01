#include "shell/bar/widgets/text_widget_definition.h"

const aurora::bar::WidgetDefinition<TextWidget::Options>& textWidgetDefinition() {
  using aurora::bar::field;
  using Options = TextWidget::Options;

  static const aurora::bar::WidgetDefinition<Options> definition{
      .type = "text",
      .fields = {
          field<&Options::text>({
              .key = "text",
          }),
      },
  };
  return definition;
}
