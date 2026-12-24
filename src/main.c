#define _GNU_SOURCE // memfd_create

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <linux/input-event-codes.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include <wayland-egl.h>
#include <xkbcommon/xkbcommon.h>

#include "camera.h"
#include "cursor-shape-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#include "wlr-screencopy-unstable-v1-client-protocol.h"

#define ZOOM_STEP 1.25     // per wheel notch or key press
#define ZOOM_KEY_RATE 1.5  // extra zoom while = or - is held, e^rate per second
#define WHEEL_NOTCH 15.0   // what compositors send for one wheel notch
#define LIGHT_RADIUS 200.0 // image pixels
#define LIGHT_SHADE 0.8    // how dark it gets outside the flashlight

typedef struct {
    struct wl_list link;
    struct wl_output *output;
    int32_t transform;
    // Screenshot
    uint32_t format, width, height, stride;
    void *pixels;
    bool upside_down, ready;
} Monitor;

static struct wl_display *display;
static struct wl_compositor *compositor;
static struct wl_shm *shm;
static struct wl_seat *seat;
static struct wp_viewporter *viewporter;
static struct zwlr_layer_shell_v1 *layer_shell;
static struct zwlr_screencopy_manager_v1 *screencopy;
static struct wp_cursor_shape_manager_v1 *cursor_shapes; // optional
static struct wl_list monitors;

static struct wl_surface *surface;
static struct wp_viewport *viewport;
static struct wl_callback *frame;
static uint32_t logical_width, logical_height;
static Monitor *monitor; // the one we are shown on, NULL until known

static struct wl_pointer *pointer;
static uint32_t pointer_serial; // of the last time it entered, 0 if it never did
static struct wp_cursor_shape_device_v1 *cursor_shape;
static struct wl_keyboard *keyboard;
static struct xkb_context *xkb;
static struct xkb_keymap *keymap;
static struct xkb_state *xkb_state;

static bool running = true, dirty = true;
static Camera camera;
static Vec2 pointer_at; // logical coordinates, as the compositor sends them
static Vec2 cursor;     // the same place in window pixels
static bool mirror, light;
static double light_radius = LIGHT_RADIUS, light_target = LIGHT_RADIUS;
static uint32_t zoom_key; // held key, 0 if none
static int zoom_key_direction;

_Noreturn static void die(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    fputs("zoomies: ", stderr);
    vfprintf(stderr, format, args);
    fputc('\n', stderr);
    va_end(args);
    exit(1);
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static void dispatch(void)
{
    if (wl_display_dispatch(display) < 0)
        die("lost the connection to the compositor");
}

// Allocate zeroed memory shared with the compositor.
static struct wl_buffer *create_buffer(uint32_t width, uint32_t height,
                                       uint32_t stride, uint32_t format, void **pixels)
{
    size_t size = (size_t)stride * height;
    if (size == 0 || size > INT32_MAX)
        die("the compositor offered no usable screenshot format");

    int fd = memfd_create("zoomies", MFD_CLOEXEC);
    if (fd < 0 || ftruncate(fd, (off_t)size) < 0)
        die("cannot allocate shared memory: %m");
    *pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (*pixels == MAP_FAILED)
        die("cannot map shared memory: %m");

    struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, (int32_t)size);
    struct wl_buffer *buffer = wl_shm_pool_create_buffer(pool, 0,
        (int32_t)width, (int32_t)height, (int32_t)stride, format);
    wl_shm_pool_destroy(pool);
    close(fd);
    return buffer;
}

// ---- Screenshot ----

static void shot_buffer(void *data, struct zwlr_screencopy_frame_v1 *shot,
                        uint32_t format, uint32_t width, uint32_t height, uint32_t stride)
{
    (void)shot;
    Monitor *m = data;
    m->format = format;
    m->width = width;
    m->height = height;
    m->stride = stride;
}

static void shot_buffer_done(void *data, struct zwlr_screencopy_frame_v1 *shot)
{
    Monitor *m = data;
    zwlr_screencopy_frame_v1_copy(shot,
        create_buffer(m->width, m->height, m->stride, m->format, &m->pixels));
}

static void shot_flags(void *data, struct zwlr_screencopy_frame_v1 *shot, uint32_t flags)
{
    (void)shot;
    ((Monitor *)data)->upside_down = flags & ZWLR_SCREENCOPY_FRAME_V1_FLAGS_Y_INVERT;
}

static void shot_ready(void *data, struct zwlr_screencopy_frame_v1 *shot,
                       uint32_t sec_hi, uint32_t sec_lo, uint32_t nsec)
{
    (void)shot, (void)sec_hi, (void)sec_lo, (void)nsec;
    ((Monitor *)data)->ready = true;
}

static void shot_failed(void *data, struct zwlr_screencopy_frame_v1 *shot)
{
    (void)data, (void)shot;
    die("the compositor refused to take a screenshot");
}

static void shot_damage(void *data, struct zwlr_screencopy_frame_v1 *shot,
                        uint32_t x, uint32_t y, uint32_t width, uint32_t height)
{
    (void)data, (void)shot, (void)x, (void)y, (void)width, (void)height;
}

static void shot_linux_dmabuf(void *data, struct zwlr_screencopy_frame_v1 *shot,
                              uint32_t format, uint32_t width, uint32_t height)
{
    (void)data, (void)shot, (void)format, (void)width, (void)height;
}

static const struct zwlr_screencopy_frame_v1_listener shot_listener = {
    .buffer = shot_buffer,
    .flags = shot_flags,
    .ready = shot_ready,
    .failed = shot_failed,
    .damage = shot_damage,
    .linux_dmabuf = shot_linux_dmabuf,
    .buffer_done = shot_buffer_done,
};

static void take_screenshot(Monitor *m)
{
    zwlr_screencopy_frame_v1_add_listener(
        zwlr_screencopy_manager_v1_capture_output(screencopy, 0, m->output), &shot_listener, m);
    while (!m->ready)
        dispatch();
}

// ---- Drawing ----

static EGLDisplay egl_display;
static EGLSurface egl_surface;
static GLint u_origin, u_scale, u_cursor, u_radius, u_shade, u_flip;

static const char vertex_source[] =
    "#version 300 es\n"
    "void main() {\n" // one triangle that covers the window
    "    vec2 p = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
    "    gl_Position = vec4(p * 4.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

static const char fragment_source[] =
    "#version 300 es\n"
    "precision highp float;\n"
    "uniform sampler2D image;\n"
    "uniform vec2 size, origin, cursor;\n" // size is of both the image and the window
    "uniform float scale, radius, shade;\n"
    "uniform bvec2 flip;\n"
    "out vec4 color;\n"
    "void main() {\n"
    "    vec2 window = vec2(gl_FragCoord.x, size.y - gl_FragCoord.y);\n"
    "    vec2 p = (window - origin) / scale;\n"
    "    bool inside = all(greaterThanEqual(p, vec2(0.0))) && all(lessThan(p, size));\n"
    "    if (flip.x) p.x = size.x - p.x;\n"
    "    if (flip.y) p.y = size.y - p.y;\n"
    // Crisp pixels whose edges are blended over one window pixel, so that they
    // do not crawl while zooming like plain nearest filtering does.
    "    vec2 edge = floor(p + 0.5);\n"
    "    p = edge + clamp((p - edge) * max(scale, 1.0), -0.5, 0.5);\n"
    "    vec3 rgb = texture(image, p / size).rgb;\n"
    "    if (!inside) rgb = vec3(0.1);\n"
    "    rgb *= 1.0 - shade * smoothstep(radius - 1.0, radius + 1.0, distance(window, cursor));\n"
    "    color = vec4(rgb, 1.0);\n"
    "}\n";

static GLuint compile(GLenum type, const char *source)
{
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    GLint ok;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(shader, sizeof log, NULL, log);
        die("shader error: %s", log);
    }
    return shader;
}

static void init_gl(int width, int height)
{
    egl_display = eglGetDisplay((EGLNativeDisplayType)display);
    if (!eglInitialize(egl_display, NULL, NULL) || !eglBindAPI(EGL_OPENGL_ES_API))
        die("cannot start EGL");

    static const EGLint config_attributes[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_NONE,
    };
    static const EGLint context_attributes[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    EGLConfig config;
    EGLint count;
    if (!eglChooseConfig(egl_display, config_attributes, &config, 1, &count) || count == 0)
        die("no suitable EGL configuration");
    EGLContext context = eglCreateContext(egl_display, config, EGL_NO_CONTEXT, context_attributes);

    egl_surface = eglCreateWindowSurface(egl_display, config,
        (EGLNativeWindowType)wl_egl_window_create(surface, width, height), NULL);
    if (!eglMakeCurrent(egl_display, egl_surface, egl_surface, context))
        die("cannot create an OpenGL ES 3 context");
    eglSwapInterval(egl_display, 0); // frame callbacks do the pacing

    GLuint program = glCreateProgram();
    glAttachShader(program, compile(GL_VERTEX_SHADER, vertex_source));
    glAttachShader(program, compile(GL_FRAGMENT_SHADER, fragment_source));
    glLinkProgram(program);
    GLint ok;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok)
        die("cannot link the shaders");
    glUseProgram(program);
    u_origin = glGetUniformLocation(program, "origin");
    u_scale = glGetUniformLocation(program, "scale");
    u_cursor = glGetUniformLocation(program, "cursor");
    u_radius = glGetUniformLocation(program, "radius");
    u_shade = glGetUniformLocation(program, "shade");
    u_flip = glGetUniformLocation(program, "flip");
    glUniform2f(glGetUniformLocation(program, "size"), (float)width, (float)height);
    glViewport(0, 0, width, height);
}

static void upload_screenshot(const Monitor *m)
{
    bool ten_bit = false, swap_red_blue = false;
    switch (m->format) {
    case WL_SHM_FORMAT_XRGB8888:
    case WL_SHM_FORMAT_ARGB8888: swap_red_blue = true; break;
    case WL_SHM_FORMAT_XBGR8888:
    case WL_SHM_FORMAT_ABGR8888: break;
    case WL_SHM_FORMAT_XRGB2101010:
    case WL_SHM_FORMAT_ARGB2101010: swap_red_blue = true; ten_bit = true; break;
    case WL_SHM_FORMAT_XBGR2101010:
    case WL_SHM_FORMAT_ABGR2101010: ten_bit = true; break;
    default: die("unsupported screenshot format 0x%08x", m->format);
    }

    GLuint texture;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, (GLint)m->stride / 4);
    glTexImage2D(GL_TEXTURE_2D, 0, ten_bit ? GL_RGB10_A2 : GL_RGBA8,
        (GLsizei)m->width, (GLsizei)m->height, 0, GL_RGBA,
        ten_bit ? GL_UNSIGNED_INT_2_10_10_10_REV : GL_UNSIGNED_BYTE, m->pixels);
    if (swap_red_blue) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_BLUE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_RED);
    }
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

static void frame_done(void *data, struct wl_callback *callback, uint32_t time)
{
    (void)data, (void)time;
    wl_callback_destroy(callback);
    frame = NULL;
}

static const struct wl_callback_listener frame_listener = {.done = frame_done};

static bool animating(void)
{
    return camera_moving(&camera) || zoom_key || light_radius != light_target;
}

static bool light_adjusting(void)
{
    return light && xkb_state && xkb_state_mod_name_is_active(xkb_state,
        XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0;
}

// Zoom the image, or resize the flashlight while Ctrl is held.
static void zoom(double factor)
{
    if (light_adjusting())
        light_target = fmin(fmax(light_target * factor, 10), 5000);
    else
        camera_zoom(&camera, factor, cursor);
    dirty = true;
}

static void render(void)
{
    static double last;
    static bool was_animating;
    double time = now();
    // After being idle there is no previous frame to measure from.
    double dt = was_animating ? fmin(time - last, 0.1) : 0.01;
    last = time;

    if (zoom_key)
        zoom(exp(zoom_key_direction * ZOOM_KEY_RATE * dt));
    camera_update(&camera, dt);
    light_radius = ease(light_radius, light_target, dt);
    dirty = false;
    was_animating = animating();

    Vec2 origin = {-camera.pos.x * camera.scale, -camera.pos.y * camera.scale};
    if (camera.scale == camera.target) { // whole pixels keep text sharp at 1x
        origin.x = round(origin.x);
        origin.y = round(origin.y);
    }
    glUniform2f(u_origin, (float)origin.x, (float)origin.y);
    glUniform1f(u_scale, (float)camera.scale);
    glUniform2f(u_cursor, (float)cursor.x, (float)cursor.y);
    glUniform1f(u_radius, (float)(light_radius * camera.scale));
    glUniform1f(u_shade, light ? (float)LIGHT_SHADE : 0.0f);
    glUniform2i(u_flip, mirror, monitor->upside_down);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    frame = wl_surface_frame(surface);
    wl_callback_add_listener(frame, &frame_listener, NULL);
    if (!eglSwapBuffers(egl_display, egl_surface))
        die("cannot draw (EGL error 0x%x)", (unsigned)eglGetError());
}

// ---- Overlay ----

static void surface_enter(void *data, struct wl_surface *s, struct wl_output *output)
{
    (void)data, (void)s;
    if (monitor)
        return;
    Monitor *m;
    wl_list_for_each(m, &monitors, link)
        if (m->output == output)
            monitor = m;
    if (!monitor)
        die("the overlay opened on an unknown monitor");
    if (monitor->transform != WL_OUTPUT_TRANSFORM_NORMAL)
        die("rotated monitors are not supported");
}

static void surface_leave(void *data, struct wl_surface *s, struct wl_output *output)
{
    (void)data, (void)s, (void)output;
}

static const struct wl_surface_listener surface_listener = {
    .enter = surface_enter,
    .leave = surface_leave,
};

static void layer_configure(void *data, struct zwlr_layer_surface_v1 *layer,
                            uint32_t serial, uint32_t width, uint32_t height)
{
    (void)data;
    zwlr_layer_surface_v1_ack_configure(layer, serial);
    if (width == 0 || height == 0)
        die("the compositor gave the overlay no size");
    if (!logical_width) // until the pointer enters
        pointer_at = (Vec2){width / 2.0, height / 2.0};
    logical_width = width;
    logical_height = height;
    // The buffer has the monitor's real size, so scaled monitors stay sharp.
    wp_viewport_set_destination(viewport, (int32_t)width, (int32_t)height);
    dirty = true;
}

static void layer_closed(void *data, struct zwlr_layer_surface_v1 *layer)
{
    (void)data, (void)layer;
    running = false;
}

static const struct zwlr_layer_surface_v1_listener layer_listener = {
    .configure = layer_configure,
    .closed = layer_closed,
};

static void update_cursor(void)
{
    if (!monitor)
        return;
    cursor.x = pointer_at.x * monitor->width / logical_width;
    cursor.y = pointer_at.y * monitor->height / logical_height;
}

static void update_pointer_image(void)
{
    if (!cursor_shape) // we could hide it, but not show it again
        return;
    if (monitor && monitor->ready)
        wp_cursor_shape_device_v1_set_shape(cursor_shape, pointer_serial,
            WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
    else
        wl_pointer_set_cursor(pointer, pointer_serial, NULL, 0, 0);
}

static void open_overlay(void)
{
    surface = wl_compositor_create_surface(compositor);
    wl_surface_add_listener(surface, &surface_listener, NULL);
    viewport = wp_viewporter_get_viewport(viewporter, surface);

    // No output given: the compositor picks the focused monitor.
    struct zwlr_layer_surface_v1 *layer = zwlr_layer_shell_v1_get_layer_surface(
        layer_shell, surface, NULL, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "zoomies");
    zwlr_layer_surface_v1_add_listener(layer, &layer_listener, NULL);
    zwlr_layer_surface_v1_set_anchor(layer,
        ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
        ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
    zwlr_layer_surface_v1_set_exclusive_zone(layer, -1); // cover panels too
    // No keyboard focus until the screenshot is taken, so that open menus stay open.
    wl_surface_commit(surface);
    while (running && !logical_width)
        dispatch();

    // A transparent pixel makes the compositor say which monitor we are on, and
    // does not show up in the screenshot.
    void *pixels;
    wl_surface_attach(surface, create_buffer(1, 1, 4, WL_SHM_FORMAT_ARGB8888, &pixels), 0, 0);
    wl_surface_damage_buffer(surface, 0, 0, 1, 1);
    wl_surface_commit(surface);
    while (running && !monitor)
        dispatch();
    if (!running)
        return;

    // Let the pointer enter first, which hides it. Compositors that draw the
    // pointer themselves would otherwise leave it in the screenshot.
    if (wl_display_roundtrip(display) < 0)
        die("lost the connection to the compositor");
    take_screenshot(monitor);
    if (pointer_serial)
        update_pointer_image();
    zwlr_layer_surface_v1_set_keyboard_interactivity(layer,
        ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
    update_cursor();
    init_gl((int)monitor->width, (int)monitor->height);
    upload_screenshot(monitor);
}

// ---- Input ----

static void move_cursor(wl_fixed_t x, wl_fixed_t y)
{
    pointer_at = (Vec2){wl_fixed_to_double(x), wl_fixed_to_double(y)};
    update_cursor();
    if (light)
        dirty = true;
}

static void pointer_enter(void *data, struct wl_pointer *p, uint32_t serial,
                          struct wl_surface *s, wl_fixed_t x, wl_fixed_t y)
{
    (void)data, (void)p, (void)s;
    pointer_serial = serial;
    update_pointer_image();
    move_cursor(x, y);
}

static void pointer_leave(void *data, struct wl_pointer *p, uint32_t serial, struct wl_surface *s)
{
    (void)data, (void)p, (void)serial, (void)s;
    camera.dragging = false;
}

static void pointer_motion(void *data, struct wl_pointer *p, uint32_t time,
                           wl_fixed_t x, wl_fixed_t y)
{
    (void)data, (void)p;
    Vec2 old = cursor;
    move_cursor(x, y);
    if (camera.dragging) {
        camera_drag(&camera, (Vec2){cursor.x - old.x, cursor.y - old.y}, cursor, time);
        dirty = true;
    }
}

static void pointer_button(void *data, struct wl_pointer *p, uint32_t serial,
                           uint32_t time, uint32_t button, uint32_t state)
{
    (void)data, (void)p, (void)serial;
    bool pressed = state == WL_POINTER_BUTTON_STATE_PRESSED;
    if (button == BTN_LEFT && pressed)
        camera_grab(&camera, time);
    else if (button == BTN_LEFT)
        camera_release(&camera, time);
    else if (button == BTN_RIGHT && pressed)
        running = false;
}

static void pointer_axis(void *data, struct wl_pointer *p, uint32_t time,
                         uint32_t axis, wl_fixed_t value)
{
    (void)data, (void)p, (void)time;
    if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL)
        zoom(pow(ZOOM_STEP, -wl_fixed_to_double(value) / WHEEL_NOTCH));
}

static const struct wl_pointer_listener pointer_listener = {
    .enter = pointer_enter,
    .leave = pointer_leave,
    .motion = pointer_motion,
    .button = pointer_button,
    .axis = pointer_axis,
};

static void keyboard_keymap(void *data, struct wl_keyboard *k, uint32_t format,
                            int32_t fd, uint32_t size)
{
    (void)data, (void)k;
    char *text = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 || text == MAP_FAILED)
        die("cannot read the keyboard layout");
    xkb_state_unref(xkb_state);
    xkb_keymap_unref(keymap);
    keymap = xkb_keymap_new_from_string(xkb, text, XKB_KEYMAP_FORMAT_TEXT_V1,
        XKB_KEYMAP_COMPILE_NO_FLAGS);
    munmap(text, size);
    xkb_state = keymap ? xkb_state_new(keymap) : NULL;
    if (!xkb_state)
        die("cannot use the keyboard layout");
}

static void keyboard_enter(void *data, struct wl_keyboard *k, uint32_t serial,
                           struct wl_surface *s, struct wl_array *keys)
{
    (void)data, (void)k, (void)serial, (void)s, (void)keys;
}

static void keyboard_leave(void *data, struct wl_keyboard *k, uint32_t serial, struct wl_surface *s)
{
    (void)data, (void)k, (void)serial, (void)s;
    zoom_key = 0;
}

static void keyboard_key(void *data, struct wl_keyboard *k, uint32_t serial,
                         uint32_t time, uint32_t key, uint32_t state)
{
    (void)data, (void)k, (void)serial, (void)time;
    if (state != WL_KEYBOARD_KEY_STATE_PRESSED) {
        if (key == zoom_key)
            zoom_key = 0;
        return;
    }
    if (!xkb_state)
        return;

    switch (xkb_state_key_get_one_sym(xkb_state, key + 8)) { // evdev to xkb code
    case XKB_KEY_q:
    case XKB_KEY_Q:
    case XKB_KEY_Escape:
        running = false;
        break;
    case XKB_KEY_equal:
    case XKB_KEY_plus:
    case XKB_KEY_KP_Add:
        zoom_key = key;
        zoom_key_direction = 1;
        zoom(ZOOM_STEP);
        break;
    case XKB_KEY_minus:
    case XKB_KEY_underscore:
    case XKB_KEY_KP_Subtract:
        zoom_key = key;
        zoom_key_direction = -1;
        zoom(1 / ZOOM_STEP);
        break;
    case XKB_KEY_0:
    case XKB_KEY_KP_0:
        camera_reset(&camera);
        mirror = false;
        dirty = true;
        break;
    case XKB_KEY_m:
    case XKB_KEY_M:
        camera_mirror(&camera, monitor->width, monitor->width);
        mirror = !mirror;
        dirty = true;
        break;
    case XKB_KEY_f:
    case XKB_KEY_F:
        light = !light;
        dirty = true;
        break;
    }
}

static void keyboard_modifiers(void *data, struct wl_keyboard *k, uint32_t serial,
                               uint32_t depressed, uint32_t latched, uint32_t locked, uint32_t group)
{
    (void)data, (void)k, (void)serial;
    if (xkb_state)
        xkb_state_update_mask(xkb_state, depressed, latched, locked, 0, 0, group);
}

static void keyboard_repeat_info(void *data, struct wl_keyboard *k, int32_t rate, int32_t delay)
{
    (void)data, (void)k, (void)rate, (void)delay;
}

static const struct wl_keyboard_listener keyboard_listener = {
    .keymap = keyboard_keymap,
    .enter = keyboard_enter,
    .leave = keyboard_leave,
    .key = keyboard_key,
    .modifiers = keyboard_modifiers,
    .repeat_info = keyboard_repeat_info,
};

static void seat_capabilities(void *data, struct wl_seat *s, uint32_t capabilities)
{
    (void)data;
    if (capabilities & WL_SEAT_CAPABILITY_POINTER && !pointer) {
        pointer = wl_seat_get_pointer(s);
        wl_pointer_add_listener(pointer, &pointer_listener, NULL);
        if (cursor_shapes)
            cursor_shape = wp_cursor_shape_manager_v1_get_pointer(cursor_shapes, pointer);
    }
    if (capabilities & WL_SEAT_CAPABILITY_KEYBOARD && !keyboard) {
        keyboard = wl_seat_get_keyboard(s);
        wl_keyboard_add_listener(keyboard, &keyboard_listener, NULL);
    }
}

static void seat_name(void *data, struct wl_seat *s, const char *name)
{
    (void)data, (void)s, (void)name;
}

static const struct wl_seat_listener seat_listener = {
    .capabilities = seat_capabilities,
    .name = seat_name,
};

// ---- Setup ----

static void output_geometry(void *data, struct wl_output *output, int32_t x, int32_t y,
                            int32_t mm_width, int32_t mm_height, int32_t subpixel,
                            const char *make, const char *model, int32_t transform)
{
    (void)output, (void)x, (void)y, (void)mm_width, (void)mm_height;
    (void)subpixel, (void)make, (void)model;
    ((Monitor *)data)->transform = transform;
}

static void output_mode(void *data, struct wl_output *output, uint32_t flags,
                        int32_t width, int32_t height, int32_t refresh)
{
    (void)data, (void)output, (void)flags, (void)width, (void)height, (void)refresh;
}

static const struct wl_output_listener output_listener = {
    .geometry = output_geometry,
    .mode = output_mode,
};

static void registry_global(void *data, struct wl_registry *registry, uint32_t name,
                            const char *interface, uint32_t version)
{
    (void)data;
#define IS(type) (strcmp(interface, type##_interface.name) == 0)
#define BIND(type, v) wl_registry_bind(registry, name, &type##_interface, v)
    if (IS(wl_compositor) && version >= 4)
        compositor = BIND(wl_compositor, 4);
    else if (IS(wl_shm))
        shm = BIND(wl_shm, 1);
    else if (IS(wl_seat) && version >= 4 && !seat)
        seat = BIND(wl_seat, 4);
    else if (IS(wp_viewporter))
        viewporter = BIND(wp_viewporter, 1);
    else if (IS(zwlr_layer_shell_v1))
        layer_shell = BIND(zwlr_layer_shell_v1, 1);
    else if (IS(zwlr_screencopy_manager_v1) && version >= 3)
        screencopy = BIND(zwlr_screencopy_manager_v1, 3);
    else if (IS(wp_cursor_shape_manager_v1))
        cursor_shapes = BIND(wp_cursor_shape_manager_v1, 1);
    else if (IS(wl_output)) {
        Monitor *m = calloc(1, sizeof *m);
        if (!m)
            die("out of memory");
        m->output = BIND(wl_output, 1);
        wl_output_add_listener(m->output, &output_listener, m);
        wl_list_insert(&monitors, &m->link);
    }
#undef IS
#undef BIND
}

static void registry_global_remove(void *data, struct wl_registry *registry, uint32_t name)
{
    (void)data, (void)registry, (void)name;
}

static const struct wl_registry_listener registry_listener = {
    .global = registry_global,
    .global_remove = registry_global_remove,
};

static void connect_to_compositor(void)
{
    display = wl_display_connect(NULL);
    if (!display)
        die("cannot connect to a Wayland compositor");
    wl_list_init(&monitors);
    wl_registry_add_listener(wl_display_get_registry(display), &registry_listener, NULL);
    if (wl_display_roundtrip(display) < 0)
        die("lost the connection to the compositor");

    if (!compositor || !shm || !seat || !viewporter)
        die("the compositor is too old");
    if (!layer_shell)
        die("the compositor does not support wlr-layer-shell");
    if (!screencopy)
        die("the compositor does not support wlr-screencopy version 3");
    if (wl_list_empty(&monitors))
        die("no monitor found");

    xkb = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!xkb)
        die("cannot start xkbcommon");
    wl_seat_add_listener(seat, &seat_listener, NULL);
}

int main(void)
{
    camera_reset(&camera);
    connect_to_compositor();
    open_overlay();

    while (running) {
        if (!frame && (dirty || animating()))
            render();
        dispatch();
    }
    // The compositor removes the overlay when the connection closes.
    wl_display_disconnect(display);
}
