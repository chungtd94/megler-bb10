/*
 * The phone's cameras for a Java app's android.hardware.Camera (megler_camera_host), with BlackBerry 10's camera API: a
 * viewfinder in NV12 that makes no window of its own (CAMERA_IMGPROP_CREATEWINDOW 0), each buffer handed to the core as it
 * comes, on the camera service's thread; focus by the camera's focus modes; the torch as the video light.
 *
 * A photo is taken while that viewfinder goes on where the camera can do both ("video snapshot"); else the viewfinder is
 * stopped for one of the photo mode's, and begun again after it. Where neither is had the core makes a photo of the last
 * picture.
 */
#include "player.h"

#include <camera/camera_api.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct cam {
    camera_handle_t h;
    camera_unit_t unit;
    megler_camera_frame_fn frame;
    void *core;
    megler_camera_focus_fn focus_done;
    void *focus_core;
    bool running;
    bool snapshot, flash;               /* photos beside the viewfinder; its light flashes for them */
    int width, height, fps;             /* the viewfinder's, as it was asked for */
} cam;

static int g_count = -1;
static camera_unit_t g_units[4];

static int MEGLER_CB c_count(void *user)
{
    unsigned n = 0;
    (void)user;
    if (g_count < 0) {
        camera_unit_t all[8];
        unsigned i;
        if (camera_get_supported_cameras(8, &n, all) != CAMERA_EOK) n = 0;
        /* (The phone's own two: the list also names desktop-sharing "cameras".) */
        g_count = 0;
        /* (The rear one first: camera 0 is the back camera on Android's phones, and apps open 0 for it.) */
        for (i = 0; i < n && i < 8; i++)
            if (all[i] == CAMERA_UNIT_REAR) g_units[g_count++] = all[i];
        for (i = 0; i < n && i < 8; i++)
            if (all[i] == CAMERA_UNIT_FRONT) g_units[g_count++] = all[i];
        player_log("camera: %d camera(s)", g_count);
    }
    return g_count;
}

static megler_camera_info g_info[4];
static bool g_info_known[4];

static bool MEGLER_CB c_info(void *user, int index, megler_camera_info *info)
{
    camera_handle_t h;
    uint32_t angle = 0;
    if (index < 0 || index >= c_count(user)) return false;
    /* (Known once: an app asks often -- PackageManager.hasSystemFeature does -- and each look opened the camera.) */
    if (g_info_known[index]) {
        *info = g_info[index];
        return true;
    }
    memset(info, 0, sizeof(*info));
    info->facing = g_units[index] == CAMERA_UNIT_FRONT ? MEGLER_CAMERA_FRONT : MEGLER_CAMERA_BACK;
    info->orientation = info->facing == MEGLER_CAMERA_FRONT ? 270 : 90;
    info->focus = info->light = -1;
    snprintf(info->name, sizeof(info->name), "BlackBerry %s camera", info->facing == MEGLER_CAMERA_FRONT ? "front" : "rear");
    if (camera_open(g_units[index], CAMERA_MODE_RO, &h) == CAMERA_EOK) {
        if (camera_get_native_orientation(h, &angle) == CAMERA_EOK) info->orientation = (int)angle % 360;
        info->focus = camera_has_feature(h, CAMERA_FEATURE_AUTOFOCUS) ? 1 : 0;
        info->light = camera_has_feature(h, CAMERA_FEATURE_VIDEOLIGHT) ? 1 : 0;
        camera_close(h);
        g_info[index] = *info;
        g_info_known[index] = true;
    }
    return true;
}

static bool can_mode(camera_handle_t h, camera_vfmode_t mode)
{
    camera_vfmode_t modes[CAMERA_VFMODE_NUM_MODES];
    uint32_t n = 0, i;
    if (camera_get_supported_vf_modes(h, CAMERA_VFMODE_NUM_MODES, &n, modes) != CAMERA_EOK) return false;
    for (i = 0; i < n && i < CAMERA_VFMODE_NUM_MODES; i++) if (modes[i] == mode) return true;
    return false;
}

static void *MEGLER_CB c_open(void *user, int index, megler_camera_caps *caps, int *error)
{
    cam *c;
    camera_res_t res[MEGLER_CAMERA_MAX_SIZES];
    uint32_t n = 0, i;
    camera_error_t e;
    memset(caps, 0, sizeof(*caps));
    if (index < 0 || index >= c_count(user)) {
        *error = MEGLER_CAMERA_FAILED;
        snprintf(caps->why, sizeof(caps->why), "no camera %d", index);
        return NULL;
    }
    if (!player_permitted("camera")) {
        *error = MEGLER_CAMERA_DENIED;
        snprintf(caps->why, sizeof(caps->why), "the user does not let the app have it (Megler's App Permissions)");
        return NULL;
    }
    c = (cam *)calloc(1, sizeof(*c));
    c->unit = g_units[index];
    if ((e = camera_open(c->unit, CAMERA_MODE_RW, &c->h)) != CAMERA_EOK) {
        *error = e == CAMERA_EACCESS ? MEGLER_CAMERA_DENIED : e == CAMERA_EBUSY ? MEGLER_CAMERA_BUSY : MEGLER_CAMERA_FAILED;
        snprintf(caps->why, sizeof(caps->why), "camera_open: error %d (the use_camera permission?)", (int)e);
        free(c);
        return NULL;
    }
    /* A video viewfinder: NV12 buffers to the app, no window of the camera's own (the default mode takes neither). */
    c->snapshot = can_mode(c->h, CAMERA_VFMODE_VIDEO_SNAPSHOT) && camera_set_vf_mode(c->h, CAMERA_VFMODE_VIDEO_SNAPSHOT) == CAMERA_EOK;
    if (!c->snapshot && (e = camera_set_vf_mode(c->h, CAMERA_VFMODE_VIDEO)) != CAMERA_EOK) player_log("camera: the video viewfinder mode refused (error %d)", (int)e);
    if (camera_get_supported_vf_resolutions(c->h, MEGLER_CAMERA_MAX_SIZES, &n, res) != CAMERA_EOK) n = 0;
    if (n > MEGLER_CAMERA_MAX_SIZES) n = MEGLER_CAMERA_MAX_SIZES;
    for (i = 0; i < n; i++) {
        caps->sizes[i].width = (int)res[i].width;
        caps->sizes[i].height = (int)res[i].height;
        caps->sizes[i].min_fps = 15;
        caps->sizes[i].max_fps = 30;
    }
    /* (Largest first, as the contract wants.) */
    for (i = 1; i < n; i++) {
        megler_camera_size s = caps->sizes[i];
        int k = (int)i - 1;
        while (k >= 0 && caps->sizes[k].width * caps->sizes[k].height < s.width * s.height) {
            caps->sizes[k + 1] = caps->sizes[k];
            k--;
        }
        caps->sizes[k + 1] = s;
    }
    caps->size_count = (int)n;
    caps->focus = camera_has_feature(c->h, CAMERA_FEATURE_AUTOFOCUS);
    caps->macro = camera_has_feature(c->h, CAMERA_FEATURE_MACROFOCUS);
    caps->torch = camera_has_feature(c->h, CAMERA_FEATURE_VIDEOLIGHT);
    caps->flash = c->flash = camera_has_feature(c->h, CAMERA_FEATURE_FLASH);
    *error = MEGLER_CAMERA_OK;
    player_log("camera: %s camera open, %u sizes (largest %dx%d), photos %s", c->unit == CAMERA_UNIT_FRONT ? "front" : "rear", n, n ? caps->sizes[0].width : 0,
               n ? caps->sizes[0].height : 0, c->snapshot ? "beside the viewfinder" : can_mode(c->h, CAMERA_VFMODE_PHOTO) ? "in its place" : "made of its pictures");
    return c;
}

static void vf_buffer(camera_handle_t h, camera_buffer_t *b, void *arg)
{
    cam *c = (cam *)arg;
    megler_camera_frame f;
    (void)h;
    if (!c->running) return;
    if (b->frametype != CAMERA_FRAMETYPE_NV12) {
        static bool said;
        if (!said) player_log("camera: its pictures are of another kind (%d) than the one asked for, and are not shown", (int)b->frametype);
        said = true;
        return;
    }
    f.width = (int)b->framedesc.nv12.width;
    f.height = (int)b->framedesc.nv12.height;
    f.y = b->framebuf;
    f.y_stride = (int)b->framedesc.nv12.stride;
    f.uv = b->framebuf + b->framedesc.nv12.uv_offset;
    f.uv_stride = (int)b->framedesc.nv12.uv_stride;
    f.time_us = b->frametimestamp;
    c->frame(c->core, &f);
}

static void vf_status(camera_handle_t h, camera_devstatus_t status, uint16_t extra, void *arg)
{
    cam *c = (cam *)arg;
    (void)h;
    (void)extra;
    if (status == CAMERA_STATUS_FOCUS_CHANGE && c->focus_done) {
        megler_camera_focus_fn done = c->focus_done;
        c->focus_done = NULL;
        done(c->focus_core, extra == CAMERA_FOCUSSTATE_LOCKED);
    } else if (status != CAMERA_STATUS_FOCUS_CHANGE) {
        static int said;
        if (said++ < 8) player_log("camera: status %d (%u)", (int)status, (unsigned)extra);
    }
    if (status == CAMERA_STATUS_DISCONNECTED) {
        if (c->running) {
            c->running = false;
            c->frame(c->core, NULL);
        }
    }
}

/* The rate the camera has that is nearest to the one asked for: the next faster one (the core drops what is too many), else its fastest. A camera names its rates one by one, or the greatest and the least of a range. */
static double rate_of(camera_handle_t h, double asked)
{
    double rates[32], best = 0, most = 0;
    uint32_t n = 0, i;
    bool range = false;
    if (camera_get_supported_vf_framerates(h, CAMERA_FRAMETYPE_NV12, 32, &n, rates, &range) != CAMERA_EOK || !n || n > 32) return asked;
    if (range && n >= 2) return asked > rates[0] ? rates[0] : asked < rates[1] ? rates[1] : asked;
    for (i = 0; i < n; i++) {
        if (rates[i] >= asked - 0.01 && (best == 0 || rates[i] < best)) best = rates[i];
        if (rates[i] > most) most = rates[i];
    }
    return best > 0 ? best : most > 0 ? most : asked;
}

/* What the camera says it can do, into the log, where it would not do what was asked. */
static void said_of(cam *c)
{
    double rates[32];
    camera_res_t res[MEGLER_CAMERA_MAX_SIZES];
    uint32_t n = 0, i;
    bool range = false;
    char line[500];
    size_t at = 0;
    line[0] = 0;
    if (camera_get_supported_vf_framerates(c->h, CAMERA_FRAMETYPE_NV12, 32, &n, rates, &range) != CAMERA_EOK) n = 0;
    for (i = 0; i < n && i < 32 && at < sizeof(line) - 20; i++) at += (size_t)snprintf(line + at, sizeof(line) - at, "%s%.1f", i ? ", " : "", rates[i]);
    player_log("camera: its rates%s: %s", range ? " (the most and the least)" : "", line);
    at = 0;
    n = 0;
    if (camera_get_supported_vf_resolutions(c->h, MEGLER_CAMERA_MAX_SIZES, &n, res) != CAMERA_EOK) n = 0;
    for (i = 0; i < n && i < MEGLER_CAMERA_MAX_SIZES && at < sizeof(line) - 20; i++) at += (size_t)snprintf(line + at, sizeof(line) - at, "%s%ux%u", i ? ", " : "", (unsigned)res[i].width, (unsigned)res[i].height);
    player_log("camera: its sizes in this mode: %s", line);
}

static bool MEGLER_CB c_start(void *user, void *camera, int width, int height, int fps, megler_camera_frame_fn frame, void *core)
{
    cam *c = (cam *)camera;
    double rate = rate_of(c->h, fps > 0 ? fps : 30);
    camera_error_t e;
    (void)user;
    c->frame = frame;
    c->core = core;
    c->width = width;
    c->height = height;
    c->fps = fps;
    e = camera_set_vf_property(c->h, CAMERA_IMGPROP_CREATEWINDOW, 0, CAMERA_IMGPROP_FORMAT, CAMERA_FRAMETYPE_NV12, CAMERA_IMGPROP_WIDTH, width,
                               CAMERA_IMGPROP_HEIGHT, height, CAMERA_IMGPROP_FRAMERATE, rate);
    if (e != CAMERA_EOK) {
        /*
         * One of them refused is all of them refused, and the camera is then as it was: with a window of its own, and pictures of a kind nobody takes. So each by itself: what the app's picture depends on first.
         */
        const camera_error_t form = camera_set_vf_property(c->h, CAMERA_IMGPROP_CREATEWINDOW, 0, CAMERA_IMGPROP_FORMAT, CAMERA_FRAMETYPE_NV12);
        const camera_error_t size = camera_set_vf_property(c->h, CAMERA_IMGPROP_WIDTH, width, CAMERA_IMGPROP_HEIGHT, height);
        const camera_error_t speed = camera_set_vf_property(c->h, CAMERA_IMGPROP_FRAMERATE, rate);
        player_log("camera: the viewfinder's %dx%d at %.1f a second (%d asked) refused (error %d); by themselves: kind %d, size %d, rate %d", width, height, rate, fps, (int)e, (int)form, (int)size, (int)speed);
    }
    c->running = true;
    if ((e = camera_start_viewfinder(c->h, vf_buffer, vf_status, c)) != CAMERA_EOK) {
        int k;
        player_log("camera: the viewfinder would not start at %dx%d, %.1f a second (error %d)", width, height, rate, (int)e);
        said_of(c);
        /* (What it took as settings it may refuse as it starts: then its other rate, and without photos beside.) */
        for (k = 0; k < 4 && e != CAMERA_EOK; k++) {
            const double other = k & 1 ? 15 : 30;
            if (k == 2) {
                if (!c->snapshot || camera_set_vf_mode(c->h, CAMERA_VFMODE_VIDEO) != CAMERA_EOK) break;
                c->snapshot = false;
            }
            camera_set_vf_property(c->h, CAMERA_IMGPROP_CREATEWINDOW, 0, CAMERA_IMGPROP_FORMAT, CAMERA_FRAMETYPE_NV12, CAMERA_IMGPROP_WIDTH, width, CAMERA_IMGPROP_HEIGHT, height, CAMERA_IMGPROP_FRAMERATE,
                                   rate = rate_of(c->h, other));
            e = camera_start_viewfinder(c->h, vf_buffer, vf_status, c);
            player_log("camera: at %.1f a second%s: %d", rate, k >= 2 ? ", with no photos beside" : "", (int)e);
        }
        if (e != CAMERA_EOK) {
            c->running = false;
            return false;
        }
    }
    player_log("camera: streaming %dx%d", width, height);
    return true;
}

static void MEGLER_CB c_stop(void *user, void *camera)
{
    cam *c = (cam *)camera;
    (void)user;
    if (!c->running) return;
    c->running = false;
    camera_config_videolight(c->h, CAMERA_VIDEOLIGHT_OFF);
    camera_stop_viewfinder(c->h);
}

/* The sizes of its photos, the largest first. */
static int MEGLER_CB c_photo_sizes(void *user, void *camera, megler_camera_size *sizes, int most)
{
    cam *c = (cam *)camera;
    camera_res_t res[64];
    unsigned int n = 0;
    int i, k, got;
    (void)user;
    if (!c->snapshot && !can_mode(c->h, CAMERA_VFMODE_PHOTO)) return 0;
    if (camera_get_photo_output_resolutions(c->h, CAMERA_FRAMETYPE_JPEG, 64, &n, res) != CAMERA_EOK) return 0;
    if (n > 64) n = 64;
    for (i = 1; i < (int)n; i++) {
        const camera_res_t r = res[i];
        for (k = i - 1; k >= 0 && res[k].width * res[k].height < r.width * r.height; k--) res[k + 1] = res[k];
        res[k + 1] = r;
    }
    got = (int)n < most ? (int)n : most;
    for (i = 0; i < got; i++) {
        memset(&sizes[i], 0, sizeof(sizes[i]));
        sizes[i].width = (int)res[i].width;
        sizes[i].height = (int)res[i].height;
    }
    return got;
}

typedef struct taken {
    uint8_t *data;
    size_t size;
} taken;

static void photo_image(camera_handle_t h, camera_buffer_t *b, void *arg)
{
    taken *t = (taken *)arg;
    (void)h;
    if (!b || b->frametype != CAMERA_FRAMETYPE_JPEG || !b->framedesc.jpeg.bufsize || t->data) return;
    t->size = (size_t)b->framedesc.jpeg.bufsize;
    if ((t->data = (uint8_t *)malloc(t->size)) != NULL) memcpy(t->data, b->framebuf, t->size);
}

static bool MEGLER_CB c_photo(void *user, void *camera, int width, int height, int quality, int flash, megler_camera_photo_fn photo, void *core)
{
    cam *c = (cam *)camera;
    const bool instead = !c->snapshot, was = c->running;
    taken t = { NULL, 0 };
    camera_error_t e;
    const char *what = "the photo mode";
    if (instead) {
        /* (No window here either, and nothing asked of its pictures.) */
        c_stop(user, camera);
        e = camera_set_vf_mode(c->h, CAMERA_VFMODE_PHOTO);
        if (e == CAMERA_EOK) {
            camera_set_vf_property(c->h, CAMERA_IMGPROP_CREATEWINDOW, 0);
            what = "the photo's viewfinder";
            e = camera_start_viewfinder(c->h, NULL, NULL, c);
        }
    } else {
        e = CAMERA_EOK;
    }
    if (e == CAMERA_EOK) {
        what = "the photo's size";
        /* (As the sensor sees it: the core writes into the file how it is to be turned.) */
        e = camera_set_photo_property(c->h, CAMERA_IMGPROP_FORMAT, CAMERA_FRAMETYPE_JPEG, CAMERA_IMGPROP_WIDTH, width, CAMERA_IMGPROP_HEIGHT, height, CAMERA_IMGPROP_ROTATION, 0,
                                      CAMERA_IMGPROP_JPEGQFACTOR, quality > 0 && quality <= 100 ? quality : 90);
    }
    if (e == CAMERA_EOK) {
        if (c->flash) camera_config_flash(c->h, flash == MEGLER_CAMERA_FLASH_ON ? CAMERA_FLASH_ON : flash == MEGLER_CAMERA_FLASH_AUTO ? CAMERA_FLASH_AUTO : CAMERA_FLASH_OFF);
        what = "the photo";
        e = camera_take_photo(c->h, NULL, NULL, NULL, photo_image, &t, true);
    }
    if (instead) {
        camera_stop_viewfinder(c->h);
        camera_set_vf_mode(c->h, CAMERA_VFMODE_VIDEO);
        if (was) c_start(user, camera, c->width, c->height, c->fps, c->frame, c->core);
    }
    if (e != CAMERA_EOK || !t.data) {
        player_log("camera: no photo of %dx%d: %s (error %d)", width, height, what, (int)e);
        free(t.data);
        return false;
    }
    photo(core, t.data, t.size);
    free(t.data);
    return true;
}

static bool MEGLER_CB c_focus(void *user, void *camera, int mode, megler_camera_focus_fn done, void *core)
{
    cam *c = (cam *)camera;
    camera_focusmode_t m = mode == MEGLER_CAMERA_FOCUS_CONTINUOUS ? CAMERA_FOCUSMODE_CONTINUOUS_AUTO
                           : mode == MEGLER_CAMERA_FOCUS_MACRO    ? CAMERA_FOCUSMODE_MACRO
                           : mode == MEGLER_CAMERA_FOCUS_ONCE     ? CAMERA_FOCUSMODE_AUTO
                                                                  : CAMERA_FOCUSMODE_OFF;
    (void)user;
    c->focus_done = mode == MEGLER_CAMERA_FOCUS_NONE ? NULL : done;
    c->focus_core = core;
    if (camera_set_focus_mode(c->h, m) != CAMERA_EOK) {
        c->focus_done = NULL;
        return false;
    }
    return true;
}

static void MEGLER_CB c_torch(void *user, void *camera, bool on)
{
    (void)user;
    camera_config_videolight(((cam *)camera)->h, on ? CAMERA_VIDEOLIGHT_ON : CAMERA_VIDEOLIGHT_OFF);
}

static void MEGLER_CB c_close(void *user, void *camera)
{
    cam *c = (cam *)camera;
    c_stop(user, camera);
    camera_close(c->h);
    free(c);
}

megler_camera_host player_camera_host(void)
{
    megler_camera_host h;
    memset(&h, 0, sizeof(h));
    h.count = c_count;
    h.info = c_info;
    h.open = c_open;
    h.start = c_start;
    h.stop = c_stop;
    h.focus = c_focus;
    h.torch = c_torch;
    h.close = c_close;
    h.photo_sizes = c_photo_sizes;
    h.photo = c_photo;
    return h;
}
