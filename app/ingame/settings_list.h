// What the in-game settings screen lists and how a row reads: the settings that apply while the game runs, with short
// labels that fit the game's menu window, and the rules for stepping a value left or right.
#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "display.h"
#include "glyphs.h"
#include "settings.h"

namespace dw3app::ingame {

// The screen is split into pages; the header names the page and L1 / R1 jump between them.
enum class Page { Graphics, Audio, Controls, Gameplay };
std::string_view page_name(Page p);

enum class Kind {
    Setting,  // left and right change the value
    Binding,  // cross waits for the next key or button
    Reset,    // cross restores every control setting
    Resolution,  // left and right pick the window size, or the screen mode in exclusive fullscreen
    Action,   // cross asks, a second cross does it (ScreenAction)
    ShowAll,  // phones: shows or hides the rows the short list leaves out
};

// Things the screen does besides changing settings.
enum class ScreenAction { SaveState, LoadState };

struct Entry {
    const SettingInfo* info;  // null for Binding and Reset rows
    std::string label;
    int step;  // Int settings: size of one left/right step
    Page page = Page::Graphics;
    Kind kind = Kind::Setting;
    input::Action action = input::Action::Up;  // Binding rows
    ScreenAction does = ScreenAction::SaveState;  // Action rows
};

// Which rows the screen lists. A computer lists every setting. A phone lists the ones that matter there, plus the
// save-state rows that replace the keyboard's hotkeys, until its "All Settings" row is turned on.
struct ListOptions {
    bool phone = false;
    bool show_all = false;
    bool pad_connected = false;  // phones: the gamepad rows are listed only then
    // Phones: cheats the short list leaves out unless they are on, so that they can be turned off.
    bool god_mode = false, game_speed = false;
    bool operator==(const ListOptions&) const = default;
};
void set_list_options(const ListOptions& options);

// What a row needs beyond the settings to read right.
struct RowContext {
    input::PromptStyle style = input::PromptStyle::Xbox;  // names of gamepad buttons (never Auto)
    std::optional<input::Action> capturing;               // the binding row that waits for a key
    const MonitorList* monitors = nullptr;                // what the monitor and resolution rows choose from
    bool adaptive_vsync = false;                          // the presenter can do adaptive vertical sync
    bool hdr_available = false;                           // the display is in HDR mode and the presenter can output it
    bool phone = false;                                   // battles are drawn at 2x at most, so the 3D scale stops there
    bool show_all = false;                                // what the ShowAll row reads
    std::optional<ScreenAction> asking;                   // the action row that waits for the second press
};

// Rows in menu order: the visual preset first, then graphics, audio, controls (the live settings, one row per
// binding, a reset row) and gameplay.
const std::vector<Entry>& entries();
// The entries of the page the entry at `index` belongs to: first index and count.
std::pair<std::size_t, std::size_t> page_range(std::size_t index);
// The first entry of the next page (direction 1) or the previous one (-1), wrapping around.
std::size_t jump_page(std::size_t index, int direction);
// Setting changes that restore every control setting and binding to its default: (id, value text).
std::vector<std::pair<std::string, std::string>> controls_reset_changes();

// "Enhanced", "On", "4X", "100": the value as a few characters.
std::string value_label(const Settings& settings, const Entry& entry, const RowContext& context = {});
// "Preset: Enhanced", "Cross: Z/A"
std::string row_text(const Settings& settings, const Entry& entry, const RowContext& context = {});
// The text to give SettingsController::set for one step (direction -1 or +1), or empty when the value cannot move
// (always for rows that are not settings). The monitor and vertical sync rows stop at what `context` offers.
// Choices and the preset wrap around, switches flip, numbers stop at their limits.
std::string stepped_value(const Settings& settings, const Entry& entry, int direction, const RowContext& context = {});
// Setting changes (id, value text) that move the resolution row one step: the window size, or the exclusive mode.
// Empty when it cannot move (borderless, or already at the end of the list).
std::vector<std::pair<std::string, std::string>> resolution_changes(const Settings& settings, const RowContext& context, int direction);

}  // namespace dw3app::ingame
