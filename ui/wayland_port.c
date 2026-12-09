#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>

#include "wayland_port.h"
#include "xdg-shell-client-protocol.h"

typedef struct {
    struct wl_buffer *buffer;
    uint32_t *pixels;
    bool busy;
    bool presented;
    lv_area_t pending;
    bool has_pending;
} frame_t;

typedef struct {
    lv_point_t point;
    bool pressed;
} touch_event_t;

static struct {
    struct wl_display *display;
    struct wl_registry *registry;
    struct wl_compositor *compositor;
    struct wl_shm *shm;
    struct wl_seat *seat;
    struct wl_touch *touch;
    struct wl_pointer *pointer;
    bool pointer_in_surface;
    bool pointer_pressed;
    struct xdg_wm_base *shell;
    struct wl_surface *surface;
    struct xdg_surface *xdg_surface;
    struct xdg_toplevel *toplevel;
    frame_t frames[2];
    uint32_t *pixels;
    lv_color_t *draw_pixels;
    bool configured;
    bool closed;
    bool pending;
    bool pressed;
    int touch_id;
    lv_point_t point;
    touch_event_t touch_events[16];
    unsigned int touch_head;
    unsigned int touch_count;
    lv_area_t dirty;
    bool dirty_valid;
    int width;
    int height;
    size_t frame_bytes;
    int pending_width;
    int pending_height;
    bool resize_pending;
    bool lvgl_ready;
    lv_disp_t *disp;
    lv_disp_drv_t disp_drv;
    lv_disp_draw_buf_t draw_buf;
    xr_display_resize_cb_t resize_cb;
} port;

static int initial_width = XR_UI_WIDTH;
static int initial_height = XR_UI_HEIGHT;
static xr_display_resize_cb_t initial_resize_cb = NULL;

void xr_display_set_initial_size(int width, int height) {
    if (width >= 480 && width <= 4096 && height >= 480 && height <= 4096) {
        initial_width = width;
        initial_height = height;
    }
}

void xr_display_set_resize_cb(xr_display_resize_cb_t cb) {
    initial_resize_cb = cb;
    port.resize_cb = cb;
}

int xr_display_width(void) {
    return port.width > 0 ? port.width : initial_width;
}

int xr_display_height(void) {
    return port.height > 0 ? port.height : initial_height;
}

bool xr_display_is_landscape(void) {
    return xr_display_width() > xr_display_height();
}

static void rect_union(lv_area_t *target, bool *valid, const lv_area_t *area) {
    if (!*valid) {
        *target = *area;
        *valid = true;
        return;
    }
    if (area->x1 < target->x1) target->x1 = area->x1;
    if (area->y1 < target->y1) target->y1 = area->y1;
    if (area->x2 > target->x2) target->x2 = area->x2;
    if (area->y2 > target->y2) target->y2 = area->y2;
}

static void copy_rect(uint32_t *destination, const lv_area_t *area) {
    int width = area->x2 - area->x1 + 1;
    for (int row = area->y1; row <= area->y2; row++)
        memcpy(destination + (size_t)row * (size_t)port.width + area->x1,
               port.pixels + (size_t)row * (size_t)port.width + area->x1,
               (size_t)width * 4);
}

static void buffer_release(void *data, struct wl_buffer *buffer) {
    (void)buffer;
    frame_t *frame = (frame_t *)data;
    frame->busy = false;
    if (frame->has_pending && frame->presented) {
        copy_rect(frame->pixels, &frame->pending);
        frame->has_pending = false;
    }
}

static const struct wl_buffer_listener buffer_listener = {.release = buffer_release};

static int create_frame(frame_t *frame) {
    int descriptor = memfd_create("xiaorui-ui-frame", MFD_CLOEXEC);
    if (descriptor < 0)
        return -1;
    if (ftruncate(descriptor, (off_t)port.frame_bytes) != 0)
    {
        close(descriptor);
        return -1;
    }
    frame->pixels = mmap(NULL, port.frame_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, descriptor, 0);
    if (frame->pixels == MAP_FAILED)
    {
        frame->pixels = NULL;
        close(descriptor);
        return -1;
    }
    struct wl_shm_pool *pool = wl_shm_create_pool(port.shm, descriptor, (int)port.frame_bytes);
    close(descriptor);
    if (!pool)
        return -1;
    frame->buffer = wl_shm_pool_create_buffer(pool, 0, port.width, port.height,
                                             port.width * 4, WL_SHM_FORMAT_XRGB8888);
    wl_shm_pool_destroy(pool);
    if (!frame->buffer)
        return -1;
    return wl_buffer_add_listener(frame->buffer, &buffer_listener, frame);
}

static void destroy_frames(void) {
    for (size_t index = 0; index < 2; index++) {
        if (port.frames[index].buffer)
            wl_buffer_destroy(port.frames[index].buffer);
        if (port.frames[index].pixels)
            munmap(port.frames[index].pixels, port.frame_bytes);
        memset(&port.frames[index], 0, sizeof(port.frames[index]));
    }
}

static void present(void) {
    if (!port.pending || !port.configured || port.closed || !port.dirty_valid)
        return;
    frame_t *target = NULL;
    for (size_t index = 0; index < 2; index++)
        if (port.frames[index].buffer && !port.frames[index].busy) {
            target = &port.frames[index];
            break;
        }
    if (!target)
        return;
    lv_area_t area = port.dirty;
    if (!target->presented) {
        memcpy(target->pixels, port.pixels, port.frame_bytes);
        area.x1 = 0;
        area.y1 = 0;
        area.x2 = port.width - 1;
        area.y2 = port.height - 1;
    } else {
        copy_rect(target->pixels, &area);
    }
    frame_t *other = (target == &port.frames[0]) ? &port.frames[1] : &port.frames[0];
    if (other->buffer) {
        if (other->busy)
            rect_union(&other->pending, &other->has_pending, &area);
        else if (other->presented)
            copy_rect(other->pixels, &area);
    }
    target->presented = true;
    wl_surface_attach(port.surface, target->buffer, 0, 0);
    wl_surface_damage(port.surface, area.x1, area.y1,
                      area.x2 - area.x1 + 1, area.y2 - area.y1 + 1);
    wl_surface_commit(port.surface);
    target->busy = true;
    target->has_pending = false;
    port.pending = false;
    port.dirty_valid = false;
}

static void flush(lv_disp_drv_t *driver, const lv_area_t *area, lv_color_t *colors) {
    int width = area->x2 - area->x1 + 1;
    for (int row = area->y1; row <= area->y2; row++)
    {
        memcpy(port.pixels + (size_t)row * (size_t)port.width + area->x1,
               colors + (size_t)(row - area->y1) * width, (size_t)width * 4);
    }
    rect_union(&port.dirty, &port.dirty_valid, area);
    if (lv_disp_flush_is_last(driver))
    {
        port.pending = true;
        present();
    }
    lv_disp_flush_ready(driver);
}

static void read_touch(lv_indev_drv_t *driver, lv_indev_data_t *data) {
    (void)driver;
    data->point = port.point;
    data->state = port.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    if (port.touch_count)
    {
        const touch_event_t *event = &port.touch_events[port.touch_head];
        data->point = event->point;
        data->state = event->pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
        port.touch_head = (port.touch_head + 1) % 16;
        port.touch_count--;
    }
    data->continue_reading = port.touch_count > 0;
}

static void queue_touch(void) {
    if (port.touch_count == 16)
    {
        port.touch_head = 0;
        port.touch_count = 0;
        port.pressed = false;
    }
    unsigned int tail = (port.touch_head + port.touch_count) % 16;
    port.touch_events[tail] = (touch_event_t){.point = port.point, .pressed = port.pressed};
    port.touch_count++;
}

static void set_point(wl_fixed_t position_x, wl_fixed_t position_y) {
    int coordinate_x = wl_fixed_to_int(position_x);
    int coordinate_y = wl_fixed_to_int(position_y);
    port.point.x = coordinate_x < 0 ? 0 :
                   coordinate_x >= port.width ? port.width - 1 : coordinate_x;
    port.point.y = coordinate_y < 0 ? 0 :
                   coordinate_y >= port.height ? port.height - 1 : coordinate_y;
}

static void touch_down(void *data, struct wl_touch *touch, uint32_t serial, uint32_t time,
                       struct wl_surface *surface, int32_t id, wl_fixed_t position_x,
                       wl_fixed_t position_y) {
    (void)data;
    (void)touch;
    (void)serial;
    (void)time;
    if (surface != port.surface || port.pressed)
        return;
    port.touch_id = id;
    set_point(position_x, position_y);
    port.pressed = true;
    queue_touch();
    fprintf(stderr, "[ui] touch down %d,%d\n", port.point.x, port.point.y);
}

static void touch_up(void *data, struct wl_touch *touch, uint32_t serial, uint32_t time,
                     int32_t id) {
    (void)data;
    (void)touch;
    (void)serial;
    (void)time;
    if (id == port.touch_id)
    {
        port.pressed = false;
        queue_touch();
    }
}

static void touch_motion(void *data, struct wl_touch *touch, uint32_t time, int32_t id,
                         wl_fixed_t position_x, wl_fixed_t position_y) {
    (void)data;
    (void)touch;
    (void)time;
    if (port.pressed && id == port.touch_id)
        set_point(position_x, position_y);
}

static void touch_frame(void *data, struct wl_touch *touch) {
    (void)data;
    (void)touch;
}

static void touch_cancel(void *data, struct wl_touch *touch) {
    (void)data;
    (void)touch;
    port.pressed = false;
    port.touch_head = 0;
    port.touch_count = 0;
    queue_touch();
}

static const struct wl_touch_listener touch_listener = {
    .down = touch_down, .up = touch_up, .motion = touch_motion,
    .frame = touch_frame, .cancel = touch_cancel,
};

#define XR_BTN_LEFT 0x110

static void pointer_enter(void *data, struct wl_pointer *pointer, uint32_t serial,
                          struct wl_surface *surface, wl_fixed_t surface_x,
                          wl_fixed_t surface_y) {
    (void)data;
    (void)pointer;
    (void)serial;
    port.pointer_in_surface = (surface == port.surface);
    if (port.pointer_in_surface && !port.pressed)
        set_point(surface_x, surface_y);
}

static void pointer_leave(void *data, struct wl_pointer *pointer, uint32_t serial,
                          struct wl_surface *surface) {
    (void)data;
    (void)pointer;
    (void)serial;
    (void)surface;
    port.pointer_in_surface = false;
    if (port.pointer_pressed)
    {
        port.pointer_pressed = false;
        port.pressed = false;
        queue_touch();
    }
}

static void pointer_motion(void *data, struct wl_pointer *pointer, uint32_t time,
                           wl_fixed_t surface_x, wl_fixed_t surface_y) {
    (void)data;
    (void)pointer;
    (void)time;
    if (!port.pointer_in_surface || (port.pressed && !port.pointer_pressed))
        return;
    set_point(surface_x, surface_y);
}

static void pointer_button(void *data, struct wl_pointer *pointer, uint32_t serial,
                           uint32_t time, uint32_t button, uint32_t state) {
    (void)data;
    (void)pointer;
    (void)serial;
    (void)time;
    if (button != XR_BTN_LEFT || !port.pointer_in_surface)
        return;
    if (state == WL_POINTER_BUTTON_STATE_PRESSED)
    {
        if (port.pressed)
            return;
        port.pointer_pressed = true;
        port.pressed = true;
        queue_touch();
        fprintf(stderr, "[ui] pointer down %d,%d\n", port.point.x, port.point.y);
    }
    else if (port.pointer_pressed)
    {
        port.pointer_pressed = false;
        port.pressed = false;
        queue_touch();
    }
}

static void pointer_axis(void *data, struct wl_pointer *pointer, uint32_t time,
                         uint32_t axis, wl_fixed_t value) {
    (void)data;
    (void)pointer;
    (void)time;
    (void)axis;
    (void)value;
}

static void pointer_frame(void *data, struct wl_pointer *pointer) {
    (void)data;
    (void)pointer;
}

static void pointer_axis_source(void *data, struct wl_pointer *pointer, uint32_t axis_source) {
    (void)data;
    (void)pointer;
    (void)axis_source;
}

static void pointer_axis_stop(void *data, struct wl_pointer *pointer, uint32_t time,
                              uint32_t axis) {
    (void)data;
    (void)pointer;
    (void)time;
    (void)axis;
}

static void pointer_axis_discrete(void *data, struct wl_pointer *pointer, uint32_t axis,
                                  int32_t discrete) {
    (void)data;
    (void)pointer;
    (void)axis;
    (void)discrete;
}

static const struct wl_pointer_listener pointer_listener = {
    .enter = pointer_enter,
    .leave = pointer_leave,
    .motion = pointer_motion,
    .button = pointer_button,
    .axis = pointer_axis,
    .frame = pointer_frame,
    .axis_source = pointer_axis_source,
    .axis_stop = pointer_axis_stop,
    .axis_discrete = pointer_axis_discrete,
};

static void seat_capabilities(void *data, struct wl_seat *seat, uint32_t capabilities) {
    (void)data;
    if ((capabilities & WL_SEAT_CAPABILITY_TOUCH) && !port.touch)
    {
        port.touch = wl_seat_get_touch(seat);
        if (!port.touch || wl_touch_add_listener(port.touch, &touch_listener, NULL) != 0)
            port.closed = true;
    }
    else if (!(capabilities & WL_SEAT_CAPABILITY_TOUCH) && port.touch)
    {
        wl_touch_destroy(port.touch);
        port.touch = NULL;
        port.pressed = false;
        queue_touch();
    }
    if ((capabilities & WL_SEAT_CAPABILITY_POINTER) && !port.pointer)
    {
        port.pointer = wl_seat_get_pointer(seat);
        if (!port.pointer || wl_pointer_add_listener(port.pointer, &pointer_listener, NULL) != 0)
            port.closed = true;
    }
    else if (!(capabilities & WL_SEAT_CAPABILITY_POINTER) && port.pointer)
    {
        wl_pointer_destroy(port.pointer);
        port.pointer = NULL;
        port.pointer_in_surface = false;
        if (port.pointer_pressed)
        {
            port.pointer_pressed = false;
            port.pressed = false;
            queue_touch();
        }
    }
}

static void seat_name(void *data, struct wl_seat *seat, const char *name) {
    (void)data;
    (void)seat;
    (void)name;
}

static const struct wl_seat_listener seat_listener = {
    .capabilities = seat_capabilities, .name = seat_name,
};

static void shell_ping(void *data, struct xdg_wm_base *shell, uint32_t serial) {
    (void)data;
    xdg_wm_base_pong(shell, serial);
}

static const struct xdg_wm_base_listener shell_listener = {.ping = shell_ping};

static void registry_add(void *data, struct wl_registry *registry, uint32_t name,
                         const char *interface, uint32_t version) {
    (void)data;
    if (!strcmp(interface, "wl_compositor"))
        port.compositor = wl_registry_bind(registry, name, &wl_compositor_interface, 1);
    else if (!strcmp(interface, "wl_shm"))
        port.shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
    else if (!strcmp(interface, "xdg_wm_base"))
    {
        port.shell = wl_registry_bind(registry, name, &xdg_wm_base_interface, 1);
        if (!port.shell || xdg_wm_base_add_listener(port.shell, &shell_listener, NULL) != 0)
            port.closed = true;
    }
    else if (!strcmp(interface, "wl_seat") && !port.seat)
    {
        port.seat = wl_registry_bind(registry, name, &wl_seat_interface, version < 5 ? version : 5);
        if (!port.seat || wl_seat_add_listener(port.seat, &seat_listener, NULL) != 0)
            port.closed = true;
    }
}

static void registry_remove(void *data, struct wl_registry *registry, uint32_t name) {
    (void)data;
    (void)registry;
    (void)name;
}

static const struct wl_registry_listener registry_listener = {
    .global = registry_add, .global_remove = registry_remove,
};

static void configure_surface(void *data, struct xdg_surface *surface, uint32_t serial) {
    (void)data;
    xdg_surface_ack_configure(surface, serial);
    port.configured = true;
}

static const struct xdg_surface_listener surface_listener = {.configure = configure_surface};

static void configure_toplevel(void *data, struct xdg_toplevel *toplevel, int32_t width,
                               int32_t height, struct wl_array *states) {
    (void)data;
    (void)toplevel;
    (void)states;
    if (width <= 0 || height <= 0)
        return;
    if (width < 480 || width > 4096 || height < 480 || height > 4096)
    {
        fprintf(stderr, "[ui] unsupported surface size: %dx%d\n", width, height);
        port.closed = true;
        return;
    }
    if (!port.lvgl_ready) {
        port.width = width;
        port.height = height;
    } else if (width != port.width || height != port.height) {
        port.pending_width = width;
        port.pending_height = height;
        port.resize_pending = true;
    }
}

static void close_toplevel(void *data, struct xdg_toplevel *toplevel) {
    (void)data;
    (void)toplevel;
    port.closed = true;
}

static const struct xdg_toplevel_listener toplevel_listener = {
    .configure = configure_toplevel, .close = close_toplevel,
};

static int allocate_buffers(int width, int height) {
    size_t bytes = (size_t)width * (size_t)height * sizeof(uint32_t);
    uint32_t *new_pixels = calloc(1, bytes);
    lv_color_t *new_draw = calloc((size_t)width * 80, sizeof(lv_color_t));
    if (!new_pixels || !new_draw) {
        free(new_pixels);
        free(new_draw);
        return -1;
    }
    free(port.pixels);
    free(port.draw_pixels);
    port.pixels = new_pixels;
    port.draw_pixels = new_draw;
    port.width = width;
    port.height = height;
    port.frame_bytes = bytes;
    port.dirty_valid = false;
    port.pending = false;
    return 0;
}

int xr_display_resize(int width, int height) {
    if (width < 480 || width > 4096 || height < 480 || height > 4096)
        return -1;
    if (width == port.width && height == port.height)
        return 0;
    if (port.display)
        destroy_frames();
    if (allocate_buffers(width, height) != 0)
        return -1;
    if (port.display) {
        if (create_frame(&port.frames[0]) || create_frame(&port.frames[1])) {
            port.closed = true;
            return -1;
        }
    }
    if (port.lvgl_ready && port.disp) {
        lv_disp_draw_buf_init(&port.draw_buf, port.draw_pixels, NULL, (uint32_t)port.width * 80);
        port.disp_drv.hor_res = (lv_coord_t)port.width;
        port.disp_drv.ver_res = (lv_coord_t)port.height;
        port.disp_drv.draw_buf = &port.draw_buf;
        lv_disp_drv_update(port.disp, &port.disp_drv);
        if (port.resize_cb)
            port.resize_cb(port.width, port.height);
        lv_obj_invalidate(lv_scr_act());
    }
    fprintf(stderr, "[ui] resized to %dx%d (%s)\n", port.width, port.height,
            port.width > port.height ? "landscape" : "portrait");
    return 0;
}

int xr_display_open(bool headless) {
    _Static_assert(sizeof(lv_color_t) == sizeof(uint32_t), "LVGL requires 32-bit color");
    memset(&port, 0, sizeof(port));
    port.width = initial_width;
    port.height = initial_height;
    port.resize_cb = initial_resize_cb;
    if (!headless)
    {
        port.display = wl_display_connect(NULL);
        if (!port.display)
            goto error;
        port.registry = wl_display_get_registry(port.display);
        if (!port.registry ||
            wl_registry_add_listener(port.registry, &registry_listener, NULL) != 0)
            goto error;
        if (wl_display_roundtrip(port.display) < 0 || !port.compositor || !port.shm ||
            !port.shell || port.closed)
            goto error;
        port.surface = wl_compositor_create_surface(port.compositor);
        if (!port.surface)
            goto error;
        port.xdg_surface = xdg_wm_base_get_xdg_surface(port.shell, port.surface);
        if (!port.xdg_surface ||
            xdg_surface_add_listener(port.xdg_surface, &surface_listener, NULL) != 0)
            goto error;
        port.toplevel = xdg_surface_get_toplevel(port.xdg_surface);
        if (!port.toplevel ||
            xdg_toplevel_add_listener(port.toplevel, &toplevel_listener, NULL) != 0)
            goto error;
        xdg_toplevel_set_title(port.toplevel, "小瑞 / Xiaorui");
        xdg_toplevel_set_app_id(port.toplevel, "org.xiaorui.panel");
        xdg_toplevel_set_fullscreen(port.toplevel, NULL);
        wl_surface_commit(port.surface);
        if (wl_display_roundtrip(port.display) < 0 || port.closed)
            goto error;
    }
    if (allocate_buffers(port.width, port.height) != 0)
        goto error;
    if (!headless) {
        if (create_frame(&port.frames[0]) || create_frame(&port.frames[1]))
            goto error;
    }
    lv_init();
    lv_disp_draw_buf_init(&port.draw_buf, port.draw_pixels, NULL, (uint32_t)port.width * 80);
    lv_disp_drv_init(&port.disp_drv);
    port.disp_drv.hor_res = (lv_coord_t)port.width;
    port.disp_drv.ver_res = (lv_coord_t)port.height;
    port.disp_drv.draw_buf = &port.draw_buf;
    port.disp_drv.flush_cb = flush;
    port.disp = lv_disp_drv_register(&port.disp_drv);
    if (!port.disp)
        goto error;
    port.lvgl_ready = true;
    static lv_indev_drv_t input;
    lv_indev_drv_init(&input);
    input.type = LV_INDEV_TYPE_POINTER;
    input.read_cb = read_touch;
    if (!lv_indev_drv_register(&input))
        goto error;
    return 0;
error:
    xr_display_close();
    return -1;
}

int xr_display_pump(int timeout_ms) {
    if (port.closed)
        return -1;
    if (!port.display) {
        if (timeout_ms > 0) {
            struct timespec delay = {.tv_sec = timeout_ms / 1000,
                                     .tv_nsec = (long)(timeout_ms % 1000) * 1000000};
            nanosleep(&delay, NULL);
        }
        return 0;
    }
    if (wl_display_dispatch_pending(port.display) < 0)
        return -1;
    struct pollfd descriptor = {.fd = wl_display_get_fd(port.display), .events = POLLIN};
    int result = poll(&descriptor, 1, timeout_ms);
    if (result < 0 && errno != EINTR)
        return -1;
    if (result > 0)
    {
        if (descriptor.revents & (POLLERR | POLLHUP | POLLNVAL))
            return -1;
        if ((descriptor.revents & POLLIN) && wl_display_dispatch(port.display) < 0)
            return -1;
    }
    if (port.resize_pending) {
        int next_w = port.pending_width;
        int next_h = port.pending_height;
        port.resize_pending = false;
        if (xr_display_resize(next_w, next_h) != 0)
            return -1;
    }
    present();
    if (wl_display_flush(port.display) < 0 && errno != EAGAIN)
        return -1;
    return port.closed ? -1 : 0;
}

int xr_display_dump(const char *path) {
    FILE *output = fopen(path, "wb");
    if (!output)
        return -1;
    size_t total = (size_t)port.width * (size_t)port.height;
    bool failed = fprintf(output, "P6\n%d %d\n255\n", port.width, port.height) < 0;
    for (size_t index = 0; index < total && !failed; index++)
    {
        uint32_t pixel = port.pixels[index];
        unsigned char rgb[] = {(pixel >> 16) & 255, (pixel >> 8) & 255, pixel & 255};
        failed = fwrite(rgb, 1, 3, output) != 3;
    }
    if (fclose(output) != 0)
        failed = true;
    return failed ? -1 : 0;
}

void xr_display_close(void) {
    destroy_frames();
    if (port.toplevel) xdg_toplevel_destroy(port.toplevel);
    if (port.xdg_surface) xdg_surface_destroy(port.xdg_surface);
    if (port.surface) wl_surface_destroy(port.surface);
    if (port.pointer) wl_pointer_destroy(port.pointer);
    if (port.touch) wl_touch_destroy(port.touch);
    if (port.seat) wl_seat_destroy(port.seat);
    if (port.shell) xdg_wm_base_destroy(port.shell);
    if (port.shm) wl_shm_destroy(port.shm);
    if (port.compositor) wl_compositor_destroy(port.compositor);
    if (port.registry) wl_registry_destroy(port.registry);
    if (port.display) wl_display_disconnect(port.display);
    free(port.draw_pixels);
    free(port.pixels);
    memset(&port, 0, sizeof(port));
}
