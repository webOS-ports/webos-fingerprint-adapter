/* @@@LICENSE
*
* Copyright (c) 2026 Herman van Hazendonk <github.com@herrie.org>
*
* Licensed under the Apache License, Version 2.0 (the "License");
* you may not use this file except in compliance with the License.
* You may obtain a copy of the License at
*
* http://www.apache.org/licenses/LICENSE-2.0
*
* Unless required by applicable law or agreed to in writing, software
* distributed under the License is distributed on an "AS IS" BASIS,
* WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
* See the License for the specific language governing permissions and
* limitations under the License.
*
* LICENSE@@@ */

#include "udfps_touch.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <linux/input.h>

#define INPUT_DIR       "/dev/input"
#define DRM_DIR         "/sys/class/drm"
#define MAX_SLOTS       32

#define BITS_PER_LONG   (sizeof(unsigned long) * CHAR_BIT)
#define NLONGS(n)       (((n) + BITS_PER_LONG - 1) / BITS_PER_LONG)
#define TEST_BIT(b, a)  (((a)[(b) / BITS_PER_LONG] >> ((b) % BITS_PER_LONG)) & 1UL)

typedef struct {
    gint32 tracking_id;     /* -1: no contact in this slot */
    gint32 x, y;
    gint32 major, minor;
} UdfpsSlot;

typedef struct {
    UdfpsTouch* owner;
    int fd;
    GIOChannel* channel;
    guint watch_id;
    gchar* path;
    int nslots;
    int slot;
    gboolean dropped;       /* SYN_DROPPED: skip until the next SYN_REPORT */
    /* x and y; px 0: the touchscreen already reports display pixels */
    gint32 min[2], span[2], px[2];
    UdfpsSlot slots[MAX_SLOTS];
} UdfpsDevice;

struct UdfpsTouch {
    gint32 x, y, radius;
    UdfpsTouchCallbacks callbacks;
    gpointer user_data;

    GPtrArray* devices;     /* NULL while not watching */

    /* the finger being followed */
    UdfpsDevice* down_dev;
    int down_slot;
};

static gint32
udfps_device_scale(const UdfpsDevice* dev, int axis, gint32 v)
{
    if (dev->px[axis] <= 0)
        return v;
    return (gint32) (((gint64) v - dev->min[axis]) * dev->px[axis] / dev->span[axis]);
}

static gint32
udfps_device_scale_length(const UdfpsDevice* dev, gint32 v)
{
    if (dev->px[0] <= 0)
        return v;
    return (gint32) ((gint64) v * dev->px[0] / dev->span[0]);
}

static gboolean
udfps_touch_inside(const UdfpsTouch* self, gint32 x, gint32 y)
{
    gint64 dx = (gint64) x - self->x;
    gint64 dy = (gint64) y - self->y;
    gint64 r = self->radius;

    return dx * dx + dy * dy <= r * r;
}

static void
udfps_touch_report_up(UdfpsTouch* self)
{
    const UdfpsSlot* s = &self->down_dev->slots[self->down_slot];
    int slot = self->down_slot;

    self->down_dev = NULL;
    self->down_slot = -1;

    if (self->callbacks.up)
        self->callbacks.up(self->user_data, slot, (float) s->x, (float) s->y,
                           (float) s->minor, (float) s->major);
}

static void
udfps_touch_frame(UdfpsTouch* self, UdfpsDevice* dev)
{
    int i;

    if (self->down_dev == dev) {
        const UdfpsSlot* s = &dev->slots[self->down_slot];

        if (s->tracking_id < 0 || !udfps_touch_inside(self, s->x, s->y)) {
            udfps_touch_report_up(self);
            /* the callback may have stopped watching, which frees dev */
            if (!self->devices)
                return;
        }
    }

    if (self->down_dev)
        return;

    for (i = 0; i < dev->nslots; i++) {
        const UdfpsSlot* s = &dev->slots[i];

        if (s->tracking_id >= 0 && udfps_touch_inside(self, s->x, s->y)) {
            self->down_dev = dev;
            self->down_slot = i;
            if (self->callbacks.down)
                self->callbacks.down(self->user_data, i, (float) s->x, (float) s->y,
                                     (float) s->minor, (float) s->major);
            return;
        }
    }
}

static void
udfps_touch_event(UdfpsTouch* self, UdfpsDevice* dev, const struct input_event* ev)
{
    UdfpsSlot* s;

    if (ev->type == EV_SYN) {
        if (ev->code == SYN_DROPPED) {
            int i;

            dev->dropped = TRUE;
            if (self->down_dev == dev) {
                udfps_touch_report_up(self);
                if (!self->devices)
                    return;
            }
            for (i = 0; i < dev->nslots; i++)
                dev->slots[i].tracking_id = -1;
        } else if (ev->code == SYN_REPORT) {
            if (dev->dropped)
                dev->dropped = FALSE;
            else
                udfps_touch_frame(self, dev);
        }
        return;
    }

    if (ev->type != EV_ABS || dev->dropped)
        return;

    if (ev->code == ABS_MT_SLOT) {
        dev->slot = ev->value;
        return;
    }

    if (dev->slot < 0 || dev->slot >= dev->nslots)
        return;
    s = &dev->slots[dev->slot];

    switch (ev->code) {
    case ABS_MT_TRACKING_ID:
        s->tracking_id = ev->value;
        if (ev->value < 0)
            s->major = s->minor = 0;
        break;
    case ABS_MT_POSITION_X:
        s->x = udfps_device_scale(dev, 0, ev->value);
        break;
    case ABS_MT_POSITION_Y:
        s->y = udfps_device_scale(dev, 1, ev->value);
        break;
    case ABS_MT_TOUCH_MAJOR:
        s->major = udfps_device_scale_length(dev, ev->value);
        break;
    case ABS_MT_TOUCH_MINOR:
        s->minor = udfps_device_scale_length(dev, ev->value);
        break;
    default:
        break;
    }
}

static gboolean
udfps_touch_readable(GIOChannel* channel, GIOCondition cond, gpointer user_data)
{
    UdfpsDevice* dev = (UdfpsDevice*) user_data;
    UdfpsTouch* self = dev->owner;
    struct input_event ev[64];
    ssize_t n;
    size_t i;

    (void) channel;

    if (cond & (G_IO_ERR | G_IO_HUP | G_IO_NVAL)) {
        g_message("%s went away", dev->path);
        goto gone;
    }

    for (;;) {
        n = read(dev->fd, ev, sizeof(ev));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                return G_SOURCE_CONTINUE;
            g_message("Reading %s: %s", dev->path, g_strerror(errno));
            goto gone;
        }
        if (n == 0)
            goto gone;

        for (i = 0; i < (size_t) n / sizeof(ev[0]); i++) {
            udfps_touch_event(self, dev, &ev[i]);
            if (!self->devices)
                return G_SOURCE_REMOVE;
        }
    }

gone:
    dev->watch_id = 0;
    if (self->down_dev == dev)
        udfps_touch_report_up(self);
    if (self->devices)
        g_ptr_array_remove(self->devices, dev);
    return G_SOURCE_REMOVE;
}

/* "<width>x<height>..." */
static gboolean
udfps_parse_mode(const gchar* mode, gint32* width, gint32* height)
{
    gchar* end;
    gint64 w, h;

    w = g_ascii_strtoll(mode, &end, 10);
    if (end == mode || *end != 'x' || w <= 0 || w > G_MAXINT32)
        return FALSE;
    mode = end + 1;
    h = g_ascii_strtoll(mode, &end, 10);
    if (end == mode || h <= 0 || h > G_MAXINT32)
        return FALSE;

    *width = (gint32) w;
    *height = (gint32) h;
    return TRUE;
}

/* the preferred mode of the first connected connector */
static gboolean
udfps_display_size(gint32* width, gint32* height)
{
    DIR* dir;
    const struct dirent* de;
    gboolean found = FALSE;

    dir = opendir(DRM_DIR);
    if (!dir)
        return FALSE;

    while (!found && (de = readdir(dir)) != NULL) {
        gchar* path;
        gchar* status = NULL;
        gchar* modes = NULL;
        gint32 w = 0, h = 0;

        /* connectors are card<N>-<type>-<index> */
        if (strncmp(de->d_name, "card", 4) != 0 || !strchr(de->d_name, '-') ||
            strstr(de->d_name, "Writeback"))
            continue;

        path = g_build_filename(DRM_DIR, de->d_name, "status", NULL);
        if (g_file_get_contents(path, &status, NULL, NULL) &&
            g_str_has_prefix(status, "connected")) {
            g_free(path);
            path = g_build_filename(DRM_DIR, de->d_name, "modes", NULL);
            if (g_file_get_contents(path, &modes, NULL, NULL) &&
                udfps_parse_mode(modes, &w, &h)) {
                *width = w;
                *height = h;
                found = TRUE;
            }
        }
        g_free(path);
        g_free(status);
        g_free(modes);
    }
    closedir(dir);

    return found;
}

static int
udfps_touch_open(const char* path, int* nslots, gint32 range[4])
{
    unsigned long props[NLONGS(INPUT_PROP_CNT)];
    unsigned long abs[NLONGS(ABS_CNT)];
    struct input_absinfo info;
    int fd;

    fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return -1;

    memset(props, 0, sizeof(props));
    memset(abs, 0, sizeof(abs));
    if (ioctl(fd, EVIOCGPROP(sizeof(props)), props) < 0 ||
        ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(abs)), abs) < 0 ||
        !TEST_BIT(INPUT_PROP_DIRECT, props) ||
        !TEST_BIT(ABS_MT_POSITION_X, abs) || !TEST_BIT(ABS_MT_POSITION_Y, abs) ||
        !TEST_BIT(ABS_MT_SLOT, abs))
        goto no;

    if (ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &info) < 0 || info.maximum < 0)
        goto no;
    *nslots = MIN(info.maximum + 1, MAX_SLOTS);

    if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &info) < 0)
        goto no;
    range[0] = info.minimum;
    range[1] = info.maximum;
    if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &info) < 0)
        goto no;
    range[2] = info.minimum;
    range[3] = info.maximum;

    return fd;

no:
    close(fd);
    return -1;
}

static void
udfps_device_close(UdfpsDevice* dev)
{
    if (dev->watch_id)
        g_source_remove(dev->watch_id);
    if (dev->channel)
        g_io_channel_unref(dev->channel);
    if (dev->fd >= 0)
        close(dev->fd);
    g_free(dev->path);
    g_free(dev);
}

UdfpsTouch*
udfps_touch_new(gint32 x, gint32 y, gint32 radius,
                const UdfpsTouchCallbacks* callbacks, gpointer user_data)
{
    UdfpsTouch* self;

    if (radius <= 0 || x < 0 || y < 0)
        return NULL;

    self = g_new0(UdfpsTouch, 1);
    self->x = x;
    self->y = y;
    self->radius = radius;
    if (callbacks)
        self->callbacks = *callbacks;
    self->user_data = user_data;
    self->down_slot = -1;

    return self;
}

gboolean
udfps_touch_start(UdfpsTouch* self)
{
    DIR* dir;
    const struct dirent* de;
    gint32 disp_w = 0, disp_h = 0;
    gboolean have_display;

    if (!self)
        return FALSE;
    if (self->devices)
        return TRUE;

    have_display = udfps_display_size(&disp_w, &disp_h);

    dir = opendir(INPUT_DIR);
    if (!dir) {
        g_warning("Cannot open %s: %s", INPUT_DIR, g_strerror(errno));
        return FALSE;
    }

    self->devices = g_ptr_array_new_with_free_func((GDestroyNotify) udfps_device_close);

    while ((de = readdir(dir)) != NULL) {
        UdfpsDevice* dev;
        gint32 range[4];
        gchar* path;
        int fd, nslots = 0, i;
        struct input_absinfo slot_info;
        gint64 span_x, span_y;

        if (strncmp(de->d_name, "event", 5) != 0)
            continue;

        path = g_build_filename(INPUT_DIR, de->d_name, NULL);
        fd = udfps_touch_open(path, &nslots, range);
        if (fd < 0) {
            g_free(path);
            continue;
        }

        dev = g_new0(UdfpsDevice, 1);
        dev->owner = self;
        dev->fd = fd;
        dev->path = path;
        dev->nslots = nslots;
        dev->slot = 0;
        if (ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &slot_info) == 0)
            dev->slot = slot_info.value;
        for (i = 0; i < MAX_SLOTS; i++)
            dev->slots[i].tracking_id = -1;

        dev->min[0] = range[0];
        dev->min[1] = range[2];
        span_x = (gint64) range[1] - range[0] + 1;
        span_y = (gint64) range[3] - range[2] + 1;
        if (have_display && span_x > 0 && span_x <= G_MAXINT32 &&
            span_y > 0 && span_y <= G_MAXINT32 &&
            (range[0] != 0 || range[2] != 0 ||
             span_x != disp_w || span_y != disp_h)) {
            dev->span[0] = (gint32) span_x;
            dev->span[1] = (gint32) span_y;
            dev->px[0] = disp_w;
            dev->px[1] = disp_h;
        }

        dev->channel = g_io_channel_unix_new(fd);
        g_io_channel_set_encoding(dev->channel, NULL, NULL);
        g_io_channel_set_buffered(dev->channel, FALSE);
        dev->watch_id = g_io_add_watch(dev->channel,
                                       G_IO_IN | G_IO_ERR | G_IO_HUP | G_IO_NVAL,
                                       udfps_touch_readable, dev);
        g_ptr_array_add(self->devices, dev);

        g_debug("Watching %s for the fingerprint sensor (%dx%d on a %dx%d display)", path,
                (gint32) span_x, (gint32) span_y, disp_w, disp_h);
    }
    closedir(dir);

    if (self->devices->len == 0) {
        g_warning("No touchscreen found in %s", INPUT_DIR);
        g_ptr_array_unref(self->devices);
        self->devices = NULL;
        return FALSE;
    }

    return TRUE;
}

void
udfps_touch_stop(UdfpsTouch* self)
{
    GPtrArray* devices;

    if (!self || !self->devices)
        return;

    self->down_dev = NULL;
    self->down_slot = -1;

    devices = self->devices;
    self->devices = NULL;
    g_ptr_array_unref(devices);
}

void
udfps_touch_free(UdfpsTouch* self)
{
    if (!self)
        return;
    udfps_touch_stop(self);
    g_free(self);
}
