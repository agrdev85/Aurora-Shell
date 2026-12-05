#include "shell/settings/settings_content_presets.h"

#include "config/config_service.h"
#include "config/preset_manager.h"
#include "config/toml.h"
#include "i18n/i18n.h"
#include "notification/notifications.h"
#include "shell/dialogs/file_dialog.h"
#include "shell/settings/effects_presets.h"
#include "shell/settings/settings_content_common.h"
#include "shell/settings/settings_page_view.h"
#include "system/process.h"
#include "ui/builders.h"
#include "ui/controls/button.h"
#include "ui/controls/flex.h"
#include "ui/controls/glyph.h"
#include "ui/controls/label.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace settings {
  namespace {

    using aurora::config::CredentialExportMode;
    using aurora::config::PresetManager;

    void clearPresetOverrides(ConfigService* configService, const std::filesystem::path& source) {
      if (configService == nullptr) {
        return;
      }
      bool changed = false;
      (void)configService->clearOverridesForPreset(source, &changed);
    }

    std::unique_ptr<Label> makeText(std::string_view text, float fontSize, ColorRole role, FontWeight weight) {
      return makeLabel(text, fontSize, colorSpecFromRole(role), weight);
    }

    void styleGlassCard(Flex& card, float scale) {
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

    std::unique_ptr<Button> actionButton(
        float scale, std::string text, std::string glyph, ButtonVariant variant, bool enabled,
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
          .onClick = std::move(onClick),
      });
    }

    void addCard(
        Flex& parent, float scale, std::string title, std::string subtitle, std::string meta,
        std::vector<std::unique_ptr<Button>> actions
    ) {
      auto text = ui::column({
          .align = FlexAlign::Stretch,
          .gap = Style::spaceXs * scale,
          .flexGrow = 1.0F,
      });
      text->addChild(
          makeText(title, Style::fontSizeTitle * scale, ColorRole::OnSurface, FontWeight::Bold)
      );
      if (!subtitle.empty()) {
        text->addChild(makeText(subtitle, Style::fontSizeCaption * scale, ColorRole::OnSurfaceVariant, FontWeight::Normal));
      }
      if (!meta.empty()) {
        text->addChild(makeText(meta, Style::fontSizeCaption * scale, ColorRole::Secondary, FontWeight::Normal));
      }

      auto row = ui::row({
          .align = FlexAlign::Center,
          .gap = Style::spaceMd * scale,
          .fillWidth = true,
      });
      row->addChild(std::move(text));

      if (!actions.empty()) {
        auto buttons = ui::row({
            .align = FlexAlign::Center,
            .gap = Style::spaceXs * scale,
        });
        for (auto& action : actions) {
          buttons->addChild(std::move(action));
        }
        row->addChild(std::move(buttons));
      }

      auto card = ui::column({
          .align = FlexAlign::Stretch,
          .gap = Style::spaceSm * scale,
          .fillWidth = true,
          .configure = [scale](Flex& container) { styleGlassCard(container, scale); },
      });
      card->addChild(std::move(row));
      parent.addChild(std::move(card));
    }

    struct ActivePreset {
      std::string name;
      bool bundle = false;
      std::filesystem::path bundleDir;
    };

    ActivePreset readActivePreset(const std::filesystem::path& configDir) {
      ActivePreset active;
      const auto path = PresetManager::presetPath(configDir);
      std::error_code ec;
      if (!std::filesystem::is_regular_file(path, ec)) {
        return active;
      }
      std::ifstream input(path, std::ios::binary);
      if (!input) {
        return active;
      }
      const std::string content((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
      const auto marker = content.find("presets/");
      if (marker != std::string::npos) {
        const auto nameStart = marker + std::string_view("presets/").size();
        const auto nameEnd = content.find('/', nameStart);
        if (nameEnd != std::string::npos && nameEnd > nameStart) {
          active.name = content.substr(nameStart, nameEnd - nameStart);
          active.bundle = true;
          active.bundleDir = PresetManager::libraryDir(configDir) / active.name;
          return active;
        }
      }
      try {
        const auto table = toml::parse(content);
        if (const auto* meta = table["aurora_preset"].as_table()) {
          active.name = (*meta)["name"].value_or<std::string>("");
          if (active.name.empty()) {
            active.name = (*meta)["id"].value_or<std::string>("");
          }
        }
      } catch (const toml::parse_error&) {
      }
      return active;
    }

    std::vector<std::string> sectionNames(const std::filesystem::path& presetFile) {
      std::vector<std::string> sections;
      try {
        const auto table = toml::parse_file(presetFile.string());
        if (const auto* include = table["include"].as_table()) {
          if (const auto* files = (*include)["files"].as_array()) {
            for (const auto& file : *files) {
              const auto value = file.value<std::string>();
              if (!value.has_value()) {
                continue;
              }
              const auto name = std::filesystem::path(*value).stem().string();
              if (!name.empty() && std::ranges::find(sections, name) == sections.end()) {
                sections.push_back(name);
              }
            }
          }
        } else {
          for (const auto& [key, value] : table) {
            const std::string name(key.str());
            if (name == "aurora_preset" || name == "include") {
              continue;
            }
            if (std::ranges::find(sections, name) == sections.end()) {
              sections.push_back(name);
            }
          }
        }
      } catch (const toml::parse_error&) {
      }
      std::ranges::sort(sections);
      return sections;
    }

    std::string joinSections(const std::vector<std::string>& sections) {
      std::string joined;
      for (const auto& section : sections) {
        if (!joined.empty()) {
          joined += ", ";
        }
        joined += section;
      }
      return joined;
    }

    std::string metadataLine(const aurora::config::PresetMetadata& meta) {
      std::string line;
      if (!meta.version.empty()) {
        line = std::format("v{}", meta.version);
      }
      if (!meta.author.empty()) {
        if (!line.empty()) {
          line += " · ";
        }
        line += meta.author;
      }
      return line;
    }


    void addLibraryTab(Flex& parent, SettingsPresetsContext& ctx) {
      const float scale = ctx.scale;
      const auto configDir = ctx.configDir;
      const auto stateDir = ctx.stateDir;
      const auto reload = ctx.reloadConfig;
      const auto rebuild = ctx.requestRebuild;

      auto toolbar = ui::row({
          .align = FlexAlign::Center,
          .gap = Style::spaceXs * scale,
          .fillWidth = true,
      });
      toolbar->addChild(
          ui::label({
              .text = i18n::tr("settings.presets.tabs.library"),
              .fontSize = Style::fontSizeBody * scale,
              .fontWeight = FontWeight::Bold,
              .color = colorSpecFromRole(ColorRole::OnSurface),
              .flexGrow = 1.0F,
          })
      );
      toolbar->addChild(actionButton(
          scale, i18n::tr("settings.presets.actions.save"), "device-floppy", ButtonVariant::Primary, true,
          [save = ctx.openSavePreset] {
            if (save) {
              save();
            }
          }
      ));
      toolbar->addChild(actionButton(
          scale, i18n::tr("settings.presets.actions.import"), "folder-open", ButtonVariant::Default, true,
          [configDir, configService = ctx.configService, reload] {
            FileDialogOptions options;
            options.mode = FileDialogMode::SelectFolder;
            options.title = i18n::tr("settings.presets.actions.import");
            (void)FileDialog::open(
                std::move(options),
                [configDir, configService, reload](std::optional<std::filesystem::path> picked) {
                  if (!picked.has_value()) {
                    return;
                  }
                  const auto result = PresetManager::importBundle(configDir, *picked);
                  if (!result.ok) {
                    notify::error("Aurora", i18n::tr("settings.presets.library.error"), result.message);
                    return;
                  }
                  clearPresetOverrides(configService, *picked);
                  notify::info("Aurora", i18n::tr("settings.presets.library.imported"), result.message);
                  if (reload) {
                    reload();
                  }
                }
            );
          }
      ));
      toolbar->addChild(actionButton(
          scale, i18n::tr("settings.presets.actions.import-file"), "file-upload", ButtonVariant::Default, true,
          [configDir, configService = ctx.configService, reload] {
            FileDialogOptions options;
            options.mode = FileDialogMode::Open;
            options.title = i18n::tr("settings.presets.actions.import-file");
            options.extensions = {".toml"};
            (void)FileDialog::open(
                std::move(options),
                [configDir, configService, reload](std::optional<std::filesystem::path> picked) {
                  if (!picked.has_value()) {
                    return;
                  }
                  const auto result = PresetManager::importPreset(configDir, *picked);
                  if (!result.ok) {
                    notify::error("Aurora", i18n::tr("settings.presets.library.error"), result.message);
                    return;
                  }
                  clearPresetOverrides(configService, *picked);
                  notify::info("Aurora", i18n::tr("settings.presets.library.imported"), result.message);
                  if (reload) {
                    reload();
                  }
                }
            );
          }
      ));
      toolbar->addChild(actionButton(
          scale, i18n::tr("settings.presets.actions.export"), "download", ButtonVariant::Default, true,
          [configDir, stateDir, reload] {
            FileDialogOptions options;
            options.mode = FileDialogMode::SelectFolder;
            options.title = i18n::tr("settings.presets.actions.export");
            options.startDirectory = configDir;
            (void)FileDialog::open(
                std::move(options),
                [configDir, stateDir, reload](std::optional<std::filesystem::path> picked) {
                  if (!picked.has_value()) {
                    return;
                  }
                  const auto result = PresetManager::exportBundle(
                      configDir, stateDir, *picked, {}, CredentialExportMode::Omit
                  );
                  if (!result.ok) {
                    notify::error("Aurora", i18n::tr("settings.presets.library.error"), result.message);
                    return;
                  }
                  notify::info("Aurora", i18n::tr("settings.presets.library.exported"), result.message);
                  if (reload) {
                    reload();
                  }
                }
            );
          }
      ));
      parent.addChild(std::move(toolbar));

      std::vector<aurora::config::PresetEntry> entries = PresetManager::listBundledPresets();
      const auto local = PresetManager::listBundles(configDir);
      entries.insert(entries.end(), local.begin(), local.end());

      if (entries.empty()) {
        parent.addChild(
            makeText(
                i18n::tr("settings.presets.library.empty"), Style::fontSizeBody * scale,
                ColorRole::OnSurfaceVariant, FontWeight::Normal
            )
        );
        return;
      }

      for (const auto& entry : entries) {
        const std::string display = entry.metadata.name.empty() ? entry.name : entry.metadata.name;
        const std::string description = entry.metadata.description.empty()
            ? i18n::tr("settings.presets.library.fallback-description")
            : entry.metadata.description;
        const auto path = entry.path;
        const auto sections = sectionNames(path);
        std::string meta = metadataLine(entry.metadata);
        if (!sections.empty()) {
          if (!meta.empty()) {
            meta += " · ";
          }
          meta += i18n::tr("settings.presets.library.sections", "sections", joinSections(sections));
        }

        std::vector<std::unique_ptr<Button>> actions;
        actions.push_back(actionButton(
            scale, i18n::tr("settings.presets.actions.preview"), "eye", ButtonVariant::Default, true,
            [configDir, path, display] {
              aurora::config::PresetPreview preview;
              const auto result = PresetManager::previewPreset(configDir, path, preview);
              if (!result.ok) {
                notify::error("Aurora", i18n::tr("settings.presets.library.error"), result.message);
                return;
              }
              const auto previewSections = sectionNames(path);
              const std::string body = i18n::tr(
                  "settings.presets.library.preview-body", "version", preview.metadata.version,
                  "schema", std::to_string(preview.schemaVersion), "sections", joinSections(previewSections)
              );
              notify::info(
                  "Aurora", i18n::tr("settings.presets.library.preview-title", "name", display), body
              );
            }
        ));
        actions.push_back(actionButton(
            scale, i18n::tr("settings.presets.actions.apply"), "palette", ButtonVariant::Primary, true,
            [configDir, configService = ctx.configService, path, display, reload] {
              const auto result = path.filename() == "preset.toml"
                  ? PresetManager::importBundle(configDir, path.parent_path())
                  : PresetManager::importPreset(configDir, path);
              if (!result.ok) {
                notify::error("Aurora", i18n::tr("settings.presets.library.error"), result.message);
                return;
              }
              clearPresetOverrides(configService, path);
              notify::info("Aurora", i18n::tr("settings.presets.library.applied"), display);
              if (reload) {
                reload();
              }
            }
        ));
        addCard(parent, scale, display, description, std::move(meta), std::move(actions));
      }
    }

    void addEffectsTab(Flex& parent, SettingsPresetsContext& ctx) {
      const float scale = ctx.scale;
      if (ctx.configService == nullptr) {
        parent.addChild(
            makeText(
                i18n::tr("settings.presets.effects.empty"), Style::fontSizeBody * scale, ColorRole::OnSurfaceVariant,
                FontWeight::Normal
            )
        );
        return;
      }

      auto toolbar = ui::row({
          .align = FlexAlign::Center,
          .gap = Style::spaceXs * scale,
          .fillWidth = true,
      });
      toolbar->addChild(
          ui::label({
              .text = i18n::tr("settings.presets.effects.description"),
              .fontSize = Style::fontSizeCaption * scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .maxLines = 0,
              .flexGrow = 1.0F,
          })
      );
      toolbar->addChild(actionButton(
          scale, i18n::tr("settings.presets.actions.save-effects"), "device-floppy", ButtonVariant::Primary, true,
          [save = ctx.openEffectSaveDialog] {
            if (save) {
              save();
            }
          }
      ));
      toolbar->addChild(actionButton(
          scale, i18n::tr("settings.presets.actions.rename-effects"), "edit", ButtonVariant::Default, true,
          [rename = ctx.openEffectRenameDialog] {
            if (rename) {
              rename();
            }
          }
      ));
      toolbar->addChild(actionButton(
          scale, i18n::tr("settings.presets.actions.delete-effects"), "trash", ButtonVariant::Destructive, true,
          [remove = ctx.openEffectDeleteDialog] {
            if (remove) {
              remove();
            }
          }
      ));
      toolbar->addChild(actionButton(
          scale, i18n::tr("settings.presets.actions.reset-effects"), "restore", ButtonVariant::Default, true,
          [reset = ctx.resetEffects] {
            if (reset) {
              reset();
            }
          }
      ));
      parent.addChild(std::move(toolbar));

      const auto presets = effects::loadEffectPresets(*ctx.configService);
      const std::string activeId = effects::effectivePresetId(*ctx.configService);
      for (const auto& preset : presets) {
        const bool active = preset.id == activeId;
        const std::string subtitle = preset.builtin
            ? i18n::tr("settings.presets.effects.builtin")
            : i18n::tr("settings.presets.effects.custom");
        std::vector<std::unique_ptr<Button>> actions;
        actions.push_back(actionButton(
            scale, i18n::tr("settings.presets.actions.apply"), "sparkles", ButtonVariant::Primary, !active,
            [service = ctx.configService, id = preset.id, rebuild = ctx.requestRebuild] {
              if (service == nullptr) {
                return;
              }
              if (!effects::applyEffectPreset(*service, id)) {
                notify::error("Aurora", i18n::tr("settings.presets.library.error"), id);
                return;
              }
              if (rebuild) {
                rebuild();
              }
            }
        ));
        addCard(
            parent, scale, preset.name, subtitle,
            active ? i18n::tr("settings.presets.effects.active") : std::string{}, std::move(actions)
        );
      }
    }

    void addThemesTab(Flex& parent, SettingsPresetsContext& ctx) {
      const float scale = ctx.scale;
      std::string active = i18n::tr("settings.presets.themes.unknown");
      if (ctx.config != nullptr) {
        if (!ctx.config->theme.builtinPalette.empty()) {
          active = ctx.config->theme.builtinPalette;
        } else if (!ctx.config->theme.communityPalette.empty()) {
          active = ctx.config->theme.communityPalette;
        } else if (!ctx.config->theme.customPalette.empty()) {
          active = ctx.config->theme.customPalette;
        }
      }

      auto card = ui::column({
          .align = FlexAlign::Stretch,
          .gap = Style::spaceSm * scale,
          .fillWidth = true,
          .configure = [scale](Flex& container) { styleGlassCard(container, scale); },
      });
      card->addChild(
          makeText(
              i18n::tr("settings.presets.themes.active", "name", active), Style::fontSizeBody * scale,
              ColorRole::OnSurface, FontWeight::Bold
          )
      );
      card->addChild(
          makeText(
              i18n::tr("settings.presets.themes.description"), Style::fontSizeCaption * scale,
              ColorRole::OnSurfaceVariant, FontWeight::Normal
          )
      );
      auto actions = ui::row({
          .align = FlexAlign::Center,
          .gap = Style::spaceXs * scale,
      });
      actions->addChild(actionButton(
          scale, i18n::tr("settings.presets.themes.export"), "download", ButtonVariant::Primary, true,
          [exportDialog = ctx.openThemeExportDialog] {
            if (exportDialog) {
              exportDialog();
            }
          }
      ));
      actions->addChild(actionButton(
          scale, i18n::tr("settings.presets.themes.import"), "file-upload", ButtonVariant::Default, true,
          [importDialog = ctx.openThemeImportDialog] {
            if (importDialog) {
              importDialog();
            }
          }
      ));
      card->addChild(std::move(actions));
      parent.addChild(std::move(card));
    }

    void addBarsTab(Flex& parent, SettingsPresetsContext& ctx) {
      const float scale = ctx.scale;
      const auto select = ctx.selectSection;
      if (ctx.config == nullptr || ctx.config->bars.empty()) {
        parent.addChild(
            makeText(
                i18n::tr("settings.presets.bars.empty"), Style::fontSizeBody * scale, ColorRole::OnSurfaceVariant,
                FontWeight::Normal
            )
        );
        return;
      }

      parent.addChild(
          makeText(
              i18n::tr("settings.presets.bars.description"), Style::fontSizeCaption * scale,
              ColorRole::OnSurfaceVariant, FontWeight::Normal
          )
      );

      for (const auto& bar : ctx.config->bars) {
        const std::string subtitle = i18n::tr(
            "settings.presets.bars.entry", "position", bar.position,
            "state", bar.enabled ? i18n::tr("settings.presets.bars.enabled")
                                 : i18n::tr("settings.presets.bars.disabled")
        );
        std::vector<std::unique_ptr<Button>> actions;
        actions.push_back(actionButton(
            scale, i18n::tr("settings.presets.actions.manage"), "adjustments", ButtonVariant::Primary, true,
            [select] {
              if (select) {
                select("panels");
              }
            }
        ));
        addCard(parent, scale, bar.name, subtitle, "", std::move(actions));
      }
    }

    void addBackupsTab(Flex& parent, SettingsPresetsContext& ctx) {
      const float scale = ctx.scale;
      const auto configDir = ctx.configDir;
      const auto stateDir = ctx.stateDir;
      const auto backupDir = configDir / "backups" / "manual";

      std::size_t count = 0;
      std::error_code ec;
      if (std::filesystem::is_directory(backupDir, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(backupDir, ec)) {
          if (ec || !entry.is_regular_file(ec)) {
            continue;
          }
          const auto extension = entry.path().extension().string();
          if (extension == ".toml" || extension == ".json") {
            ++count;
          }
        }
      }

      auto summary = ui::column({
          .align = FlexAlign::Stretch,
          .gap = Style::spaceXs * scale,
          .fillWidth = true,
          .configure = [scale](Flex& container) { styleGlassCard(container, scale); },
      });
      summary->addChild(
          makeText(
              i18n::tr("settings.presets.backups.description"), Style::fontSizeCaption * scale,
              ColorRole::OnSurfaceVariant, FontWeight::Normal
          )
      );
      summary->addChild(
          makeText(
              count == 0
                  ? i18n::tr("settings.presets.backups.empty")
                  : i18n::tr(
                        "settings.presets.backups.summary", "count", std::to_string(count), "path",
                        backupDir.string()
                    ),
              Style::fontSizeBody * scale, ColorRole::OnSurface, FontWeight::Bold
          )
      );
      auto actions = ui::row({
          .align = FlexAlign::Center,
          .gap = Style::spaceXs * scale,
      });
      actions->addChild(actionButton(
          scale, i18n::tr("settings.presets.backups.create"), "archive", ButtonVariant::Primary, true,
          [configDir, stateDir, backupDir, rebuild = ctx.requestRebuild] {
            const auto result = PresetManager::backupConfig(configDir, backupDir, stateDir);
            if (!result.ok) {
              notify::error("Aurora", i18n::tr("settings.presets.backups.error"), result.message);
              return;
            }
            notify::info("Aurora", i18n::tr("settings.presets.backups.created"), result.message);
            if (rebuild) {
              rebuild();
            }
          }
      ));
      actions->addChild(actionButton(
          scale, i18n::tr("settings.presets.backups.restore"), "restore", ButtonVariant::Destructive, count > 0,
          [restore = ctx.openRestoreDialog] {
            if (restore) {
              restore();
            }
          }
      ));
      summary->addChild(std::move(actions));
      parent.addChild(std::move(summary));
    }

  } // namespace

  void addSettingsPresets(Flex& content, SettingsPresetsContext ctx) {
    if (ctx.selectedSection != "presets" || !ctx.searchQuery.empty()) {
      return;
    }

    const float scale = ctx.scale;
    auto section = ui::column({
        .align = FlexAlign::Stretch,
        .gap = Style::spaceMd * scale,
        .padding = Style::spaceLg * scale,
        .fillWidth = true,
    });
    Flex* root = section.get();

    setupSettingsPageHeader(
        *root,
        SettingsPageHeaderProps{
            .title = i18n::tr("settings.navigation.sections.presets"),
            .glyph = "bookmarks",
            .description = i18n::tr("settings.presets.description"),
            .scale = scale,
            .searchQuery = ctx.searchQuery,
            .pageTitleRow = ctx.pageTitleRow,
        }
    );

    const auto active = readActivePreset(ctx.configDir);
    auto hero = ui::row({
        .align = FlexAlign::Center,
        .gap = Style::spaceLg * scale,
        .padding = Style::spaceLg * scale,
        .fillWidth = true,
        .configure = [scale](Flex& container) { styleGlassCard(container, scale); },
    });
    auto heroText = ui::column({
        .align = FlexAlign::Stretch,
        .gap = Style::spaceXs * scale,
        .flexGrow = 1.0F,
    });
    heroText->addChild(
        makeText(
            active.name.empty() ? i18n::tr("settings.presets.hero.none") : active.name,
            Style::fontSizeTitle * scale, ColorRole::OnSurface, FontWeight::Bold
        )
    );
    heroText->addChild(
        makeText(
            i18n::tr("settings.presets.hero.subtitle"), Style::fontSizeCaption * scale,
            ColorRole::OnSurfaceVariant, FontWeight::Normal
        )
    );
    hero->addChild(std::move(heroText));

    auto heroActions = ui::row({
        .align = FlexAlign::Center,
        .gap = Style::spaceXs * scale,
    });
    heroActions->addChild(actionButton(
        scale, i18n::tr("settings.presets.actions.apply"), "palette", ButtonVariant::Default, !active.name.empty(),
        [configDir = ctx.configDir, configService = ctx.configService, active, reload = ctx.reloadConfig] {
          if (active.name.empty()) {
            return;
          }
          const auto result = active.bundle
              ? PresetManager::importBundle(configDir, active.bundleDir)
              : PresetManager::importPreset(configDir, PresetManager::presetPath(configDir));
          if (!result.ok) {
            notify::error("Aurora", i18n::tr("settings.presets.library.error"), result.message);
            return;
          }
          clearPresetOverrides(
              configService, active.bundle ? active.bundleDir : PresetManager::presetPath(configDir)
          );
          notify::info("Aurora", i18n::tr("settings.presets.library.applied"), active.name);
          if (reload) {
            reload();
          }
        }
    ));
    heroActions->addChild(actionButton(
        scale, i18n::tr("settings.presets.actions.save"), "device-floppy", ButtonVariant::Primary, true,
        [save = ctx.openSavePreset] {
          if (save) {
            save();
          }
        }
    ));
    hero->addChild(std::move(heroActions));
    root->addChild(std::move(hero));

    const std::array<ui::SegmentedOption, 5> tabs{{
        {i18n::tr("settings.presets.tabs.library"), "bookmarks", {}},
        {i18n::tr("settings.presets.tabs.effects"), "sparkles", {}},
        {i18n::tr("settings.presets.tabs.themes"), "palette", {}},
        {i18n::tr("settings.presets.tabs.bars"), "layout-bottombar", {}},
        {i18n::tr("settings.presets.tabs.backups"), "archive", {}},
    }};
    const std::size_t activeTab = std::min(ctx.activeTab, tabs.size() - 1);
    std::vector<ui::SegmentedOption> tabOptions(tabs.begin(), tabs.end());
    root->addChild(
        ui::segmented({
            .options = std::move(tabOptions),
            .selectedIndex = activeTab,
            .fontSize = Style::fontSizeCaption,
            .scale = scale,
            .onChange =
                [select = ctx.selectTab](std::size_t index) {
                  if (select) {
                    select(index);
                  }
                },
        })
    );

    switch (activeTab) {
    case 0:
      addLibraryTab(*root, ctx);
      break;
    case 1:
      addEffectsTab(*root, ctx);
      break;
    case 2:
      addThemesTab(*root, ctx);
      break;
    case 3:
      addBarsTab(*root, ctx);
      break;
    case 4:
      addBackupsTab(*root, ctx);
      break;
    default:
      addLibraryTab(*root, ctx);
      break;
    }

    content.addChild(std::move(section));
  }

} // namespace settings
