#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

struct KeyChord {
  std::uint32_t sym = 0;       // XKB keysym
  std::uint32_t modifiers = 0; // KeyMod bitmask

  bool operator==(const KeyChord&) const = default;
};

// Throws std::runtime_error if spec contains a Super-family modifier.
// Bare printable keys (e.g. "1", "a") are accepted — UI-level policy is
// enforced by KeybindRecorder's ModifierPolicy, not here.
std::optional<KeyChord> parseKeyChordSpec(std::string_view spec);
// Like parseKeyChordSpec, but the Super family (Mod/Super/Mod4/...) is accepted
// and kept as KeyMod::Super: Niri chords such as "Mod+T" need it.
std::optional<KeyChord> parseNiriChordSpec(std::string_view spec);
std::string keyChordToString(const KeyChord& chord);
// Canonical Niri spelling: Mod+Ctrl+Alt+Shift+Key. Empty when the chord has no key.
std::string niriChordToString(const KeyChord& chord);
std::string keyChordDisplayLabel(const KeyChord& chord);
bool keyChordMatches(const KeyChord& chord, std::uint32_t sym, std::uint32_t modifiers) noexcept;
bool isPrintableKey(std::uint32_t sym);
// True when the chord types text (printable key with at most Shift held), so a
// focused text input such as the lock-screen password field must own it.
bool isTextKeyChord(const KeyChord& chord);

// True for a text-producing key a focused text input should own: a printable
// codepoint (>= U+0020, excluding DEL), no Ctrl/Alt/Super held, not a dead-key
// preview. Such a key is text even when its codepoint doubles as a keybind
// chord (e.g. Space is bound to Validate but must type a space when focused).
bool isPlainPrintableKey(std::uint32_t utf32, std::uint32_t modifiers, bool preedit) noexcept;
