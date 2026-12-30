/*
 * The phone's sensors, location and microphone for an app (megler_sensor_host, megler_location_host,
 * megler_microphone_host), with BlackBerry 10's BPS and QSA.
 *
 * BPS delivers a sensor's or the location's events to the thread that asked for them, which is the player's main loop
 * (player.c): the app's threads ask (start, stop) by changing what is wanted, and the loop asks BPS for it at its next turn
 * (player_devices_apply, a fifth of a second at most), and hands each event over here (player_devices_event).
 *
 * The core takes sensors as Windows reads them (megler.h): BB10's are Android's own way (m/s^2 with the gravity +9.81 on
 * z lying face up, rad/s, microtesla, lux, cm), so the accelerometers are turned into g the other way about and the
 * gyroscope into degrees a second.
 */
#include "player.h"
#include "qsa.h"

#include <bps/audiodevice.h>
#include <bps/bps.h>
#include <bps/geolocation.h>
#include <bps/sensor.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/asoundlib.h>
#include <time.h>

/* ---------------------------------------------------------------------------------------------------------- sensors */

static const struct { int kind; sensor_type_t type; const char *name; double range; } k_sensors[] = {
    { MEGLER_SENSOR_ACCELEROMETER, SENSOR_TYPE_ACCELEROMETER, "BlackBerry accelerometer", 2 },
    { MEGLER_SENSOR_GRAVITY, SENSOR_TYPE_GRAVITY, "BlackBerry gravity", 1 },
    { MEGLER_SENSOR_LINEAR_ACCELERATION, SENSOR_TYPE_LINEAR_ACCEL, "BlackBerry linear acceleration", 2 },
    { MEGLER_SENSOR_GYROMETER, SENSOR_TYPE_GYROSCOPE, "BlackBerry gyroscope", 2000 },
    { MEGLER_SENSOR_MAGNETOMETER, SENSOR_TYPE_MAGNETOMETER, "BlackBerry magnetometer", 1200 },
    { MEGLER_SENSOR_LIGHT, SENSOR_TYPE_LIGHT, "BlackBerry light", 10000 },
    { MEGLER_SENSOR_PROXIMITY, SENSOR_TYPE_PROXIMITY, "BlackBerry proximity", 50 },
};
#define NSENSORS ((int)(sizeof(k_sensors) / sizeof(k_sensors[0])))

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_want_ms[NSENSORS];                  /* -1 not wanted, else the interval */
static int g_have_ms[NSENSORS];                  /* what BPS was last asked for */
static bool g_supported[NSENSORS], g_listed;

static int MEGLER_CB s_list(void *user, megler_sensor_info *info, int max)
{
    int i, n = 0;
    (void)user;
    for (i = 0; i < NSENSORS && n < max; i++) {
        if (!g_listed) g_supported[i] = sensor_is_supported(k_sensors[i].type);
        if (!g_supported[i]) continue;
        memset(&info[n], 0, sizeof(info[n]));
        info[n].kind = k_sensors[i].kind;
        snprintf(info[n].name, sizeof(info[n].name), "%s", k_sensors[i].name);
        snprintf(info[n].vendor, sizeof(info[n].vendor), "BlackBerry");
        info[n].min_interval_ms = k_sensors[i].kind == MEGLER_SENSOR_LIGHT || k_sensors[i].kind == MEGLER_SENSOR_PROXIMITY ? 0 : 5;
        info[n].max_range = k_sensors[i].range;
        n++;
    }
    g_listed = true;
    return n;
}

static int index_of(int kind)
{
    int i;
    for (i = 0; i < NSENSORS; i++)
        if (k_sensors[i].kind == kind) return i;
    return -1;
}

static void MEGLER_CB s_start(void *user, int kind, int interval_ms)
{
    int i = index_of(kind);
    (void)user;
    if (i < 0) return;
    pthread_mutex_lock(&g_lock);
    g_want_ms[i] = interval_ms < 5 ? 5 : interval_ms;
    pthread_mutex_unlock(&g_lock);
}

static void MEGLER_CB s_stop(void *user, int kind)
{
    int i = index_of(kind);
    (void)user;
    if (i < 0) return;
    pthread_mutex_lock(&g_lock);
    g_want_ms[i] = -1;
    pthread_mutex_unlock(&g_lock);
}

megler_sensor_host player_sensor_host(void)
{
    megler_sensor_host h;
    int i;
    for (i = 0; i < NSENSORS; i++) g_want_ms[i] = g_have_ms[i] = -1;
    memset(&h, 0, sizeof(h));
    h.list = s_list;
    h.start = s_start;
    h.stop = s_stop;
    return h;
}

/* --------------------------------------------------------------------------------------------------------- location */

static volatile int g_loc_want_ms = -1, g_loc_have_ms = -1;
static megler_location g_fix;
static bool g_has_fix;

static int MEGLER_CB l_access(void *user, bool ask)
{
    (void)user;
    (void)ask;
    return MEGLER_LOCATION_ON;
}

static bool g_place_set;
static long long now_ms(void);

/* Megler's setting "a place set by hand" (settings.c): every fix is that place, and the phone's own is never asked. */
void player_location_place(double latitude, double longitude)
{
    pthread_mutex_lock(&g_lock);
    memset(&g_fix, 0, sizeof(g_fix));
    g_fix.latitude = latitude;
    g_fix.longitude = longitude;
    g_fix.accuracy_m = 20;
    g_fix.time_ms = 0;
    g_fix.source = MEGLER_LOCATION_NETWORK;
    g_has_fix = true;
    g_place_set = true;
    pthread_mutex_unlock(&g_lock);
    player_log("location: the place set in Megler's settings, %.5f,%.5f", latitude, longitude);
}

static bool MEGLER_CB l_start(void *user, int interval_ms)
{
    (void)user;
    if (g_place_set) return true;
    g_loc_want_ms = interval_ms < 1000 ? 1000 : interval_ms;
    return true;
}

static void MEGLER_CB l_stop(void *user)
{
    (void)user;
    g_loc_want_ms = -1;
}

static bool MEGLER_CB l_last(void *user, megler_location *fix)
{
    bool has;
    (void)user;
    pthread_mutex_lock(&g_lock);
    has = g_has_fix;
    if (has) *fix = g_fix;
    pthread_mutex_unlock(&g_lock);
    if (has && g_place_set) fix->time_ms = now_ms();
    return has;
}

megler_location_host player_location_host(void)
{
    megler_location_host h;
    memset(&h, 0, sizeof(h));
    h.access = l_access;
    h.start = l_start;
    h.stop = l_stop;
    h.last = l_last;
    return h;
}

/* ------------------------------------------------------------------------------------- the main loop's part of it */

/* What is wanted, asked of BPS: on the main loop's thread, the one its events come to. */
/*
 * Where the phone's sound goes (bps/audiodevice.h: an event at the start and at each change), told to the app in Android's
 * words (megler_set_audio_output): headphones in the jack, Bluetooth, HDMI -- an app hears ACTION_HEADSET_PLUG, and
 * ACTION_AUDIO_BECOMING_NOISY as the headphones go (a music app pauses on it).
 */
static bool g_route_asked;

static void route_told(audiodevice_device_t d, const char *path)
{
    static int said = -1;
    int type;
    const char *name;
    switch (d) {
    case AUDIODEVICE_DEVICE_HEADPHONE: type = MEGLER_AUDIO_OUT_WIRED_HEADPHONES, name = "Headphones"; break;
    case AUDIODEVICE_DEVICE_HEADSET: type = MEGLER_AUDIO_OUT_WIRED_HEADSET, name = "Headset"; break;
    case AUDIODEVICE_DEVICE_A2DP: type = MEGLER_AUDIO_OUT_BLUETOOTH_A2DP, name = "Bluetooth"; break;
    case AUDIODEVICE_DEVICE_BTSCO: type = MEGLER_AUDIO_OUT_BLUETOOTH_SCO, name = "Bluetooth headset"; break;
    case AUDIODEVICE_DEVICE_HDMI: type = MEGLER_AUDIO_OUT_HDMI, name = "HDMI"; break;
    case AUDIODEVICE_DEVICE_LINEOUT:
    case AUDIODEVICE_DEVICE_TOSLINK: type = MEGLER_AUDIO_OUT_LINE, name = "Line out"; break;
    default: type = MEGLER_AUDIO_OUT_SPEAKER, name = NULL; break;
    }
    if (type != said) player_log("audio: the phone's sound goes to device %d (%s): Android's output type %d", (int)d, path ? path : "?", type);
    said = type;
    player_audio_path(path);
    megler_set_audio_output(type, name);
}

void player_devices_apply(void)
{
    int i, want, loc;
    if (!g_route_asked) {
        g_route_asked = true;
        if (audiodevice_request_events(0) != BPS_SUCCESS) player_log("audio: the output device's changes are not told");
    }
    for (i = 0; i < NSENSORS; i++) {
        pthread_mutex_lock(&g_lock);
        want = g_want_ms[i];
        pthread_mutex_unlock(&g_lock);
        if (want == g_have_ms[i]) continue;
        if (want < 0) {
            sensor_stop_events(k_sensors[i].type);
        } else {
            sensor_set_rate(k_sensors[i].type, (unsigned)want * 1000u);
            sensor_set_skip_duplicates(k_sensors[i].type, k_sensors[i].kind == MEGLER_SENSOR_LIGHT || k_sensors[i].kind == MEGLER_SENSOR_PROXIMITY);
            if (g_have_ms[i] < 0 && sensor_request_events(k_sensors[i].type) != BPS_SUCCESS) player_log("sensors: %s refused", k_sensors[i].name);
            else player_log("sensors: %s every %d ms", k_sensors[i].name, want);
        }
        g_have_ms[i] = want;
    }
    loc = g_loc_want_ms;
    if (loc != g_loc_have_ms) {
        if (loc < 0) {
            geolocation_stop_events(0);
        } else {
            geolocation_set_period((unsigned)(loc / 1000));
            if (g_loc_have_ms < 0 && geolocation_request_events(0) != BPS_SUCCESS) player_log("location: refused (the access_location_services permission?)");
            else player_log("location: a fix every %d s", loc / 1000);
        }
        g_loc_have_ms = loc;
    }
}

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* A BPS event of the sensors' or the location's domain: true when it was one. */
bool player_devices_event(bps_event_t *ev)
{
    int domain = bps_event_get_domain(ev);
    if (g_route_asked && domain == audiodevice_get_domain()) {
        if (bps_event_get_code(ev) == AUDIODEVICE_INFO) route_told(audiodevice_event_get_device(ev), audiodevice_event_get_path(ev));
        return true;
    }
    if (domain == sensor_get_domain()) {
        int code = (int)bps_event_get_code(ev), i;
        megler_sensor_sample s;
        float x = 0, y = 0, z = 0;
        memset(&s, 0, sizeof(s));
        for (i = 0; i < NSENSORS; i++) {
            static const int readings[] = { SENSOR_ACCELEROMETER_READING, SENSOR_GRAVITY_READING, SENSOR_LINEAR_ACCEL_READING, SENSOR_GYROSCOPE_READING,
                                            SENSOR_MAGNETOMETER_READING, SENSOR_LIGHT_READING, SENSOR_PROXIMITY_READING };
            if (readings[i] == code) break;
        }
        if (i == NSENSORS) return true;
        s.kind = k_sensors[i].kind;
        s.accuracy = MEGLER_SENSOR_ACCURACY_UNKNOWN;
        switch (s.kind) {
        case MEGLER_SENSOR_LIGHT:
            s.values[0] = sensor_event_get_illuminance(ev);
            break;
        case MEGLER_SENSOR_PROXIMITY: {
            float cm = sensor_event_get_proximity(ev), norm = sensor_event_get_proximity_normalized(ev);
            s.values[0] = norm < 0.5f ? 1 : 0;
            s.values[1] = cm >= 0 ? cm * 10 : -1;
            break;
        }
        default:
            sensor_event_get_xyz(ev, &x, &y, &z);
            if (s.kind == MEGLER_SENSOR_GYROMETER) {
                s.values[0] = x * 180.0 / M_PI;
                s.values[1] = y * 180.0 / M_PI;
                s.values[2] = z * 180.0 / M_PI;
            } else if (s.kind == MEGLER_SENSOR_MAGNETOMETER) {
                s.values[0] = x;
                s.values[1] = y;
                s.values[2] = z;
            } else {
                /* m/s^2, Android's way, to g as Windows has them (the core turns them back). */
                s.values[0] = -x / 9.80665;
                s.values[1] = -y / 9.80665;
                s.values[2] = -z / 9.80665;
            }
            break;
        }
        megler_sensor_push(&s);
        return true;
    }
    if (domain == geolocation_get_domain()) {
        if (bps_event_get_code(ev) == GEOLOCATION_INFO) {
            megler_location f;
            memset(&f, 0, sizeof(f));
            f.latitude = geolocation_event_get_latitude(ev);
            f.longitude = geolocation_event_get_longitude(ev);
            f.accuracy_m = (float)geolocation_event_get_accuracy(ev);
            if (geolocation_event_is_altitude_valid(ev)) {
                f.altitude = geolocation_event_get_altitude(ev);
                f.has |= MEGLER_LOCATION_HAS_ALTITUDE;
            }
            if (geolocation_event_is_altitude_accuracy_valid(ev)) {
                f.altitude_accuracy_m = (float)geolocation_event_get_altitude_accuracy(ev);
                f.has |= MEGLER_LOCATION_HAS_ALTITUDE_ACCURACY;
            }
            if (geolocation_event_is_speed_valid(ev)) {
                f.speed_mps = (float)geolocation_event_get_speed(ev);
                f.has |= MEGLER_LOCATION_HAS_SPEED;
            }
            if (geolocation_event_is_heading_valid(ev)) {
                f.bearing_deg = (float)geolocation_event_get_heading(ev);
                f.has |= MEGLER_LOCATION_HAS_BEARING;
            }
            f.time_ms = now_ms();
            f.source = geolocation_event_is_coarse(ev) ? MEGLER_LOCATION_NETWORK : MEGLER_LOCATION_SATELLITES;
            pthread_mutex_lock(&g_lock);
            g_fix = f;
            g_has_fix = true;
            pthread_mutex_unlock(&g_lock);
        }
        return true;
    }
    return false;
}

/* ------------------------------------------------------------------------------------------------------- microphone */

static snd_pcm_t *g_mic;
static pthread_t g_mic_thread;
static volatile int g_mic_on;
static int g_mic_frame_bytes;

static void *mic_main(void *arg)
{
    int16_t buf[2 * 1024];
    struct sched_param sp;
    (void)arg;
    /* (Above the app's threads, as the output's own: audio.c, out_main. What it is late for is lost.) */
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = 19;
    pthread_setschedparam(pthread_self(), SCHED_RR, &sp);
    while (g_mic_on) {
        ssize_t r = qsa_read(g_mic, buf, sizeof(buf));
        if (r <= 0) {
            snd_pcm_plugin_prepare(g_mic, SND_PCM_CHANNEL_CAPTURE);
            continue;
        }
        megler_microphone_push(buf, (int)(r / g_mic_frame_bytes));
    }
    return NULL;
}

static bool MEGLER_CB m_start(void *user, int rate, int channels)
{
    snd_pcm_channel_params_t p;
    int card = 0, device = 0, r;
    (void)user;
    if (g_mic_on) return true;
    if (!player_permitted("microphone")) return false;
    if ((r = snd_pcm_open_preferred(&g_mic, &card, &device, SND_PCM_OPEN_CAPTURE)) < 0) {
        player_log("microphone: none (%s)", snd_strerror(r));
        return false;
    }
    memset(&p, 0, sizeof(p));
    p.channel = SND_PCM_CHANNEL_CAPTURE;
    p.mode = SND_PCM_MODE_BLOCK;
    p.start_mode = SND_PCM_START_DATA;
    p.stop_mode = SND_PCM_STOP_ROLLOVER;
    p.format.interleave = 1;
    p.format.format = SND_PCM_SFMT_S16_LE;
    p.format.rate = rate;
    p.format.voices = channels;
    p.buf.block.frag_size = rate / 50 * 2 * channels;
    p.buf.block.frags_min = 1;
    p.buf.block.frags_max = 8;
    if ((r = snd_pcm_plugin_params(g_mic, &p)) < 0) {
        player_log("microphone: refused (%s, why %u)", snd_strerror(r), p.why_failed);
        snd_pcm_close(g_mic);
        return false;
    }
    snd_pcm_plugin_prepare(g_mic, SND_PCM_CHANNEL_CAPTURE);
    g_mic_frame_bytes = 2 * channels;
    g_mic_on = 1;
    pthread_create(&g_mic_thread, NULL, mic_main, NULL);
    player_log("microphone: QSA card %d device %d, %d Hz, %d channels", card, device, rate, channels);
    return true;
}

static void MEGLER_CB m_stop(void *user)
{
    (void)user;
    if (!g_mic_on) return;
    g_mic_on = 0;
    pthread_join(g_mic_thread, NULL);
    snd_pcm_close(g_mic);
    g_mic = NULL;
}

megler_microphone_host player_microphone_host(void)
{
    megler_microphone_host h;
    memset(&h, 0, sizeof(h));
    h.start = m_start;
    h.stop = m_stop;
    return h;
}
