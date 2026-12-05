#include "shell/settings/settings_page_view.h"

#include "shell/settings/settings_content_common.h"
#include "ui/builders.h"
#include "ui/controls/button.h"
#include "ui/controls/flex.h"
#include "ui/controls/glyph.h"
#include "ui/controls/label.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <utility>

namespace settings {

  void setupSettingsPageHeader(Flex& section, const SettingsPageHeaderProps& props) {
    const float scale = props.scale;

    auto titleColumn = ui::column({
        .align = FlexAlign::Start,
        .gap = Style::spaceXs * scale,
        .fillWidth = true,
    });

    auto titleRow = ui::row(
        {.align = FlexAlign::Center, .gap = Style::spaceSm * scale, .fillWidth = true},
        ui::glyph({
            .glyph = std::string(props.glyph),
            .glyphSize = Style::fontSizeHeader * scale,
            .color = colorSpecFromRole(ColorRole::Primary),
        }),
        makeLabel(
            std::string(props.title), Style::fontSizeHeader * scale, colorSpecFromRole(ColorRole::Primary),
            FontWeight::Bold
        )
    );
    titleColumn->addChild(std::move(titleRow));

    if (!props.description.empty()) {
      titleColumn->addChild(
          makeLabel(std::string(props.description), Style::fontSizeBody * scale, colorSpecFromRole(ColorRole::OnSurfaceVariant))
      );
    }

    if (props.pageTitleRow != nullptr && props.searchQuery.empty() && props.pageTitleRow->children().empty()) {
      props.pageTitleRow->addChild(std::move(titleColumn));
    } else {
      section.addChild(std::move(titleColumn));
    }
  }

  void setupSettingsPagePills(
      Flex& groupJumpRow, std::string_view searchQuery,
      const std::vector<GroupPillProps>& pills,
      std::unordered_map<std::string, Button*>* outPillByGroup
  ) {
    if (pills.empty() || !searchQuery.empty()) {
      return;
    }
    const float scale = 1.0F;
    for (const auto& pillProps : pills) {
      Button* pill = nullptr;
      groupJumpRow.addChild(
          ui::button({
              .out = &pill,
              .text = pillProps.label,
              .fontSize = Style::fontSizeCaption * scale,
              .variant = pillProps.active ? ButtonVariant::Primary : ButtonVariant::Default,
              .styleRadius = Style::radiusMd,
              .styleRadiusScale = scale,
              .onClick = pillProps.onClick,
          })
      );
      if (outPillByGroup != nullptr) {
        outPillByGroup->emplace(pillProps.id, pill);
      }
    }
  }

} // namespace settings
