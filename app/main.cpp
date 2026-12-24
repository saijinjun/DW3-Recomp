// DW3Recomp entry point: boots the recompiled game on the native kernel.
//
// Settings: user-facing options live in settings.toml in the user data dir (see docs/SETTINGS.md); defaults are
// overridden by that file and the file by the flags below, which are never written back.
//   --config PATH     read (and create, if missing) this settings file instead of <user data dir>/settings.toml
//   --no-config       neither read nor write any settings file (defaults plus flags only)
//   --preset P         original (default), enhanced or remaster: a bundle of the graphics options below; flags that
//                      follow on the command line still override its members
//
// Options:
//   --disc PATH        disc image (.cue), used as given; default: the path saved by the first-run setup (system.disc_path),
//                      then game/Digimon World 3 (USA).cue if that exists
//   --module PATH      load the recompiled code from this game module instead of the code linked into the executable
//   --prepare          build the game module from the disc (what the setup does for a player), then exit
//   --setup            open the first-run setup window (it also opens by itself when no valid disc is configured)
//   --setup-shots DIR  with --setup: walk through the setup unattended, saving a picture of each page to DIR (nothing is saved)
//   --frames N         exit after N emulated frames (audit runs)
//   --screenshot PATH  save a BMP of the last frame before exiting
//   --trace-bios       log every kernel call
//   --memcard1 PATH    memory card for slot 1 (.mcd/.gme, created formatted if missing);
//                      default <user data dir>/memcards/slot1.mcd
//   --memcard2 PATH    memory card for slot 2; default <user data dir>/memcards/slot2.mcd, inserted only if it exists
//   --no-memcard       no memory cards inserted (games see "no card")
//   --press B@F[+N]    hold button B (UP DOWN LEFT RIGHT CROSS CIRCLE SQUARE TRIANGLE START SELECT L1 R1 L2 R2)
//                      from frame F for N frames (default 6)
//   --intro            with --frames, do not press START at frame 300 (by default audit runs skip the intro)
//   --uncapped         do not pace to real time (always on with --frames)
//   --renderer R       auto (default: the plume GPU renderer, falling back to software if it cannot start; on Windows
//                      Direct3D 12 first, then Vulkan; on macOS Metal), gpu (the same without the software fallback),
//                      vulkan, d3d12 or metal (that API only), or software (CPU rasterizer shown through an SDL renderer)
//   --internal-res N   GPU renderer internal resolution multiplier, 1 (default) to 8
//   --true-color       GPU renderer: no dithering, full 8-bit shading and blending on screen (game-visible VRAM unchanged)
//   --precise-geometry GPU renderer: sub-pixel 3D vertices and perspective-correct textures from the GTE's projections
//                      (best with --internal-res > 1; off by default)
//   --texture-filter F GPU renderer: nearest (default), bilinear (3D triangles) or xbr (sprites, needs --internal-res > 1)
//   --seamless-bg      GPU renderer: draw the parts of a field map the game has not loaded yet (no popping blocks at the edges)
//   --hd-backgrounds   GPU renderer: show the replacement backgrounds of the texture pack (--texture-pack NAME, a folder
//                      under <user data dir>/texture-packs)
//   --dump-textures DIR  GPU renderer: record the background images the game draws and write them to DIR on exit
//                      (input of tools/texpack, which builds a texture pack)
//   --window-size WxH  initial window size in pixels (default 1280x960)
//   --fullscreen       start in borderless fullscreen; F11 or Alt+Enter toggles it
//   --display-mode M   windowed, borderless or exclusive; --monitor N picks the monitor (0 auto, 1 and up)
//   --show-fps         frame rate counter; --gamma P and --brightness P adjust the picture (percent, GPU renderer)
//   --resize-at F WxH  resize the window at frame F (repeatable; for checking swap chain resizing in audit runs)
//   --fullscreen-at F  toggle fullscreen at frame F (repeatable)
//   --compare-at F     press the Original/enhanced comparison hotkey at frame F (repeatable; for audit runs)
//   --scale M          fit (default, 4:3 letterbox), integer or stretch
//   --widescreen A     off (default), 16:9, 16:10 or 21:9: wider battles and fields (GPU renderer)
//   --filter F         nearest (default), linear or fsr
//   --frame-stats      at exit, log percentiles of the host time per frame: emulation, present (includes any wait for
//                      the display), pacing sleep, and their sum without the sleep (p50/p95/p99/max, frames over 16.7 and 33 ms)
//   --no-vsync         present without waiting for the display refresh (always on with --uncapped/--frames)
//   --mute             no audio output (the SPU still runs; audio is also off for --frames audit runs)
//   --audio            with --frames: play audio and pace to real time (logs buffer underruns and drops at exit)
//   --screenshot-every N DIR   save the window image every N frames
//   --vram-dump PATH   save the whole VRAM as a BMP on exit
//   --trace-io LO:HI   log bus accesses to the hex physical range LO..HI
//   --load-state PATH  start from a save state file instead of booting (it must come from the same game; a load
//                      warns when an inserted memory card differs from the one the state was taken with)
//
// Hotkeys: F9 switches between the Original picture and the chosen enhanced preset (a quick comparison, not saved);
// Tab (held) or F10 (latched) fast-forwards at system.fast_forward_speed; on a gamepad, pressing the right stick
// fast-forwards while held and pressing the left stick latches it. F4 (the gamepad's Guide button) cycles
// gameplay.game_speed through 1x to 4x. These four hotkeys and every console button can be rebound ([controls]).
//
// Save states (keyboard): F5 saves and F7 loads the current slot, F6 / F8 select the previous / next slot (1 to 9).
// Slots are <user data dir>/states/slotN.state. A state is written or restored within a frame or two of the key
// press, at the next point where the recompiled game can be interrupted safely.

#include <SDL3/SDL.h>
#if defined(DW3_ANDROID)
#include <SDL3/SDL_main.h>  // SDL's Java activity calls SDL_main in libmain.so

#include "android_support.h"
#endif

#include <array>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <span>
#include <optional>
#include <map>
#include <mutex>
#include <memory>
#include <string>
#include <vector>

#include "audio_out.h"
#include "dw3/recomp.h"
#include "dw3/digipool.h"
#include "dw3/host.h"
#include "dw3/platform.h"
#include "auto_battle.h"
#include "host_input.h"
#include "ingame/field_menu.h"
#include "ingame/audio_groups.h"
#include "ingame/gameplay.h"
#include "frame_stats.h"
#include "present/minimap.h"
#include "present/battle_hud.h"
#include "present/party_hud.h"
#include "present/story_guide.h"
#include "present/monitors.h"
#include "present/native_window.h"
#include "settings/controller.h"
#include "settings/display.h"
#include "settings/fastforward.h"
#include "present/post_options.h"
#include "present/presenter.h"
#include "present/texture_packs.h"
#include "assets.h"
#include "disc_check.h"
#include "disc_location.h"
#include "game_config.h"
#include "module_build.h"
#include "process_runner.h"
#include "wizard_ui.h"

namespace {

struct Options {
    std::string disc;  // --disc, as given
    std::string module;  // --module: game module to load instead of the linked code
    bool prepare = false;  // --prepare: build the game module from the disc, then exit
    bool setup = false;
    std::string setup_shots;
    int max_frames = -1;
    std::string screenshot;
    bool trace_bios = false;
    std::string vram_dump;
    std::string dump_textures;
    uint32_t trace_lo = 0, trace_hi = 0;
    bool uncapped = false;
    bool frame_stats = false;
    bool audio = false;
    struct WindowAction {
        int64_t frame;
        int w, h;  // 0x0: toggle fullscreen
    };
    std::vector<WindowAction> window_actions;
    std::vector<int64_t> compare_frames;
    bool intro = false;
    int shot_every = 0;
    std::string shot_dir;
    std::string load_state;
    using Press = dw3app::input::HostInput::Press;
    std::vector<Press> presses;
    // Settings given as flags: (setting id, value text) in command-line order.
    std::vector<std::pair<std::string, std::string>> overrides;
    std::string config_path;
    bool no_config = false;
};

uint16_t button_from_name(const std::string& n) {
    static const std::map<std::string, uint16_t> names = {
        {"UP", dw3::kPadUp},         {"DOWN", dw3::kPadDown},     {"LEFT", dw3::kPadLeft},
        {"RIGHT", dw3::kPadRight},   {"CROSS", dw3::kPadCross},   {"CIRCLE", dw3::kPadCircle},
        {"SQUARE", dw3::kPadSquare}, {"TRIANGLE", dw3::kPadTriangle}, {"START", dw3::kPadStart},
        {"SELECT", dw3::kPadSelect}, {"L1", dw3::kPadL1},         {"R1", dw3::kPadR1},
        {"L2", dw3::kPadL2},         {"R2", dw3::kPadR2},
    };
    auto it = names.find(n);
    return it == names.end() ? 0 : it->second;
}

bool parse_size(const char* text, int& w, int& h) {
    char* end = nullptr;
    const long a = std::strtol(text, &end, 10);
    if (end == text || (*end != 'x' && *end != 'X')) return false;
    const char* rest = end + 1;
    const long b = std::strtol(rest, &end, 10);
    if (end == rest || *end != '\0') return false;
    w = static_cast<int>(a);
    h = static_cast<int>(b);
    return true;
}

Options parse(int argc, char** argv) {
    Options o;
    auto set = [&](const char* id, std::string value) { o.overrides.emplace_back(id, std::move(value)); };
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--disc" && i + 1 < argc) o.disc = argv[++i];
        else if (a == "--module" && i + 1 < argc) o.module = argv[++i];
        else if (a == "--prepare") o.prepare = true;
        else if (a == "--setup") o.setup = true;
        else if (a == "--setup-shots" && i + 1 < argc) o.setup_shots = argv[++i];
        else if (a == "--frames" && i + 1 < argc) o.max_frames = std::atoi(argv[++i]);
        else if (a == "--screenshot" && i + 1 < argc) o.screenshot = argv[++i];
        else if (a == "--trace-bios") o.trace_bios = true;
        else if (a == "--config" && i + 1 < argc) o.config_path = argv[++i];
        else if (a == "--no-config") o.no_config = true;
        else if (a == "--memcard1" && i + 1 < argc) set("system.memcard1", argv[++i]);
        else if (a == "--memcard2" && i + 1 < argc) set("system.memcard2", argv[++i]);
        else if (a == "--no-memcard") set("system.memcards", "false");
        else if (a == "--uncapped") o.uncapped = true;
        else if (a == "--frame-stats") o.frame_stats = true;
        else if (a == "--mute") set("audio.mute", "true");
        else if (a == "--audio") o.audio = true;
        else if (a == "--window-size" && i + 1 < argc) {
            int w = 0, h = 0;
            if (!parse_size(argv[++i], w, h)) {
                std::fprintf(stderr, "bad --window-size %s (WxH)\n", argv[i]);
                std::exit(2);
            }
            set("graphics.window_width", std::to_string(w));
            set("graphics.window_height", std::to_string(h));
        }
        else if (a == "--fullscreen") set("graphics.display_mode", "borderless");
        else if (a == "--display-mode" && i + 1 < argc) set("graphics.display_mode", argv[++i]);
        else if (a == "--monitor" && i + 1 < argc) set("graphics.monitor", argv[++i]);
        else if (a == "--show-fps") set("graphics.show_fps", "true");
        else if (a == "--gamma" && i + 1 < argc) set("graphics.gamma", argv[++i]);
        else if (a == "--brightness" && i + 1 < argc) set("graphics.brightness", argv[++i]);
        else if (a == "--resize-at" && i + 2 < argc) {
            Options::WindowAction act{std::atoll(argv[++i]), 0, 0};
            if (!parse_size(argv[++i], act.w, act.h) || act.w < 160 || act.h < 120) {
                std::fprintf(stderr, "bad --resize-at size %s (WxH)\n", argv[i]);
                std::exit(2);
            }
            o.window_actions.push_back(act);
        }
        else if (a == "--fullscreen-at" && i + 1 < argc) o.window_actions.push_back({std::atoll(argv[++i]), 0, 0});
        else if (a == "--compare-at" && i + 1 < argc) o.compare_frames.push_back(std::atoll(argv[++i]));
        else if (a == "--intro") o.intro = true;
        else if (a == "--renderer" && i + 1 < argc) set("graphics.renderer", argv[++i]);
        else if (a == "--preset" && i + 1 < argc) set("graphics.preset", argv[++i]);
        else if (a == "--scale" && i + 1 < argc) set("graphics.scale_mode", argv[++i]);
        else if (a == "--widescreen" && i + 1 < argc) set("graphics.widescreen", argv[++i]);
        else if (a == "--filter" && i + 1 < argc) set("graphics.output_filter", argv[++i]);
        else if (a == "--internal-res" && i + 1 < argc) set("graphics.internal_res", argv[++i]);
        else if (a == "--true-color") set("graphics.true_color", "true");
        else if (a == "--precise-geometry") set("graphics.precise_geometry", "true");
        else if (a == "--texture-filter" && i + 1 < argc) set("graphics.texture_filter", argv[++i]);
        else if (a == "--no-vsync") set("graphics.vsync", "off");
        else if (a == "--hd-backgrounds") set("graphics.hd_backgrounds", "true");
        else if (a == "--seamless-bg") set("graphics.seamless_bg", "true");
        else if (a == "--texture-pack" && i + 1 < argc) set("graphics.texture_pack", argv[++i]);
        else if (a == "--dump-textures" && i + 1 < argc) o.dump_textures = argv[++i];
        else if (a == "--fast-forward-speed" && i + 1 < argc) set("system.fast_forward_speed", argv[++i]);
        else if (a == "--encounters" && i + 1 < argc) set("gameplay.encounters", argv[++i]);
        else if (a == "--game-speed" && i + 1 < argc) set("gameplay.game_speed", argv[++i]);
        else if (a == "--god-mode") set("gameplay.god_mode", "true");
        else if (a == "--xp-multiplier" && i + 1 < argc) set("gameplay.xp_multiplier", argv[++i]);
        else if (a == "--text-speed" && i + 1 < argc) set("gameplay.text_speed", argv[++i]);
        else if (a == "--screenshot-every" && i + 2 < argc) {
            o.shot_every = std::atoi(argv[++i]);
            o.shot_dir = argv[++i];
        }
        else if (a == "--press" && i + 1 < argc) {
            std::string spec = argv[++i];
            auto at = spec.find('@'), plus = spec.find('+');
            uint16_t bit = button_from_name(spec.substr(0, at));
            if (!bit || at == std::string::npos) {
                std::fprintf(stderr, "bad --press %s\n", spec.c_str());
                std::exit(2);
            }
            int64_t from = std::stoll(spec.substr(at + 1, plus == std::string::npos ? std::string::npos : plus - at - 1));
            int64_t len = plus == std::string::npos ? 6 : std::stoll(spec.substr(plus + 1));
            o.presses.push_back({bit, from, from + len});
        }
        else if (a == "--load-state" && i + 1 < argc) o.load_state = argv[++i];
        else if (a == "--vram-dump" && i + 1 < argc) o.vram_dump = argv[++i];
        else if (a == "--trace-io" && i + 1 < argc) {
            std::string r = argv[++i];
            auto colon = r.find(':');
            o.trace_lo = static_cast<uint32_t>(std::stoul(r.substr(0, colon), nullptr, 16));
            o.trace_hi = static_cast<uint32_t>(std::stoul(r.substr(colon + 1), nullptr, 16));
        }
    }
    return o;
}

// Ctrl+C or SIGTERM asks the frame loop to stop; a second one exits at once, in case the loop is stuck (for
// example in a present the compositor never completes).
std::atomic<bool> g_quit_requested{false};

void on_quit_signal(int) {
    if (g_quit_requested.exchange(true)) std::_Exit(130);
}

}  // namespace

int main(int argc, char** argv) {
#if defined(DW3_ANDROID)
    dw3setup::android::init_environment();  // before anything reads or writes the user data directory
    dw3setup::android::capture_log();       // shown when the renderer cannot start
#endif
    // Arguments are UTF-8 on every platform (on Windows main() would otherwise get them in the ANSI code page).
    std::vector<std::string> args = dw3::platform::command_line_utf8(argc, argv);
    std::vector<char*> arg_ptrs;
    for (std::string& a : args) arg_ptrs.push_back(a.data());
    Options opt = parse(static_cast<int>(arg_ptrs.size()), arg_ptrs.data());
    // Settings: defaults, then the file, then flags. Audit runs and --no-config never touch the user's file.
    std::filesystem::path config_file;
    dw3app::Settings stored;
    if (!opt.no_config && (opt.config_path.empty() ? opt.max_frames < 0 : true)) {
        config_file = opt.config_path.empty() ? dw3app::default_settings_path() : dw3::platform::path_from_utf8(opt.config_path);
        dw3app::LoadReport report;
        stored = dw3app::load_settings_file(config_file, report);
        for (const std::string& m : report.messages) SDL_Log("settings: %s", m.c_str());
        if (!report.file_found) {
            std::string err;
#if defined(DW3_ANDROID)
            // First start on a phone: the quality-of-life options on, so the game plays smoother than the original
            // out of the box. All of them can be changed (or set back to the original) in the in-game menu.
            for (const auto& [id, value] : {std::pair<const char*, const char*>{"graphics.preset", "enhanced"},
                                            {"graphics.internal_res", "2"},
                                            {"graphics.widescreen", "16:9"},
                                            {"gameplay.encounters", "half"},
                                            {"gameplay.xp_multiplier", "2x"},
                                            {"gameplay.bits_multiplier", "2x"},
                                            {"gameplay.battle_speed", "2x"},
                                            {"gameplay.minimap", "true"},
                                            {"gameplay.text_speed", "fast"},
                                            {"system.fast_forward_speed", "4x"},
                                            {"system.more_digimon", "true"},
                                            {"system.resume", "true"}})
                if (!dw3app::set_text(stored, *dw3app::find_setting(id), value, err)) SDL_Log("settings: %s", err.c_str());
#endif
            if (dw3app::save_settings_file(config_file, stored, err)) SDL_Log("created %s", dw3::platform::path_to_utf8(config_file).c_str());
            else SDL_Log("settings: %s", err.c_str());
        }
    }
#if defined(DW3_ANDROID)
    // Phones set up before the 2x default got the Enhanced preset's 4x, which makes battles stutter (they render every
    // emulated frame, twice as many at 2x battle speed). Lowered once; the settings screen can raise it again.
    {
        const std::filesystem::path marker = dw3::platform::user_data_dir() / "phone-tuning-1";
        std::error_code marker_ec;
        if (!config_file.empty() && !std::filesystem::exists(marker, marker_ec)) {
            std::string err;
            if (stored.graphics.internal_res > 2 && dw3app::set_text(stored, *dw3app::find_setting("graphics.internal_res"), "2", err))
                dw3app::save_settings_file(config_file, stored, err);
            std::ofstream(marker, std::ios::binary) << "1\n";
        }
    }
#endif
    dw3app::Settings active = stored;
#if defined(DW3_ANDROID)
    // A phone has no windows: the game always fills the screen.
    if (active.graphics.display_mode == 0) active.graphics.display_mode = 1;
#endif
    {
        // The preset first, so that the other flags override its members whatever their order.
        auto apply_flag = [&](const std::pair<std::string, std::string>& f) {
            const dw3app::SettingInfo* info = dw3app::find_setting(f.first);
            std::string err;
            if (!info || !dw3app::set_text(active, *info, f.second, err)) {
                std::fprintf(stderr, "bad value for %s: %s\n", f.first.c_str(), err.c_str());
                std::exit(2);
            }
        };
        for (const auto& f : opt.overrides)
            if (f.first == "graphics.preset") apply_flag(f);
        for (const auto& f : opt.overrides)
            if (f.first != "graphics.preset") apply_flag(f);
    }
    SDL_Log("DW3Recomp starting (os=%s arch=%s)", dw3::platform::os_name(dw3::platform::host_os()).data(),
            dw3::platform::arch_name(dw3::platform::host_arch()).data());

    // The disc: --disc, else the one the setup saved, else the checkout's own copy. With none, the setup window opens (not in
    // audit runs, which must not wait for a person).
    auto disc_usable = [](const std::string& p) { return dw3setup::check_disc(dw3::platform::path_from_utf8(p)).ok(); };
#if defined(DW3_ANDROID)
    // Earlier personal builds unpacked their owner's disc here, and the setup was never asked for it: keep using it.
    if (opt.disc.empty() && active.system.disc_path.empty()) {
        const std::filesystem::path earlier = dw3::platform::user_data_dir() / "bundle" / "disc.cue";
        std::error_code ec;
        if (std::filesystem::exists(earlier, ec)) opt.disc = dw3::platform::path_to_utf8(earlier);
    }
#endif
    std::optional<std::string> disc = dw3setup::locate_disc(opt.disc, active.system.disc_path, "game/Digimon World 3 (USA).cue", disc_usable);
    // Without recompiled code in the executable the game is a module built from the disc (see module_build.h).
    std::optional<dw3setup::PrepareSetup> prepare;
    std::filesystem::path prepared_module;
    if (!dw3::host::Host::has_linked_code() && opt.module.empty()) {
        const std::string build_id = dw3setup::make_build_id(DW3_VERSION, kGameConfigToml, dw3setup::retail_usa().exe_sha256);
        prepared_module = dw3setup::module_path(dw3::platform::user_data_dir(), build_id, dw3::platform::host_os());
        std::error_code module_ec;
        if (!std::filesystem::exists(prepared_module, module_ec)) {
#if defined(DW3_ANDROID)
            std::string toolchain_error;
            auto toolchain = dw3setup::android::toolchain(dw3::platform::user_data_dir(), toolchain_error);
            if (!toolchain) {
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Digimon World 3", toolchain_error.c_str(), nullptr);
                return 1;
            }
#else
            const char* base = SDL_GetBasePath();
            auto toolchain = dw3setup::find_toolchain(base ? dw3::platform::path_from_utf8(base) : std::filesystem::path());
            if (!toolchain) {
                std::fprintf(stderr, "this installation is incomplete: the toolchain folder next to the program is missing\n");
                return 1;
            }
#endif
            prepare = dw3setup::PrepareSetup{*toolchain, kGameConfigToml, build_id, false};
        }
    }
    if (opt.prepare) {
        if (!prepare) {
            std::fprintf(stderr, "the game is already prepared\n");
            return 0;
        }
        if (!disc) {
            std::fprintf(stderr, "no disc image: pass --disc PATH\n");
            return 1;
        }
        dw3setup::PrepareConfig config;
        config.user_data = dw3::platform::user_data_dir();
        config.disc = dw3::platform::path_from_utf8(*disc);
        config.game_config = prepare->game_config;
        config.toolchain = prepare->toolchain;
        config.build_id = prepare->build_id;
        config.jobs = std::max(2u, std::thread::hardware_concurrency());
        config.run = [](const std::vector<std::string>& command, const std::atomic<bool>& cancel) { return dw3setup::run_process(command, cancel); };
        dw3setup::ModulePreparer preparer(std::move(config));
        std::atomic<bool> done{false};
        std::thread reporter([&] {
            std::string last;
            while (!done) {
                const auto snap = preparer.snapshot();
                if (snap.status != last) std::fprintf(stderr, "%s\n", (last = snap.status).c_str());
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }
        });
        const dw3setup::PrepareResult result = preparer.run();
        done = true;
        reporter.join();
        if (!result.ok) {
            std::fprintf(stderr, "%s\n", result.error.c_str());
            return 1;
        }
        std::fprintf(stderr, "prepared %s\n", dw3::platform::path_to_utf8(result.module).c_str());
        return 0;
    }
    // HD backgrounds that were asked for (in the setup, or by turning them on in the settings) but are not built yet: the
    // setup opens for them alone. Phones have no --setup, and building them takes hours and may be stopped.
    bool hd_only = false;
#if defined(DW3_ANDROID)
    hd_only = disc && !prepare && !opt.setup && opt.max_frames < 0 && active.graphics.hd_backgrounds &&
              !dw3setup::hd_pack_complete(dw3::platform::user_data_dir());
#endif
    if (opt.setup || !disc || prepare || hd_only) {
        if (opt.max_frames >= 0) {
            std::fprintf(stderr, "%s\n", prepare ? "the game is not prepared: run once without --frames, or with --prepare, to build it from the disc"
                                                : "no disc image: pass --disc PATH, or run without --frames to open the setup");
            return 1;
        }
        dw3setup::WizardLaunch launch;
        launch.initial_disc = disc ? *disc : active.system.disc_path;
        launch.user_data = dw3::platform::user_data_dir();
        launch.prepare = prepare;
        if (launch.prepare) launch.prepare->disc_verified = disc.has_value() && !opt.setup;
        launch.screenshot_dir = opt.setup_shots;
        launch.hd_only = hd_only;
        const dw3setup::WizardOutcome outcome = dw3setup::run_setup_wizard(launch);
        if (!outcome.completed) return opt.setup || hd_only ? 0 : 1;
        auto store = [&](const char* id, const std::string& value) {
            for (dw3app::Settings* target : {&stored, &active}) {
                std::string err;
                if (!dw3app::set_text(*target, *dw3app::find_setting(id), value, err)) SDL_Log("settings: %s", err.c_str());
            }
        };
        store("system.disc_path", outcome.disc_path);
        if (outcome.hd_backgrounds) {
            store("graphics.texture_pack", dw3setup::kPackName);
            store("graphics.hd_backgrounds", "true");
        } else if (hd_only) {
            store("graphics.hd_backgrounds", "false");  // "Not now": not offered again until they are turned on again
        }
        if (!config_file.empty()) {
            std::string err;
            if (!dw3app::save_settings_file(config_file, stored, err)) SDL_Log("settings: %s", err.c_str());
        }
        disc = outcome.disc_path;
    }
    dw3::host::Config cfg;
    cfg.disc_path = *disc;
    cfg.module_path = !opt.module.empty() ? opt.module : dw3::platform::path_to_utf8(prepared_module);
    cfg.card_mode = active.system.memcards ? dw3::host::CardMode::Files : dw3::host::CardMode::None;
    cfg.card_path = {active.system.memcard1, active.system.memcard2};
    if (active.system.more_digimon) {
        dw3::host::digipool::Build pool;
        std::string perr;
        if (dw3::host::digipool::build(*disc, pool, perr)) {
            SDL_Log("more digimon: %zu forms", pool.forms.size());
            cfg.disc_mod = std::make_shared<dw3::host::DiscMod>(std::move(pool.mod));
        } else {
            SDL_Log("more digimon: %s", perr.c_str());
        }
    }
    cfg.trace_bios = opt.trace_bios;
    cfg.trace_lo = opt.trace_lo;
    cfg.trace_hi = opt.trace_hi;
    cfg.log = [](const std::string& s) { SDL_Log("%s", s.c_str()); };
    std::string error;
    auto host = dw3::host::Host::create(cfg, error);
    if (!host) {
        SDL_Log("%s", error.c_str());
        return 1;
    }
    dw3::Machine& machine = host->machine();
    dw3::Bios& bios = host->bios();
    // Audit runs skip the intro FMV with START at frame 300 unless --intro is given.
    if (opt.max_frames >= 0 && !opt.intro) opt.presses.push_back({dw3::kPadStart, 300, 306});

    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    SDL_SetHint(SDL_HINT_APP_ID, "dw3recomp");  // matches dw3recomp.desktop, so Linux desktops show its icon
    std::signal(SIGINT, on_quit_signal);
    std::signal(SIGTERM, on_quit_signal);
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMEPAD)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }
    const bool unpaced = opt.uncapped || opt.max_frames >= 0;
    dw3app::FastForwardInput fast_forward;
    // What the presenter should do for a configuration; vsync is off whenever the run is not paced to the display.
    dw3app::TexturePackCache texture_packs;
    dw3app::StageLibraryCache stage_libraries;
    // The field is pre-rendered art and sprites: a high 3D scale buys nothing there and costs a lot of GPU memory and
    // bandwidth, so while a field runs the internal resolution is limited to what its HD images and filter can use.
    bool in_field = false;
    // Battles (and their results screens) and walking the field may run faster than the rest of the game:
    // gameplay.battle_speed and gameplay.field_speed.
    bool in_battle = false;
    auto speed_choice = [&](const dw3app::Settings& st) {
        return std::max({st.gameplay.game_speed, in_battle ? st.gameplay.battle_speed : 0,
                         in_field ? st.gameplay.field_speed : 0});
    };
    auto present_options = [&](const dw3app::Settings& st) {
        dw3app::PresentOptions po;
        const auto& g = st.graphics;
        po.vsync = unpaced || fast_forward.active() || speed_choice(st) != 0 ? dw3app::VsyncMode::Off
                                                                                       : static_cast<dw3app::VsyncMode>(g.vsync);
        po.linear = g.output_filter >= 1;
        po.post = dw3app::post_fx_from(g);
        po.true_color = g.true_color;
        po.texture_filter = g.texture_filter;
        po.precise_geometry = g.precise_geometry;
        po.widescreen = static_cast<dw3::WideAspect>(g.widescreen);
        po.texture_pack = texture_packs.get(g);
        po.stage_library = stage_libraries.get(g, *disc, st.gameplay.minimap);
        po.internal_res = g.internal_res;
        if (in_field) {
            const int usable = po.texture_pack ? po.texture_pack->scale() : po.texture_filter == 2 ? 2 : 1;
            po.internal_res = std::min(g.internal_res, std::max(usable, 1));
        }
#ifdef __ANDROID__
        // Battles are 3D and drawn at the full internal resolution: on a phone 4x and up (Remaster is 8x) cannot keep 60
        // frames a second, and a phone screen shows little of the difference, so phones draw them at 2x at most.
        else {
            po.internal_res = std::min(g.internal_res, 2);
        }
#endif
        po.seamless_bg = g.seamless_bg;
        const char* modes[] = {"fit", "integer", "stretch"};
        dw3::parse_scale_mode(modes[g.scale_mode], po.scale);
        return po;
    };
    SDL_Window* window = nullptr;
    std::unique_ptr<dw3app::Presenter> presenter = dw3app::create_presenter(
        "Digimon World 3 Recomp", active.graphics.window_width, active.graphics.window_height,
        static_cast<dw3app::RendererChoice>(active.graphics.renderer), present_options(active), [](const std::string& s) { SDL_Log("%s", s.c_str()); },
        window);
    if (!presenter) {
        SDL_Log("no presentation path available");
        return 1;
    }
    SDL_Log("presenting with %s", presenter->name());
#if defined(DW3_ANDROID)
    if (std::string(presenter->name()).find("software") != std::string::npos)
        dw3setup::android::show_log("The GPU renderer did not start");
#endif
    dw3app::MonitorList monitors;
    double refresh_hz = 0.0;
    bool display_hdr = false;
    auto refresh_display_state = [&] {
        monitors = dw3app::query_monitors(window);
        refresh_hz = dw3app::window_refresh_hz(window);
        display_hdr = dw3app::window_hdr_enabled(window);
    };
    dw3app::apply_display_settings(window, active.graphics);
    refresh_display_state();
    int last_fullscreen_mode = active.graphics.display_mode != 0 ? active.graphics.display_mode : 1;
    presenter->attach(machine.gpu());
    // The field minimap (gameplay.minimap) and how many of its checks found the map unchanged.
    dw3app::Minimap minimap;
    uint64_t minimap_seen = 0;
    int minimap_stale = 0;
    // Where the minimap is on screen (w = 0 while hidden), and whether a tap on it made it large.
    int minimap_x = 0, minimap_y = 0, minimap_w = 0, minimap_h = 0;
    bool minimap_large = false;
    // The party HUD (gameplay.party_hud).
    dw3app::PartyHud party_hud;
    // The battle HUD (gameplay.battle_hud).
    dw3app::BattleHud battle_hud;
    // The story guide (gameplay.story_guide).
    dw3app::StoryGuide story_guide;
#if defined(DW3_ANDROID)
    // On-screen controls; they hide while a gamepad is used and come back when the screen is touched.
    dw3app::TouchControls touch;
    presenter->set_touch_controls(&touch);
    // The phone's own vibrator, which SDL lists as a haptic device.
    SDL_Haptic* vibrator = nullptr;
    if (SDL_InitSubSystem(SDL_INIT_HAPTIC)) {
        int count = 0;
        if (SDL_HapticID* ids = SDL_GetHaptics(&count)) {
            for (int i = 0; i < count && !vibrator; ++i) {
                vibrator = SDL_OpenHaptic(ids[i]);
                if (vibrator && !SDL_InitHapticRumble(vibrator)) {
                    SDL_CloseHaptic(vibrator);
                    vibrator = nullptr;
                }
            }
            SDL_free(ids);
        }
    }
    uint32_t touch_presses = 0;
#endif
    const bool software_presenter = std::string(presenter->name()).find("software") != std::string::npos;
    if (software_presenter && (active.graphics.hd_backgrounds || active.graphics.seamless_bg || !opt.dump_textures.empty()))
        SDL_Log("texture replacement, seamless backgrounds and dumping need the GPU renderer; ignored");
    if (!opt.dump_textures.empty() && presenter->set_texture_dump(opt.dump_textures))
        SDL_Log("recording background images for %s", opt.dump_textures.c_str());
    bool precise_installed = false;
    // The GTE side of precise geometry is installed the first time it is wanted and then left in place; the renderer
    // decides per configuration whether to use it.
    auto ensure_precise = [&](const dw3app::Settings& st) {
        if (!st.graphics.precise_geometry || precise_installed) return;
        if (software_presenter) {
            SDL_Log("precise geometry needs the GPU renderer; ignored");
            return;
        }
        machine.enable_precise_geometry();
        precise_installed = true;
    };
    ensure_precise(active);

    dw3app::AudioOutput audio;
    audio.open(opt.uncapped || (opt.max_frames >= 0 && !opt.audio), active.audio.mute, active.audio.device,
               active.audio.volume);
    audio.set_speed(dw3app::game_speed_multiplier(speed_choice(active)));

    // Live changes of settings: one function applies whatever changed.
    struct LiveSink final : dw3app::SettingsSink {
        std::function<bool(const dw3app::Settings&, std::span<const dw3app::SettingInfo* const>)> fn;
        bool apply(const dw3app::Settings& now, std::span<const dw3app::SettingInfo* const> changed) override { return fn(now, changed); }
    } sink;
    dw3app::SettingsController settings(stored, active, &sink, config_file);
    dw3app::input::HostInput host_input(settings, [&](const std::string& message) { presenter->notify(message); });
    dw3app::ingame::FieldMenuSettings settings_screen(machine, settings, &host_input);
    settings_screen.set_display_context(&monitors, presenter->supports_adaptive_vsync());
#if defined(DW3_ANDROID)
    settings_screen.set_phone(true);
#endif
    dw3app::ingame::GameplayHooks gameplay(machine, settings);
    dw3app::ingame::AudioGroups audio_groups(machine, settings);
    sink.fn = [&](const dw3app::Settings& now, std::span<const dw3app::SettingInfo* const> changed) {
        bool ok = true, graphics = false, display = false;
        for (const dw3app::SettingInfo* info : changed) {
            const std::string_view id = info->id;
            if (id == "graphics.display_mode" || id == "graphics.monitor" || id.starts_with("graphics.window_") ||
                id.starts_with("graphics.fullscreen_")) display = true;
            else if (id == "gameplay.game_speed" || id == "gameplay.battle_speed" || id == "gameplay.field_speed") {
                audio.set_speed(dw3app::game_speed_multiplier(speed_choice(now)));
                graphics = true;  // vsync is off while the game runs faster than the display
            }
            else if (id == "audio.mute") audio.set_muted(now.audio.mute);
            else if (id == "audio.volume") audio.set_volume(now.audio.volume);
            else if (id == "audio.music_volume" || id == "audio.sfx_volume") audio_groups.apply();
            else if (id == "audio.device") audio.set_device(now.audio.device);
            else if (id.starts_with("controls.")) host_input.settings_changed();
            else if (id.starts_with("graphics.")) graphics = true;  // presentation, filters and the presets built from them
        }
        if (display) {
            dw3app::apply_display_settings(window, now.graphics);
            refresh_display_state();
        }
        if (graphics) {
            ensure_precise(now);
            ok = presenter->update_options(present_options(now), machine.gpu());
        }
        return ok;
    };

    // Reads a state file; on failure `why` gets a short reason for the on-screen message.
    auto read_state_file = [](const std::string& path, std::vector<uint8_t>& data, std::string* why = nullptr) {
        std::string err;
        if (dw3::savestate::read_file(path, data, err)) return true;
        SDL_Log("%s", err.c_str());
        if (why) *why = err;
        return false;
    };
    bool pacing_reset = false;  // a state was loaded: emulated time jumped, so restart the real-time pacing
    if (!opt.load_state.empty()) {
        std::vector<uint8_t> data;
        if (!read_state_file(opt.load_state, data)) return 1;
        std::string load_error;
        host->load_state(std::move(data), [&](const std::string& e) { load_error = e; });
        if (!load_error.empty()) {
            SDL_Log("cannot load %s: %s", opt.load_state.c_str(), load_error.c_str());
            return 1;
        }
        SDL_Log("loaded state %s", opt.load_state.c_str());
        presenter->notify("Loaded " + dw3::platform::path_to_utf8(dw3::platform::path_from_utf8(opt.load_state).filename()));
    }

    // The game the last run left off at (system.resume), if the player wants it back.
    // More Digimon changes the game's files, so its states cannot be loaded without it, nor the others with it: each
    // has its own folder.
    std::filesystem::path state_dir = dw3::platform::user_data_dir() / "states";
    if (cfg.disc_mod) state_dir /= "more-digimon";
    const std::filesystem::path resume_path = state_dir / "resume.state";
    if (opt.load_state.empty() && opt.max_frames < 0 && active.system.resume && std::filesystem::exists(resume_path)) {
        const SDL_MessageBoxButtonData buttons[] = {{SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Continue"},
                                                    {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Start normally"}};
        const SDL_MessageBoxData box{SDL_MESSAGEBOX_INFORMATION, window, "Digimon World 3",
                                     "Continue where you left off last time?", 2, buttons, nullptr};
        int choice = 0;
        std::vector<uint8_t> data;
        if (SDL_ShowMessageBox(&box, &choice) && choice == 1 && read_state_file(dw3::platform::path_to_utf8(resume_path), data)) {
            host->load_state(std::move(data), [&](const std::string& e) {
                if (e.empty()) presenter->notify("Continued where you left off");
                else SDL_Log("cannot load the resume state: %s", e.c_str());
            });
        }
    }

    host_input.script = &opt.presses;
    dw3app::ingame::AutoBattlePad pad(host_input, machine, settings);
    machine.sio().set_pad_source(0, &pad);
    std::size_t funcs = 0;
    for (const auto& segment : host->segments()) funcs += segment.func_count;
    SDL_Log("recompiled code: %zu segments, %zu functions", host->segments().size(), funcs);
    host->on_tty = [](const std::string& s) { SDL_Log("[game] %s", s.c_str()); };

    auto shutdown = [&](int code) -> int {
        if (!opt.dump_textures.empty()) {
            std::string dump_error;
            if (presenter->write_texture_dump(dump_error)) SDL_Log("wrote texture dump to %s", opt.dump_textures.c_str());
            else SDL_Log("texture dump failed: %s", dump_error.c_str());
        }
        if (!opt.vram_dump.empty()) {
            std::vector<uint32_t> v;
            machine.gpu().snapshot_vram(v);
            if (SDL_Surface* s = SDL_CreateSurfaceFrom(dw3::kVramWidth, dw3::kVramHeight, SDL_PIXELFORMAT_ABGR8888,
                                                       v.data(), dw3::kVramWidth * 4)) {
                SDL_SaveBMP(s, opt.vram_dump.c_str());
                SDL_DestroySurface(s);
                SDL_Log("saved VRAM dump %s", opt.vram_dump.c_str());
            }
        }
        SDL_Log("gpu: commands=%llu primitives=%llu display=%dx%d enabled=%d",
                static_cast<unsigned long long>(machine.gpu().commands()),
                static_cast<unsigned long long>(machine.gpu().primitives()), machine.gpu().display().width,
                machine.gpu().display().height, machine.gpu().display().enabled);
        SDL_Log("exit: frames=%llu cycles=%lld bios_calls=%llu irqs=%llu lookups=%llu",
                static_cast<unsigned long long>(machine.video().frame_count()),
                static_cast<long long>(machine.ctx().cycles), static_cast<unsigned long long>(bios.calls()),
                static_cast<unsigned long long>(bios.interrupts_delivered()),
                static_cast<unsigned long long>(machine.lookups()));
        audio.close();
        machine.gpu().set_rasterizer(nullptr);
        presenter.reset();
        SDL_DestroyWindow(window);
        SDL_Quit();
        return code;
    };
    // The game owns the main thread; each emulated VBLANK pumps the window and presents.
    dw3app::Capture capture;
    auto save_capture = [&](const std::string& path) {
        if (capture.rgba.empty()) return false;
        SDL_Surface* s = SDL_CreateSurfaceFrom(capture.w, capture.h, SDL_PIXELFORMAT_ABGR8888, capture.rgba.data(),
                                               capture.w * 4);
        if (!s) return false;
        bool ok = SDL_SaveBMP(s, path.c_str());
        SDL_DestroySurface(s);
        return ok;
    };
    int state_slot = 1;
    auto slot_path = [&] { return dw3::platform::path_to_utf8(state_dir / ("slot" + std::to_string(state_slot) + ".state")); };
    // Saves are encoded and written on the host's worker thread; it hands the outcome back here and the frame
    // loop shows it. Declared static so it outlives the host, whose destructor finishes the queued saves.
    struct SaveResults {
        std::mutex mutex;
        std::vector<std::string> messages;
        std::array<int, 10> in_flight{};  // saves not yet on disk, per slot
    };
    static SaveResults saves;
    // system.resume: the running game is saved to resume_path every minute of play and when the app is sent away.
    static std::atomic<bool> resume_saving{false};
    uint64_t next_resume_save = 3600;
    auto save_resume = [&] {
        if (!settings.active().system.resume || resume_saving.exchange(true)) return;
        const std::string path = dw3::platform::path_to_utf8(resume_path);
        host->save_state_async([path](std::vector<uint8_t> file, const std::string& err) {
            std::string werr;
            if (!err.empty() || !dw3::savestate::write_file(path + ".part", file, werr)) {
                SDL_Log("cannot keep the resume state: %s", (err.empty() ? werr : err).c_str());
            } else {
                std::error_code ec;
                std::filesystem::rename(dw3::platform::path_from_utf8(path + ".part"), dw3::platform::path_from_utf8(path), ec);
            }
            resume_saving = false;
        });
    };
    auto save_slot = [&] {
        const std::string path = slot_path();
        const int slot = state_slot;
        {
            std::lock_guard lock(saves.mutex);
            ++saves.in_flight[static_cast<std::size_t>(slot)];
        }
        host->save_state_async([path, slot](std::vector<uint8_t> file, const std::string& err) {
            std::string werr, message;
            if (!err.empty()) {
                SDL_Log("cannot save state: %s", err.c_str());
                message = "Save failed: " + err;
            } else if (!dw3::savestate::write_file(path, file, werr)) {
                SDL_Log("cannot save state: %s", werr.c_str());
                message = "Save failed: " + werr;
            } else {
                SDL_Log("saved state %s", path.c_str());
                message = "Saved slot " + std::to_string(slot);
            }
            std::lock_guard lock(saves.mutex);
            --saves.in_flight[static_cast<std::size_t>(slot)];
            saves.messages.push_back(std::move(message));
        });
    };
    auto select_slot = [&] {
        SDL_Log("state slot %d", state_slot);
        presenter->notify("Slot " + std::to_string(state_slot) +
                          (std::filesystem::exists(dw3::platform::path_from_utf8(slot_path())) ? "" : " (empty)"));
    };
    auto load_slot = [&] {
        const std::string path = slot_path();
        const int slot = state_slot;
        {
            std::lock_guard lock(saves.mutex);
            if (saves.in_flight[static_cast<std::size_t>(slot)] > 0) {
                presenter->notify("Slot " + std::to_string(slot) + " is still saving");
                return;
            }
        }
        if (!std::filesystem::exists(dw3::platform::path_from_utf8(path))) {
            SDL_Log("slot %d is empty", slot);
            presenter->notify("Slot " + std::to_string(slot) + " is empty");
            return;
        }
        std::vector<uint8_t> data;
        std::string why;
        if (!read_state_file(path, data, &why)) {
            presenter->notify("Load failed: " + why);
            return;
        }
        host->load_state(std::move(data), [&, path, slot](const std::string& e) {
            if (e.empty()) {
                pacing_reset = true;
                SDL_Log("loaded state %s", path.c_str());
                presenter->notify("Loaded slot " + std::to_string(slot));
            } else {
                SDL_Log("cannot load %s: %s", path.c_str(), e.c_str());
                presenter->notify("Load failed: " + e);
            }
        });
    };
    // Switches between windowed and the fullscreen mode used last (borderless to begin with).
    auto toggle_fullscreen = [&] {
        const int mode = settings.active().graphics.display_mode;
        if (mode != 0) last_fullscreen_mode = mode;
        const int next = mode != 0 ? 0 : last_fullscreen_mode;
        settings.set("graphics.display_mode", next == 0 ? "windowed" : next == 1 ? "borderless" : "exclusive");
        SDL_Log("display mode %d", next);
    };
    auto toggle_fast_forward_latch = [&] {
        fast_forward.toggle_latch();
        const double mult = dw3app::fast_forward_multiplier(settings.active().system.fast_forward_speed);
        presenter->notify(fast_forward.latched()
                              ? (mult > 0 ? "Fast-forward on (" + std::to_string(static_cast<int>(mult)) + "x)" : std::string("Fast-forward on (unlimited)"))
                              : std::string("Fast-forward off"));
    };
    [[maybe_unused]] auto toggle_auto_battle = [&] {  // the touch controls' AUTO button
        const bool on = !settings.active().gameplay.auto_battle;
        settings.set("gameplay.auto_battle", on ? "true" : "false");
        presenter->notify(on ? "Auto-battle on" : "Auto-battle off");
    };
    auto cycle_game_speed = [&] {
        const int next = (settings.active().gameplay.game_speed + 1) % 4;
        const std::string value = std::to_string(next + 1) + "x";
        settings.set("gameplay.game_speed", value);
        presenter->notify("Game speed " + value);
    };
    constexpr uint32_t kGameMode = 0x800554D0;
    settings_screen.on_action = [&](dw3app::ingame::ScreenAction action) {  // the phone list's Save State and Load State
        constexpr uint32_t kTitleMode = 0xE;
        if (action == dw3app::ingame::ScreenAction::LoadState) load_slot();
        else if (dw3_read32(&machine.ctx(), kGameMode) == kTitleMode) presenter->notify("Start a game first");
        else save_slot();
    };
    settings_screen.on_restart_needed = [&](const dw3app::SettingInfo& info) {
        presenter->notify(std::string(info.label) + " changes at the next start. Save your game first.");
    };
    host_input.hotkeys = {toggle_fast_forward_latch, cycle_game_speed, [&] {
                              const std::string mode = settings.toggle_comparison();
                              SDL_Log("visual preset: %s", mode.c_str());
                              presenter->notify("Visual preset: " + mode);
                          }};
    dw3app::Pacer pacer;
    dw3app::PresentCadence present_cadence;
    bool pacer_started = false, fast_forwarding = false, display_changed = false, fps_shown = false;
    uint64_t fps_window_start = SDL_GetTicksNS();
    uint64_t last_shown_ns = 0;  // when the last present returned
    int fps_frames = 0;
    constexpr uint64_t kFpsWindowNs = 500'000'000;
    dw3app::FrameStats frame_stats;
    uint64_t callback_returned_ns = 0;
    int64_t present_total_ns = 0;
    auto on_frame = [&](uint64_t frame) {
        const uint64_t callback_began_ns = SDL_GetTicksNS();
        const int64_t emulation_ns = callback_returned_ns ? static_cast<int64_t>(callback_began_ns - callback_returned_ns) : -1;
        int64_t sleep_ns = 0;
        struct StatsGuard {
            std::function<void()> finish;
            ~StatsGuard() { finish(); }
        } stats_guard{[&] {
            if (opt.frame_stats && emulation_ns >= 0) {
                frame_stats.series("emu").add(emulation_ns);
                frame_stats.series("present").add(present_total_ns);
                frame_stats.series("sleep").add(sleep_ns);
                frame_stats.series("host").add(emulation_ns + static_cast<int64_t>(SDL_GetTicksNS() - callback_began_ns) - sleep_ns);
            }
            callback_returned_ns = SDL_GetTicksNS();
        }};
        host_input.frame = static_cast<int64_t>(frame);
        settings_screen.apply_pending();
        settings_screen.set_hdr_available(display_hdr && presenter->supports_hdr());
        for (const auto& act : opt.window_actions) {
            if (act.frame != static_cast<int64_t>(frame)) continue;
            if (act.w > 0) {
                SDL_SetWindowSize(window, act.w, act.h);
                SDL_Log("window resized to %dx%d", act.w, act.h);
            } else {
                toggle_fullscreen();
            }
        }
        for (const int64_t f : opt.compare_frames)
            if (f == static_cast<int64_t>(frame)) {
                const std::string mode = settings.toggle_comparison();
                SDL_Log("visual preset: %s", mode.c_str());
                presenter->notify("Visual preset: " + mode);
            }
        audio.pump(machine.spu());
        {
            std::lock_guard lock(saves.mutex);
            for (std::string& message : saves.messages) presenter->notify(std::move(message));
            saves.messages.clear();
        }
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT) dw3::host::Host::stop();
            if ((e.type >= SDL_EVENT_DISPLAY_FIRST && e.type <= SDL_EVENT_DISPLAY_LAST) || e.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED ||
                e.type == SDL_EVENT_WINDOW_HDR_STATE_CHANGED)
                display_changed = true;
#if defined(DW3_ANDROID)
            if (e.type == SDL_EVENT_FINGER_DOWN || e.type == SDL_EVENT_FINGER_MOTION) {
                int ww = 0, wh = 0;
                SDL_GetWindowSizeInPixels(window, &ww, &wh);
                const float x = e.tfinger.x * static_cast<float>(ww), y = e.tfinger.y * static_cast<float>(wh);
                const bool on_minimap = minimap_w > 0 && x >= static_cast<float>(minimap_x) && y >= static_cast<float>(minimap_y) &&
                                        x < static_cast<float>(minimap_x + minimap_w) && y < static_cast<float>(minimap_y + minimap_h);
                if (e.type == SDL_EVENT_FINGER_DOWN && on_minimap) {
                    minimap_large = !minimap_large;  // a tap on the minimap shows it large in the middle, another shrinks it
                } else if (e.type == SDL_EVENT_FINGER_DOWN) touch.finger_down(e.tfinger.fingerID, x, y, ww, wh);
                else touch.finger_move(e.tfinger.fingerID, x, y, ww, wh);
            } else if (e.type == SDL_EVENT_FINGER_UP || e.type == SDL_EVENT_FINGER_CANCELED) {
                touch.finger_up(e.tfinger.fingerID);
            } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                touch.set_visible(false);
            } else if (e.type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
                touch.release_all();
                save_resume();
            } else if (e.type == SDL_EVENT_DID_ENTER_FOREGROUND) {
                // The app was away: the window has a new surface, and real time moved on without the game.
                presenter->surface_changed();
                pacing_reset = true;
            }
#endif
            if (host_input.handle_event(e)) continue;
            if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
                switch (e.key.scancode) {
                    case SDL_SCANCODE_F5: save_slot(); break;
                    case SDL_SCANCODE_F7: load_slot(); break;
                    case SDL_SCANCODE_F6: state_slot = state_slot > 1 ? state_slot - 1 : 9; select_slot(); break;
                    case SDL_SCANCODE_F11: toggle_fullscreen(); break;
                    case SDL_SCANCODE_RETURN:
                        if (e.key.mod & SDL_KMOD_ALT) toggle_fullscreen();
                        break;
                    case SDL_SCANCODE_F8: state_slot = state_slot < 9 ? state_slot + 1 : 1; select_slot(); break;
                    default: break;
                }
            }
        }
        if (display_changed) {
            display_changed = false;
            refresh_display_state();
        } else if (frame % 120 == 0) {
            refresh_hz = dw3app::window_refresh_hz(window);
        }
        host_input.update();
#if defined(DW3_ANDROID)
        host_input.touch_buttons = touch.buttons();
        for (const dw3app::TouchAction action : touch.take_actions()) {
            switch (action) {
                case dw3app::TouchAction::FastForward: toggle_fast_forward_latch(); break;
                case dw3app::TouchAction::AutoBattle: toggle_auto_battle(); break;
            }
        }
        touch.set_fast_forward(fast_forward.latched());
        touch.set_auto_battle(settings.active().gameplay.auto_battle);
        touch.set_style(settings.active().controls.touch_size, settings.active().controls.touch_opacity);
        if (touch.presses() != touch_presses) {
            touch_presses = touch.presses();
            if (vibrator && settings.active().controls.touch_vibration) SDL_PlayHapticRumble(vibrator, 0.35f, 12);
        }
#endif
        fast_forward.set_held(host_input.fast_forward_held());
        if (g_quit_requested) dw3::host::Host::stop();
        const bool last = opt.max_frames >= 0 && static_cast<int64_t>(frame) >= opt.max_frames;
        const bool periodic = opt.shot_every > 0 && frame % static_cast<uint64_t>(opt.shot_every) == 0;
        const bool want_shot = periodic || (last && !opt.screenshot.empty());
        gameplay.tick();
        const uint32_t game_mode = dw3_read32(&machine.ctx(), kGameMode);
        if (const bool field = game_mode == 2, battle = game_mode == 6 || game_mode == 0x14;
            field != in_field || battle != in_battle) {
            const int before = speed_choice(settings.active());
            in_field = field;
            in_battle = battle;
            if (speed_choice(settings.active()) != before)
                audio.set_speed(dw3app::game_speed_multiplier(speed_choice(settings.active())));
            presenter->update_options(present_options(settings.active()), machine.gpu());
        }
        presenter->set_wide_mode(settings.active().graphics.widescreen != 0 ? dw3::wide_mode_for_game_mode(game_mode)
                                                                            : dw3::WideMode::Off);
        // The minimap (gameplay.minimap), in the field, a few times a second. It hides when the renderer has not
        // recognised the map for a while (a map that is still loading, or one the disc's map files do not cover).
        if (settings.active().gameplay.minimap && in_field) {
            if (frame % 4 == 0) {
                int map = 0, sx = 0, sy = 0;
                uint64_t seen = 0;
                const auto library = stage_libraries.get(settings.active().graphics, *disc, true);
                const bool known = library && library->ready() && presenter->field_position(map, sx, sy, seen);
                minimap_stale = known && seen != minimap_seen ? 0 : minimap_stale + 1;
                minimap_seen = seen;
                const dw3app::OsdImage* image = nullptr;
                int ww = 0, wh = 0;
                SDL_GetWindowSizeInPixels(window, &ww, &wh);
                const int u = std::min(ww, wh);
                if (known && minimap_stale < 8) {
                    // The party: the field's player object, whose position is in map pixels (where its feet are).
                    constexpr uint32_t kPlayerObject = 0x8004ADC0, kPlayerX = 0x58, kPlayerY = 0x5C;
                    const dw3::DisplayState& shown_area = machine.gpu().display();
                    int px = sx + shown_area.width / 2, py = sy + shown_area.height / 2;
                    if (const uint32_t player = dw3_read32(&machine.ctx(), kPlayerObject)) {
                        px = static_cast<int32_t>(dw3_read32(&machine.ctx(), player + kPlayerX));
                        py = static_cast<int32_t>(dw3_read32(&machine.ctx(), player + kPlayerY));
                    }
                    image = minimap.frame(*library, map, sx, sy, shown_area.width, shown_area.height, px, py,
                                          u * (minimap_large ? 80 : 22) / 100);
                }
                minimap_w = image ? image->w : 0;
                minimap_h = image ? image->h : 0;
                minimap_x = minimap_large ? (ww - minimap_w) / 2 : u * 5 / 100;
                minimap_y = minimap_large ? (wh - minimap_h) / 2 : u * 28 / 100;  // below L1
                presenter->set_panel(0, image, minimap_x, minimap_y, minimap.serial());
            }
        } else {
            presenter->set_panel(0, nullptr, 0, 0, 0);
            minimap_w = 0;
        }
        // The party HUD, in the field, on the right between the shoulder and the face buttons.
        if (settings.active().gameplay.party_hud && in_field) {
            if (frame % 6 == 0) {
                int ww = 0, wh = 0;
                SDL_GetWindowSizeInPixels(window, &ww, &wh);
                const int u = std::min(ww, wh);
                const dw3app::PartyState party = dw3app::read_party([&](uint32_t addr) { return dw3_read32(&machine.ctx(), addr); });
                const dw3app::OsdImage* image = party_hud.frame(party, u * 34 / 100);
                presenter->set_panel(1, image, image ? ww - u * 5 / 100 - image->w : 0, u * 30 / 100, party_hud.serial());
            }
        } else if (settings.active().gameplay.battle_hud && game_mode == 6) {
            // The battle HUD: the party's cards on the right and the enemies' bars on the left, in the space beside
            // the 4:3 picture where there is room (between the shoulder buttons and the d-pad or face buttons).
            if (frame % 3 == 0) {
                int ww = 0, wh = 0;
                SDL_GetWindowSizeInPixels(window, &ww, &wh);
                const int u = std::min(ww, wh), margin = (ww - wh * 4 / 3) / 2;
                const int width = std::clamp(margin - u * 6 / 100, u * 30 / 100, u * 38 / 100);
                const dw3app::BattleState battle = dw3app::read_battle([&](uint32_t addr) { return dw3_read32(&machine.ctx(), addr); });
                const dw3app::OsdImage* cards = battle_hud.party(battle, width);
                presenter->set_panel(1, cards, cards ? ww - u * 4 / 100 - cards->w : 0, u * 28 / 100, battle_hud.party_serial());
                const dw3app::OsdImage* bars = battle_hud.enemies(battle, width);
                presenter->set_panel(2, bars, u * 4 / 100, u * 28 / 100, battle_hud.enemies_serial());
            }
        } else {
            presenter->set_panel(1, nullptr, 0, 0, 0);
        }
        if (!(settings.active().gameplay.battle_hud && game_mode == 6)) presenter->set_panel(2, nullptr, 0, 0, 0);
        // The story guide, in the field, at the top centre between the shoulder buttons and below the app buttons. Out
        // of the way while someone talks, a scene runs or the large minimap is open.
        if (settings.active().gameplay.story_guide && in_field && !(minimap_large && minimap_w > 0) &&
            dw3_read32(&machine.ctx(), dw3app::kFieldEventBusy) == 0) {
            if (frame % 6 == 0) {
                int ww = 0, wh = 0;
                SDL_GetWindowSizeInPixels(window, &ww, &wh);
                const int u = std::min(ww, wh);
                const std::string_view hint = dw3app::story_hint([&](uint32_t addr) { return dw3_read32(&machine.ctx(), addr); });
                const int room = std::min(ww - u * 62 / 100, u * 110 / 100);
                const dw3app::OsdImage* image = story_guide.frame(hint, room, std::max(1, u / 360));
                presenter->set_panel(3, image, image ? (ww - image->w) / 2 : 0, u * 9 / 100, story_guide.serial());
            }
        } else {
            presenter->set_panel(3, nullptr, 0, 0, 0);
        }
        const auto& shown = settings.active().graphics;
        // Frame pacing "even" repeats presents only while the measured gap between back-to-back presents says the
        // display really runs at a multiple of 60 Hz; the reported refresh rate is just the hint to try.
        present_cadence.set_enabled(shown.frame_pacing == 1 && shown.vsync != 0 && !unpaced && !fast_forward.active() &&
                                    speed_choice(settings.active()) == 0);
        present_cadence.set_reported_hz(refresh_hz);
        const int planned = present_cadence.plan_frame();
        const uint64_t present_began_ns = SDL_GetTicksNS();
        // Faster than real time the frames come quicker than the display shows them, so only one per refresh is
        // presented. Where vsync cannot be turned off (most phones) every present waits for the display, so the gap is
        // counted from when the last present returned: counting from when it began, the wait itself filled the gap and
        // every frame was presented, holding the game to normal speed.
        const bool sped_up = fast_forward.active() || speed_choice(settings.active()) != 0;
        const uint64_t refresh_ns = static_cast<uint64_t>(1e9 / (refresh_hz > 0.0 ? refresh_hz : 60.0));
        const bool skip_present = sped_up && !want_shot && !unpaced && present_began_ns - last_shown_ns < refresh_ns * 9 / 10;
        const int presents = skip_present ? 0 : planned;
        if (!skip_present) {
            presenter->present(machine.gpu(), want_shot ? &capture : nullptr);
            last_shown_ns = SDL_GetTicksNS();
        }
        uint64_t last_present_ns = presents > 1 ? SDL_GetTicksNS() : 0;
        for (int again = 1; again < presents; ++again) {
            presenter->present(machine.gpu(), nullptr);
            const uint64_t done_ns = SDL_GetTicksNS();
            present_cadence.on_present_gap(static_cast<int64_t>(done_ns - last_present_ns));
            last_present_ns = done_ns;
        }
        present_total_ns = static_cast<int64_t>(SDL_GetTicksNS() - present_began_ns);
        if (present_cadence.end_frame(pacer_started && !pacing_reset ? pacer.lag_ns(SDL_GetTicksNS(), machine.ctx().cycles) : 0))
            pacing_reset = true;
        ++fps_frames;
        if (frame >= next_resume_save) {
            save_resume();
            next_resume_save = frame + 3600;
        }
        if (const uint64_t now = SDL_GetTicksNS(); now - fps_window_start >= kFpsWindowNs) {
            if (shown.show_fps) {
                const double fps = static_cast<double>(fps_frames) * 1e9 / static_cast<double>(now - fps_window_start);
                presenter->set_status(std::to_string(static_cast<int>(std::lround(fps))) + " FPS");
            } else if (fps_shown) {
                presenter->set_status("");
            }
            fps_shown = shown.show_fps;
            fps_window_start = now;
            fps_frames = 0;
        }
        if (periodic) {
            char name[64];
            std::snprintf(name, sizeof(name), "/frame_%06llu.bmp", static_cast<unsigned long long>(frame));
            save_capture(opt.shot_dir + name);
        }
        if (last) {
            if (!opt.screenshot.empty() && save_capture(opt.screenshot)) SDL_Log("saved screenshot %s", opt.screenshot.c_str());
            dw3::host::Host::stop();
        }
        // Real-time pacing against emulated time (exact NTSC/PAL frame period from the video clock). Fast-forward
        // changes the speed; the sound is dropped while it lasts so it can neither crackle nor build up latency.
        const bool ff = fast_forward.active();
        if (ff != fast_forwarding) {
            fast_forwarding = ff;
            audio.set_discard(ff);
            presenter->update_options(present_options(settings.active()), machine.gpu());
        }
        if (!unpaced || opt.audio) {
            const uint64_t now = SDL_GetTicksNS();
            if (!pacer_started || pacing_reset) {
                pacer.reset(now, machine.ctx().cycles);
                pacer_started = true;
                pacing_reset = false;
            }
            pacer.set_speed(ff ? dw3app::fast_forward_multiplier(settings.active().system.fast_forward_speed)
                                : dw3app::game_speed_multiplier(speed_choice(settings.active())),
                            now,
                            machine.ctx().cycles);
            if (opt.uncapped) return;
            const uint64_t wait = pacer.delay_ns(now, machine.ctx().cycles);
            if (wait) SDL_DelayPrecise(wait);
            sleep_ns = static_cast<int64_t>(SDL_GetTicksNS() - now);
        }
    };

    host->prepare_save_states();
    SDL_Log("booting SLUS_014.36");
    auto result = host->run(on_frame);
    if (opt.frame_stats) SDL_Log("frame stats:\n%s", frame_stats.report().c_str());
    if (result.end == dw3::host::RunResult::End::Fatal) {
        SDL_Log("FATAL: %s", result.fatal_message.c_str());
        return shutdown(2);
    }
    if (result.end == dw3::host::RunResult::End::Returned) SDL_Log("game entry returned");
    return shutdown(0);
}
