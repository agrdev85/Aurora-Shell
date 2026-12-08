#include "config/config_types.h"
#include "config/schema/config_schema.h"
#include "config/schema/config_schema_fields.h"
#include "config/schema/diagnostics.h"
#include "config/schema/engine.h"
#include "config/schema/ranges.h"

#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_set>

namespace aurora::config::schema {

  namespace {
    const Schema<ShortcutConfig>& shortcutSchema() {
      static const Schema<ShortcutConfig> s = {field(&ShortcutConfig::type, "type")};
      return s;
    }

    const Schema<ControlCenterNavItemConfig>& controlCenterNavItemSchema() {
      static const Schema<ControlCenterNavItemConfig> s = {
          field(&ControlCenterNavItemConfig::id, "id"),
          field(&ControlCenterNavItemConfig::glyph, "glyph"),
          field(&ControlCenterNavItemConfig::label, "label"),
          field(&ControlCenterNavItemConfig::visible, "visible"),
          field(&ControlCenterNavItemConfig::iconSize, "icon_size", Range<float>{0.0F, 128.0F}),
          field(&ControlCenterNavItemConfig::labelSize, "label_size", Range<float>{0.0F, 64.0F}),
          optionalColorField(&ControlCenterNavItemConfig::color, "color"),
      };
      return s;
    }

    void readControlCenterNavigationTable(
        const toml::table& nav, ControlCenterNavigationConfig& out, std::string_view parentPath, Diagnostics& diag
    ) {
      if (auto v = nav["enabled"].value<bool>()) out.enabled = *v;
      if (auto v = nav["position"].value<std::string>()) {
        if (auto e = enumLookup(kControlCenterNavPositions, std::size(kControlCenterNavPositions), *v)) out.position = *e;
        else diag.warn(joinPath(parentPath, "position"), "unknown value \"" + *v + "\"");
      }
      if (auto v = nav["mode"].value<std::string>()) {
        if (auto e = enumLookup(kControlCenterSidebarModes, std::size(kControlCenterSidebarModes), *v)) out.mode = *e;
      }
      if (auto v = nav["style"].value<std::string>()) {
        if (auto e = enumLookup(kControlCenterSidebarModes, std::size(kControlCenterSidebarModes), *v)) out.mode = *e;
      }
      if (auto v = nav["show_labels"].value<bool>()) out.showLabels = *v;
      if (auto v = finiteDouble(nav["icon_size"])) out.iconSize = std::clamp(static_cast<float>(*v), 0.0F, 128.0F);
      if (auto v = finiteDouble(nav["label_size"])) out.labelSize = std::clamp(static_cast<float>(*v), 0.0F, 64.0F);
      if (auto v = finiteDouble(nav["background_opacity"])) out.backgroundOpacity = std::clamp(static_cast<float>(*v), 0.0F, 1.0F);
      if (auto v = nav["icon_pack"].value<std::string>()) out.iconPack = StringUtils::trim(*v);
      if (nav.contains("background")) {
        if (auto v = nav["background"].value<std::string>()) {
          if (StringUtils::trim(*v).empty()) out.backgroundColor.reset();
          else out.backgroundColor = colorSpecFromConfigString(*v, joinPath(parentPath, "background"));
        }
      }
      if (nav.contains("border")) {
        if (auto v = nav["border"].value<std::string>()) {
          if (StringUtils::trim(*v).empty()) out.borderColor.reset();
          else out.borderColor = colorSpecFromConfigString(*v, joinPath(parentPath, "border"));
        }
      }
      if (nav.contains("text_color")) {
        if (auto v = nav["text_color"].value<std::string>()) {
          if (StringUtils::trim(*v).empty()) out.textColor.reset();
          else out.textColor = colorSpecFromConfigString(*v, joinPath(parentPath, "text_color"));
        }
      }
      if (nav.contains("active_color")) {
        if (auto v = nav["active_color"].value<std::string>()) {
          if (StringUtils::trim(*v).empty()) out.activeColor.reset();
          else out.activeColor = colorSpecFromConfigString(*v, joinPath(parentPath, "active_color"));
        }
      }
      if (const auto* items = nav["items"].as_array()) {
        out.items.clear();
        std::unordered_set<std::string> seenIds;
        std::size_t index = 0;
        for (const auto& node : *items) {
          const auto* sub = node.as_table();
          if (sub == nullptr) {
            warnWrongType(diag, joinPath(parentPath, "items") + '[' + std::to_string(index++) + ']', node, "a table");
            continue;
          }
          ++index;
          ControlCenterNavItemConfig item;
          readInto(*sub, item, controlCenterNavItemSchema(), joinPath(parentPath, "items"), diag);
          item.id = StringUtils::trim(item.id);
          item.glyph = StringUtils::trim(item.glyph);
          item.label = StringUtils::trim(item.label);
          if (item.id.empty()) continue;
          if (!seenIds.insert(item.id).second) {
            diag.warn(
                joinPath(parentPath, "items") + '[' + std::to_string(index - 1) + ']',
                "duplicate tab id \"" + item.id + "\" ignored"
            );
            continue;
          }
          out.items.push_back(std::move(item));
        }
      }
    }

    toml::table writeControlCenterNavigationTable(const ControlCenterNavigationConfig& in) {
      toml::table t;
      t.insert_or_assign("enabled", in.enabled);
      t.insert_or_assign("position", std::string(enumToKey(kControlCenterNavPositions, in.position)));
      t.insert_or_assign("mode", std::string(enumToKey(kControlCenterSidebarModes, in.mode)));
      t.insert_or_assign("show_labels", in.showLabels);
      t.insert_or_assign("icon_size", static_cast<double>(in.iconSize));
      t.insert_or_assign("label_size", static_cast<double>(in.labelSize));
      t.insert_or_assign("background_opacity", static_cast<double>(in.backgroundOpacity));
      t.insert_or_assign("icon_pack", in.iconPack);
      if (in.backgroundColor.has_value()) t.insert_or_assign("background", colorSpecToConfigString(*in.backgroundColor));
      if (in.borderColor.has_value()) t.insert_or_assign("border", colorSpecToConfigString(*in.borderColor));
      if (in.textColor.has_value()) t.insert_or_assign("text_color", colorSpecToConfigString(*in.textColor));
      if (in.activeColor.has_value()) t.insert_or_assign("active_color", colorSpecToConfigString(*in.activeColor));
      toml::array items;
      for (const auto& item : in.items) {
        if (item.id.empty()) continue;
        items.push_back(writeTable(item, controlCenterNavItemSchema()));
      }
      t.insert_or_assign("items", std::move(items));
      return t;
    }

    const Schema<ControlCenterConfig::CalendarTabConfig>& calendarTabSchema() {
      static const Schema<ControlCenterConfig::CalendarTabConfig> s = {
          field(&ControlCenterConfig::CalendarTabConfig::showEventsCard, "show_events_card"),
          field(&ControlCenterConfig::CalendarTabConfig::showWeekNumbers, "show_week_numbers"),
          field(&ControlCenterConfig::CalendarTabConfig::showEventsLocation, "show_events_location"),
          field(&ControlCenterConfig::CalendarTabConfig::hidePastEvents, "hide_past_events"),
          field(
              &ControlCenterConfig::CalendarTabConfig::pastEventsThresholdMinutes, "past_events_threshold_minutes",
              kPastEventsThresholdMinutesRange
          ),
      };
      return s;
    }

    const Schema<ControlCenterConfig::MediaTabConfig>& mediaTabSchema() {
      static const Schema<ControlCenterConfig::MediaTabConfig> s = {
          field(&ControlCenterConfig::MediaTabConfig::showVisualizer, "show_visualizer"),
      };
      return s;
    }
  } // namespace

  const Schema<ControlCenterConfig>& controlCenterSchema() {
    static const Schema<ControlCenterConfig> s = {
        enumField(&ControlCenterConfig::sidebarMode, "sidebar", kControlCenterSidebarModes),
        enumField(&ControlCenterConfig::sidebarSectionMode, "sidebar_section", kControlCenterSidebarModes),
        field(&ControlCenterConfig::width, "width", kControlCenterWidthRange),
        field(&ControlCenterConfig::infoPanelWidthPercent, "info_panel_width_percent", Range<float>{40.0F, 80.0F}),
        field(&ControlCenterConfig::showSystemRow, "show_system_row"),
        field(&ControlCenterConfig::showBottomNav, "show_bottom_nav"),
        field(&ControlCenterConfig::systemRowHeight, "system_row_height", Range<float>{0.0F, 240.0F}),
        field(&ControlCenterConfig::bottomNavHeight, "bottom_nav_height", Range<float>{0.0F, 160.0F}),
        field(&ControlCenterConfig::showShortcutLabels, "show_shortcut_labels"),
        field(&ControlCenterConfig::showSessionButton, "show_session_button"),
        field(&ControlCenterConfig::showAvatarBorder, "show_avatar_border"),
        field(&ControlCenterConfig::hiddenTabs, "hidden_tabs"),
        subTable(&ControlCenterConfig::calendarTab, "calendar", calendarTabSchema()),
        subTable(&ControlCenterConfig::mediaTab, "media", mediaTabSchema()),
        arrayOf<ControlCenterConfig, ShortcutConfig>(
            &ControlCenterConfig::shortcuts, "shortcuts", shortcutSchema(),
            [](const ShortcutConfig& sc) { return !sc.type.empty(); }
        ),
        custom<ControlCenterConfig>(
            "navigation",
            [](const toml::table& tbl, ControlCenterConfig& out, std::string_view parentPath, Diagnostics& diag) {
              if (const auto* nav = tbl["navigation"].as_table()) {
                readControlCenterNavigationTable(*nav, out.navigation, joinPath(parentPath, "navigation"), diag);
              }
            },
            [](toml::table& tbl, const ControlCenterConfig& in) {
              tbl.insert_or_assign("navigation", writeControlCenterNavigationTable(in.navigation));
            }
        ),
        custom<ControlCenterConfig>(
            "bottom_nav",
            [](const toml::table& tbl, ControlCenterConfig& out, std::string_view parentPath, Diagnostics& diag) {
              if (tbl.contains("navigation")) {
                return;
              }
              if (const auto* nav = tbl["bottom_nav"].as_table()) {
                readControlCenterNavigationTable(*nav, out.navigation, joinPath(parentPath, "bottom_nav"), diag);
              }
            },
            [](toml::table&, const ControlCenterConfig&) {}
        ),
    };
    return s;
  }

  namespace {
    // TOML key is "name" but the field is displayName.
    const Schema<CalendarConfig::Account>& calendarAccountSchema() {
      static const Schema<CalendarConfig::Account> s = {
          field(&CalendarConfig::Account::type, "type"),
          field(&CalendarConfig::Account::displayName, "name"),
          field(&CalendarConfig::Account::color, "color"),
          field(&CalendarConfig::Account::provider, "provider"),
          field(&CalendarConfig::Account::serverUrl, "server_url"),
          field(&CalendarConfig::Account::username, "username"),
          field(&CalendarConfig::Account::calendars, "calendars"),
          custom<CalendarConfig::Account>(
              "credential_source",
              [](const toml::table& table, CalendarConfig::Account& out, std::string_view parentPath,
                 Diagnostics& diag) {
                const auto value = table["credential_source"].value<std::string>();
                if (!value.has_value()) {
                  warnWrongType(table, "credential_source", parentPath, diag, "a string");
                  return;
                }
                const std::string source = StringUtils::trim(*value);
                if (source == "secret-service") {
                  out.credentialSource = CalendarCredentialSource::SecretService;
                } else if (source == "file") {
                  out.credentialSource = CalendarCredentialSource::File;
                } else {
                  diag.error(
                      joinPath(parentPath, "credential_source"),
                      R"(credential_source must be "secret-service" or "file")"
                  );
                }
              },
              [](toml::table& table, const CalendarConfig::Account& in) {
                table.insert_or_assign(
                    "credential_source",
                    in.credentialSource == CalendarCredentialSource::File ? "file" : "secret-service"
                );
              }
          ),
          pathStringField(&CalendarConfig::Account::passwordFile, "password_file"),
          pathStringField(&CalendarConfig::Account::clientCertFile, "client_cert_file"),
          pathStringField(&CalendarConfig::Account::clientKeyFile, "client_key_file"),
          pathStringField(&CalendarConfig::Account::path, "path"),
          finalize<CalendarConfig::Account>([](CalendarConfig::Account& out, std::string_view parentPath,
                                               Diagnostics& diag) {
            if (out.type != "caldav") {
              if (!out.clientCertFile.empty()) {
                diag.error(joinPath(parentPath, "client_cert_file"), "client_cert_file is only valid for caldav");
              }
              if (!out.clientKeyFile.empty()) {
                diag.error(joinPath(parentPath, "client_key_file"), "client_key_file is only valid for caldav");
              }
            }
            if (out.type == "vdir") {
              if (out.credentialSource != CalendarCredentialSource::SecretService) {
                diag.error(joinPath(parentPath, "credential_source"), "credential_source is only valid for caldav");
              }
              if (!out.passwordFile.empty()) {
                diag.error(joinPath(parentPath, "password_file"), "password_file is only valid for caldav");
              }
              if (!out.username.empty()) {
                diag.error(joinPath(parentPath, "username"), "username is only valid for caldav");
              }
              if (!out.provider.empty()) {
                diag.error(joinPath(parentPath, "provider"), "provider is only valid for caldav");
              }
              if (!out.serverUrl.empty()) {
                diag.error(joinPath(parentPath, "server_url"), "server_url is not used for vdir accounts (use path)");
              }
              return;
            }
            if (out.type == "ics") {
              if (out.serverUrl.empty()) {
                diag.error(joinPath(parentPath, "server_url"), "ics accounts require server_url (.ics file URL)");
              }
              if (out.credentialSource != CalendarCredentialSource::SecretService) {
                diag.error(joinPath(parentPath, "credential_source"), "credential_source is only valid for caldav");
              }
              if (!out.passwordFile.empty()) {
                diag.error(joinPath(parentPath, "password_file"), "password_file is only valid for caldav");
              }
              if (!out.username.empty()) {
                diag.error(joinPath(parentPath, "username"), "username is only valid for caldav");
              }
              if (!out.provider.empty()) {
                diag.error(joinPath(parentPath, "provider"), "provider is only valid for caldav");
              }
              return;
            }
            if (out.type != "caldav") {
              if (out.credentialSource != CalendarCredentialSource::SecretService) {
                diag.error(joinPath(parentPath, "credential_source"), "credential_source is only valid for caldav");
              }
              if (!out.passwordFile.empty()) {
                diag.error(joinPath(parentPath, "password_file"), "password_file is only valid for caldav");
              }
              return;
            }
            if (out.credentialSource == CalendarCredentialSource::File) {
              if (out.passwordFile.empty()) {
                diag.error(
                    joinPath(parentPath, "password_file"),
                    R"(caldav accounts with credential_source = "file" require password_file)"
                );
              } else if (!std::filesystem::path(out.passwordFile).is_absolute()) {
                diag.error(joinPath(parentPath, "password_file"), "password_file must resolve to an absolute path");
              }
            } else if (!out.passwordFile.empty()) {
              diag.error(joinPath(parentPath, "password_file"), R"(password_file requires credential_source = "file")");
            }
            if (!out.clientCertFile.empty() || !out.clientKeyFile.empty()) {
              if (out.clientCertFile.empty()) {
                diag.error(joinPath(parentPath, "client_key_file"), "client_key_file without client_cert_file");
              } else if (!std::filesystem::path(out.clientCertFile).is_absolute()) {
                diag.error(
                    joinPath(parentPath, "client_cert_file"), "client_cert_file must resolve to an absolute path"
                );
              }
              if (out.clientKeyFile.empty()) {
                diag.error(joinPath(parentPath, "client_cert_file"), "client_cert_file without client_key_file");
              } else if (!std::filesystem::path(out.clientKeyFile).is_absolute()) {
                diag.error(joinPath(parentPath, "client_key_file"), "client_key_file must resolve to an absolute path");
              }
            }
            if (out.provider.empty()) {
              diag.error(
                  joinPath(parentPath, "provider"), R"(caldav accounts require provider = "icloud" or "custom")"
              );
              return;
            }
            if (out.provider == "icloud") {
              if (!out.serverUrl.empty()) {
                diag.error(joinPath(parentPath, "server_url"), "icloud accounts use the built-in CalDAV server URL");
              }
              return;
            }
            if (out.provider == "custom") {
              if (out.serverUrl.empty()) {
                diag.error(joinPath(parentPath, "server_url"), "custom caldav accounts require server_url");
              }
              return;
            }
            diag.error(joinPath(parentPath, "provider"), "unknown caldav provider \"" + out.provider + "\"");
          }),
      };
      return s;
    }
  } // namespace

  const Schema<CalendarConfig::Reminders>& calendarRemindersSchema() {
    static const Schema<CalendarConfig::Reminders> s = {
        field(&CalendarConfig::Reminders::enabled, "enabled"),
        field(&CalendarConfig::Reminders::useEventReminders, "use_event_reminders"),
        field(&CalendarConfig::Reminders::defaultLeadMinutes, "default_lead_minutes", kReminderLeadMinutesRange),
        field(&CalendarConfig::Reminders::allDayDigestTime, "all_day_digest_time"),
    };
    return s;
  }

  const Schema<CalendarConfig>& calendarSchema() {
    static const Schema<CalendarConfig> s = {
        field(&CalendarConfig::enabled, "enabled"),
        field(&CalendarConfig::dedupeEvents, "dedupe_events"),
        field(&CalendarConfig::dedupeIgnorePatterns, "dedupe_ignore_patterns"),
        field(&CalendarConfig::refreshMinutes, "refresh_minutes", kRefreshMinutesRange),
        field(&CalendarConfig::eventDateFormat, "event_date_format"),
        field(&CalendarConfig::eventTimeFormat, "event_time_format"),
        subTable(&CalendarConfig::reminders, "reminders", calendarRemindersSchema()),
        namedMap<CalendarConfig, CalendarConfig::Account>(
            &CalendarConfig::accounts, "account", calendarAccountSchema(),
            [](CalendarConfig::Account& a, std::string_view id) { a.id = std::string(id); },
            [](const CalendarConfig::Account& a) { return a.id; }, true
        ),
    };
    return s;
  }

} // namespace aurora::config::schema
