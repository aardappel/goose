/* The gfx layer: the device, the window and its screen, frames, input and
   time, plus the handle tables and error reporting the other files share. */

#include "gfx_internal.h"

#include <stdarg.h>
#include <stdlib.h>

#ifdef SDL_PLATFORM_APPLE
#include <SDL3/SDL_metal.h>
#endif

gfx_state gfx;

/* How many times gfx was opened, which close() leaves: handles from an
   earlier open are gone once it changes. */
static int64_t gfx_opens;

/* --- errors ---------------------------------------------------------------- */

static void gfx_vset(const char *fmt, va_list args) {
    vsnprintf(gfx.error, sizeof gfx.error, fmt, args);
}

bool gfx_fail(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    gfx_vset(fmt, args);
    va_end(args);
    return false;
}

bool gfx_misuse(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    gfx_vset(fmt, args);
    va_end(args);
    /* The Goose side aborts with the latest at the next frame; the first few
       are shown as they happen, since a misuse often causes others. */
    if (++gfx.misuse <= 8) fprintf(stderr, "gfx: %s\n", gfx.error);
    return false;
}

bool gfx_sdl_fail(const char *what) {
    /* A lost device fails every later wait and submit at once, so a program
       drawing each frame would spin, submitting work that never runs. frame()
       returns false from the next call instead, as if the window were closed. */
    if (!gfx.lost && SDL_strstr(SDL_GetError(), "DEVICE_LOST")) {
        gfx.lost = true;
        gfx.quit = true;
        fprintf(stderr, "gfx: the GPU device was lost (%s: %s); frame() returns false\n", what,
                SDL_GetError());
    }
    return gfx_fail("%s: %s", what, SDL_GetError());
}

bool gfx_need_device(const char *what) {
    if (gfx.dev) return true;
    if (gfx.window_only) return gfx_misuse("%s: gfx is open WINDOW_ONLY, with no device", what);
    return gfx_misuse("%s: gfx is not open (call gfx::open or gfx::open_headless first)", what);
}

bool gfx_need_open(const char *what) {
    if (gfx.dev || gfx.window_only) return true;
    return gfx_misuse("%s: gfx is not open (call gfx::open or gfx::open_headless first)", what);
}

/* SDL_GPU checks its own usage with release asserts, whose default handler
   shows a dialog: a misuse here instead, and the call is skipped. */
static SDL_AssertState SDLCALL gfx_assert_handler(const SDL_AssertData *data, void *user) {
    (void)user;
    gfx_misuse("SDL: %s (%s:%d)", data->condition, data->filename, data->linenum);
    return SDL_ASSERTION_IGNORE;
}

int64_t gs_gfx_error(gs_gfx_bytes out) {
    int64_t n = (int64_t)strlen(gfx.error);
    int64_t k = n < out.len ? n : out.len;
    if (k > 0) memcpy(out.data, gfx.error, (size_t)k);
    return n;
}

int64_t gs_gfx_misuse_count(void) { return gfx.misuse; }

/* --- handle tables --------------------------------------------------------- */

void *gfx_table_add(gfx_table *t, uint32_t *id) {
    uint32_t i;
    if (t->nfree) {
        i = t->freelist[--t->nfree];
    } else {
        if (t->count == t->cap) {
            uint32_t cap = t->cap ? t->cap * 2 : 64;
            if (cap > GFX_INDEX_MASK) {
                gfx_fail("too many %ss", t->what);
                return NULL;
            }
            t->items = (unsigned char *)realloc(t->items, (size_t)cap * t->item_size);
            t->gens = (uint16_t *)realloc(t->gens, cap * sizeof(uint16_t));
            t->live = (uint8_t *)realloc(t->live, cap);
            t->freelist = (uint32_t *)realloc(t->freelist, cap * sizeof(uint32_t));
            t->cap = cap;
        }
        i = t->count++;
        t->gens[i] = 0;
    }
    t->gens[i] = (uint16_t)(t->gens[i] % 4095 + 1);
    t->live[i] = 1;
    void *item = t->items + (size_t)i * t->item_size;
    memset(item, 0, t->item_size);
    *id = ((uint32_t)t->gens[i] << GFX_INDEX_BITS) | i;
    return item;
}

void *gfx_table_find(gfx_table *t, uint32_t id) {
    uint32_t i = id & GFX_INDEX_MASK;
    if (!id || i >= t->count || !t->live[i] || t->gens[i] != id >> GFX_INDEX_BITS) return NULL;
    return t->items + (size_t)i * t->item_size;
}

void *gfx_table_get(gfx_table *t, uint32_t id) {
    void *item = gfx_table_find(t, id);
    if (!item) {
        if (!id) gfx_misuse("a null %s handle", t->what);
        else gfx_misuse("a %s handle that was released, or never created", t->what);
    }
    return item;
}

void gfx_table_remove(gfx_table *t, uint32_t id) {
    if (!gfx_table_find(t, id)) return;
    uint32_t i = id & GFX_INDEX_MASK;
    t->live[i] = 0;
    t->freelist[t->nfree++] = i;
}

void gfx_table_each(gfx_table *t, void (*f)(void *item)) {
    for (uint32_t i = 0; i < t->count; i++)
        if (t->live[i]) f(t->items + (size_t)i * t->item_size);
}

void gfx_table_clear(gfx_table *t) {
    free(t->items);
    free(t->gens);
    free(t->live);
    free(t->freelist);
    const char *what = t->what;
    uint32_t size = t->item_size;
    memset(t, 0, sizeof *t);
    t->what = what;
    t->item_size = size;
}

static void gfx_init_tables(void) {
    gfx.buffers.what = "buffer";
    gfx.buffers.item_size = sizeof(gfx_buffer_slot);
    gfx.textures.what = "texture";
    gfx.textures.item_size = sizeof(gfx_texture_slot);
    gfx.samplers.what = "sampler";
    gfx.samplers.item_size = sizeof(gfx_sampler_slot);
    gfx.pipelines.what = "pipeline";
    gfx.pipelines.item_size = sizeof(gfx_pipeline_slot);
    gfx.computes.what = "compute pipeline";
    gfx.computes.item_size = sizeof(gfx_compute_slot);
    gfx.readbacks.what = "read back";
    gfx.readbacks.item_size = sizeof(gfx_readback_slot);
}

/* --- command buffers ------------------------------------------------------- */

SDL_GPUCommandBuffer *gfx_cmd(void) {
    gfx.gpu_work = true;
    if (!gfx.cmd) {
        gfx.cmd = SDL_AcquireGPUCommandBuffer(gfx.dev);
        if (!gfx.cmd) gfx_sdl_fail("acquiring a command buffer");
        memset(gfx.uniforms_pushed, 0, sizeof gfx.uniforms_pushed);
    }
    return gfx.cmd;
}

bool gfx_submit(void) {
    if (!gfx.cmd) return true;
    SDL_GPUCommandBuffer *cb = gfx.cmd;
    gfx.cmd = NULL;
    if (!gfx.nwaiting) return SDL_SubmitGPUCommandBuffer(cb) || gfx_sdl_fail("submitting commands");
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cb);
    gfx_readbacks_submitted(fence, fence != NULL);
    return fence || gfx_sdl_fail("submitting commands");
}

bool gfx_finish(void) {
    /* An empty command buffer's fence still follows all earlier work on the
       queue, which is what waiting here is for. */
    SDL_GPUCommandBuffer *cb = gfx_cmd();
    if (!cb) return false;
    gfx.cmd = NULL;
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cb);
    if (!fence) {
        gfx_readbacks_submitted(NULL, false);
        return gfx_sdl_fail("submitting commands");
    }
    bool ok = SDL_WaitForGPUFences(gfx.dev, true, &fence, 1);
    SDL_ReleaseGPUFence(gfx.dev, fence);
    gfx_readbacks_submitted(NULL, ok);
    return ok || gfx_sdl_fail("waiting for the GPU");
}

void gs_gfx_flush(void) {
    if (!gfx_need_device("flush")) return;
    if (gfx.pass || gfx.cpass) {
        gfx_misuse("flush inside a pass: end the pass first");
        return;
    }
    gfx_finish();
}

/* --- the screen -------------------------------------------------------------- */

/* A 2D texture in a slot the layer owns: the screen's, which keeps its handle
   when a resize replaces the texture. */
static bool gfx_screen_texture(gs_gfx_texture *h, SDL_GPUTextureFormat format, uint32_t usage,
                               int32_t goose_format, int w, int h_) {
    SDL_GPUTextureCreateInfo ci;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = format;
    ci.usage = usage;
    ci.width = (Uint32)w;
    ci.height = (Uint32)h_;
    ci.layer_count_or_depth = 1;
    ci.num_levels = 1;
    ci.sample_count = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTexture *tex = SDL_CreateGPUTexture(gfx.dev, &ci);
    if (!tex) return gfx_sdl_fail("creating the screen");
    gfx_texture_slot *s = (gfx_texture_slot *)gfx_table_find(&gfx.textures, h->id);
    if (s) {
        SDL_ReleaseGPUTexture(gfx.dev, s->tex);
    } else {
        s = (gfx_texture_slot *)gfx_table_add(&gfx.textures, &h->id);
        if (!s) {
            SDL_ReleaseGPUTexture(gfx.dev, tex);
            return false;
        }
    }
    s->tex = tex;
    s->format = format;
    s->usage = usage;
    s->desc.kind = GS_GFX_TEXTURE_2D;
    s->desc.format = goose_format;
    s->desc.usage = (int32_t)usage;
    s->desc.width = w;
    s->desc.height = h_;
    s->desc.depth = 1;
    s->desc.mips = 1;
    s->desc.samples = 1;
    return true;
}

/* The screen's depth target, made the first time a program asks for it and
   remade with the screen after that: a 2D program never asks, so it never
   pays for a window-sized depth buffer. */
static bool gfx_has_screen_depth(void) {
    return gfx.screen_depth.id && gfx_table_find(&gfx.textures, gfx.screen_depth.id);
}

static bool gfx_create_screen_depth(int w, int h) {
    SDL_GPUTextureFormat depth;
    gfx_texture_format(GS_GFX_DEPTH, &depth);
    if (!gfx_screen_texture(&gfx.screen_depth, depth, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET,
                            GS_GFX_DEPTH, w, h))
        return false;
    /* Far until the program draws, rather than whatever the memory held; asked
       for inside a pass, it waits for the program's own clear. */
    if (gfx.pass || gfx.cpass) return true;
    SDL_GPUCommandBuffer *cb = gfx_cmd();
    if (!cb) return false;
    SDL_GPUDepthStencilTargetInfo dt;
    SDL_zero(dt);
    dt.texture = gfx_texture_slot_of(gfx.screen_depth)->tex;
    dt.clear_depth = 1.0f;
    dt.load_op = SDL_GPU_LOADOP_CLEAR;
    dt.store_op = SDL_GPU_STOREOP_STORE;
    dt.stencil_load_op = SDL_GPU_LOADOP_CLEAR;
    dt.stencil_store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass *p = SDL_BeginGPURenderPass(cb, NULL, 0, &dt);
    if (p) SDL_EndGPURenderPass(p);
    return true;
}

bool gfx_create_screen(int w, int h) {
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (!gfx_screen_texture(&gfx.screen, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                            SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
                            GS_GFX_RGBA8, w, h))
        return false;
    gfx.width = w;
    gfx.height = h;
    /* Black until the program draws, rather than whatever the memory held. */
    SDL_GPUCommandBuffer *cb = gfx_cmd();
    if (!cb) return false;
    SDL_GPUColorTargetInfo ct;
    SDL_zero(ct);
    ct.texture = gfx_texture_slot_of(gfx.screen)->tex;
    ct.clear_color.a = 1.0f;
    ct.load_op = SDL_GPU_LOADOP_CLEAR;
    ct.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass *p = SDL_BeginGPURenderPass(cb, &ct, 1, NULL);
    if (p) SDL_EndGPURenderPass(p);
    return !gfx_has_screen_depth() || gfx_create_screen_depth(w, h);
}

gs_gfx_texture gs_gfx_screen(void) {
    gfx_need_device("screen");
    return gfx.screen;
}

gs_gfx_texture gs_gfx_screen_depth(void) {
    if (gfx_need_device("screen_depth") && gfx.screen.id && !gfx_has_screen_depth())
        gfx_create_screen_depth(gfx.width, gfx.height);
    return gfx.screen_depth;
}

void gs_gfx_screen_size(gs_gfx_int2 *out) {
    out->x = gfx.width;
    out->y = gfx.height;
}

/* What SDL says of the window, for the program to use as it likes: gfx itself
   scales nothing by these. 1 without a window, as headless. */
float gs_gfx_pixel_density(void) {
    float density = gfx.window ? SDL_GetWindowPixelDensity(gfx.window) : 0;
    return density > 0 ? density : 1;
}

float gs_gfx_display_scale(void) {
    float scale = gfx.window ? SDL_GetWindowDisplayScale(gfx.window) : 0;
    return scale > 0 ? scale : 1;
}

/* --- open and close -------------------------------------------------------- */

uint8_t gs_gfx_available(void) { return 1; }

/* A NUL-terminated copy of a Goose string, for SDL. */
static const char *gfx_cstr(gs_gfx_bytes s, char *buf, size_t cap) {
    size_t n = s.len < 0 ? 0 : (size_t)s.len;
    if (n >= cap) n = cap - 1;
    if (n) memcpy(buf, s.data, n);
    buf[n] = 0;
    return buf;
}

/* SDL reports the mouse in window coordinates, which a high-density display
   has fewer of than pixels; gfx reports pixels, as the screen has them. The
   window's size in both, taken again whenever either changes. */
static void gfx_update_input_scale(void) {
    int w = 0, h = 0, pw = 0, ph = 0;
    if (!gfx.window || !SDL_GetWindowSize(gfx.window, &w, &h) ||
        !SDL_GetWindowSizeInPixels(gfx.window, &pw, &ph) || w <= 0 || h <= 0 || pw <= 0 ||
        ph <= 0)
        return;
    gfx.window_w = w;
    gfx.window_h = h;
    gfx.window_pw = pw;
    gfx.window_ph = ph;
}

/* A window coordinate in pixels: multiplied before dividing, in double, so
   one that is a whole number of pixels comes out exactly that. */
static float gfx_to_pixels(float v, int pixels, int size) {
    return (float)((double)v * pixels / size);
}

/* Where the mouse is as the window opens: SDL says only once it moves, or
   once the window gets the keyboard, which one opened behind another does
   not. Wayland keeps the mouse's place on the desktop from programs. Over
   the window or not is left to SDL's mouse focus: the desktop position
   can be stale (an X server under WSLg knows it only from its own
   windows). */
static void gfx_seed_mouse(void) {
    gfx.mouse_in = SDL_GetMouseFocus() == gfx.window;
    const char *driver = SDL_GetCurrentVideoDriver();
    if (driver && !SDL_strcmp(driver, "wayland")) return;
    float gx = 0, gy = 0;
    int wx = 0, wy = 0;
    SDL_GetGlobalMouseState(&gx, &gy);
    if (!SDL_GetWindowPosition(gfx.window, &wx, &wy)) return;
    gfx.mouse_x = gfx_to_pixels(gx - (float)wx, gfx.window_pw, gfx.window_w);
    gfx.mouse_y = gfx_to_pixels(gy - (float)wy, gfx.window_ph, gfx.window_h);
}

/* The window's native handle into gfx.native, with on Linux its display
   and kind. For WINDOW_ONLY (window_only), the handle another renderer draws
   into, and failing the open where there is none: on Apple's systems the
   CAMetalLayer of a Metal view made for it. For a window gfx draws into, the
   window itself, or NULL where the platform or video driver gives none: on
   Apple's systems the NSWindow or UIWindow, as SDL's Metal device makes the
   window's layer itself. */
static bool gfx_record_native(bool window_only) {
    SDL_PropertiesID props = SDL_GetWindowProperties(gfx.window);
#ifdef SDL_PLATFORM_APPLE
    if (window_only) {
        gfx.metal_view = SDL_Metal_CreateView(gfx.window);
        gfx.native = gfx.metal_view ? SDL_Metal_GetLayer(gfx.metal_view) : NULL;
    } else {
#ifdef SDL_PLATFORM_MACOS
        gfx.native = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL);
#else
        gfx.native = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, NULL);
#endif
    }
#elif defined(SDL_PLATFORM_WINDOWS)
    gfx.native = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
#elif defined(SDL_PLATFORM_ANDROID)
    gfx.native = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, NULL);
#elif defined(SDL_PLATFORM_LINUX)
    const char *driver = SDL_GetCurrentVideoDriver();
    if (SDL_strcmp(driver, "wayland") == 0) {
        gfx.native_kind = GS_GFX_NATIVE_WAYLAND;
        gfx.native_display = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, NULL);
        gfx.native = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, NULL);
    } else if (SDL_strcmp(driver, "x11") == 0) {
        gfx.native_kind = GS_GFX_NATIVE_X11;
        gfx.native_display = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, NULL);
        gfx.native = (void *)(uintptr_t)SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
    } else if (window_only) {
        return gfx_fail("WINDOW_ONLY: SDL's %s video driver gives no native window", driver);
    }
    if (!gfx.native_display) gfx.native = NULL;
#else
    (void)props;
    if (window_only) return gfx_fail("WINDOW_ONLY: no native window on this platform");
#endif
    if (window_only && !gfx.native) return gfx_sdl_fail("getting the window's native handle");
    return true;
}

/* WINDOW_ONLY's open: the window and its native handle, and no device. */
static bool gfx_start_window_only(bool windowed, gs_gfx_bytes title, int64_t width,
                                  int64_t height, int64_t flags) {
    gfx.window_only = true;
    gfx.width = (int)width;
    gfx.height = (int)height;
    gfx.window_w = gfx.window_h = gfx.window_pw = gfx.window_ph = 1;
    if (windowed) {
        char buf[512];
        SDL_WindowFlags wf = SDL_WINDOW_HIGH_PIXEL_DENSITY;
        if (flags & GS_GFX_WINDOW_RESIZABLE) wf |= SDL_WINDOW_RESIZABLE;
        if (flags & GS_GFX_WINDOW_HIDDEN) wf |= SDL_WINDOW_HIDDEN;
        if (flags & GS_GFX_WINDOW_FULLSCREEN) wf |= SDL_WINDOW_FULLSCREEN;
#ifdef SDL_PLATFORM_APPLE
        wf |= SDL_WINDOW_METAL;
#endif
        gfx.window = SDL_CreateWindow(gfx_cstr(title, buf, sizeof buf), (int)width, (int)height, wf);
        if (!gfx.window) {
            gfx_sdl_fail("creating the window");
            gs_gfx_close();
            return false;
        }
        if (!gfx_record_native(true)) {
            gs_gfx_close();
            return false;
        }
        SDL_GetWindowSizeInPixels(gfx.window, &gfx.width, &gfx.height);
        gfx_update_input_scale();
        gfx_seed_mouse();
    }
    gfx.focused = !gfx.window || (SDL_GetWindowFlags(gfx.window) & SDL_WINDOW_INPUT_FOCUS) != 0;
    gfx.cursor_visible = true;
    if (gfx.window) SDL_ShowCursor();
    gfx.start_ns = gfx.last_ns = SDL_GetTicksNS();
    gfx.inject_event = SDL_RegisterEvents(1);
    gfx_opens++;
    return true;
}

uint64_t gs_gfx_native_window(void) {
#ifdef SDL_PLATFORM_ANDROID
    /* SDL frees the ANativeWindow when the app goes to the background and
       makes a new one when it comes back, so read it each time. */
    if (gfx.window)
        return (uint64_t)(uintptr_t)SDL_GetPointerProperty(
            SDL_GetWindowProperties(gfx.window), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, NULL);
#endif
    return (uint64_t)(uintptr_t)gfx.native;
}

uint64_t gs_gfx_native_display(void) { return (uint64_t)(uintptr_t)gfx.native_display; }

int64_t gs_gfx_native_kind(void) { return gfx.native_kind; }

void gs_gfx_presented(uint8_t shown) {
    if (!gfx.window_only) {
        gfx_misuse("presented: only for WINDOW_ONLY, whose renderer presents itself");
        return;
    }
    gfx.presented = shown != 0;
    if (shown) gfx.expose = 0;
}

uint8_t gs_gfx_needs_present(void) { return gfx.expose > 0; }

static bool gfx_start(bool windowed, gs_gfx_bytes title, int64_t width, int64_t height,
                      int64_t flags) {
    if (gfx.dev || gfx.window_only) return gfx_misuse("gfx is already open: close() it first");
    /* A windowed program run by a test runner draws off screen instead. */
    const char *headless = SDL_getenv("GOOSE_GFX_HEADLESS");
    if (headless && SDL_atoi(headless)) windowed = false;
    if (width < 1 || height < 1 || width > 16384 || height > 16384)
        return gfx_misuse("a screen of %lld x %lld pixels", (long long)width, (long long)height);
    int64_t backend = flags & (GS_GFX_VULKAN | GS_GFX_D3D12 | GS_GFX_METAL);
    if (backend & (backend - 1)) return gfx_misuse("open: at most one of VULKAN, D3D12 and METAL");
    if (backend && (flags & GS_GFX_WINDOW_ONLY))
        return gfx_misuse("open: WINDOW_ONLY makes no device, so it takes no VULKAN, D3D12 or METAL");
    gfx.error[0] = 0;
    gfx.flags = flags;
    gfx_init_tables();
    SDL_SetAssertionHandler(gfx_assert_handler, NULL);
    SDL_SetHint(SDL_HINT_APP_NAME, "Goose");
    if (windowed) {
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) return gfx_sdl_fail("initializing SDL video");
    } else {
        /* Headless needs no display: the offscreen video driver gives
           SDL_GPU the video device it requires without trying the display
           servers first, which can take a minute and more to fail (WSL's
           X server, unreachable, does). SDL_VIDEO_DRIVER in the environment
           still overrides the hint; and if offscreen is not built in, the
           default drivers are tried. Not on Apple's systems: SDL_GPU's
           Metal backend needs a video driver that makes Metal views, which
           offscreen doesn't, and Cocoa starts at once without a display. */
#ifndef SDL_PLATFORM_APPLE
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
#endif
        bool ok = SDL_InitSubSystem(SDL_INIT_VIDEO);
        SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
        if (!ok && !SDL_InitSubSystem(SDL_INIT_VIDEO)) return gfx_sdl_fail("initializing SDL video");
    }
    gfx.video_inited = true;
#ifdef SDL_PLATFORM_ANDROID
    /* On Android each pass of SDL_WaitEventTimeout() pushes a poll sentinel that
       ends the wait at once, so WAIT_WHEN_IDLE's wait would spin. frame() drains
       all events itself, so it needs no sentinel. Set once video is up, as
       close() resets it. */
    if (flags & GS_GFX_WAIT_WHEN_IDLE) SDL_SetHint(SDL_HINT_POLL_SENTINEL, "0");
#endif
    /* With a pad open, SDL_WaitEventTimeout() wakes every 1 ms to read it.
       WAIT_WHEN_IDLE reads the pads in frame() instead, and caps the wait. */
    if (flags & GS_GFX_WAIT_WHEN_IDLE) SDL_SetHint(SDL_HINT_AUTO_UPDATE_JOYSTICKS, "0");
    /* No gamepad subsystem is no gamepads, not a failure. */
    gfx.gamepad_inited = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    if (flags & GS_GFX_WINDOW_ONLY) return gfx_start_window_only(windowed, title, width, height, flags);
    SDL_GPUShaderFormat formats = SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL;
    if (gfx_have_dxbc()) formats |= SDL_GPU_SHADERFORMAT_DXBC;
#ifdef NDEBUG
    bool debug = (flags & GS_GFX_DEBUG) != 0;
#else
    bool debug = true;
#endif
    const char *env = SDL_getenv("GOOSE_GFX_DEBUG");
    if (env) debug = SDL_atoi(env) != 0;
    /* gfx always clips depth, so it never needs Vulkan's depth clamp. Shaders
       may use clip distances, so they stay on where the GPU has them; a device
       without them (Mali's Vulkan) gets a second try. */
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN,
                           (formats & SDL_GPU_SHADERFORMAT_SPIRV) != 0);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_MSL_BOOLEAN,
                           (formats & SDL_GPU_SHADERFORMAT_MSL) != 0);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_DXBC_BOOLEAN,
                           (formats & SDL_GPU_SHADERFORMAT_DXBC) != 0);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, debug);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DEPTH_CLAMPING_BOOLEAN, false);
    /* SDL's own names. SDL_GPU_DRIVER in the environment still wins over
       this, as SDL reads its hint first. */
    const char *name = backend == GS_GFX_VULKAN ? "vulkan"
                     : backend == GS_GFX_D3D12 ? "direct3d12"
                     : backend == GS_GFX_METAL ? "metal" : NULL;
    if (name) SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, name);
    gfx.dev = SDL_CreateGPUDeviceWithProperties(props);
    if (!gfx.dev) {
        SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN, false);
        gfx.dev = SDL_CreateGPUDeviceWithProperties(props);
    }
    SDL_DestroyProperties(props);
    if (!gfx.dev) {
        gfx_fail("no GPU device%s%s: %s", name ? " on " : "", name ? name : "", SDL_GetError());
        gs_gfx_close();
        return false;
    }
    SDL_GPUShaderFormat have = SDL_GetGPUShaderFormats(gfx.dev);
    gfx.format = (have & SDL_GPU_SHADERFORMAT_SPIRV) ? SDL_GPU_SHADERFORMAT_SPIRV
               : (have & SDL_GPU_SHADERFORMAT_DXBC) ? SDL_GPU_SHADERFORMAT_DXBC
               : SDL_GPU_SHADERFORMAT_MSL;
    int pw = (int)width, ph = (int)height;
    gfx.window_w = gfx.window_h = gfx.window_pw = gfx.window_ph = 1;
    if (windowed) {
        char buf[512];
        /* The display's every pixel, where some would otherwise draw fewer and
           have the window scaled up. */
        SDL_WindowFlags wf = SDL_WINDOW_HIGH_PIXEL_DENSITY;
        if (flags & GS_GFX_WINDOW_RESIZABLE) wf |= SDL_WINDOW_RESIZABLE;
        if (flags & GS_GFX_WINDOW_HIDDEN) wf |= SDL_WINDOW_HIDDEN;
        if (flags & GS_GFX_WINDOW_FULLSCREEN) wf |= SDL_WINDOW_FULLSCREEN;
        gfx.window = SDL_CreateWindow(gfx_cstr(title, buf, sizeof buf), (int)width, (int)height,
                                      wf);
        if (!gfx.window || !SDL_ClaimWindowForGPUDevice(gfx.dev, gfx.window)) {
            gfx_sdl_fail("creating the window");
            gs_gfx_close();
            return false;
        }
        if (flags & GS_GFX_NO_VSYNC) {
            /* Immediate first: full screen, NVIDIA's Vulkan driver holds mailbox
               to the display's refresh. */
            SDL_GPUPresentMode modes[] = { SDL_GPU_PRESENTMODE_IMMEDIATE,
                                           SDL_GPU_PRESENTMODE_MAILBOX };
            for (int i = 0; i < 2; i++) {
                if (SDL_WindowSupportsGPUPresentMode(gfx.dev, gfx.window, modes[i])) {
                    SDL_SetGPUSwapchainParameters(gfx.dev, gfx.window,
                                                  SDL_GPU_SWAPCHAINCOMPOSITION_SDR, modes[i]);
                    break;
                }
            }
        }
        gfx_record_native(false);
        SDL_GetWindowSizeInPixels(gfx.window, &pw, &ph);
        gfx_update_input_scale();
        gfx_seed_mouse();
    }
    /* Headless programs start focused so their ordinary input loop runs. */
    gfx.focused = !gfx.window || (SDL_GetWindowFlags(gfx.window) & SDL_WINDOW_INPUT_FOCUS) != 0;
    gfx.cursor_visible = true;
    if (gfx.window) SDL_ShowCursor();
    if (!gfx_create_screen(pw, ph)) {
        char why[sizeof gfx.error];
        memcpy(why, gfx.error, sizeof why);
        gs_gfx_close();
        memcpy(gfx.error, why, sizeof why);
        return false;
    }
    gfx.start_ns = gfx.last_ns = SDL_GetTicksNS();
    gfx.inject_event = SDL_RegisterEvents(1);
    gfx_opens++;
    return true;
}

uint8_t gs_gfx_open(gs_gfx_bytes title, int64_t width, int64_t height, int64_t flags) {
    return gfx_start(true, title, width, height, flags);
}

uint8_t gs_gfx_open_headless(int64_t width, int64_t height, int64_t flags) {
    gs_gfx_bytes none = { NULL, 0 };
    return gfx_start(false, none, width, height, flags);
}

void gs_gfx_close(void) {
    if (gfx.dev) {
        if (gfx.pass) SDL_EndGPURenderPass(gfx.pass);
        if (gfx.cpass) SDL_EndGPUComputePass(gfx.cpass);
        gfx.pass = NULL;
        gfx.cpass = NULL;
        gfx_submit();
        SDL_WaitForGPUIdle(gfx.dev);
        gfx_release_pipelines();
        gfx_release_resources();
        gfx_release_fences(true);
        gfx_staging_close();
        if (gfx.window) SDL_ReleaseWindowFromGPUDevice(gfx.dev, gfx.window);
        SDL_DestroyGPUDevice(gfx.dev);
    }
    free(gfx.events);
    free(gfx.waiting);
    for (int i = 0; i < gfx.ninjected; i++) SDL_free(gfx.injected[i]);
    free(gfx.injected);
    SDL_free(gfx.clipboard);
    if (gfx.window) {
        SDL_SetWindowRelativeMouseMode(gfx.window, false);
        SDL_ShowCursor();
        SDL_SetCursor(SDL_GetDefaultCursor());
#ifdef SDL_PLATFORM_APPLE
        if (gfx.metal_view) SDL_Metal_DestroyView(gfx.metal_view);
#endif
        SDL_DestroyWindow(gfx.window);
    }
    for (int i = 0; i < SDL_SYSTEM_CURSOR_COUNT; i++)
        SDL_DestroyCursor(gfx.cursors[i]);
    for (int i = 0; i < GS_GFX_MAX_GAMEPADS; i++)
        if (gfx.gamepads[i].pad) SDL_CloseGamepad(gfx.gamepads[i].pad);
    if (gfx.gamepad_inited) SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    if (gfx.video_inited) SDL_QuitSubSystem(SDL_INIT_VIDEO);
#ifdef SDL_PLATFORM_ANDROID
    if (gfx.flags & GS_GFX_WAIT_WHEN_IDLE) SDL_ResetHint(SDL_HINT_POLL_SENTINEL);
#endif
    if (gfx.flags & GS_GFX_WAIT_WHEN_IDLE) SDL_ResetHint(SDL_HINT_AUTO_UPDATE_JOYSTICKS);
    /* What went wrong outlives the device, for gs_gfx_error after a failed
       open. */
    char error[sizeof gfx.error];
    memcpy(error, gfx.error, sizeof error);
    int64_t misuse = gfx.misuse;
    void *d3dcompiler = gfx.d3dcompiler, *d3dcompile = gfx.d3dcompile;
    memset(&gfx, 0, sizeof gfx);
    memcpy(gfx.error, error, sizeof error);
    gfx.misuse = misuse;
    gfx.d3dcompiler = d3dcompiler;
    gfx.d3dcompile = d3dcompile;
}

int64_t gs_gfx_driver(gs_gfx_bytes out) {
    const char *name = gfx.dev ? SDL_GetGPUDeviceDriver(gfx.dev) : "";
    if (!name) name = "";
    int64_t n = (int64_t)strlen(name);
    int64_t k = n < out.len ? n : out.len;
    if (k > 0) memcpy(out.data, name, (size_t)k);
    return n;
}

void gs_gfx_set_title(gs_gfx_bytes title) {
    char buf[512];
    if (gfx.window) SDL_SetWindowTitle(gfx.window, gfx_cstr(title, buf, sizeof buf));
}

/* Desktop fullscreen (the display's own mode, no mode switch), or back to
   a window. SDL applies it asynchronously; fullscreen() reports the
   window's current flags. */
uint8_t gs_gfx_set_fullscreen(uint8_t on) {
    if (!gfx.window) return 0;
    if (!SDL_SetWindowFullscreenMode(gfx.window, NULL) || !SDL_SetWindowFullscreen(gfx.window, on != 0)) {
        gfx_sdl_fail("setting fullscreen");
        return 0;
    }
    return 1;
}

uint8_t gs_gfx_fullscreen(void) {
    return gfx.window && (SDL_GetWindowFlags(gfx.window) & SDL_WINDOW_FULLSCREEN) != 0;
}

void gs_gfx_maximize(void) {
    if (gfx.window) SDL_MaximizeWindow(gfx.window);
}

void gs_gfx_quit(void) { gfx.quit = true; }

/* --- frames ------------------------------------------------------------------ */

/* WAIT_WHEN_IDLE: how long frame() waits after a frame that drew nothing,
   and for how many frames it retries a present that got no image. */
#define GFX_IDLE_WAIT_MS 1000
#define GFX_PRESENT_TRIES 8
/* With a pad open and focus (without it SDL drops pad input), the idle wait
   ends this often, so frame() reads the pads and the program sees a stick
   move, with its own deadzone, as soon as it would while drawing. */
#define GFX_GAMEPAD_WAIT_MS 16

/* Shows the screen in the window: a blit into the swapchain texture, which
   may be missing (a minimized window, or a surface being recreated), in which
   case nothing is shown and it returns false. */
static bool gfx_present(void) {
    SDL_GPUCommandBuffer *cb = gfx_cmd();
    if (!cb) return false;
    SDL_GPUTexture *swap = NULL;
    Uint32 sw = 0, sh = 0;
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(cb, gfx.window, &swap, &sw, &sh)) {
        gfx_sdl_fail("acquiring the window's image");
        return false;
    }
    if (!swap) return false;
    SDL_GPUBlitInfo bi;
    SDL_zero(bi);
    bi.source.texture = gfx_texture_slot_of(gfx.screen)->tex;
    bi.source.w = (Uint32)gfx.width;
    bi.source.h = (Uint32)gfx.height;
    bi.destination.texture = swap;
    bi.destination.w = sw;
    bi.destination.h = sh;
    bi.load_op = SDL_GPU_LOADOP_DONT_CARE;
    bi.filter = sw == (Uint32)gfx.width && sh == (Uint32)gfx.height ? SDL_GPU_FILTER_NEAREST
                                                                     : SDL_GPU_FILTER_LINEAR;
    SDL_BlitGPUTexture(cb, &bi);
    return true;
}

/* A new event at the end of this frame's list. */
static gs_gfx_event *gfx_event(int32_t kind) {
    if (gfx.nevents == gfx.events_cap) {
        gfx.events_cap = gfx.events_cap ? gfx.events_cap * 2 : 64;
        gfx.events = (gs_gfx_event *)realloc(gfx.events,
                                             sizeof(gs_gfx_event) * (size_t)gfx.events_cap);
    }
    gs_gfx_event *e = &gfx.events[gfx.nevents++];
    memset(e, 0, sizeof *e);
    e->kind = kind;
    return e;
}

/* The mouse injected input comes from, whose positions are pixels already. */
#define GFX_INJECTED_MOUSE ((SDL_MouseID)-16)

/* The modifier keys down now, from the keys' own state, which injected key
   events keep as real ones do. */
static int32_t gfx_mods(void) {
    int32_t m = 0;
    if (gfx.keys[SDL_SCANCODE_LSHIFT] || gfx.keys[SDL_SCANCODE_RSHIFT]) m |= GS_GFX_MOD_SHIFT;
    if (gfx.keys[SDL_SCANCODE_LCTRL] || gfx.keys[SDL_SCANCODE_RCTRL]) m |= GS_GFX_MOD_CTRL;
    if (gfx.keys[SDL_SCANCODE_LALT] || gfx.keys[SDL_SCANCODE_RALT]) m |= GS_GFX_MOD_ALT;
    if (gfx.keys[SDL_SCANCODE_LGUI] || gfx.keys[SDL_SCANCODE_RGUI]) m |= GS_GFX_MOD_GUI;
    return m;
}

/* One text event per character of UTF-8 `text`. */
static void gfx_text_events(const char *text) {
    if (!text) return;
    Uint32 cp;
    while ((cp = SDL_StepUTF8(&text, NULL)) != 0)
        gfx_event(GS_GFX_EVENT_TEXT)->codepoint = cp;
}

/* Real input and the releases on focus loss take the same path, keeping
   held state, per-frame edges, and the ordered events in agreement. */
static void gfx_key_event(SDL_Scancode sc, SDL_Keycode key, bool down, bool repeat) {
    if (sc > SDL_SCANCODE_UNKNOWN && sc < SDL_SCANCODE_COUNT) {
        if (down && !gfx.keys[sc]) gfx.pressed_keys[sc] = 1;
        if (!down && gfx.keys[sc]) gfx.released_keys[sc] = 1;
        gfx.keys[sc] = down;
    }
    gs_gfx_event *ev = gfx_event(GS_GFX_EVENT_KEY);
    ev->scancode = (int32_t)sc;
    ev->keycode = (int32_t)key;
    ev->mods = gfx_mods();
    ev->down = down;
    ev->repeat = repeat;
}

static void gfx_button_event(int button, bool down, int clicks) {
    if (button > 0 && button < 32) {
        uint32_t bit = 1u << button;
        if (down && !(gfx.buttons & bit)) gfx.pressed_buttons |= bit;
        if (!down && (gfx.buttons & bit)) gfx.released_buttons |= bit;
        gfx.buttons = down ? gfx.buttons | bit : gfx.buttons & ~bit;
        if (down) gfx.button_clicks[button] = (uint8_t)clicks;
    }
    gs_gfx_event *ev = gfx_event(GS_GFX_EVENT_MOUSE_BUTTON);
    ev->button = button;
    ev->clicks = clicks;
    ev->down = down;
    ev->x = gfx.mouse_x;
    ev->y = gfx.mouse_y;
}

/* Focus is keyboard focus, not whether the mouse happens to be over us.
   Never recapture on focus gain: the game can wait for a click to resume. */
static void gfx_focus(bool focused) {
    if (gfx.focused == focused) return;
    gfx.focused = focused;
    if (!focused) {
        gs_gfx_set_mouse_relative(false);
        gs_gfx_set_cursor_visible(true);
        for (int sc = 1; sc < SDL_SCANCODE_COUNT; sc++) {
            if (gfx.keys[sc])
                gfx_key_event((SDL_Scancode)sc,
                              SDL_GetKeyFromScancode((SDL_Scancode)sc, SDL_KMOD_NONE, false),
                              false, false);
        }
        for (int b = 1; b < 32; b++) {
            if (gfx.buttons & (1u << b)) gfx_button_event(b, false, gfx.button_clicks[b]);
        }
        gfx.mouse_dx = gfx.mouse_dy = gfx.wheel = 0;
    } else if (gfx.window) {
        gfx_seed_mouse();
    }
    gfx_event(focused ? GS_GFX_EVENT_FOCUS_GAINED : GS_GFX_EVENT_FOCUS_LOST);
}

/* --- gamepads --------------------------------------------------------------- */

static int gfx_gamepad_slot_of(SDL_JoystickID id) {
    for (int i = 0; i < GS_GFX_MAX_GAMEPADS; i++)
        if (gfx.gamepads[i].pad && gfx.gamepads[i].id == id) return i;
    return -1;
}

static void gfx_gamepad_added(SDL_JoystickID id) {
    if (gfx_gamepad_slot_of(id) >= 0) return;
    for (int i = 0; i < GS_GFX_MAX_GAMEPADS; i++) {
        if (gfx.gamepads[i].pad) continue;
        SDL_Gamepad *pad = SDL_OpenGamepad(id);
        if (!pad) return;
        gfx.gamepads[i].pad = pad;
        gfx.gamepads[i].id = id;
        gfx.gamepads[i].buttons = gfx.gamepads[i].pressed = gfx.gamepads[i].released = 0;
        gfx.gamepad_changes++;
        return;
    }
}

static void gfx_gamepad_removed(SDL_JoystickID id) {
    int i = gfx_gamepad_slot_of(id);
    if (i < 0) return;
    SDL_CloseGamepad(gfx.gamepads[i].pad);
    /* Whatever was held is released by the pad going away. */
    gfx.gamepads[i].released |= gfx.gamepads[i].buttons;
    gfx.gamepads[i].buttons = 0;
    gfx.gamepads[i].pad = NULL;
    gfx.gamepad_changes++;
}

static void gfx_gamepad_button(SDL_JoystickID id, uint8_t button, bool down) {
    int i = gfx_gamepad_slot_of(id);
    if (i < 0 || button >= 32) return;
    uint32_t bit = 1u << button;
    if (down && !(gfx.gamepads[i].buttons & bit)) gfx.gamepads[i].pressed |= bit;
    if (!down && (gfx.gamepads[i].buttons & bit)) gfx.gamepads[i].released |= bit;
    if (down) gfx.gamepads[i].buttons |= bit;
    else gfx.gamepads[i].buttons &= ~bit;
}

static bool gfx_gamepad_slot(int64_t slot) {
    if (slot < 0 || slot >= GS_GFX_MAX_GAMEPADS) {
        gfx_misuse("no gamepad slot %lld: slots are 0..%d", (long long)slot,
                   GS_GFX_MAX_GAMEPADS - 1);
        return false;
    }
    return true;
}

static uint32_t gfx_gamepad_bit(int64_t button) {
    if (button < 0 || button >= SDL_GAMEPAD_BUTTON_COUNT) {
        gfx_misuse("no gamepad button %lld", (long long)button);
        return 0;
    }
    return 1u << button;
}

uint8_t gs_gfx_gamepad_connected(int64_t slot) {
    return gfx_gamepad_slot(slot) && gfx.gamepads[slot].pad != NULL;
}

int64_t gs_gfx_gamepad_changes(void) { return gfx.gamepad_changes; }

int64_t gs_gfx_gamepad_type(int64_t slot) {
    if (!gs_gfx_gamepad_connected(slot)) return 0;
    return (int64_t)SDL_GetGamepadType(gfx.gamepads[slot].pad);
}

float gs_gfx_gamepad_axis(int64_t slot, int64_t axis) {
    if (axis < 0 || axis >= SDL_GAMEPAD_AXIS_COUNT) {
        gfx_misuse("no gamepad axis %lld", (long long)axis);
        return 0;
    }
    if (!gs_gfx_gamepad_connected(slot)) return 0;
    int16_t v = SDL_GetGamepadAxis(gfx.gamepads[slot].pad, (SDL_GamepadAxis)axis);
    return v < 0 ? (float)v / 32768.0f : (float)v / 32767.0f;
}

uint8_t gs_gfx_gamepad_down(int64_t slot, int64_t button) {
    uint32_t bit = gfx_gamepad_bit(button);
    return gfx_gamepad_slot(slot) && (gfx.gamepads[slot].buttons & bit) != 0;
}

uint8_t gs_gfx_gamepad_pressed(int64_t slot, int64_t button) {
    uint32_t bit = gfx_gamepad_bit(button);
    return gfx_gamepad_slot(slot) && (gfx.gamepads[slot].pressed & bit) != 0;
}

uint8_t gs_gfx_gamepad_released(int64_t slot, int64_t button) {
    uint32_t bit = gfx_gamepad_bit(button);
    return gfx_gamepad_slot(slot) && (gfx.gamepads[slot].released & bit) != 0;
}

uint8_t gs_gfx_gamepad_rumble(int64_t slot, float low, float high, int64_t ms) {
    if (!gs_gfx_gamepad_connected(slot)) return 0;
    float l = low < 0 ? 0 : low > 1 ? 1 : low, h = high < 0 ? 0 : high > 1 ? 1 : high;
    uint32_t duration = ms < 0 ? 0 : ms > 0xFFFFFFFF ? 0xFFFFFFFF : (uint32_t)ms;
    return SDL_RumbleGamepad(gfx.gamepads[slot].pad, (Uint16)(l * 65535), (Uint16)(h * 65535),
                             duration);
}

/* A window event for gfx's window; headless, an injected one. */
static bool gfx_own_window(const SDL_Event *e) {
    return e->window.windowID == (gfx.window ? SDL_GetWindowID(gfx.window) : 0);
}

uint8_t gs_gfx_frame(void) {
    if (!gfx_need_open("frame")) return 0;
    if (gfx.pass || gfx.cpass) {
        gfx_misuse("frame() inside a %s pass: end the pass first", gfx.pass ? "render" : "compute");
        return 0;
    }
    if (gfx.lost) return 0;
    /* The first call starts the first frame; every later one ends one. With
       WAIT_WHEN_IDLE a frame that drew nothing isn't presented, and the next one
       waits for an event, up to GFX_IDLE_WAIT_MS so a program's timers still run.
       WINDOW_ONLY's renderer presents itself and says whether it did. */
    bool on_demand = (gfx.flags & GS_GFX_WAIT_WHEN_IDLE) != 0;
    bool work = gfx.gpu_work;           /* before the present's own blit */
    bool presented = gfx.presented;
    bool drew = !on_demand || (gfx.window_only ? presented : work || gfx.expose > 0 || gfx.unshown);
    bool shown = drew;
    gfx.presented = false;
    if (gfx.window_only) {
        /* needs_present() stays true a few frames after an expose, as gfx
           retries its own present, with WAIT_WHEN_IDLE or without. */
        if (!presented && gfx.expose > 0) gfx.expose--;
    } else if (gfx.window && gfx.frames > 0 && drew) {
        /* No image: Android recreates the surface on resume, so retry for a few
           frames, then at each idle wakeup until one comes. */
        shown = gfx_present();
        gfx.unshown = !shown;
        if (shown) gfx.expose = 0;
        else if (work) gfx.expose = GFX_PRESENT_TRIES;
        else if (gfx.expose > 0) gfx.expose--;
    }
    if (gfx.dev) {
        gfx_submit();
        gfx_release_fences(false);
    }
    gfx.gpu_work = false;
    if (on_demand && gfx.window && gfx.frames > 0 && !shown && gfx.expose <= 0 && !gfx.quit) {
        bool pads = false;
        for (int i = 0; i < GS_GFX_MAX_GAMEPADS; i++) pads |= gfx.gamepads[i].pad != NULL;
        uint64_t t0 = SDL_GetTicksNS();
        SDL_WaitEventTimeout(NULL, pads && gfx.focused ? GFX_GAMEPAD_WAIT_MS : GFX_IDLE_WAIT_MS);
        gfx.last_ns += SDL_GetTicksNS() - t0;   /* delta_time() leaves out the wait */
    }
    memset(gfx.pressed_keys, 0, sizeof gfx.pressed_keys);
    memset(gfx.released_keys, 0, sizeof gfx.released_keys);
    gfx.pressed_buttons = gfx.released_buttons = 0;
    gfx.mouse_dx = gfx.mouse_dy = gfx.wheel = 0;
    for (int i = 0; i < GS_GFX_MAX_GAMEPADS; i++)
        gfx.gamepads[i].pressed = gfx.gamepads[i].released = 0;
    gfx.nevents = 0;
    bool resized = false;
    if (on_demand) {
        /* SDL's own updates are off. The idle wait leaves SDL's poll sentinel
           queued, which would end the loop below before the pads' events. */
        SDL_UpdateJoysticks();
        SDL_FlushEvent(SDL_EVENT_POLL_SENTINEL);
    }
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                gfx.quit = true;
                break;
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP: {
                if (!gfx.focused) break;
                gfx_key_event(e.key.scancode, e.key.key, e.key.down, e.key.repeat);
            } break;
            case SDL_EVENT_TEXT_INPUT:
                if (gfx.focused) gfx_text_events(e.text.text);
                break;
            case SDL_EVENT_MOUSE_MOTION: {
                if (!gfx.focused) break;
                bool injected = e.motion.which == GFX_INJECTED_MOUSE;
                int pw = injected ? 1 : gfx.window_pw, w = injected ? 1 : gfx.window_w;
                int ph = injected ? 1 : gfx.window_ph, h = injected ? 1 : gfx.window_h;
                gfx.mouse_x = gfx_to_pixels(e.motion.x, pw, w);
                gfx.mouse_y = gfx_to_pixels(e.motion.y, ph, h);
                if (injected)
                    gfx.mouse_in = gfx.mouse_x >= 0 && gfx.mouse_y >= 0 &&
                                   gfx.mouse_x < (float)gfx.width && gfx.mouse_y < (float)gfx.height;
                gfx.mouse_dx += gfx_to_pixels(e.motion.xrel, pw, w);
                gfx.mouse_dy += gfx_to_pixels(e.motion.yrel, ph, h);
                gs_gfx_event *ev = gfx_event(GS_GFX_EVENT_MOUSE_MOTION);
                ev->x = gfx.mouse_x;
                ev->y = gfx.mouse_y;
            } break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP: {
                if (!gfx.focused) break;
                bool injected = e.button.which == GFX_INJECTED_MOUSE;
                gfx.mouse_x = injected ? e.button.x
                                       : gfx_to_pixels(e.button.x, gfx.window_pw, gfx.window_w);
                gfx.mouse_y = injected ? e.button.y
                                       : gfx_to_pixels(e.button.y, gfx.window_ph, gfx.window_h);
                gfx_button_event(e.button.button, e.button.down, e.button.clicks);
            } break;
            case SDL_EVENT_MOUSE_WHEEL: {
                if (!gfx.focused) break;
                gfx.wheel += e.wheel.y;
                gs_gfx_event *ev = gfx_event(GS_GFX_EVENT_MOUSE_WHEEL);
                ev->x = e.wheel.x;
                ev->y = e.wheel.y;
            } break;
            case SDL_EVENT_GAMEPAD_ADDED:
                gfx_gamepad_added(e.gdevice.which);
                break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                gfx_gamepad_removed(e.gdevice.which);
                break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            case SDL_EVENT_GAMEPAD_BUTTON_UP:
                gfx_gamepad_button(e.gbutton.which, e.gbutton.button, e.gbutton.down);
                break;
            case SDL_EVENT_WINDOW_MOUSE_ENTER:
            case SDL_EVENT_WINDOW_MOUSE_LEAVE:
                gfx.mouse_in = e.type == SDL_EVENT_WINDOW_MOUSE_ENTER;
                break;
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                if (gfx_own_window(&e)) gfx_focus(e.type == SDL_EVENT_WINDOW_FOCUS_GAINED);
                break;
            case SDL_EVENT_WINDOW_RESIZED:
                gfx_update_input_scale();
                break;
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                if (!gfx_own_window(&e)) break;
                gfx_update_input_scale();
                resized = true;
                gfx.expose = GFX_PRESENT_TRIES;
                break;
            case SDL_EVENT_WINDOW_EXPOSED:
            case SDL_EVENT_WINDOW_SHOWN:
            case SDL_EVENT_WINDOW_RESTORED:
                if (gfx_own_window(&e)) gfx.expose = GFX_PRESENT_TRIES;
                break;
            case SDL_EVENT_DID_ENTER_FOREGROUND:
                gfx.expose = GFX_PRESENT_TRIES;
                break;
            default:
                if (gfx.inject_event && e.type == gfx.inject_event && e.user.code >= 0 &&
                    e.user.code < gfx.ninjected) {
                    if (gfx.focused) gfx_text_events(gfx.injected[e.user.code]);
                    SDL_free(gfx.injected[e.user.code]);
                    gfx.injected[e.user.code] = NULL;
                }
                break;
        }
    }
    /* Every injected text has been seen once the queue is empty. */
    gfx.ninjected = 0;
    if (resized && gfx.window) {
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(gfx.window, &w, &h);
        if (w > 0 && h > 0 && (w != gfx.width || h != gfx.height)) {
            if (gfx.window_only) {
                gfx.width = w;
                gfx.height = h;
            } else {
                gfx_create_screen(w, h);
            }
        }
    }
    uint64_t now = SDL_GetTicksNS();
    gfx.delta = (double)(now - gfx.last_ns) / 1e9;
    gfx.last_ns = now;
    gfx.frames++;
    return !gfx.quit;
}

double gs_gfx_time(void) {
    return gfx.dev || gfx.window_only ? (double)(SDL_GetTicksNS() - gfx.start_ns) / 1e9 : 0.0;
}

double gs_gfx_delta_time(void) { return gfx.delta; }

int64_t gs_gfx_frame_count(void) { return gfx.frames; }

int64_t gs_gfx_open_count(void) { return gfx_opens; }

/* --- input ------------------------------------------------------------------- */

/* SDL names a few keys after their platform's labels, and knows each only
   by the name its own platform has: every one of them is taken everywhere.
   Not "Menu", which Windows, X11 and Wayland call the Application key, but
   which is also SDL's name for a key of its own. */
static const struct {
    SDL_Scancode scancode;
    const char *name;
} gfx_key_aliases[] = {
    { SDL_SCANCODE_LALT, "Left Alt" },
    { SDL_SCANCODE_LALT, "Left Option" },
    { SDL_SCANCODE_RALT, "Right Alt" },
    { SDL_SCANCODE_RALT, "Right Option" },
    { SDL_SCANCODE_LGUI, "Left GUI" },
    { SDL_SCANCODE_LGUI, "Left Command" },
    { SDL_SCANCODE_LGUI, "Left Windows" },
    { SDL_SCANCODE_RGUI, "Right GUI" },
    { SDL_SCANCODE_RGUI, "Right Command" },
    { SDL_SCANCODE_RGUI, "Right Windows" },
    { SDL_SCANCODE_APPLICATION, "Application" },
};

static SDL_Scancode gfx_find_scancode(const char *name) {
    SDL_Scancode sc = SDL_GetScancodeFromName(name);
    for (size_t i = 0; sc == SDL_SCANCODE_UNKNOWN && i < SDL_arraysize(gfx_key_aliases); i++)
        if (SDL_strcasecmp(name, gfx_key_aliases[i].name) == 0) sc = gfx_key_aliases[i].scancode;
    return sc;
}

static SDL_Scancode gfx_scancode(gs_gfx_bytes name) {
    char buf[64];
    SDL_Scancode sc = gfx_find_scancode(gfx_cstr(name, buf, sizeof buf));
    if (sc == SDL_SCANCODE_UNKNOWN) gfx_misuse("no key is called '%s'", buf);
    return sc;
}

uint8_t gs_gfx_key_down(gs_gfx_bytes name) {
    SDL_Scancode sc = gfx_scancode(name);
    return sc != SDL_SCANCODE_UNKNOWN && gfx.keys[sc];
}

uint8_t gs_gfx_key_pressed(gs_gfx_bytes name) {
    SDL_Scancode sc = gfx_scancode(name);
    return sc != SDL_SCANCODE_UNKNOWN && gfx.pressed_keys[sc];
}

uint8_t gs_gfx_key_released(gs_gfx_bytes name) {
    SDL_Scancode sc = gfx_scancode(name);
    return sc != SDL_SCANCODE_UNKNOWN && gfx.released_keys[sc];
}

static uint32_t gfx_button(int64_t button) {
    if (button < 1 || button > 31) {
        gfx_misuse("no mouse button %lld", (long long)button);
        return 0;
    }
    return 1u << button;
}

uint8_t gs_gfx_mouse_down(int64_t button) { return (gfx.buttons & gfx_button(button)) != 0; }

uint8_t gs_gfx_mouse_pressed(int64_t button) {
    return (gfx.pressed_buttons & gfx_button(button)) != 0;
}

uint8_t gs_gfx_mouse_released(int64_t button) {
    return (gfx.released_buttons & gfx_button(button)) != 0;
}

void gs_gfx_mouse_pos(gs_gfx_float2 *out) {
    out->x = gfx.mouse_x;
    out->y = gfx.mouse_y;
}

void gs_gfx_mouse_delta(gs_gfx_float2 *out) {
    out->x = gfx.mouse_dx;
    out->y = gfx.mouse_dy;
}

float gs_gfx_mouse_wheel(void) { return gfx.wheel; }

uint8_t gs_gfx_mouse_in_window(void) { return gfx.mouse_in; }

uint8_t gs_gfx_focused(void) { return gfx.focused; }

uint8_t gs_gfx_mouse_relative(void) { return gfx.mouse_relative; }

uint8_t gs_gfx_cursor_visible(void) { return gfx.cursor_visible && !gfx.mouse_relative; }

uint8_t gs_gfx_set_mouse_relative(uint8_t on) {
    if (!gfx_need_open("set_mouse_relative")) return 0;
    bool enabled = on != 0;
    if (enabled && !gfx.focused) return gfx_fail("set_mouse_relative: the window is not focused");
    if (gfx.mouse_relative == enabled) return 1;
    if (gfx.window) {
        if (!SDL_SetWindowRelativeMouseMode(gfx.window, enabled))
            return gfx_sdl_fail("set_mouse_relative");
        /* Hide explicitly as well, so SDL's relative-cursor-visible hint
           cannot make the query disagree with what the window displays. */
        if (enabled || !gfx.cursor_visible) SDL_HideCursor();
        else SDL_ShowCursor();
    }
    gfx.mouse_relative = enabled;
    /* A move before the mode change must not turn the camera afterwards.
       SDL flushes real motion too; explicitly include injected/headless motion. */
    SDL_FlushEvent(SDL_EVENT_MOUSE_MOTION);
    gfx.mouse_dx = gfx.mouse_dy = 0;
    return 1;
}

uint8_t gs_gfx_set_cursor(int64_t shape) {
    if (!gfx_need_open("set_cursor")) return 0;
    if (shape < GS_GFX_CURSOR_DEFAULT || shape > GS_GFX_CURSOR_W_RESIZE)
        return gfx_fail("set_cursor: invalid system cursor %lld", (long long)shape);
    if (!gfx.window) return 1;
    SDL_Cursor *cursor = gfx.cursors[shape];
    if (!cursor) {
        cursor = SDL_CreateSystemCursor((SDL_SystemCursor)shape);
        if (!cursor) return gfx_sdl_fail("set_cursor: creating a system cursor");
        gfx.cursors[shape] = cursor;
    }
    return SDL_SetCursor(cursor) || gfx_sdl_fail("set_cursor");
}

uint8_t gs_gfx_set_cursor_visible(uint8_t visible) {
    if (!gfx_need_open("set_cursor_visible")) return 0;
    bool show = visible != 0;
    if (!show && !gfx.focused) return gfx_fail("set_cursor_visible: the window is not focused");
    if (gfx.window && !gfx.mouse_relative) {
        if (!(show ? SDL_ShowCursor() : SDL_HideCursor()))
            return gfx_sdl_fail("set_cursor_visible");
    }
    gfx.cursor_visible = show;
    return 1;
}

uint8_t gs_gfx_inject_focus(uint8_t focused) {
    if (!gfx_need_open("inject_focus")) return 0;
    SDL_Event e;
    SDL_zero(e);
    e.type = focused ? SDL_EVENT_WINDOW_FOCUS_GAINED : SDL_EVENT_WINDOW_FOCUS_LOST;
    e.window.timestamp = SDL_GetTicksNS();
    e.window.windowID = gfx.window ? SDL_GetWindowID(gfx.window) : 0;
    return SDL_PushEvent(&e);
}

/* Queues an input event as if it came from the keyboard or mouse, seen at
   the next frame(): what tests drive input with. */
uint8_t gs_gfx_inject_key(gs_gfx_bytes name, uint8_t down) {
    if (!gfx_need_open("inject_key")) return 0;
    SDL_Scancode sc = gfx_scancode(name);
    if (sc == SDL_SCANCODE_UNKNOWN) return 0;
    SDL_Event e;
    SDL_zero(e);
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.timestamp = SDL_GetTicksNS();
    e.key.scancode = sc;
    e.key.key = SDL_GetKeyFromScancode(sc, SDL_KMOD_NONE, false);
    e.key.down = down != 0;
    return SDL_PushEvent(&e);
}

void gs_gfx_inject_mouse(float x, float y, int64_t button, uint8_t down) {
    if (!gfx_need_open("inject_mouse")) return;
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_EVENT_MOUSE_MOTION;
    e.motion.timestamp = SDL_GetTicksNS();
    e.motion.which = GFX_INJECTED_MOUSE;
    e.motion.x = x;
    e.motion.y = y;
    e.motion.xrel = x - gfx.mouse_x;
    e.motion.yrel = y - gfx.mouse_y;
    SDL_PushEvent(&e);
    if (button) {
        if (!gfx_button(button)) return;
        SDL_zero(e);
        e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        e.button.timestamp = SDL_GetTicksNS();
        e.button.which = GFX_INJECTED_MOUSE;
        e.button.button = (Uint8)button;
        e.button.down = down != 0;
        e.button.clicks = 1;
        e.button.x = x;
        e.button.y = y;
        SDL_PushEvent(&e);
    }
}

int64_t gs_gfx_events(gs_gfx_event_slice out) {
    int64_t k = gfx.nevents < out.len ? gfx.nevents : out.len;
    if (k > 0) memcpy(out.data, gfx.events, sizeof(gs_gfx_event) * (size_t)k);
    return gfx.nevents;
}

void gs_gfx_text_input(uint8_t on) {
    if (!gfx_need_open("text_input") || !gfx.window) return;
    if (on) SDL_StartTextInput(gfx.window);
    else SDL_StopTextInput(gfx.window);
}

/* Text as if typed, seen at the next frame(): a user event in the queue
   keeps its place among injected keys and clicks. */
uint8_t gs_gfx_inject_text(gs_gfx_bytes text) {
    if (!gfx_need_open("inject_text")) return 0;
    if (!gfx.inject_event) return gfx_fail("inject_text: SDL has no user event left");
    if (gfx.ninjected == gfx.injected_cap) {
        gfx.injected_cap = gfx.injected_cap ? gfx.injected_cap * 2 : 8;
        gfx.injected = (char **)realloc(gfx.injected, sizeof(char *) * (size_t)gfx.injected_cap);
    }
    size_t n = text.len > 0 ? (size_t)text.len : 0;
    char *copy = (char *)SDL_malloc(n + 1);
    if (n) memcpy(copy, text.data, n);
    copy[n] = 0;
    SDL_Event e;
    SDL_zero(e);
    e.type = gfx.inject_event;
    e.user.timestamp = SDL_GetTicksNS();
    e.user.code = gfx.ninjected;
    gfx.injected[gfx.ninjected++] = copy;
    return SDL_PushEvent(&e);
}

int64_t gs_gfx_scancode(gs_gfx_bytes name) {
    char buf[64];
    return gfx_find_scancode(gfx_cstr(name, buf, sizeof buf));
}

int64_t gs_gfx_key_name(int64_t scancode, gs_gfx_bytes out) {
    if (scancode < 0 || scancode >= SDL_SCANCODE_COUNT) {
        gfx_misuse("key_name: no scancode %lld", (long long)scancode);
        return 0;
    }
    const char *name = SDL_GetScancodeName((SDL_Scancode)scancode);
    int64_t n = (int64_t)strlen(name);
    int64_t k = n < out.len ? n : out.len;
    if (k > 0) memcpy(out.data, name, (size_t)k);
    return n;
}

/* Headless, gfx keeps a clipboard of its own, which keeps tests and the
   programs a test runner drives off the system's. */
int64_t gs_gfx_clipboard(gs_gfx_bytes out) {
    if (!gfx_need_open("clipboard")) return 0;
    char *text = gfx.window ? SDL_GetClipboardText() : gfx.clipboard;
    int64_t n = text ? (int64_t)strlen(text) : 0;
    int64_t k = n < out.len ? n : out.len;
    if (k > 0) memcpy(out.data, text, (size_t)k);
    if (gfx.window) SDL_free(text);
    return n;
}

uint8_t gs_gfx_set_clipboard(gs_gfx_bytes text) {
    if (!gfx_need_open("set_clipboard")) return 0;
    size_t n = text.len > 0 ? (size_t)text.len : 0;
    char *copy = (char *)SDL_malloc(n + 1);
    if (!copy) return gfx_fail("out of memory for the clipboard");
    if (n) memcpy(copy, text.data, n);
    copy[n] = 0;
    if (!gfx.window) {
        SDL_free(gfx.clipboard);
        gfx.clipboard = copy;
        return 1;
    }
    bool ok = SDL_SetClipboardText(copy);
    SDL_free(copy);
    return ok || gfx_sdl_fail("set_clipboard");
}
