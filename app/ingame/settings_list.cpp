#include "settings_list.h"

#include <algorithm>
#include <cctype>
#include <string_view>

#include "presets.h"

namespace dw3app::ingame {
namespace {

struct Labels {
    std::string_view id, label;
    int step;
};

// Short names, in the order the screen lists them.
constexpr Labels kLabels[] = {
    {"graphics.preset", "Preset", 1},
    {"graphics.comparison_preset", "F9 Preset", 1},
    {"graphics.internal_res", "3D Scale", 1},
    {"graphics.true_color", "True Color", 1},
    {"graphics.texture_filter", "Texture", 1},
    {"graphics.precise_geometry", "Precise 3D", 1},
    {"graphics.hd_backgrounds", "HD BG", 1},
    {"graphics.seamless_bg", "Seamless BG", 1},
    {"graphics.output_filter", "Output", 1},
    {"graphics.antialiasing", "AA", 1},
    {"graphics.sharpening", "Sharpen", 1},
    {"graphics.color_grade", "Color", 1},
    {"graphics.crt", "CRT", 1},
    {"graphics.scale_mode", "Scaling", 1},
    {"graphics.widescreen", "Widescreen", 1},
    {"graphics.display_mode", "Display", 1},
    {"graphics.monitor", "Monitor", 1},
    {"graphics.vsync", "VSync", 1},
    {"graphics.frame_pacing", "Pacing", 1},
    {"graphics.show_fps", "Show FPS", 1},
    {"graphics.gamma", "Gamma", 5},
    {"graphics.brightness", "Bright", 5},
    {"graphics.hdr", "HDR", 1},
    {"graphics.hdr_peak_nits", "HDR Peak", 50},
    {"graphics.hdr_paper_white", "HDR White", 10},
    {"audio.mute", "Mute", 1},
    {"audio.volume", "Volume", 10},
    {"audio.music_volume", "Music", 10},
    {"audio.sfx_volume", "Effects", 10},
    {"controls.pad", "Gamepad", 1},
    {"controls.left_stick", "Left Stick", 1},
    {"controls.deadzone", "Deadzone", 5},
    {"controls.prompts", "Prompts", 1},
    {"controls.touch_vibration", "Vibration", 1},
    {"controls.touch_size", "Touch Size", 10},
    {"controls.touch_opacity", "Touch Opacity", 10},
    {"system.fast_forward_speed", "Fast Forward", 1},
    {"system.resume", "Resume", 1},
    {"gameplay.encounters", "Encounters", 1},
    {"gameplay.game_speed", "Game Speed", 1},
    {"gameplay.god_mode", "God Mode", 1},
    {"gameplay.xp_multiplier", "XP", 1},
    {"gameplay.bits_multiplier", "Bits", 1},
    {"gameplay.difficulty", "Difficulty", 1},
    {"gameplay.heal_after_battle", "Auto Heal", 1},
    {"gameplay.minimap", "Minimap", 1},
    {"gameplay.party_hud", "Party HUD", 1},
    {"gameplay.battle_hud", "Battle HUD", 1},
    {"gameplay.story_guide", "Story Guide", 1},
    {"gameplay.text_speed", "Text Speed", 1},
    {"gameplay.auto_battle", "Auto Battle", 1},
    {"gameplay.battle_speed", "Battle Speed", 1},
    {"gameplay.field_speed", "Field Speed", 1},
    {"system.more_digimon", "More Digimon", 1},
};

// Rows a phone leaves out: they set up a computer's window or monitor, change details the preset already covers, or
// repeat another row (Game Speed: Battle Speed, Field Speed and fast-forward).
constexpr std::string_view kNotOnPhones[] = {
    "graphics.comparison_preset", "graphics.true_color", "graphics.texture_filter", "graphics.precise_geometry", "graphics.output_filter",
    "graphics.antialiasing", "graphics.sharpening", "graphics.color_grade", "graphics.crt", "graphics.scale_mode", "graphics.display_mode",
    "graphics.monitor", "graphics.vsync", "graphics.frame_pacing", "graphics.gamma", "graphics.brightness", "graphics.hdr",
    "graphics.hdr_peak_nits", "graphics.hdr_paper_white", "gameplay.game_speed", "gameplay.god_mode",
};
constexpr std::string_view kNeedsPad[] = {"controls.pad", "controls.left_stick", "controls.deadzone", "controls.prompts"};
constexpr int kPhoneMaxScale = 2;

ListOptions g_options;
std::vector<Entry> g_list;

std::string capitalised(std::string_view name) {
    std::string s(name);
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

std::string choice_label(std::string_view name) {
    if (name == "xbr") return "xBR";
    if (name == "smaa") return "SMAA";
    if (name == "fsr") return "FSR";
    if (name == "crt") return "Full";
    if (name.find(':') != std::string_view::npos) return std::string(name);
    if (name.size() == 2 && name[1] == 'x' && std::isdigit(static_cast<unsigned char>(name[0]))) return std::string(1, name[0]) + "X";
    if (name == "unlimited") return "Max";
    if (name == "playstation") return "PlayStation";
    return capitalised(name);
}

int choice_index(const Settings& settings, const SettingInfo& info) {
    const std::string current = get_text(settings, info);
    for (std::size_t i = 0; i < info.choices.size(); ++i)
        if (info.choices[i] == current) return static_cast<int>(i);
    return -1;
}

// The preset cycles through the three named presets; Custom is only ever a result of changing the options.
std::string stepped_preset(const Settings& settings, int direction) {
    const int current = settings.graphics.preset;
    const int from = current == kPresetCustom ? settings.graphics.preset_base : current;
    const int next = (from + direction + kNamedPresets) % kNamedPresets;
    return std::string(preset(next).name);
}

// The monitor row shows the monitor's name when it is short and made of characters the game's font has.
bool fits_the_row(std::string_view name) {
    constexpr std::size_t kMaxName = 8;
    if (name.empty() || name.size() > kMaxName) return false;
    return std::all_of(name.begin(), name.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '.' || c == '/' || c == ':' || c == '-';
    });
}

std::string monitor_label(const Settings& settings, const RowContext& context) {
    const int number = settings.graphics.monitor;
    if (number == 0) return "Auto";
    if (context.monitors && static_cast<std::size_t>(number) <= context.monitors->monitors.size()) {
        const std::string& name = context.monitors->monitors[static_cast<std::size_t>(number) - 1].name;
        if (fits_the_row(name)) return name;
    }
    return std::to_string(number);
}

// The mode exclusive fullscreen uses: the saved size and refresh rate, or the desktop mode while none is saved.
ScreenMode exclusive_mode_of(const Settings& settings, const MonitorInfo& monitor) {
    const auto& g = settings.graphics;
    if (g.fullscreen_width <= 0 || g.fullscreen_height <= 0) return monitor.desktop;
    if (g.fullscreen_refresh > 0) return {g.fullscreen_width, g.fullscreen_height, g.fullscreen_refresh};
    ScreenMode best{g.fullscreen_width, g.fullscreen_height, 0};
    for (const ScreenMode& m : monitor.modes)
        if (m.w == best.w && m.h == best.h) best.refresh_chz = std::max(best.refresh_chz, m.refresh_chz);
    return best;
}

std::string resolution_label(const Settings& settings, const RowContext& context) {
    const auto& g = settings.graphics;
    if (g.display_mode == static_cast<int>(DisplayMode::Windowed)) return size_label({g.window_width, g.window_height});
    const MonitorInfo* monitor = context.monitors ? context.monitors->effective(g.monitor) : nullptr;
    if (g.display_mode == static_cast<int>(DisplayMode::Exclusive) && monitor) return mode_label(exclusive_mode_of(settings, *monitor)) + "Hz";
    return "Desktop";
}

Page page_of(const SettingInfo& info) {
    switch (info.group) {
        case Group::Graphics: return Page::Graphics;
        case Group::Audio: return Page::Audio;
        case Group::Controls: return Page::Controls;
        default: return Page::Gameplay;
    }
}

}  // namespace

std::string_view page_name(Page p) {
    switch (p) {
        case Page::Graphics: return "Graphics";
        case Page::Audio: return "Audio";
        case Page::Controls: return "Controls";
        case Page::Gameplay: return "Gameplay";
    }
    return "";
}

namespace {

bool on_phone(const Entry& e, const ListOptions& o) {
    if (o.show_all || e.kind == Kind::Action || e.kind == Kind::ShowAll) return true;
    if (e.kind == Kind::Resolution) return false;
    if (e.kind == Kind::Binding || e.kind == Kind::Reset) return o.pad_connected;
    const std::string_view id = e.info->id;
    if (id == "gameplay.god_mode") return o.god_mode;
    if (id == "gameplay.game_speed") return o.game_speed;
    if (std::find(std::begin(kNeedsPad), std::end(kNeedsPad), id) != std::end(kNeedsPad)) return o.pad_connected;
    return std::find(std::begin(kNotOnPhones), std::end(kNotOnPhones), id) == std::end(kNotOnPhones);
}

const std::vector<Entry>& all_entries() {
    static const std::vector<Entry> list = [] {
        // Of the settings that need a restart only More Digimon is listed; the others are paths and the card slots.
        const auto listed = [](const SettingInfo& info) {
            return !info.hidden && (info.apply == Apply::Live || info.id == "system.more_digimon") && info.type != Type::String;
        };
        std::vector<Entry> out;
        for (const Labels& l : kLabels) {
            const SettingInfo* info = find_setting(l.id);
            if (info && listed(*info)) out.push_back({info, std::string(l.label), l.step, page_of(*info)});
        }
        // A live setting added later shows up with its full label until it gets a short one above.
        for (const SettingInfo& info : all_settings()) {
            const bool known = std::any_of(out.begin(), out.end(), [&](const Entry& e) { return e.info == &info; });
            if (listed(info) && !known) out.push_back({&info, std::string(info.label), 1, page_of(info)});
        }
        const auto monitor_row = std::find_if(out.begin(), out.end(), [](const Entry& e) { return e.info && e.info->id == "graphics.monitor"; });
        if (monitor_row != out.end()) out.insert(monitor_row + 1, Entry{nullptr, "Res", 0, Page::Graphics, Kind::Resolution});
        // Stable by page, so that the pages are contiguous whatever order the settings were listed in.
        std::stable_sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.page < b.page; });
        // The bindings and the reset row close the controls page, after its settings.
        auto at = std::find_if(out.begin(), out.end(), [](const Entry& e) { return e.page > Page::Controls; });
        std::vector<Entry> bindings;
        for (std::size_t i = 0; i < input::kActionCount; ++i) {
            const input::Action a = input::action_at(i);
            bindings.push_back({nullptr, std::string(input::action_label(a)), 0, Page::Controls, Kind::Binding, a});
        }
        bindings.push_back({nullptr, "Reset Controls", 0, Page::Controls, Kind::Reset});
        out.insert(at, bindings.begin(), bindings.end());
        return out;
    }();
    return list;
}

}  // namespace

const std::vector<Entry>& entries() {
    if (g_list.empty()) g_list = all_entries();
    return g_list;
}

void set_list_options(const ListOptions& options) {
    if (options == g_options) return;
    g_options = options;
    g_list = all_entries();
    if (!options.phone) return;
    std::erase_if(g_list, [&](const Entry& e) { return !on_phone(e, options); });
    const auto gameplay = std::find_if(g_list.begin(), g_list.end(), [](const Entry& e) { return e.page == Page::Gameplay; });
    const Entry states[] = {{nullptr, "Save State", 0, Page::Gameplay, Kind::Action, {}, ScreenAction::SaveState},
                            {nullptr, "Load State", 0, Page::Gameplay, Kind::Action, {}, ScreenAction::LoadState}};
    g_list.insert(gameplay, std::begin(states), std::end(states));
    g_list.push_back({nullptr, "All Settings", 0, Page::Gameplay, Kind::ShowAll});
}

std::pair<std::size_t, std::size_t> page_range(std::size_t index) {
    const auto& list = entries();
    const Page page = list[index].page;
    std::size_t first = index, last = index;
    while (first > 0 && list[first - 1].page == page) --first;
    while (last + 1 < list.size() && list[last + 1].page == page) ++last;
    return {first, last - first + 1};
}

std::size_t jump_page(std::size_t index, int direction) {
    const auto& list = entries();
    const auto [first, count] = page_range(index);
    if (direction > 0) return first + count < list.size() ? first + count : 0;
    return first > 0 ? page_range(first - 1).first : page_range(list.size() - 1).first;
}

std::vector<std::pair<std::string, std::string>> controls_reset_changes() {
    const Settings defaults;
    std::vector<std::pair<std::string, std::string>> out;
    for (const SettingInfo& info : all_settings())
        if (info.group == Group::Controls) out.emplace_back(std::string(info.id), get_text(defaults, info));
    return out;
}

bool is_hdr_row(const SettingInfo& info) { return info.id.starts_with("graphics.hdr"); }

std::string value_label(const Settings& settings, const Entry& entry, const RowContext& context) {
    if (entry.kind == Kind::Reset) return "";
    if (entry.kind == Kind::Action) return context.asking == entry.does ? "Sure?" : "";
    if (entry.kind == Kind::ShowAll) return context.show_all ? "On" : "Off";
    if (entry.kind == Kind::Setting && is_hdr_row(*entry.info) && !context.hdr_available) return "N/A";
    if (entry.kind == Kind::Resolution) return resolution_label(settings, context);
    if (entry.kind == Kind::Binding) {
        if (context.capturing == entry.action) return "Press key";
        const auto bindings = input::bindings_from_text(settings.controls.bindings);
        return input::binding_label(bindings[input::index_of(entry.action)], context.style);
    }
    const SettingInfo& info = *entry.info;
    switch (info.type) {
        case Type::Bool: return get_text(settings, info) == "true" ? "On" : "Off";
        case Type::Int: {
            std::string v = get_text(settings, info);
            if (info.id == "graphics.internal_res") {
                if (context.phone) v = std::to_string(std::min(settings.graphics.internal_res, kPhoneMaxScale));
                v += "X";
            }
            if (info.id == "graphics.monitor") return monitor_label(settings, context);
            if (info.id == "graphics.gamma") {
                const int percent = settings.graphics.gamma;
                return std::to_string(percent / 100) + "." + (percent % 100 < 10 ? "0" : "") + std::to_string(percent % 100);
            }
            if (info.id == "graphics.brightness" && settings.graphics.brightness > 0) return "+" + v;
            return v;
        }
        case Type::Choice: return choice_label(get_text(settings, info));
        case Type::String: return get_text(settings, info);
    }
    return "";
}

std::string row_text(const Settings& settings, const Entry& entry, const RowContext& context) {
    if (entry.kind == Kind::Reset || (entry.kind == Kind::Action && context.asking != entry.does)) return entry.label;
    // A mode with its refresh rate is as wide as the window: it goes without the label.
    if (entry.kind == Kind::Resolution && settings.graphics.display_mode == static_cast<int>(DisplayMode::Exclusive) &&
        context.monitors && context.monitors->effective(settings.graphics.monitor))
        return value_label(settings, entry, context);
    return entry.label + ": " + value_label(settings, entry, context);
}

std::vector<std::pair<std::string, std::string>> resolution_changes(const Settings& settings, const RowContext& context, int direction) {
    const auto& g = settings.graphics;
    const MonitorInfo* monitor = context.monitors ? context.monitors->effective(g.monitor) : nullptr;
    const auto at = [&](const auto& list, std::size_t from) -> std::optional<std::size_t> {
        const long long next = static_cast<long long>(from) + direction;
        if (list.empty() || next < 0 || next >= static_cast<long long>(list.size())) return std::nullopt;
        return static_cast<std::size_t>(next);
    };
    if (g.display_mode == static_cast<int>(DisplayMode::Windowed)) {
        const ScreenSize current{g.window_width, g.window_height};
        const auto sizes = windowed_sizes(monitor ? monitor->usable : ScreenSize{16384, 16384}, current);
        const auto next = at(sizes, nearest_size(sizes, current));
        if (!next) return {};
        return {{"graphics.window_width", std::to_string(sizes[*next].w)}, {"graphics.window_height", std::to_string(sizes[*next].h)}};
    }
    if (g.display_mode == static_cast<int>(DisplayMode::Exclusive) && monitor) {
        const auto modes = exclusive_modes(monitor->modes);
        const auto next = at(modes, nearest_mode(modes, exclusive_mode_of(settings, *monitor)));
        if (!next) return {};
        return {{"graphics.fullscreen_width", std::to_string(modes[*next].w)},
                {"graphics.fullscreen_height", std::to_string(modes[*next].h)},
                {"graphics.fullscreen_refresh", std::to_string(modes[*next].refresh_chz)}};
    }
    return {};
}

std::string stepped_value(const Settings& settings, const Entry& entry, int direction, const RowContext& context) {
    if (entry.kind != Kind::Setting) return "";
    const SettingInfo& info = *entry.info;
    if (is_hdr_row(info) && !context.hdr_available) return "";
    switch (info.type) {
        case Type::Bool: return get_text(settings, info) == "true" ? "false" : "true";
        case Type::Int: {
            const bool capped = context.phone && info.id == "graphics.internal_res";
            const int current = std::min(std::stoi(get_text(settings, info)), capped ? kPhoneMaxScale : info.max);
            const int highest = capped ? kPhoneMaxScale : info.id == "graphics.monitor" && context.monitors ? static_cast<int>(context.monitors->monitors.size()) : info.max;
            const int next = std::clamp(current + direction * entry.step, info.min, std::min(info.max, std::max(highest, current)));
            return next == current ? "" : std::to_string(next);
        }
        case Type::Choice: {
            if (info.id == "graphics.preset") return stepped_preset(settings, direction);
            const int n = info.id == "graphics.vsync" && !context.adaptive_vsync ? 2 : static_cast<int>(info.choices.size());
            const int at = std::max(choice_index(settings, info), 0);
            return std::string(info.choices[static_cast<std::size_t>((at + direction + n) % n)]);
        }
        case Type::String: return "";
    }
    return "";
}

}  // namespace dw3app::ingame
