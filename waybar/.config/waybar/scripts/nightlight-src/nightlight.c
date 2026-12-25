/*
 * nightlight — минимальный демон ночного освещения для Wayland-композиторов,
 * поддерживающих wlr-gamma-control-unstable-v1 (niri, sway, hyprland и т.д.).
 *
 * Пока процесс запущен, гамма всех выходов смещается в тёплую сторону.
 * При завершении (SIGTERM/SIGINT) композитору отправляется уничтожение
 * контроля гаммы, и цвета возвращаются к обычным.
 *
 * Использование: nightlight [температура-K]   (по умолчанию 4000)
 */

#define _GNU_SOURCE
#include <errno.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>

#include "gamma.h"

#define MAX_OUTPUTS 32

struct output {
    uint32_t name;
    struct wl_output *wl_output;
    struct zwlr_gamma_control_v1 *control;
    int gamma_size;
};

static volatile sig_atomic_t running = 1;
static struct wl_display *display = NULL;
static struct wl_registry *registry = NULL;
static struct zwlr_gamma_control_manager_v1 *manager = NULL;
static struct output outputs[MAX_OUTPUTS];
static int output_count = 0;
static int temperature = 4000;

static void on_signal(int signum) {
    (void)signum;
    running = 0;
}

/* ---- преобразование цветовой температуры в множители RGB ---- */
static void temp_to_rgb(int temp, double *out_r, double *out_g, double *out_b) {
    double t = (double)temp / 100.0;
    double r, g, b;

    if (temp <= 6600)
        r = 255.0;
    else
        r = 329.698727446 * pow(t - 60.0, -0.1332047592);

    if (temp <= 6600)
        g = 99.4708025861 * log(t) - 161.1195681661;
    else
        g = 288.1221695283 * pow(t - 60.0, -0.0755148492);

    if (temp >= 6600)
        b = 255.0;
    else if (temp <= 1900)
        b = 0.0;
    else
        b = 138.5177312231 * log(t - 10.0) - 305.0447927307;

    r = fmin(fmax(r / 255.0, 0.0), 1.0);
    g = fmin(fmax(g / 255.0, 0.0), 1.0);
    b = fmin(fmax(b / 255.0, 0.0), 1.0);

    /* Не теряем яркость: самый яркий канал всегда 1.0. */
    double m = fmax(r, fmax(g, b));
    if (m > 0.0) {
        r /= m;
        g /= m;
        b /= m;
    }

    *out_r = r;
    *out_g = g;
    *out_b = b;
}

static void apply_gamma(struct output *out) {
    if (!out->control || out->gamma_size <= 0)
        return;

    int size = out->gamma_size;
    size_t bytes = (size_t)size * 3 * sizeof(uint16_t);
    int fd = memfd_create("nightlight-gamma", MFD_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "nightlight: memfd_create: %s\n", strerror(errno));
        return;
    }
    if (ftruncate(fd, (off_t)bytes) != 0) {
        fprintf(stderr, "nightlight: ftruncate: %s\n", strerror(errno));
        close(fd);
        return;
    }

    uint16_t *table = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (table == MAP_FAILED) {
        fprintf(stderr, "nightlight: mmap: %s\n", strerror(errno));
        close(fd);
        return;
    }

    double r, g, b;
    temp_to_rgb(temperature, &r, &g, &b);
    /*
     * Формат wlr-gamma-control: три последовательные таблицы (плоскостями),
     * сначала вся красная, затем зелёная, затем синяя. Не перепутать
     * с чередованием RGB — иначе цвет экрана искажается.
     */
    for (int i = 0; i < size; i++) {
        double v = size > 1 ? (double)i / (double)(size - 1) : 0.0;
        table[i] = (uint16_t)lround(v * 65535.0 * r);
        table[size + i] = (uint16_t)lround(v * 65535.0 * g);
        table[2 * size + i] = (uint16_t)lround(v * 65535.0 * b);
    }

    munmap(table, bytes);
    zwlr_gamma_control_v1_set_gamma(out->control, fd);
    close(fd);
}

/* ---- события контроля гаммы ---- */
static void gamma_size(void *data, struct zwlr_gamma_control_v1 *control,
                       uint32_t size) {
    (void)control;
    struct output *out = data;
    out->gamma_size = (int)size;
    apply_gamma(out);
}

static void gamma_failed(void *data, struct zwlr_gamma_control_v1 *control) {
    (void)control;
    struct output *out = data;
    fprintf(stderr, "nightlight: не удалось установить гамму для выхода %u\n",
            out->name);
}

static const struct zwlr_gamma_control_v1_listener gamma_listener = {
    .gamma_size = gamma_size,
    .failed = gamma_failed,
};

static void create_control(struct output *out) {
    if (!manager || out->control)
        return;
    out->control = zwlr_gamma_control_manager_v1_get_gamma_control(
        manager, out->wl_output);
    if (out->control)
        zwlr_gamma_control_v1_add_listener(out->control, &gamma_listener, out);
}

/* ---- события wl_output (нам достаточно факта существования) ---- */
static void output_geometry(void *data, struct wl_output *wl_output, int32_t x,
                            int32_t y, int32_t physical_width,
                            int32_t physical_height, int32_t subpixel,
                            const char *make, const char *model,
                            int32_t transform) {
    (void)data; (void)wl_output; (void)x; (void)y; (void)physical_width;
    (void)physical_height; (void)subpixel; (void)make; (void)model;
    (void)transform;
}
static void output_mode(void *data, struct wl_output *wl_output, uint32_t flags,
                        int32_t width, int32_t height, int32_t refresh) {
    (void)data; (void)wl_output; (void)flags; (void)width; (void)height;
    (void)refresh;
}
static void output_done(void *data, struct wl_output *wl_output) {
    (void)data; (void)wl_output;
}
static void output_scale(void *data, struct wl_output *wl_output, int32_t factor) {
    (void)data; (void)wl_output; (void)factor;
}
static void output_name(void *data, struct wl_output *wl_output, const char *name) {
    (void)data; (void)wl_output; (void)name;
}
static void output_description(void *data, struct wl_output *wl_output,
                               const char *description) {
    (void)data; (void)wl_output; (void)description;
}

static const struct wl_output_listener output_listener = {
    .geometry = output_geometry,
    .mode = output_mode,
    .done = output_done,
    .scale = output_scale,
    .name = output_name,
    .description = output_description,
};

/* ---- реестр Wayland ---- */
static void registry_global(void *data, struct wl_registry *reg, uint32_t name,
                            const char *interface, uint32_t version) {
    (void)data;
    if (strcmp(interface, wl_output_interface.name) == 0) {
        if (output_count >= MAX_OUTPUTS)
            return;
        struct output *out = &outputs[output_count++];
        memset(out, 0, sizeof(*out));
        out->name = name;
        uint32_t v = version < 4 ? version : 4;
        out->wl_output = wl_registry_bind(reg, name, &wl_output_interface, v);
        if (out->wl_output)
            wl_output_add_listener(out->wl_output, &output_listener, out);
        create_control(out);
    } else if (strcmp(interface,
                      zwlr_gamma_control_manager_v1_interface.name) == 0) {
        if (!manager) {
            manager = wl_registry_bind(reg, name,
                                       &zwlr_gamma_control_manager_v1_interface, 1);
            for (int i = 0; i < output_count; i++)
                create_control(&outputs[i]);
        }
    }
}

static void registry_global_remove(void *data, struct wl_registry *reg,
                                   uint32_t name) {
    (void)data; (void)reg;
    for (int i = 0; i < output_count; i++) {
        if (outputs[i].name == name) {
            if (outputs[i].control)
                zwlr_gamma_control_v1_destroy(outputs[i].control);
            if (outputs[i].wl_output)
                wl_output_destroy(outputs[i].wl_output);
            outputs[i] = outputs[--output_count];
            return;
        }
    }
}

static const struct wl_registry_listener registry_listener = {
    .global = registry_global,
    .global_remove = registry_global_remove,
};

int main(int argc, char **argv) {
    if (argc > 1) {
        int t = atoi(argv[1]);
        if (t >= 1000 && t <= 10000)
            temperature = t;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);

    display = wl_display_connect(NULL);
    if (!display) {
        fprintf(stderr, "nightlight: не удалось подключиться к Wayland\n");
        return 1;
    }

    registry = wl_display_get_registry(display);
    wl_registry_add_listener(registry, &registry_listener, NULL);
    wl_display_roundtrip(display);
    wl_display_roundtrip(display);

    if (!manager) {
        fprintf(stderr,
                "nightlight: композитор не поддерживает wlr-gamma-control\n");
        wl_display_disconnect(display);
        return 2;
    }

    while (running) {
        if (wl_display_prepare_read(display) != 0) {
            /* Ошибка соединения (например, композитор завершился). */
            if (wl_display_get_error(display) != 0)
                break;
            wl_display_dispatch_pending(display);
            continue;
        }
        wl_display_flush(display);
        struct pollfd pfd = {
            .fd = wl_display_get_fd(display),
            .events = POLLIN,
        };
        int r = poll(&pfd, 1, 250);
        if (r > 0 && (pfd.revents & POLLIN)) {
            wl_display_read_events(display);
        } else {
            wl_display_cancel_read(display);
        }
        if (wl_display_dispatch_pending(display) < 0 &&
            wl_display_get_error(display) != 0)
            break;
    }

    for (int i = 0; i < output_count; i++) {
        if (outputs[i].control)
            zwlr_gamma_control_v1_destroy(outputs[i].control);
        if (outputs[i].wl_output)
            wl_output_destroy(outputs[i].wl_output);
    }
    wl_display_roundtrip(display);
    if (manager)
        zwlr_gamma_control_manager_v1_destroy(manager);
    wl_registry_destroy(registry);
    wl_display_flush(display);
    wl_display_disconnect(display);
    return 0;
}
