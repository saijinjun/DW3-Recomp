// Host-side presentation of the emulated display, once per VBLANK. Implementations: SoftwarePresenter (the
// CPU rasterizer's VRAM shown through an SDL renderer) and HwPresenter (the plume GPU renderer).
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "dw3/gpu.h"
#include "dw3/postfx.h"
#include "dw3/present_layout.h"
#include "dw3/texrep/pack.h"
#include "dw3/texrep/stage_library.h"
#include "dw3/widescreen.h"
#include "osd.h"
#include "touch_controls.h"

struct SDL_Window;

namespace dw3app {

enum class VsyncMode { Off, On, Adaptive };

struct PresentOptions {
    dw3::ScaleMode scale = dw3::ScaleMode::Fit;
    bool linear = false;  // linear filtering instead of nearest
    VsyncMode vsync = VsyncMode::On;
    int internal_res = 1;  // GPU renderer internal resolution multiplier (1..8)
    bool true_color = false;  // GPU renderer: no dithering, full precision shading
    int texture_filter = 0;   // GPU renderer: 0 nearest, 1 bilinear, 2 xBR
    bool precise_geometry = false;  // GPU renderer: sub-pixel 3D vertices from the GTE
    dw3::WideAspect widescreen = dw3::WideAspect::Off;  // GPU renderer: wider battles (see dw3/widescreen.h)
    dw3::PostFx post;               // GPU renderer: post-processing (the software path ignores it)
    std::shared_ptr<const dw3::texrep::TexturePack> texture_pack;  // GPU renderer: replacement backgrounds (null: off)
    std::shared_ptr<dw3::texrep::StageLibrary> stage_library;      // GPU renderer: map pieces for field backgrounds (null: none)
    bool seamless_bg = false;                                      // ... also inside the 4:3 area, not only in widescreen margins
};

// Window contents as seen by the user (borders included), RGBA8888.
struct Capture {
    std::vector<uint32_t> rgba;
    int w = 0, h = 0;
};

class Presenter {
public:
    virtual ~Presenter() = default;
    virtual const char* name() const = 0;
    virtual void set_vsync(VsyncMode mode) = 0;
    // Whether this path can output HDR (the display must be in HDR mode as well, see window_hdr_enabled).
    virtual bool supports_hdr() const { return false; }
    // Whether VsyncMode::Adaptive does anything beyond On on this path.
    virtual bool supports_adaptive_vsync() const { return false; }
    // Applies changed display options to the running presenter: scaling, filtering, vsync and, on the GPU renderer,
    // internal resolution, true colour, texture filter and precise geometry (the render targets are rebuilt and the
    // current VRAM image carried over). Returns false if the renderer could not take the new configuration; it
    // then keeps the old one. Must be called from the thread that presents.
    virtual bool update_options(const PresentOptions& options, dw3::Gpu& gpu) = 0;
    // Turns the wide picture on while the game is in a mode that has one (battles). Ignored without the GPU renderer
    // or a widescreen option.
    virtual void set_wide_mode(dw3::WideMode) {}
    // Starts recording the background images the game draws into `directory` (see dw3::HwRenderer::set_texture_dump).
    // Returns false if this presenter cannot (the software path).
    virtual bool set_texture_dump(const std::string& directory) { return false; }
    virtual bool write_texture_dump(std::string& error) { return true; }
    // The field map and scroll the GPU renderer recognised last (see dw3::HwRenderer::field_position). False on the
    // software path or when no field is known.
    virtual bool field_position(int& map, int& scroll_x, int& scroll_y, uint64_t& frame) const { return false; }
    // Draws and presents one frame. When capture is non-null it receives the window image of this frame.
    virtual bool present(dw3::Gpu& gpu, Capture* capture) = 0;
    // Called once with the machine's GPU before the game starts, so a presenter can install its rasterizer.
    virtual void attach(dw3::Gpu&) {}
    // The window's drawing surface was replaced (Android, back from the background): present to the new one.
    virtual void surface_changed() {}
    // Shows a short message over the top-left of the window for a couple of seconds. It is drawn after the
    // emulated picture and is not part of captures.
    void notify(std::string text);
    // A small line of text kept in the top-right corner (the frame rate); empty removes it. Not part of captures.
    void set_status(std::string text);
    // On-screen touch controls to draw under the notifications (null: none). Not part of captures.
    void set_touch_controls(TouchControls* touch) { touch_ = touch; }
    // Pictures kept on screen at window position (x, y), such as the minimap (slot 0), the party HUD or the battle party cards (slot 1) the enemy bars (slot 2) and the story guide (slot 3); null
    // removes one. `serial` changes whenever its pixels do. The image must stay valid until it is replaced. Not part
    // of captures.
    static constexpr int kPanelSlots = 4;
    void set_panel(int slot, const OsdImage* image, int x, int y, uint64_t serial);

protected:
    // What to blend over the window this frame: the notification alone, or the touch controls with the notification
    // drawn into them. False when there is nothing. `serial` changes whenever the pixels do.
    struct OverlayFrame {
        const uint32_t* rgba = nullptr;
        int w = 0, h = 0, x = 0, y = 0;
        int dest_w = 0, dest_h = 0;  // drawn at this size in window pixels (0: w x h)
        uint64_t serial = 0;
        float opacity = 1.0f;
    };
    bool overlay_frame(int window_w, int window_h, OverlayFrame& out);

    Osd osd_;
    TouchControls* touch_ = nullptr;

private:
    OsdImage composite_;
    uint64_t composite_touch_ = ~0ull, composite_osd_ = ~0ull, composite_serial_ = 0, composite_panel_ = ~0ull;
    struct Panel {
        const OsdImage* image = nullptr;
        int x = 0, y = 0;
        uint64_t serial = 0;
    };
    Panel panels_[kPanelSlots];
    uint64_t panels_key() const;
    // Without touch controls: the panels drawn together into their bounding box, when there is more than one.
    OsdImage panels_image_;
    uint64_t panels_image_key_ = ~0ull, panels_image_serial_ = 0;
    int panels_image_x_ = 0, panels_image_y_ = 0;
    int composite_osd_x_ = -1;
};

enum class RendererChoice { Auto, Gpu, Vulkan, D3D12, Metal, Software };

// Creates the window and the requested presenter for it. Auto tries the GPU renderer on each graphics API the
// platform offers (Direct3D 12, then Vulkan, on Windows; Metal on macOS; Vulkan elsewhere) and falls back to a plain
// window with the software path; Gpu does the same without the fallback; Vulkan, D3D12 and Metal try only that API. `log` receives
// diagnostics. Returns null if no path works.
std::unique_ptr<Presenter> create_presenter(const char* title, int width, int height, RendererChoice choice,
                                            const PresentOptions& options, void (*log)(const std::string&),
                                            SDL_Window*& window);

}  // namespace dw3app
