#pragma once

#include "shell/settings/settings_modal_host.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

class Button;
class Flex;
class Label;
class Renderer;

namespace settings {

  enum class ConfigRestoreScope : std::uint8_t {
    ConfigOnly,
    ConfigAndSettings,
  };

  struct ConfigRestoreDialogRequest {
    float scale = 1.0F;
    std::string backupPath;
    std::function<void(ConfigRestoreScope scope)> callback;
  };

  class ConfigRestoreDialogModal {
  public:
    ConfigRestoreDialogModal() = default;
    ~ConfigRestoreDialogModal();

    void initialize(SettingsModalHost& host, std::function<void()> dismissSelectDropdown);
    void open(ConfigRestoreDialogRequest request);
    void close();

    bool isOpen() const noexcept { return m_open; }
    void requestLayout();
    void requestRedraw();

  private:
    [[nodiscard]] std::unique_ptr<Node> build();
    LayoutSize measure(Renderer& renderer, const SettingsModalLayoutSpace& space);
    void arrange(Renderer& renderer, float width, float height);
    void setScope(ConfigRestoreScope scope);
    void arm();
    void accept();
    void resetState();
    void clearNodePointers();

    std::shared_ptr<void> m_aliveGuard = std::make_shared<int>(0);
    SettingsModalHost* m_host = nullptr;
    std::optional<SettingsModalHost::ModalId> m_modalId;
    std::function<void()> m_dismissSelectDropdown;
    std::function<void(ConfigRestoreScope scope)> m_callback;
    float m_scale = 1.0F;
    std::string m_backupPath;
    ConfigRestoreScope m_scope = ConfigRestoreScope::ConfigOnly;
    bool m_armed = false;
    bool m_open = false;

    Flex* m_root = nullptr;
    Label* m_warning = nullptr;
    Button* m_restoreButton = nullptr;
  };

} // namespace settings
