/*
 * The phone's battery, network and SIM for the apps (megler_set_battery, megler_set_network, megler_set_cellular), as the W10M
 * shell's player/PhoneState.cpp has Windows': said before the app starts and each time BlackBerry 10 says they changed. Without
 * it an app has a full battery on mains power and the Internet over Wi-Fi, whatever the phone has.
 *
 * The battery and the network are BPS' (battery.h, netstatus.h), asked for with no permission; the SIM's state and its operator
 * are read of the PPS objects of the phone's radio services an app may read. (The Leap this was made on has no SIM: that of a
 * phone with one is read as the objects' names say, and was not seen.)
 */
#include "player.h"

#include <bps/battery.h>
#include <bps/bps.h>
#include <bps/netstatus.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_battery_said[120], g_network_said[120], g_sim_said[200], g_firmware_said[96];
static bool g_asked;

/* Whether `line` is news to the log and the core, and kept as what they know. */
static bool news(char *said, size_t cap, const char *line)
{
    bool is;
    pthread_mutex_lock(&g_lock);
    is = strcmp(said, line) != 0;
    if (is) snprintf(said, cap, "%s", line);
    pthread_mutex_unlock(&g_lock);
    return is;
}

/* Milliampere-hours of a cell, as BPS has them, in milliwatt-hours, as the core does; 0 where the phone does not say. */
static int cell_mwh(int mah) { return mah != BATTERY_INVALID_VALUE && mah > 0 && mah < 100000 ? mah * 19 / 5 : 0; }

static void tell_battery(battery_info_t *info)
{
    megler_battery now;
    char line[120];
    const int level = battery_info_get_state_of_charge(info), charger = battery_info_get_charger_info(info), mv = battery_info_get_battery_voltage(info),
              ma = battery_info_get_charger_max_input_current(info), mw = battery_info_get_battery_average_power(info), left = battery_info_get_battery_available_energy(info);
    const float degrees = battery_info_get_battery_temperature(info);
    memset(&now, 0, sizeof(now));
    now.present = battery_info_is_battery_present(info);
    now.level = level < 0 ? 0 : level > 100 ? 100 : level;
    /* (A USB port gives half an ampere; what gives more is taken for a charger.) */
    now.plugged = charger != BATTERY_CHARGER_PLUGGED && charger != BATTERY_CHARGER_CHARGING ? 0 : ma > 0 && ma <= 500 ? 2 : 1;
    /* (What the phone says of its charger as nothing is plugged in is not always NONE: a Passport running on its battery was told "unknown", which apps read as neither charging nor not.) */
    now.status = charger == BATTERY_CHARGER_CHARGING ? 2 : charger == BATTERY_CHARGER_PLUGGED ? (now.level >= 100 ? 5 : 4) : now.present || charger == BATTERY_CHARGER_NONE ? 3 : 1;
    now.voltage_mv = mv > 2000 && mv < 6000 ? mv : 0;
    now.temperature = degrees > -60 && degrees < 120 ? (int)(degrees * 10) : INT_MIN;
    /* (Below zero what the battery gives, here as there.) */
    now.rate_known = mw != BATTERY_INVALID_VALUE && mw > -100000 && mw < 100000;
    now.rate_mw = now.rate_known ? mw : 0;
    now.remaining_mwh = left != BATTERY_INVALID_VALUE && left > 0 && left < 400000 ? left : 0;
    now.full_mwh = cell_mwh(battery_info_get_battery_full_charge_capacity(info));
    now.design_mwh = cell_mwh(battery_info_get_battery_design_capacity(info));
    megler_set_battery(&now);
    snprintf(line, sizeof(line), "%d %%, %s, %s", now.level,
             now.status == 2 ? "charging" : now.status == 3 ? "discharging" : now.status == 4 ? "not charging" : now.status == 5 ? "full" : "state unknown",
             !now.plugged ? "on battery" : now.plugged == 1 ? "plugged in" : "plugged in to USB");
    if (news(g_battery_said, sizeof(g_battery_said), line)) player_log("phone: the battery is at %s", line);
}

static void tell_network(netstatus_info_t *info)
{
    megler_network now;
    netstatus_interface_details_t *details = NULL;
    const char *name = netstatus_info_get_default_interface(info);
    char line[120];
    memset(&now, 0, sizeof(now));
    now.access = netstatus_info_get_availability(info) ? MEGLER_NETWORK_INTERNET : name && name[0] ? MEGLER_NETWORK_LOCAL : MEGLER_NETWORK_NONE;
    now.transport = MEGLER_NETWORK_WIFI;
    if (name && name[0] && netstatus_get_interface_details(name, &details) == BPS_SUCCESS && details) {
        netstatus_interface_type_t type = netstatus_interface_get_type(details);
        if (type == NETSTATUS_INTERFACE_TYPE_VPN) {
            /* (What the VPN goes over.) */
            const char *under = netstatus_interface_get_parent_interface(details);
            netstatus_interface_details_t *parent = NULL;
            if (under && under[0] && netstatus_get_interface_details(under, &parent) == BPS_SUCCESS && parent) {
                type = netstatus_interface_get_type(parent);
                netstatus_free_interface_details(&parent);
            }
        }
        if (type == NETSTATUS_INTERFACE_TYPE_CELLULAR || type == NETSTATUS_INTERFACE_TYPE_BB) now.transport = MEGLER_NETWORK_CELLULAR;
        else if (type == NETSTATUS_INTERFACE_TYPE_WIRED || type == NETSTATUS_INTERFACE_TYPE_USB || type == NETSTATUS_INTERFACE_TYPE_BLUETOOTH_DUN) now.transport = MEGLER_NETWORK_ETHERNET;
        netstatus_free_interface_details(&details);
    }
    now.metered = now.transport == MEGLER_NETWORK_CELLULAR;
    megler_set_network(&now);
    snprintf(line, sizeof(line), "%s%s%s%s", now.access == MEGLER_NETWORK_NONE ? "none" : now.transport == MEGLER_NETWORK_CELLULAR ? "cellular" : now.transport == MEGLER_NETWORK_ETHERNET ? "wired" : "Wi-Fi",
             now.access == MEGLER_NETWORK_INTERNET ? ", the Internet" : now.access == MEGLER_NETWORK_LOCAL ? ", the Internet not reached" : "", name && name[0] ? ", " : "", name && name[0] ? name : "");
    if (news(g_network_said, sizeof(g_network_said), line)) player_log("phone: the network is %s", line);
}

/* A PPS object's text, "" where it is not there or not for an app to read. */
static void pps_read(const char *path, char *out, size_t cap)
{
    FILE *f = fopen(path, "r");
    size_t n = f ? fread(out, 1, cap - 1, f) : 0;
    if (f) fclose(f);
    out[n] = 0;
}

/* The string `key` has in the JSON object an attribute's line holds: "home_carrier:json:{"name_long":"...","name_short":"..."}". */
static void pps_json(const char *text, const char *attribute, const char *key, char *out, size_t cap)
{
    char head[64], name[40];
    const char *line, *end, *p;
    size_t n = 0;
    out[0] = 0;
    snprintf(head, sizeof(head), "%s:json:", attribute);
    snprintf(name, sizeof(name), "\"%s\":", key);
    line = strstr(text, head);
    if (!line) return;
    end = strchr(line, '\n');
    p = strstr(line, name);
    if (!p || (end && p > end)) return;
    p += strlen(name);
    if (*p == '"') p++;
    for (; *p && *p != '"' && *p != ',' && *p != '}' && n + 1 < cap; p++) out[n++] = *p;
    out[n] = 0;
}

static void tell_cellular(void)
{
    static const char card[] = "/pps/services/cellular/uicc/card0/", radio[] = "/pps/services/cellular/radioctrl/status_public", modem[] = "/pps/services/radioctrl/modem0/status_public";
    char open_text[2048], own_text[2048], radio_text[2048], modem_text[1024], firmware[96], path[100], state[24], name[80], mcc[8], mnc[8], id[20], line[200];
    megler_cellular now;
    snprintf(path, sizeof(path), "%sstatus_public", card);
    pps_read(path, open_text, sizeof(open_text));
    snprintf(path, sizeof(path), "%sstatus_private", card);
    pps_read(path, own_text, sizeof(own_text));
    pps_read(radio, radio_text, sizeof(radio_text));
    /* The modem's firmware (by Alex Nguyen): "M8960A-AAAATCZM-6.1.02149  1  [Feb 04 2016 04:00:00]", of which its name is Android's baseband version, that of a phone of Google's having no spaces. */
    pps_read(modem, modem_text, sizeof(modem_text));
    pps_json(modem_text, "radio_device_info", "modem_fw_version", firmware, sizeof(firmware));
    firmware[strcspn(firmware, " \t")] = 0;
    megler_set_radio_version(firmware);
    pps_json(own_text, "uicc_state", "state", state, sizeof(state));
    pps_json(open_text, "home_carrier", "name_long", name, sizeof(name));
    if (!name[0]) pps_json(open_text, "home_carrier", "name_short", name, sizeof(name));
    pps_json(open_text, "home_carrier", "mcc", mcc, sizeof(mcc));
    pps_json(open_text, "home_carrier", "mnc", mnc, sizeof(mnc));
    snprintf(id, sizeof(id), "%s%s", mcc, mnc);
    memset(&now, 0, sizeof(now));
    now.sim_ready = !strcmp(state, "READY") || name[0];
    now.operator_name = name[0] ? name : NULL;
    now.mcc_mnc = mcc[0] && mnc[0] ? id : NULL;
    now.network_type = strstr(radio_text, "LTE") ? 13 : strstr(radio_text, "HSPA") ? 10 : strstr(radio_text, "UMTS") ? 3 : strstr(radio_text, "EDGE") ? 2 : strstr(radio_text, "GSM") ? 1 : 0;
    megler_set_cellular(&now);
    if (now.sim_ready) snprintf(line, sizeof(line), "a SIM, %s%s%s, network type %d", name[0] ? name : "its operator not said", id[0] ? ", " : "", id, now.network_type);
    else snprintf(line, sizeof(line), "no SIM");
    if (news(g_sim_said, sizeof(g_sim_said), line)) player_log("phone: %s", line);
    if (news(g_firmware_said, sizeof(g_firmware_said), firmware[0] ? firmware : "not said")) player_log("phone: the modem's firmware is %s", firmware[0] ? firmware : "not said");
}

/* megler_system_host.look_at_battery: an app asks what goes into the battery, once a second at the most. BPS is each thread's own. */
void MEGLER_CB player_look_at_battery(void *user)
{
    battery_info_t *battery = NULL;
    (void)user;
    if (bps_initialize() != BPS_SUCCESS) return;
    if (battery_get_info(&battery) == BPS_SUCCESS && battery) {
        tell_battery(battery);
        battery_free_info(&battery);
    }
    bps_shutdown();
}

static void *first_main(void *unused)
{
    battery_info_t *battery = NULL;
    netstatus_info_t *network = NULL;
    (void)unused;
    bps_initialize();                                  /* (this thread's own; its end takes it) */
    if (battery_get_info(&battery) == BPS_SUCCESS && battery) {
        tell_battery(battery);
        battery_free_info(&battery);
    } else player_log("phone: how the battery is is not said: an app is told it is full");
    if (netstatus_get_info(&network) == BPS_SUCCESS && network) {
        tell_network(network);
        netstatus_free_info(&network);
    } else player_log("phone: the network is not said: an app is told of the Internet over Wi-Fi");
    tell_cellular();
    bps_shutdown();
    return NULL;
}

/* Before the app starts: asked on a thread of its own while the player makes the rest ready, and waited for. */
static pthread_t g_first;
static bool g_first_runs;

void player_phone_begin(void) { g_first_runs = pthread_create(&g_first, NULL, first_main, NULL) == 0; }

void player_phone_told(void)
{
    if (g_first_runs) pthread_join(g_first, NULL);
    g_first_runs = false;
}

void player_phone_apply(void)
{
    if (g_asked) return;
    g_asked = true;
    if (battery_request_events(0) != BPS_SUCCESS) player_log("phone: the battery's changes are not told");
    if (netstatus_request_events(0) != BPS_SUCCESS) player_log("phone: the network's changes are not told");
}

bool player_phone_event(bps_event_t *ev)
{
    const int domain = bps_event_get_domain(ev);
    if (domain == battery_get_domain()) {
        battery_info_t *info = bps_event_get_code(ev) == BATTERY_INFO ? battery_event_get_info(ev) : NULL;
        if (info) tell_battery(info);
        return true;
    }
    if (domain == netstatus_get_domain()) {
        netstatus_info_t *info = bps_event_get_code(ev) == NETSTATUS_INFO ? netstatus_event_get_info(ev) : NULL;
        if (info) tell_network(info);
        tell_cellular();
        return true;
    }
    return false;
}
