#include "config/config_types.h"
#include "config/schema/config_schema.h"
#include "config/schema/engine.h"
#include "config/schema/ranges.h"

namespace aurora::config::schema {

  const Schema<DesktopIntegrationConfig>& desktopIntegrationSchema() {
    static constexpr Range<double> kDesktopVolumeRange{0.0, 1.0, 0.01};
    static const Schema<DesktopIntegrationConfig> s = {
        field(&DesktopIntegrationConfig::gtkTheme, "gtk_theme"),
        field(&DesktopIntegrationConfig::qtTheme, "qt_theme"),
        field(&DesktopIntegrationConfig::iconTheme, "icon_theme"),
        field(&DesktopIntegrationConfig::cursorTheme, "cursor_theme"),
        field(&DesktopIntegrationConfig::powerProfile, "power_profile"),
        field(&DesktopIntegrationConfig::preventDiskSpindown, "prevent_disk_spindown"),
        field(&DesktopIntegrationConfig::diskDevices, "disk_devices"),
        field(&DesktopIntegrationConfig::volume, "volume", kDesktopVolumeRange),
        field(&DesktopIntegrationConfig::wifiNetwork, "wifi_network"),
    };
    return s;
  }

} // namespace aurora::config::schema
