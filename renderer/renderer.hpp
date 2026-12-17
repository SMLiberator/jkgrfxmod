#pragma once

#include "base/filesystem.hpp"
#include "base/id.hpp"
#include "base/md5.hpp"
#include "base/span.hpp"
#include "common/config.hpp"
#include "common/material.hpp"
#include "math/point.hpp"
#include "math/size.hpp"
#include "renderer_fwd.hpp"
#include <Windows.h>
#include <d3d.h>
#include <ddraw.h>
#include <memory>

namespace jkgm {
    class texture_cache;
    struct gpu_3do_instance;

    enum class renderer_mode { menu, ingame };

    class renderer {
    public:
        std::unique_ptr<texture_cache> texture_cache;

        virtual ~renderer() = default;

        virtual void set_renderer_mode(renderer_mode mode) = 0;
        virtual size<2, int> get_internal_screen_resolution() = 0;
        virtual point<2, int> get_cursor_pos(point<2, int> real_pos) = 0;

        virtual bool is_parallax_enabled() = 0;
        virtual bool is_reflections_enabled() = 0;
        // Read-only preflight on the game/render thread; no GL calls or jobs.
        virtual bool can_use_early_impostor(gpu_3do_instance const &) {return false;}
        virtual bool can_use_baked_geometry(gpu_3do_instance const &) {return false;}
        // Missing/incomplete atlases are not rejections. Rejected sources
        // retain authored distance LOD until their capture backoff expires.
        virtual bool impostor_source_rejected(gpu_3do_instance const &) {return true;}
        // Does the opt-in unconfigured-MAT default require GPU normal maps?
        virtual bool is_default_specular_enabled() = 0;
        // A D3D texture upload can invalidate native MAT-to-handle associations
        // even when JK's pause screen doesn't change renderer mode.
        virtual void notify_texture_uploaded() = 0;
        // Resident image metadata only; keep original MAT dimensions for UVs.
        virtual bool particle_albedo_dimensions(uintptr_t,int32_t,unsigned &,unsigned &) {return false;}

        virtual void initialize(HINSTANCE hInstance, HWND parentWnd) = 0;

        virtual HRESULT enumerate_devices(LPDDENUMCALLBACKA cb, LPVOID lpContext) = 0;

        virtual void show_directplay_dialog() = 0;
        virtual void restore_from_directplay_dialog() = 0;

        virtual void set_menu_palette(UINT start, span<RGBQUAD const> entries) = 0;
        virtual void set_menu_source(HGDIOBJ ho, char const *indexed_bitmap) = 0;
        virtual void maybe_clear_menu_source(HGDIOBJ ho) = 0;
        virtual void present_menu_gdi() = 0;
        virtual void present_menu_surface_immediate() = 0;
        virtual void present_menu_surface_delayed() = 0;

        virtual void depth_clear_game() = 0;
        virtual void begin_game() = 0;
        virtual void execute_game(IDirect3DExecuteBuffer *cmdbuf, IDirect3DViewport *vp) = 0;
        virtual void end_game() = 0;
        virtual void present_game() = 0;
        // JK Screenshot hotkey/COG command requests a PNG from the next
        // fully presented OpenGL backbuffer, not the legacy magenta DD surface.
        virtual bool queue_screenshot_png() = 0;

        virtual IDirectDraw *get_directdraw() = 0;
        virtual IDirectDraw2 *get_directdraw2() = 0;
        virtual IDirect3D *get_direct3d() = 0;
        virtual IDirect3DDevice *get_direct3ddevice() = 0;
        virtual IDirect3DViewport *get_direct3dviewport() = 0;

        virtual IDirect3DExecuteBuffer *create_direct3dexecutebuffer(size_t bufsz) = 0;

        virtual IDirectDrawSurface *get_directdraw_primary_surface() = 0;
        virtual IDirectDrawSurface *get_directdraw_backbuffer_surface() = 0;
        virtual IDirectDrawSurface *get_directdraw_backbuffer_menu_surface() = 0;
        virtual IDirectDrawSurface *get_directdraw_offscreen_surface(DDSURFACEDESC const &desc) = 0;
        virtual IDirectDrawSurface *get_directdraw_zbuffer_surface(DDSURFACEDESC const &desc) = 0;
        virtual IDirectDrawSurface *
            get_directdraw_sysmem_texture_surface(DDSURFACEDESC const &desc) = 0;
        virtual IDirectDrawSurface *
            get_directdraw_vidmem_texture_surface(DDSURFACEDESC const &desc) = 0;

        virtual IDirectDrawPalette *get_directdraw_palette(span<PALETTEENTRY const> entries) = 0;
    };

    std::unique_ptr<renderer> create_renderer(HINSTANCE dll_instance, config const *the_config);
}