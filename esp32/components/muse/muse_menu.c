/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "muse_theme_lvgl.h"
#include "muse_menu.h"
#include "muse_menu_wifi.h"
#include "muse_power.h"
#include "muse_restart.h"
#include "muse_splash.h"

#include <stdio.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#include "muse_battery.h"
#include "muse_ble.h"
#include "muse_board.h"
#include "muse_chat.h"
#include "muse_input.h"
#include "muse_lang.h"
#include "muse_link.h"
#include "muse_settings.h"
#include "muse_state.h"
#include "muse_text.h"
#include "muse_voice.h"
#include "muse_wakeword_glue.h"
#include "muse_wifi.h"
#if CONFIG_MUSE_VIDEO
#include "muse_video.h"
#endif
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
#include "muse_call.h"
#endif
#if CONFIG_MUSE_APP_VIEW
#include "muse_app_view.h"
#endif

static const char *TAG = "muse_menu";

#define COLOR_TEXT 0xf2efff
#define COLOR_DIM 0x8b84a8
#define COLOR_ACCENT 0xa77dff
#define COLOR_SELECTED 0x2e2552
#define COLOR_RULE 0x2a2345
#define COLOR_DANGER 0xff5c5c

/* 128 px screens want a smaller face than the 14 px every board has. */
#if LV_FONT_MONTSERRAT_12
#define FONT_COMPACT (&lv_font_montserrat_12)
#else
#define FONT_COMPACT (&lv_font_montserrat_14)
#endif

#define IDLE_CLOSE_S 30.0f      /* back to the face if left alone */
#define REFRESH_S 0.25f

/*
 * One list, stepped through with Down and acted on with Select. Settings
 * cycle through a few values on each Select (wrapping around), so nothing
 * needs a long press or a third button.
 */
typedef enum {
    ITEM_VOLUME,
    ITEM_SPEAKER,
    ITEM_BRIGHTNESS,
    ITEM_MIC,
#if CONFIG_MUSE_WAKEWORD_ENABLE
    ITEM_WAKE,
#endif
    ITEM_SLEEP,
#if CONFIG_MUSE_SMALL_FULL_REPLY
    ITEM_TEXT,
#endif
    ITEM_PHONE,
    ITEM_WIFI,
    ITEM_NETWORKS,
#if CONFIG_MUSE_VIDEO
    ITEM_CAMERA,
#endif
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    ITEM_CALL,
#endif
#if CONFIG_MUSE_APP_VIEW
    ITEM_APPS_ON,
    ITEM_APPS,
#endif
    ITEM_INFO,
    ITEM_BATTERY,
    ITEM_RESET,
    ITEM_SLEEP_NOW,
    ITEM_POWER,
    ITEM_RESTART,
    ITEM_CLOSE,
    ITEM_COUNT,
} item_t;

static const char *const ITEM_NAMES[ITEM_COUNT] = {
    [ITEM_VOLUME] = "Volume",
    [ITEM_SPEAKER] = "Speaker",
    [ITEM_BRIGHTNESS] = "Brightness",
    [ITEM_MIC] = "Mic gain",
#if CONFIG_MUSE_WAKEWORD_ENABLE
    [ITEM_WAKE] = "Wake word",
#endif
    [ITEM_SLEEP] = "Auto-sleep",
#if CONFIG_MUSE_SMALL_FULL_REPLY
    [ITEM_TEXT] = "Text size",
#endif
    [ITEM_PHONE] = "Phone setup",
    [ITEM_WIFI] = "Wi-Fi",
    [ITEM_NETWORKS] = "Networks",
#if CONFIG_MUSE_VIDEO
    [ITEM_CAMERA] = "Phone camera",
#endif
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    [ITEM_CALL] = "Live call",
#endif
#if CONFIG_MUSE_APP_VIEW
    [ITEM_APPS_ON] = "Run apps",
    [ITEM_APPS] = "Apps",
#endif
    [ITEM_INFO] = "Status",
    [ITEM_BATTERY] = "Battery",
    [ITEM_RESET] = "Reset pairing",
    [ITEM_SLEEP_NOW] = "Screen off",
    [ITEM_POWER] = "Power off",
    [ITEM_RESTART] = "Restart",
    [ITEM_CLOSE] = "Close menu",
};

/* What the talk button does on each row. */
static const char *const ITEM_ACTIONS[ITEM_COUNT] = {
    [ITEM_VOLUME] = "Change",
    [ITEM_SPEAKER] = "Toggle",
    [ITEM_BRIGHTNESS] = "Change",
    [ITEM_MIC] = "Change",
#if CONFIG_MUSE_WAKEWORD_ENABLE
    [ITEM_WAKE] = "Toggle",
#endif
    [ITEM_SLEEP] = "Change",
#if CONFIG_MUSE_SMALL_FULL_REPLY
    [ITEM_TEXT] = "Change",
#endif
    [ITEM_PHONE] = "Toggle",
    [ITEM_WIFI] = "Toggle",
    [ITEM_NETWORKS] = "Open",
#if CONFIG_MUSE_VIDEO
    [ITEM_CAMERA] = "Open",
#endif
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    [ITEM_CALL] = "Select",   /* starts a call, or ends the one that's on */
#endif
#if CONFIG_MUSE_APP_VIEW
    [ITEM_APPS_ON] = "Toggle",
    [ITEM_APPS] = "Open",
#endif
    [ITEM_INFO] = "Open",
    [ITEM_BATTERY] = "Open",
    [ITEM_RESET] = "Select",
    [ITEM_SLEEP_NOW] = "Select",
    [ITEM_POWER] = "Select",
    [ITEM_RESTART] = "Select",
    [ITEM_CLOSE] = "Close",
};

/* Ascending; Select moves to the next one and wraps. */
static const int VOLUME_STEPS[] = { 10, 25, 40, 55, 70, 85, 100 };
static const int BRIGHT_STEPS[] = { 10, 25, 50, 75, 100 };
static const int GAIN_STEPS[] = { 0, 6, 12, 18, 24, 30, 36 };
static const int SLEEP_STEPS[] = { 0, 30, 60, 120, 300, 600 };
static const char *const SLEEP_NAMES[] = { "Never", "30 s", "1 min", "2 min", "5 min", "10 min" };
#if CONFIG_MUSE_SMALL_FULL_REPLY
static const char *const TEXT_NAMES[MUSE_TEXT_SIZES] = { "Extra small", "Small", "Medium", "Large", "Extra large" };
#endif
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

typedef enum {
    VIEW_CLOSED,
    VIEW_LIST,
    VIEW_STATUS,
    VIEW_BATTERY,
    VIEW_POWER,
    VIEW_RESTART,
    VIEW_RESET,
    VIEW_NETWORKS,      /* the saved networks, and adding one (below) */
    VIEW_NET_SCAN,
    VIEW_NET_PICKER,    /* the password wheel: the one page that asks for holds */
    VIEW_NET_DONE,
    VIEW_NET_JOINING,
    VIEW_NET_FAILED,
    VIEW_NET_PAGE,
} view_t;

static QueueHandle_t s_keys;
static volatile bool s_open;
static view_t s_view;
static int s_sel;
static int s_shown_sel = -1;
static int s_first;             /* top visible row */
static int s_visible_rows;
static int s_row_h;
static float s_last_key;
static float s_next_refresh;
static int64_t s_batt_shown_us;   /* the battery page reads the PM stats, so once a second */

static lv_obj_t *s_root;
static lv_obj_t *s_title;
static lv_obj_t *s_list;
static lv_obj_t *s_rows[ITEM_COUNT];
static lv_obj_t *s_values[ITEM_COUNT];
static lv_obj_t *s_page;        /* status and power-off confirmation text */
static bool s_status_saver_note;   /* this Status opening took the battery saver's note (muse_power.h) */
static lv_obj_t *s_page_box;    /* s_page's window, which scrolls a page that runs past it */
static lv_obj_t *s_hint_down;
static lv_obj_t *s_hint_select;
static const char *s_down_text;
static const lv_font_t *s_fine;   /* the title's and pages' unscii */

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text)
{
    text = muse_lang_menu(text);
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font == s_fine ? muse_lang_label_font(text, font) : font, 0);
    muse_theme_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, text);
    return l;
}

/* In the screen's language; the title and pages take the caption font for
 * accented letters, which their unscii lacks. */
static void set_text(lv_obj_t *l, const char *text)
{
    text = muse_lang_menu(text);
    if (strcmp(lv_label_get_text(l), text) != 0) {
        if (l == s_title || l == s_page) {
            const lv_font_t *font = muse_lang_label_font(text, s_fine);
            lv_obj_set_style_text_font(l, font, 0);
            if (l == s_title) {
                /* unscii's spaced capitals; the caption font's wider letters close up to fit */
                lv_obj_set_style_text_letter_space(l, font == s_fine ? 1 : 0, 0);
            }
        }
        lv_label_set_text(l, text);
    }
}

static void select_hint(const char *action)
{
    char text[40];
    snprintf(text, sizeof(text), "%s%s", muse_board->keyboard ? "Enter " : "", muse_lang_menu(action));
    set_text(s_hint_select, text);
}

/* A page longer than its window (a compact screen's, in the caption font)
 * moves by a window less a line; false once it's at that end. */
static bool page_scroll(int direction)
{
    lv_obj_update_layout(s_page_box);
    int y = lv_obj_get_scroll_y(s_page_box);
    int room = direction > 0 ? lv_obj_get_scroll_bottom(s_page_box) : y;
    if (room <= 0) {
        return false;
    }
    int line = lv_font_get_line_height(lv_obj_get_style_text_font(s_page, 0)) +
               lv_obj_get_style_text_line_space(s_page, 0);
    int step = lv_obj_get_content_height(s_page_box) - line;
    step = step < line ? line : (step > room ? room : step);
    lv_obj_scroll_to_y(s_page_box, y + direction * step, LV_ANIM_OFF);
    return true;
}

/* Down's hint on a page: Down while there's more of it, else what Down does
 * at its end. A keyboard's arrows scroll and its Esc hint stays. */
static void page_hint(void)
{
    if (muse_board->keyboard) {
        return;
    }
    lv_obj_update_layout(s_page_box);
    bool page = s_view == VIEW_STATUS || s_view == VIEW_BATTERY;
    set_text(s_hint_down, lv_obj_get_scroll_bottom(s_page_box) > 0 ? s_down_text : (page ? "Back" : "Cancel"));
}

static int value_step(const int *steps, int n, int cur, int direction)
{
    if (direction < 0) {
        for (int i = n - 1; i >= 0; --i) if (steps[i] < cur) return steps[i];
        return steps[n - 1];
    }
    for (int i = 0; i < n; ++i) if (steps[i] > cur) return steps[i];
    return steps[0];
}

static const char *sleep_name(int secs)
{
    for (int i = 0; i < COUNT(SLEEP_STEPS); i++) {
        if (SLEEP_STEPS[i] == secs) {
            return SLEEP_NAMES[i];
        }
    }
    return "Custom";
}

static void value_text(int item, char *buf, size_t n)
{
    static const char *const WIFI_VALUES[] = { "Off", "Not set", "Joining", "On", "Failed", "Not found" };
    muse_wifi_status_t w;
    muse_power_t p;

    switch (item) {
    case ITEM_VOLUME:
        snprintf(buf, n, "%d%%", muse_settings_volume());
        break;
    case ITEM_SPEAKER:
        strlcpy(buf, muse_settings_speaker_on() ? "On" : "Off", n);
        break;
    case ITEM_BRIGHTNESS:
        snprintf(buf, n, "%d%%", muse_settings_brightness());
        break;
    case ITEM_MIC:
        snprintf(buf, n, "%d dB", muse_settings_mic_gain());
        break;
#if CONFIG_MUSE_WAKEWORD_ENABLE
    case ITEM_WAKE:
        strlcpy(buf, muse_wakeword_enabled() ? "On" : "Off", n);
        break;
#endif
    case ITEM_SLEEP:
        strlcpy(buf, sleep_name(muse_settings_sleep_s()), n);
        break;
#if CONFIG_MUSE_SMALL_FULL_REPLY
    case ITEM_TEXT:
        strlcpy(buf, TEXT_NAMES[muse_settings_text_size()], n);
        break;
#endif
    case ITEM_PHONE:
        strlcpy(buf, muse_settings_ble_on() ? "On" : "Off", n);
        break;
    case ITEM_WIFI:
        muse_wifi_status(&w);
        strlcpy(buf, WIFI_VALUES[w.state], n);
        break;
    case ITEM_NETWORKS: {
        muse_wifi_saved_t saved[MUSE_WIFI_SAVED_MAX];
        snprintf(buf, n, "%d", muse_wifi_saved(saved, MUSE_WIFI_SAVED_MAX));
        break;
    }
#if CONFIG_MUSE_VIDEO
    case ITEM_CAMERA:
        strlcpy(buf, muse_video_has_client() ? "Ready" : "No phone", n);
        break;
#endif
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    case ITEM_CALL: {
        int secs;
        muse_call_phase_t call = muse_call_phase(&secs);
        if (call == MUSE_CALL_LIVE) {
            snprintf(buf, n, "End %d:%02d", secs / 60, secs % 60);
        } else {
            strlcpy(buf, call != MUSE_CALL_NONE ? "End" : muse_call_available() ? "Start" : "No phone", n);
        }
        break;
    }
#endif
#if CONFIG_MUSE_APP_VIEW
    case ITEM_APPS_ON:
        strlcpy(buf, muse_settings_apps_on() ? "On" : "Off", n);
        break;
#endif
    case ITEM_BATTERY:
        p = muse_state_power();
        if (p.usb || p.battery_pct < 0) {
            strlcpy(buf, "USB", n);
        } else {
            snprintf(buf, n, "%d%%", p.battery_pct);
        }
        break;
    default:
        buf[0] = '\0';
        break;
    }
}

static void status_text(char *buf, size_t n)
{
    muse_wifi_status_t w;
    muse_wifi_status(&w);
    muse_hatch_status_t h;
    muse_hatch_status(&h);
    muse_ble_status_t b;
    muse_ble_status(&b);
    muse_power_t p = muse_state_power();

    char batt[16] = "USB";
    if (p.battery_pct >= 0) {
        snprintf(batt, sizeof(batt), "%d%%%s", p.battery_pct, p.charging ? " +" : "");
    }
    const char *phone = b.state == MUSE_BLE_OFF ? muse_lang_menu("Off")
                      : (b.state == MUSE_BLE_CONNECTED ? muse_lang_menu("Connected") : b.name);
    snprintf(buf, n, muse_lang_menu("Wi-Fi %s\nIP    %s\nLink  %s\nMuse  %s\nPhone %s\nPower %s\nVer   %s"),
             w.state == MUSE_WIFI_CONNECTED ? w.ssid : muse_lang_menu(w.state == MUSE_WIFI_OFF ? "off" : "offline"),
             w.state == MUSE_WIFI_CONNECTED ? w.ip : "-", muse_lang_menu(muse_link_state_name(muse_link_state())),
             muse_lang_menu(muse_hatch_state_name(h.state)), phone, batt,
             esp_app_get_description()->version);
    if (s_status_saver_note) {
        /* The reserve guard was on while the gadget slept: say so once,
         * on the first Status page opened after the wake. */
        size_t used = strlen(buf);
        if (used < n) {
            snprintf(buf + used, n - used, "%s", muse_lang_menu("\nBATTERY SAVER\nRING OFF <15%"));
        }
    }
    muse_text_to_label(buf, n);   /* network and phone names can have curly quotes */
}

static void pm_text(char out[24], int pm)
{
    if (pm < 0) {
        strlcpy(out, "-", 24);
    } else {
        snprintf(out, 24, "%d.%d%%", pm / 10, pm % 10);
    }
}

/* The battery meter (muse_battery.h), 15 columns wide. */
static void battery_text(char *buf, size_t n)
{
    muse_battery_t b;
    muse_battery_read(&b);
    if (!b.started) {
        strlcpy(buf, "Unplug USB to\nmeasure how\nlong the\nbattery lasts.", n);
        return;
    }
    char t[24], rate[24] = "-", full[24] = "-", wakes[24] = "-", off[24], slept[24], busy[24];
    int h = (int)(b.secs / 3600), m = (int)(b.secs / 60 % 60), rate10, full_h;
    if (h) {
        snprintf(t, sizeof(t), "%dh%02dm", h, m);
    } else {
        snprintf(t, sizeof(t), "%dm", m);
    }
    if (muse_battery_drain(&b, &rate10, &full_h)) {
        snprintf(rate, sizeof(rate), "%d.%d%%/h", rate10 / 10, rate10 % 10);
        snprintf(full, sizeof(full), "~%d h", full_h);
    }
    if (b.secs && b.slept_pm >= 0) {
        int per10 = (int)(b.sleeps * 10LL / b.secs);
        snprintf(wakes, sizeof(wakes), "%d.%d/s", per10 / 10, per10 % 10);
    }
    pm_text(off, b.screen_off_pm);
    pm_text(slept, b.slept_pm);
    pm_text(busy, b.busy_pm);
    snprintf(buf, n, muse_lang_menu("%s %s\nBatt  %d>%d%%\nRate  %s\nFull  %s\nOff   %s\nSleep %s\nWakes %s\nBusy  %s"),
             muse_lang_menu(b.running ? "On batt" : "Last run"), t, b.pct_start, b.pct_now, rate, full, off, slept,
             wakes, busy);
}

/* A row the board offers: the call's only where a call works (muse_call_supported, as Settings and the home). */
static bool item_shown(int i)
{
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    if (i == ITEM_CALL) {
        return muse_call_supported();
    }
#endif
    (void)i;
    return true;
}

/* Its place in the list as shown (a hidden row takes none). */
static int item_vis(int i)
{
    int v = 0;
    for (int k = 0; k < i; k++) {
        v += item_shown(k);
    }
    return v;
}

/* ---- Networks: saved, scan, and a two-button password picker ----
 *
 * The settings tile's Wi-Fi page, for a board with no touch to tap it
 * with. Everything under it is the same machinery the tile uses —
 * muse_wifi_scan/saved/forget and muse_settings_set_wifi, the keeper
 * owning NVS — with two differences the buttons force, both about not
 * losing a working network to a mistyped password:
 *
 * Saving is save-first, not a trial. The trial that gives a network back
 * (wifi_known_trial_begin) belongs to phone setup; a person's own change
 * ends a trial rather than running one, and the keeper saves the chosen
 * network first among the eight, leaves the old connection, tries the
 * chosen one alone for twenty seconds, and only then falls back to the
 * saved ones. A ninth network would push the oldest out unsaid, and a
 * wrong password for a saved network would overwrite the right one in
 * place. So these pages never offer either: eight saved asks for a forget
 * first, a saved network in a scan is named as saved and changed only by
 * forgetting it and joining again, and a new network that couldn't be
 * joined is forgotten again here, which sends the keeper straight back
 * to the saved ones. What a wrong password costs is the typing, and even
 * that is kept in RAM for a retry or a fix until the person leaves.
 *
 * Why a join failed, the status does not say — a wrong password, an
 * access point that won't have it, no address given out all read
 * "Can't join" — and a network behind a sign-in page joins like any
 * other, with Muse unreachable over it. The pages say what they know.
 *
 * A scan is the person's, on the press that asks for it, never a timer's.
 * Keys poke the screen awake as everywhere in the menu; a scan or a join
 * in flight pokes it too, for its bounded seconds; a picker left alone
 * closes with the menu (and is wiped) rather than holding the panel lit.
 * Hidden networks stay the USB console's: a wheel that can spell a
 * password could spell a name too, but a name typed blind, with no scan
 * to check it against, is a worse page than the cable.
 */

#define NET_APS_MAX 16          /* the keeper's scan list (SCAN_MAX, muse_glue.c) */
#define NET_ROWS_MAX 8          /* rows built; a window shows as many as fit */
#define NET_IDLE_S 120.0f       /* typing a password is slower than picking a setting */

_Static_assert(MUSE_PICKER_MAX == MUSE_PASS_MAX, "the picker's buffer is a password's");
_Static_assert(MUSE_NET_SAVED_MAX == MUSE_WIFI_SAVED_MAX, "eight saved networks");
_Static_assert(MUSE_NET_SSID_MAX == MUSE_SSID_MAX, "a network name's length");
_Static_assert((int)MUSE_NET_OFF == (int)MUSE_WIFI_OFF && (int)MUSE_NET_NO_NETWORK == (int)MUSE_WIFI_NO_NETWORK &&
               (int)MUSE_NET_CONNECTING == (int)MUSE_WIFI_CONNECTING &&
               (int)MUSE_NET_CONNECTED == (int)MUSE_WIFI_CONNECTED &&
               (int)MUSE_NET_FAILED == (int)MUSE_WIFI_FAILED &&
               (int)MUSE_NET_NOT_NEARBY == (int)MUSE_WIFI_NOT_NEARBY,
               "muse_menu_wifi.h reads muse_wifi.h's states");

typedef enum {
    NP_OFF,             /* Wi-Fi off: turn it on? */
    NP_FULL,            /* eight saved: forget one first */
    NP_SAVED,           /* in the scan, saved already */
    NP_FORGET,          /* forget this one? */
    NP_SCANNING,
    NP_BUSY,            /* the radio was joining something */
    NP_NONE,            /* a scan that found nothing */
    NP_JOINED,
} net_page_t;

static muse_wifi_saved_t s_saved[MUSE_WIFI_SAVED_MAX];
static int s_saved_n;
static muse_wifi_ap_t s_aps[NET_APS_MAX];
static int s_ap_n;
static uint32_t s_scan_gen;   /* the results from before this scan, so stale ones aren't shown as fresh */
static int s_net_sel;
static int s_net_first;
static int s_net_rows;          /* rows that fit, from muse_menu_build */
static int s_net_row_h;
static int s_net_box_h;
static int s_net_cells;         /* characters of a name a row holds */
static net_page_t s_net_page;
static char s_target[MUSE_SSID_MAX + 1];   /* the network being joined, whole */
static bool s_target_secure;
static muse_picker_t s_picker;
static bool s_show_plain;       /* the password, where the person asked to see it */
static float s_reveal_until;    /* the character just taken shows until then */
static muse_join_watch_t s_watch;
static muse_join_t s_join_result;
static float s_now;             /* the tick's clock, for the pages it refreshes */

static lv_obj_t *s_net_box;
static lv_obj_t *s_net_row[NET_ROWS_MAX];
static lv_obj_t *s_net_name[NET_ROWS_MAX];
static lv_obj_t *s_net_sub[NET_ROWS_MAX];
static lv_obj_t *s_net_msg;
static lv_obj_t *s_pick_box;
static lv_obj_t *s_pick_ssid;
static lv_obj_t *s_pick_groups;
static lv_obj_t *s_pick_prev;
static lv_obj_t *s_pick_char;
static lv_obj_t *s_pick_next;
static lv_obj_t *s_pick_mask;
static lv_obj_t *s_pick_help;
static const lv_font_t *s_font_big;    /* the character showing */
static const lv_font_t *s_font_mid;    /* its neighbours, and "space" */

static void show(view_t view);

static bool net_view(view_t v)
{
    return v == VIEW_NETWORKS || v == VIEW_NET_SCAN || v == VIEW_NET_DONE ||
           v == VIEW_NET_FAILED || v == VIEW_NET_PAGE || v == VIEW_NET_JOINING || v == VIEW_NET_PICKER;
}

static void net_reload_saved(void)
{
    s_saved_n = muse_wifi_saved(s_saved, MUSE_WIFI_SAVED_MAX);
}

static bool net_is_saved(const char *ssid)
{
    for (int i = 0; i < s_saved_n; i++) {
        if (!strcmp(s_saved[i].ssid, ssid)) {
            return true;
        }
    }
    return false;
}

/* The password goes, and being shown with it: every way out of typing
 * that isn't the join or its retry. */
static void net_wipe(void)
{
    muse_picker_wipe(&s_picker);
    s_show_plain = false;
}

static void net_show_page(net_page_t page)
{
    s_net_page = page;
    show(VIEW_NET_PAGE);
}

static void net_open(void)
{
    net_wipe();
    net_reload_saved();
    s_net_sel = s_net_first = 0;
    if (!muse_settings_wifi_on()) {
        net_show_page(NP_OFF);
        return;
    }
    show(VIEW_NETWORKS);
}

static void net_scan(void)
{
    net_reload_saved();
    muse_wifi_ap_t before[1];
    muse_wifi_scan_results(before, 1, &s_scan_gen);
    if (muse_wifi_scan() != ESP_OK) {
        net_show_page(NP_BUSY);   /* joining something: a scan would take the radio from it */
        return;
    }
    net_show_page(NP_SCANNING);
}

static int net_count(void)
{
    switch (s_view) {
    case VIEW_NETWORKS:
        return s_saved_n + 2;               /* the saved ones, Add network, Back */
    case VIEW_NET_SCAN:
        return s_ap_n + 2;                  /* what the scan found, Scan again, Back */
    case VIEW_NET_DONE:
        return 5;                           /* Join, Delete last, Show/Hide, Keep typing, Cancel */
    case VIEW_NET_FAILED:
        return s_target_secure ? 3 : 2;     /* Try again, Fix password, Networks */
    default:
        return 0;
    }
}

/* One row's words. Names are cut to the row; the network is always the
 * whole name behind it (muse_menu_wifi.h). */
static void net_row_text(int i, char *name, size_t nn, char *sub, size_t sn, uint32_t *sub_color)
{
    muse_wifi_status_t w;
    *sub_color = COLOR_DIM;
    sub[0] = '\0';
    if (s_view == VIEW_NETWORKS) {
        if (i < s_saved_n) {
            muse_net_trunc(name, nn, s_saved[i].ssid, s_net_cells);
            muse_wifi_status(&w);
            if (w.state == MUSE_WIFI_CONNECTED && !strcmp(w.ssid, s_saved[i].ssid)) {
                strlcpy(sub, muse_lang_menu("connected"), sn);
                *sub_color = COLOR_ACCENT;
            } else {
                strlcpy(sub, muse_lang_menu(s_saved[i].hidden ? "saved, hidden" : "saved"), sn);
            }
        } else if (i == s_saved_n) {
            strlcpy(name, muse_lang_menu("Add network"), nn);
            snprintf(sub, sn, muse_lang_menu("%d of %d saved"), s_saved_n, MUSE_WIFI_SAVED_MAX);
        } else {
            strlcpy(name, muse_lang_menu("Back"), nn);
        }
    } else if (s_view == VIEW_NET_SCAN) {
        if (i < s_ap_n) {
            muse_net_trunc(name, nn, s_aps[i].ssid, s_net_cells);
            snprintf(sub, sn, "%s, %s",
                     muse_lang_menu(net_is_saved(s_aps[i].ssid) ? "saved" : s_aps[i].secure ? "locked" : "open"),
                     muse_lang_menu(muse_net_signal(s_aps[i].rssi)));
            if (net_is_saved(s_aps[i].ssid)) {
                *sub_color = COLOR_ACCENT;
            }
        } else {
            strlcpy(name, muse_lang_menu(i == s_ap_n ? "Scan again" : "Back"), nn);
        }
    } else if (s_view == VIEW_NET_DONE) {
        char mask[MUSE_PICKER_MAX + 4];
        muse_picker_mask(&s_picker, mask, sizeof(mask), s_net_cells, s_show_plain);
        switch (i) {
        case 0:
            strlcpy(name, muse_lang_menu("Join"), nn);
            if (muse_picker_joinable(&s_picker)) {
                snprintf(sub, sn, "%s  (%d)", mask, s_picker.len);
            } else {
                snprintf(sub, sn, muse_lang_menu("needs %d+ characters (%d so far)"),
                         MUSE_PICKER_MIN, s_picker.len);
                *sub_color = COLOR_DANGER;
            }
            break;
        case 1:
            strlcpy(name, muse_lang_menu("Delete last"), nn);
            snprintf(sub, sn, "%s  (%d)", mask, s_picker.len);
            break;
        case 2:
            strlcpy(name, muse_lang_menu(s_show_plain ? "Hide password" : "Show password"), nn);
            break;
        case 3:
            strlcpy(name, muse_lang_menu("Keep typing"), nn);
            break;
        default:
            strlcpy(name, muse_lang_menu("Cancel"), nn);
            *sub_color = COLOR_DANGER;
            break;
        }
    } else {   /* VIEW_NET_FAILED */
        if (i == 0) {
            strlcpy(name, muse_lang_menu("Try again"), nn);
            strlcpy(sub, muse_lang_menu(s_target_secure ? "the same password" : "join it again"), sn);
        } else if (s_target_secure && i == 1) {
            strlcpy(name, muse_lang_menu("Fix password"), nn);
            strlcpy(sub, muse_lang_menu("what you typed is still there"), sn);
        } else {
            strlcpy(name, muse_lang_menu("Networks"), nn);
            strlcpy(sub, muse_lang_menu("your saved ones are untouched"), sn);
        }
    }
    muse_text_to_label(name, nn);   /* a network's name can have curly quotes */
}

static const char *net_select_action(void)
{
    if (s_view == VIEW_NETWORKS) {
        return s_net_sel < s_saved_n ? "Forget" : s_net_sel == s_saved_n ? "Scan" : "Back";
    }
    if (s_view == VIEW_NET_SCAN && s_net_sel < s_ap_n) {
        return net_is_saved(s_aps[s_net_sel].ssid) ? "Saved" : "Join";
    }
    return "Select";
}

/* What a list says above itself, if anything: a failure owes its reason
 * before its choices, and the password's page its network. Returns the
 * height it took. */
static int net_list_msg(void)
{
    char buf[200];
    if (s_view == VIEW_NET_FAILED) {
        snprintf(buf, sizeof(buf), muse_lang_menu(s_join_result == MUSE_JOIN_TIMED_OUT
            ? "No answer from %s in a minute. It is not saved."
            : "Couldn't join %s. A wrong password is the usual reason. It is not saved."), s_target);
    } else if (s_view == VIEW_NET_DONE) {
        muse_net_trunc(buf, sizeof(buf), s_target, s_net_cells + 4);
    } else {
        lv_obj_add_flag(s_net_msg, LV_OBJ_FLAG_HIDDEN);
        return 0;
    }
    muse_text_to_label(buf, sizeof(buf));
    lv_obj_remove_flag(s_net_msg, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_pos(s_net_msg, 0, 0);
    set_text(s_net_msg, buf);
    lv_obj_update_layout(s_net_msg);
    return lv_obj_get_height(s_net_msg) + 6;
}

static void net_refresh_list(void)
{
    int top = net_list_msg();
    int rows = (s_net_box_h - top) / s_net_row_h;
    rows = rows < 1 ? 1 : rows > s_net_rows ? s_net_rows : rows;
    int n = net_count();
    if (s_net_sel >= n) {
        s_net_sel = n - 1;
    }
    if (s_net_sel < 0) {
        s_net_sel = 0;
    }
    s_net_first = muse_net_window(s_net_sel, s_net_first, rows, n);
    for (int r = 0; r < NET_ROWS_MAX; r++) {
        int i = s_net_first + r;
        bool shown = r < rows && i < n;
        lv_obj_set_flag(s_net_row[r], LV_OBJ_FLAG_HIDDEN, !shown);
        if (!shown) {
            continue;
        }
        lv_obj_set_pos(s_net_row[r], 0, top + r * s_net_row_h);
        char name[80], sub[96];
        uint32_t color;
        net_row_text(i, name, sizeof(name), sub, sizeof(sub), &color);
        set_text(s_net_name[r], name);
        set_text(s_net_sub[r], sub);
        muse_theme_set_style_text_color(s_net_sub[r], lv_color_hex(color), 0);
        lv_obj_set_style_bg_opa(s_net_row[r], i == s_net_sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
    select_hint(net_select_action());
}

static void net_page_text(char *buf, size_t n)
{
    muse_wifi_status_t w;
    switch (s_net_page) {
    case NP_OFF:
        strlcpy(buf, muse_lang_menu("Wi-Fi is off.\n\nTurn it on to see your networks?"), n);
        break;
    case NP_FULL:
        snprintf(buf, n, muse_lang_menu("%d networks saved, and that is all Muse holds.\n\n"
                                        "Forget one first, then add the new one."), MUSE_WIFI_SAVED_MAX);
        break;
    case NP_SAVED:
        snprintf(buf, n, muse_lang_menu("%s is saved already.\n\nIf its password changed, forget it "
                                        "first, then join it again. A mistyped password here can "
                                        "never replace a working one."), s_target);
        break;
    case NP_FORGET:
        muse_wifi_status(&w);
        snprintf(buf, n, muse_lang_menu("Forget %s?\n\n%s"), s_target,
                 muse_lang_menu(w.state == MUSE_WIFI_CONNECTED && !strcmp(w.ssid, s_target)
                                    ? "Muse is on it now. It will leave, and join another saved "
                                      "network if one is in range."
                                    : "Muse will not join it again until you add it back."));
        break;
    case NP_SCANNING:
        strlcpy(buf, muse_lang_menu("Scanning...\n\nA few seconds."), n);
        break;
    case NP_BUSY:
        strlcpy(buf, muse_lang_menu("The radio is busy joining a network.\n\nGive it a moment, then scan again."), n);
        break;
    case NP_NONE:
        strlcpy(buf, muse_lang_menu("No networks found.\n\nCloser to the access point, then scan again."), n);
        break;
    case NP_JOINED:
    default:
        muse_wifi_status(&w);
        snprintf(buf, n, muse_lang_menu("Joined %s.\n\n%s\n\nSaved. Muse joins it on its own from now on."),
                 s_target, w.state == MUSE_WIFI_CONNECTED ? w.ip : "");
        break;
    }
    muse_text_to_label(buf, n);
}

static void net_refresh_picker(void)
{
    char buf[160];
    if (s_picker.reveal_last && s_now >= s_reveal_until) {
        s_picker.reveal_last = false;   /* its moment is over: stars again */
    }
    muse_net_trunc(buf, sizeof(buf), s_target, s_net_cells + 4);
    muse_text_to_label(buf, sizeof(buf));
    set_text(s_pick_ssid, buf);
    char groups[40] = "";
    for (int g = 0; g < MUSE_PICKER_GROUP_COUNT; g++) {
        char one[10];
        snprintf(one, sizeof(one), g == s_picker.group ? "[%s] " : "%s ", MUSE_PICKER_GROUP_NAMES[g]);
        strlcat(groups, one, sizeof(groups));
    }
    set_text(s_pick_groups, groups);
    char c = muse_picker_char(&s_picker);
    /* A space has no letter to be huge: its name, at the neighbours' size. */
    lv_obj_set_style_text_font(s_pick_char, c == ' ' ? s_font_mid : s_font_big, 0);
    if (c == ' ') {
        strlcpy(buf, muse_lang_menu("space"), sizeof(buf));
    } else {
        buf[0] = c;
        buf[1] = '\0';
    }
    set_text(s_pick_char, buf);
    for (int side = 0; side < 2; side++) {
        char near = muse_picker_near(&s_picker, side ? 1 : -1);
        buf[0] = near == ' ' ? '_' : near;
        buf[1] = '\0';
        set_text(side ? s_pick_next : s_pick_prev, buf);
    }
    char mask[MUSE_PICKER_MAX + 4];
    muse_picker_mask(&s_picker, mask, sizeof(mask), s_net_cells, s_picker.show_plain);
    snprintf(buf, sizeof(buf), s_picker.len ? "%s  (%d)" : "%s", mask, s_picker.len);
    set_text(s_pick_mask, s_picker.len ? buf : muse_lang_menu("password"));
}

/* Saving it is the join (the keeper leaves the old connection and tries
 * the chosen one alone); this watches that to its end. The password stays
 * in RAM, unshown, so a failure can be retried or fixed without retyping
 * it — wiped on joined, on leaving, and with the menu. */
static void net_join(void)
{
    ESP_LOGI(TAG, "networks: joining %s", s_target);   /* the name, never the password */
    muse_join_watch_start(&s_watch, s_target, (uint32_t)(esp_timer_get_time() / 1000));
    muse_settings_set_wifi(s_target, s_target_secure ? s_picker.buf : "");
    show(VIEW_NET_JOINING);
}

static void net_refresh_joining(void)
{
    muse_state_poke();   /* bounded seconds, and the answer should be seen */
    muse_wifi_status_t w;
    muse_wifi_status(&w);
    s_join_result = muse_join_watch_poll(&s_watch, (muse_net_state_t)w.state, w.ssid,
                                         (uint32_t)(esp_timer_get_time() / 1000));
    if (s_join_result == MUSE_JOIN_WAITING) {
        char buf[160];
        snprintf(buf, sizeof(buf), muse_lang_menu("Joining %s...\n\nUp to twenty seconds. "
                                                  "Muse leaves the old network to try it."), s_target);
        muse_text_to_label(buf, sizeof(buf));
        set_text(s_net_msg, buf);
        return;
    }
    if (s_join_result == MUSE_JOIN_JOINED) {
        net_wipe();
        net_show_page(NP_JOINED);
        return;
    }
    /* It couldn't be joined, so it isn't saved: forgetting it here sends
     * the keeper straight back to the networks that work, and a wrong
     * password never sits first among them, tried before the right ones. */
    ESP_LOGI(TAG, "networks: couldn't join %s; not saved", s_target);
    muse_wifi_forget(s_target);
    s_net_sel = s_net_first = 0;
    show(VIEW_NET_FAILED);
}

static void net_refresh(void)
{
    if (s_view == VIEW_NETWORKS) {
        net_reload_saved();   /* a forget lands in the keeper; the list keeps up */
        net_refresh_list();
    } else if (s_view == VIEW_NET_SCAN || s_view == VIEW_NET_DONE || s_view == VIEW_NET_FAILED) {
        net_refresh_list();
    } else if (s_view == VIEW_NET_PICKER) {
        net_refresh_picker();
    } else if (s_view == VIEW_NET_JOINING) {
        net_refresh_joining();
    } else if (s_view == VIEW_NET_PAGE && s_net_page == NP_SCANNING) {
        muse_state_poke();
        if (!muse_wifi_scanning()) {
            uint32_t gen;
            s_ap_n = muse_wifi_scan_results(s_aps, NET_APS_MAX, &gen);
            if (gen == s_scan_gen) {
                net_show_page(NP_BUSY);   /* the radio refused it mid-scan; the last results aren't this scan's */
                return;
            }
            net_reload_saved();
            s_net_sel = s_net_first = 0;
            if (s_ap_n) {
                show(VIEW_NET_SCAN);
            } else {
                net_show_page(NP_NONE);
            }
        }
    }
}

static void net_pick_scan(int i)
{
    if (i == s_ap_n) {
        net_scan();
        return;
    }
    if (i > s_ap_n) {
        s_net_sel = s_net_first = 0;
        show(VIEW_NETWORKS);
        return;
    }
    strlcpy(s_target, s_aps[i].ssid, sizeof(s_target));   /* whole, however the row cut it */
    s_target_secure = s_aps[i].secure;
    if (net_is_saved(s_target)) {
        net_show_page(NP_SAVED);
        return;
    }
    if (!muse_net_can_add(s_saved_n, false)) {
        net_show_page(NP_FULL);
        return;
    }
    net_wipe();
    muse_picker_init(&s_picker);
    if (s_target_secure) {
        show(VIEW_NET_PICKER);
    } else {
        net_join();   /* open: nothing to type */
    }
}

static void net_activate(void)
{
    if (s_view == VIEW_NETWORKS) {
        if (s_net_sel < s_saved_n) {
            strlcpy(s_target, s_saved[s_net_sel].ssid, sizeof(s_target));
            net_show_page(NP_FORGET);
        } else if (s_net_sel == s_saved_n) {
            if (s_saved_n >= MUSE_WIFI_SAVED_MAX) {
                net_show_page(NP_FULL);
            } else {
                net_scan();
            }
        } else {
            show(VIEW_LIST);
        }
    } else if (s_view == VIEW_NET_SCAN) {
        net_pick_scan(s_net_sel);
    } else if (s_view == VIEW_NET_DONE) {
        switch (s_net_sel) {
        case 0:
            if (muse_picker_joinable(&s_picker)) {
                s_show_plain = false;
                net_join();
            } else {
                show(VIEW_NET_PICKER);   /* too short to be one: back to the wheel */
            }
            break;
        case 1:
            muse_picker_backspace(&s_picker);   /* stays here, so several can go */
            net_refresh_list();
            break;
        case 2:
            s_show_plain = !s_show_plain;
            net_refresh_list();
            break;
        case 3:
            s_show_plain = false;
            show(VIEW_NET_PICKER);
            break;
        default:
            net_wipe();
            s_net_sel = s_net_first = 0;
            show(VIEW_NET_SCAN);
            break;
        }
    } else if (s_view == VIEW_NET_FAILED) {
        if (s_net_sel == 0) {
            net_join();
        } else if (s_target_secure && s_net_sel == 1) {
            s_show_plain = false;
            show(VIEW_NET_PICKER);
        } else {
            net_wipe();
            s_net_sel = s_net_first = 0;
            show(VIEW_NETWORKS);
        }
    }
}

/* A page's two buttons: Select does the thing, Down (or Esc) doesn't —
 * the power and reset confirmations' shape. */
static void net_page_key(bool select)
{
    switch (s_net_page) {
    case NP_OFF:
        if (select) {
            muse_settings_set_wifi_on(true);
            s_net_sel = s_net_first = 0;
            show(VIEW_NETWORKS);
        } else {
            show(VIEW_LIST);
        }
        break;
    case NP_FORGET:
        if (select) {
            ESP_LOGI(TAG, "networks: forgetting %s", s_target);
            muse_wifi_forget(s_target);
        }
        s_net_sel = s_net_first = 0;
        show(VIEW_NETWORKS);
        break;
    case NP_SCANNING:
        if (!select) {
            s_net_sel = s_net_first = 0;
            show(VIEW_NETWORKS);   /* the scan finishes in the keeper; nobody waits on it */
        }
        break;
    case NP_BUSY:
    case NP_NONE:
        if (select) {
            net_scan();
        } else {
            s_net_sel = s_net_first = 0;
            show(VIEW_NETWORKS);
        }
        break;
    case NP_SAVED:
        s_net_sel = s_net_first = 0;
        show(VIEW_NET_SCAN);
        break;
    case NP_FULL:
    case NP_JOINED:
    default:
        s_net_sel = s_net_first = 0;
        show(VIEW_NETWORKS);
        break;
    }
}

static void net_handle(muse_menu_key_t key)
{
    if (s_view == VIEW_NET_JOINING) {
        return;   /* bounded, and leaving would strand a network that may not work */
    }
    if (s_view == VIEW_NET_PICKER) {
        switch (key) {
        case MUSE_MENU_DOWN:
            muse_picker_step(&s_picker, 1);
            break;
        case MUSE_MENU_UP:
            muse_picker_step(&s_picker, -1);
            break;
        case MUSE_MENU_DOWN_HOLD:
        case MUSE_MENU_RIGHT:
            muse_picker_group_step(&s_picker, 1);
            break;
        case MUSE_MENU_LEFT:
            muse_picker_group_step(&s_picker, -1);
            break;
        case MUSE_MENU_SELECT:
            if (muse_picker_add(&s_picker)) {
                s_reveal_until = s_now + 2.0f;
            }
            break;
        case MUSE_MENU_CHORD:
            muse_picker_toggle_plain(&s_picker);   /* see it as you type, or hide it again */
            break;
        case MUSE_MENU_SELECT_HOLD:
        case MUSE_MENU_BACK:
            s_picker.reveal_last = false;
            s_net_sel = s_net_first = 0;
            show(VIEW_NET_DONE);   /* join, delete, show, keep typing, cancel */
            return;
        }
        net_refresh_picker();
        return;
    }
    if (s_view == VIEW_NET_PAGE) {
        if (key == MUSE_MENU_SELECT) {
            net_page_key(true);
        } else if (key == MUSE_MENU_DOWN || key == MUSE_MENU_UP || key == MUSE_MENU_BACK ||
                   key == MUSE_MENU_LEFT) {
            net_page_key(false);
        }
        return;
    }
    /* The lists, as the menu's own: Down steps and wraps, Select acts. */
    if (key == MUSE_MENU_DOWN || key == MUSE_MENU_UP) {
        s_net_sel = muse_net_step(s_net_sel, net_count(), key == MUSE_MENU_UP ? -1 : 1);
        net_refresh_list();
    } else if (key == MUSE_MENU_SELECT) {
        net_activate();
    } else if (key == MUSE_MENU_BACK || key == MUSE_MENU_LEFT) {
        if (s_view == VIEW_NETWORKS) {
            show(VIEW_LIST);
        } else if (s_view == VIEW_NET_DONE) {
            s_show_plain = false;
            show(VIEW_NET_PICKER);
        } else {
            net_wipe();
            s_net_sel = s_net_first = 0;
            show(VIEW_NETWORKS);
        }
    }
}

/* A Networks view's title and button hints, from show(). */
static void net_setup_view(void)
{
    char buf[256];
    bool page = s_view == VIEW_NET_PAGE || s_view == VIEW_NET_JOINING;
    lv_obj_set_flag(s_net_msg, LV_OBJ_FLAG_HIDDEN, !page && s_view != VIEW_NET_FAILED && s_view != VIEW_NET_DONE);
    for (int r = 0; r < NET_ROWS_MAX; r++) {
        lv_obj_set_flag(s_net_row[r], LV_OBJ_FLAG_HIDDEN, page);
    }
    if (s_view == VIEW_NET_PICKER) {
        set_text(s_title, "Password");
        set_text(s_hint_down, muse_board->keyboard ? "Esc Done" : "Next");
        select_hint("Add");
        return;
    }
    if (s_view == VIEW_NET_JOINING) {
        set_text(s_title, "Joining");
        set_text(s_hint_down, "");
        select_hint("Wait");
        lv_obj_set_pos(s_net_msg, 0, 0);
        return;
    }
    if (s_view == VIEW_NET_PAGE) {
        static const char *const titles[] = { "Networks", "Networks", "Saved", "Forget",
                                              "Scanning", "Scanning", "Scanning", "Joined" };
        static const char *const actions[] = { "Turn on", "OK", "Back", "Forget",
                                               "Wait", "Scan", "Scan", "OK" };
        set_text(s_title, titles[s_net_page]);
        set_text(s_hint_down, muse_board->keyboard ? "Esc Back"
                              : s_net_page == NP_FORGET || s_net_page == NP_OFF ? "Cancel" : "Back");
        select_hint(actions[s_net_page]);
        muse_theme_set_style_text_color(s_hint_select,
                                        lv_color_hex(s_net_page == NP_FORGET ? COLOR_DANGER : COLOR_TEXT), 0);
        lv_obj_set_pos(s_net_msg, 0, 0);
        net_page_text(buf, sizeof(buf));
        set_text(s_net_msg, buf);
        return;
    }
    set_text(s_title, s_view == VIEW_NETWORKS ? "Networks" : s_view == VIEW_NET_SCAN ? "Add network"
                      : s_view == VIEW_NET_DONE ? "Password" : "Couldn't join");
    set_text(s_hint_down, s_down_text);
}

static void refresh(void)
{
    char buf[256];   /* a page whose labels and names are UTF-8 (status_text) */
    if (net_view(s_view)) {
        net_refresh();
    } else if (s_view == VIEW_LIST) {
        for (int i = 0; i < ITEM_COUNT; i++) {
            value_text(i, buf, sizeof(buf));
            set_text(s_values[i], buf);
        }
        if (s_sel != s_shown_sel) {
            for (int i = 0; i < ITEM_COUNT; i++) {
                lv_obj_set_style_bg_opa(s_rows[i], i == s_sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
            }
            /* Scroll by whole rows so none is ever cut in half. */
            int v = item_vis(s_sel);
            if (v < s_first) {
                s_first = v;
            } else if (v >= s_first + s_visible_rows) {
                s_first = v - s_visible_rows + 1;
            }
            lv_obj_scroll_to_y(s_list, s_first * s_row_h, LV_ANIM_OFF);
            select_hint(ITEM_ACTIONS[s_sel]);
            s_shown_sel = s_sel;
        }
    } else if (s_view == VIEW_STATUS) {
        status_text(buf, sizeof(buf));
        set_text(s_page, buf);
        page_hint();
    } else if (s_view == VIEW_BATTERY) {
        int64_t now = esp_timer_get_time();
        if (!s_batt_shown_us || now - s_batt_shown_us >= 1000000) {
            s_batt_shown_us = now;
            battery_text(buf, sizeof(buf));
            set_text(s_page, buf);
            page_hint();
        }
    }
}

static void show(view_t view)
{
    s_view = view;
    s_shown_sel = -1;
    s_batt_shown_us = 0;
    lv_obj_set_flag(s_list, LV_OBJ_FLAG_HIDDEN, view != VIEW_LIST);
    lv_obj_set_flag(s_page_box, LV_OBJ_FLAG_HIDDEN, view == VIEW_LIST || net_view(view));
    lv_obj_set_flag(s_net_box, LV_OBJ_FLAG_HIDDEN, !net_view(view) || view == VIEW_NET_PICKER);
    lv_obj_set_flag(s_pick_box, LV_OBJ_FLAG_HIDDEN, view != VIEW_NET_PICKER);
    lv_obj_scroll_to_y(s_page_box, 0, LV_ANIM_OFF);
    bool danger = view == VIEW_POWER || view == VIEW_RESTART || view == VIEW_RESET;
    muse_theme_set_style_text_color(s_hint_select, lv_color_hex(danger ? COLOR_DANGER : COLOR_TEXT), 0);

    if (net_view(view)) {
        net_setup_view();
        refresh();
        return;
    }
    switch (view) {
    case VIEW_STATUS:
        s_status_saver_note = muse_power_saver_note_take();
        /* fall through */
    case VIEW_BATTERY:
        set_text(s_title, view == VIEW_STATUS ? "Status" : "Battery");
        set_text(s_hint_down, muse_board->keyboard ? "Esc Back" : "Back");
        select_hint("Back");
        break;
    case VIEW_POWER: {
        char text[96];
        snprintf(text, sizeof(text), muse_lang_menu("Turn Muse off?\n\nPress the %s button to turn it back on."),
                 muse_board->keyboard      ? "GO"
                 : muse_board->wake_button ? muse_board->wake_button
                                           : muse_board->aux_button);
        set_text(s_title, "Power off");
        set_text(s_page, text);
        set_text(s_hint_down, muse_board->keyboard ? "Esc Cancel" : "Cancel");
        select_hint("Power off");
        page_hint();
        break;
    }
    case VIEW_RESTART:
        set_text(s_title, "Restart");
        set_text(s_page, "Restart Muse?\n\nIt will be back in a few seconds.");
        set_text(s_hint_down, muse_board->keyboard ? "Esc Cancel" : "Cancel");
        select_hint("Restart");
        page_hint();
        break;
    case VIEW_RESET:
        set_text(s_title, "Reset pairing");
        set_text(s_page, "Forget Wi-Fi and the Muse app pairing, then restart?");
        set_text(s_hint_down, muse_board->keyboard ? "Esc Cancel" : "Cancel");
        select_hint("Reset");
        page_hint();
        break;
    default:
        set_text(s_title, muse_board->keyboard ? "MENU  ^v Move  <> Change" : "MENU");
        set_text(s_hint_down, s_down_text);
        break;
    }
    refresh();
}

static void open_menu(void)
{
    ESP_LOGI(TAG, "open");
    s_sel = s_first = 0;
    while (!item_shown(s_sel)) {
        s_sel++;
    }
    lv_obj_move_foreground(s_root);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    show(VIEW_LIST);
    s_open = true;
}

static void activate(int item, int direction)
{
    ESP_LOGI(TAG, "select %s", ITEM_NAMES[item]);
    switch (item) {
    case ITEM_VOLUME:
        muse_settings_set_volume(value_step(VOLUME_STEPS, COUNT(VOLUME_STEPS), muse_settings_volume(), direction));
        muse_voice_request_chirp();
        break;
    case ITEM_SPEAKER:
        muse_settings_set_speaker_on(!muse_settings_speaker_on());
        break;
    case ITEM_BRIGHTNESS:
        muse_settings_set_brightness(value_step(BRIGHT_STEPS, COUNT(BRIGHT_STEPS), muse_settings_brightness(), direction));
        break;
    case ITEM_MIC:
        muse_settings_set_mic_gain(value_step(GAIN_STEPS, COUNT(GAIN_STEPS), muse_settings_mic_gain(), direction));
        break;
#if CONFIG_MUSE_WAKEWORD_ENABLE
    case ITEM_WAKE:
        muse_wakeword_set_enabled(!muse_wakeword_enabled());
        break;
#endif
    case ITEM_SLEEP:
        muse_settings_set_sleep_s(value_step(SLEEP_STEPS, COUNT(SLEEP_STEPS), muse_settings_sleep_s(), direction));
        break;
#if CONFIG_MUSE_SMALL_FULL_REPLY
    case ITEM_TEXT:
        muse_settings_set_text_size((muse_settings_text_size() + (direction < 0 ? COUNT(TEXT_NAMES) - 1 : 1)) % COUNT(TEXT_NAMES));
        break;
#endif
    case ITEM_PHONE:
        muse_ble_phone_setup(!muse_settings_ble_on());
        break;
    case ITEM_WIFI:
        muse_settings_set_wifi_on(!muse_settings_wifi_on());
        break;
    case ITEM_NETWORKS:
        net_open();
        return;
#if CONFIG_MUSE_VIDEO
    case ITEM_CAMERA:
        muse_menu_close();
        muse_video_open();
        return;
#endif
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    case ITEM_CALL:
        muse_menu_close();   /* the face shows the call */
        if (muse_call_active()) {
            muse_call_end_from("menu");
        } else {
            muse_call_start_from("menu");
        }
        return;
#endif
#if CONFIG_MUSE_APP_VIEW
    case ITEM_APPS_ON:   /* restarts the gadget */
        muse_settings_set_apps_on(!muse_settings_apps_on());
        break;
    case ITEM_APPS:   /* the apps' launcher (muse_app_view.h) */
        if (!muse_settings_apps_on()) {
            break;
        }
        muse_menu_close();
        muse_app_view_home();
        return;
#endif
    case ITEM_INFO:
        show(VIEW_STATUS);
        return;
    case ITEM_BATTERY:
        show(VIEW_BATTERY);
        return;
    case ITEM_SLEEP_NOW:
        muse_menu_close();
        muse_state_set_asleep(true);
        return;
    case ITEM_RESET:
        show(VIEW_RESET);
        return;
    case ITEM_POWER:
        show(VIEW_POWER);
        return;
    case ITEM_RESTART:
        show(VIEW_RESTART);
        return;
    case ITEM_CLOSE:
    default:
        muse_menu_close();
        return;
    }
    refresh();
}

/* Only Enter/Select may activate a confirmation. Arrow keys never confirm
 * reset/power-off, and left/right only adjust actual settings in the list. */
static void handle(muse_menu_key_t key)
{
    if (net_view(s_view)) {
        net_handle(key);
        return;
    }
    switch (s_view) {
    case VIEW_CLOSED:
        if (key == MUSE_MENU_DOWN || key == MUSE_MENU_UP ||
            key == MUSE_MENU_BACK || key == MUSE_MENU_SELECT) open_menu();
        break;
    case VIEW_LIST:
        if (key == MUSE_MENU_BACK) {
            muse_menu_close();
        } else if (key == MUSE_MENU_DOWN || key == MUSE_MENU_UP) {
            do {
                s_sel = (s_sel + (key == MUSE_MENU_UP ? ITEM_COUNT - 1 : 1)) % ITEM_COUNT;
            } while (!item_shown(s_sel));
            refresh();
        } else if (key == MUSE_MENU_SELECT) {
            activate(s_sel, 1);
        } else if ((key == MUSE_MENU_LEFT || key == MUSE_MENU_RIGHT) && s_sel <= ITEM_WIFI) {
            activate(s_sel, key == MUSE_MENU_LEFT ? -1 : 1);
        }
        break;
    case VIEW_STATUS:
    case VIEW_BATTERY:
        /* Up and Down scroll a page that runs past the screen, then go back. */
        if ((key == MUSE_MENU_DOWN || key == MUSE_MENU_UP) && page_scroll(key == MUSE_MENU_DOWN ? 1 : -1)) {
            page_hint();
        } else if (key == MUSE_MENU_BACK || key == MUSE_MENU_LEFT || key == MUSE_MENU_SELECT ||
                   key == MUSE_MENU_DOWN || key == MUSE_MENU_UP) {
            show(VIEW_LIST);
        }
        break;
    case VIEW_POWER:
    case VIEW_RESTART:
    case VIEW_RESET:
        if ((key == MUSE_MENU_DOWN || key == MUSE_MENU_UP) && page_scroll(key == MUSE_MENU_DOWN ? 1 : -1)) {
            page_hint();   /* the rest of the question; an arrow still never confirms */
        } else if (key == MUSE_MENU_BACK || key == MUSE_MENU_LEFT ||
                   key == MUSE_MENU_DOWN || key == MUSE_MENU_UP) {
            show(VIEW_LIST);
        } else if (key == MUSE_MENU_SELECT) {
            bool power = s_view == VIEW_POWER;
            bool restart = s_view == VIEW_RESTART;
            muse_menu_close();
            if (power) muse_input_request_power_off();
            else if (restart) {
                muse_state_set_caption("Restarting...");
                /* A planned restart, marked as one and handed to the
                 * restart task (this is the UI's stack): muse_restart()
                 * leaves its marker, then esp_restart() (muse_restart.h). */
                muse_restart_soon(MUSE_RESTART_OTHER);
            } else {
                muse_state_set_caption("Resetting...");
                muse_link_reset_setup();
            }
        }
        break;
    default:
        break;   /* the Networks views, handled above */
    }
}

void muse_menu_key(muse_menu_key_t key)
{
    muse_splash_dismiss();   /* a button press takes the boot splash down (muse_splash.h) */
    if (s_keys) {
        uint8_t k = (uint8_t)key;
        xQueueSend(s_keys, &k, 0);
    }
}

bool muse_menu_is_open(void)
{
    return s_open;
}

bool muse_menu_wants_holds(void)
{
    return s_open && s_view == VIEW_NET_PICKER;
}

/* Where on the bottom bar a button's hint goes, from its face icon: -1 left,
 * 0 middle, 1 right. An icon centred on an edge goes by the side it's moved to. */
static int bar_slot(const muse_button_hint_t *icon)
{
    switch (icon->align) {
    case LV_ALIGN_BOTTOM_LEFT:
    case LV_ALIGN_LEFT_MID:
        return -1;
    case LV_ALIGN_BOTTOM_MID:
    case LV_ALIGN_TOP_MID:
        return (icon->x > 0) - (icon->x < 0);
    default:
        return 1;
    }
}

static void align_on_bar(lv_obj_t *l, int slot, int pad)
{
    if (slot < 0) {
        lv_obj_align(l, LV_ALIGN_BOTTOM_LEFT, 2 * pad, -pad);
    } else if (slot == 0) {
        lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -pad);
    } else {
        lv_obj_align(l, LV_ALIGN_BOTTOM_RIGHT, -2 * pad, -pad);
    }
}

void muse_menu_build(lv_obj_t *parent, int w, int h)
{
    bool small = h < 200 || w < 200;
    const lv_font_t *font = muse_lang_montserrat(small ? FONT_COMPACT : &lv_font_montserrat_20);
    const lv_font_t *fine = small ? &lv_font_unscii_8 : &lv_font_unscii_16;
    s_fine = fine;
    int pad = small ? 2 : 8;
    /* The title's font is the caption font for accented letters (set_text). */
    int title_h = small ? lv_font_get_line_height(muse_lang_label_font(muse_lang_menu("MENU"), fine)) + 5 : 40;
    int hint_h = small ? 17 : 44;
    s_row_h = small ? 16 : 36;
    s_visible_rows = (h - title_h - hint_h) / s_row_h;
    /* A button on the right edge (StickS3) gets its hint turned on end in a
     * strip beside it, clear of the list, unless the board can't spare the
     * RAM to draw it turned. */
    const muse_button_hint_t *talk = &muse_board->talk_hint, *aux = &muse_board->aux_hint;
    bool aux_side = aux->align == LV_ALIGN_RIGHT_MID && !muse_board->flat_menu_hints;
    int strip = aux_side ? lv_font_get_line_height(font) + 2 : 0;

    s_keys = xQueueCreate(8, sizeof(uint8_t));

    s_root = lv_obj_create(parent);
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, w, h);
    muse_theme_set_style_bg_color(s_root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);

    s_title = label(s_root, fine, COLOR_DIM, "MENU");
    lv_obj_set_style_text_letter_space(s_title, lv_obj_get_style_text_font(s_title, 0) == fine ? 1 : 0, 0);
    lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, small ? 3 : 12);

    s_list = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_list);
    lv_obj_set_size(s_list, w - strip, s_visible_rows * s_row_h);
    lv_obj_set_pos(s_list, 0, title_h);
    lv_obj_set_style_pad_hor(s_list, pad, 0);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(s_list, LV_OBJ_FLAG_CLICKABLE);
    for (int i = 0; i < ITEM_COUNT; i++) {
        lv_obj_t *r = lv_obj_create(s_list);
        lv_obj_remove_style_all(r);
        lv_obj_set_size(r, lv_pct(100), s_row_h);
        lv_obj_set_style_pad_hor(r, small ? 3 : 10, 0);
        lv_obj_set_style_radius(r, small ? 3 : 8, 0);
        muse_theme_set_style_bg_color(r, lv_color_hex(COLOR_SELECTED), 0);
        lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        uint32_t color = i == ITEM_POWER || i == ITEM_RESTART ? COLOR_DANGER : COLOR_TEXT;
        lv_obj_align(label(r, font, color, ITEM_NAMES[i]), LV_ALIGN_LEFT_MID, 0, 0);
        s_values[i] = label(r, font, COLOR_ACCENT, "");
        lv_obj_align(s_values[i], LV_ALIGN_RIGHT_MID, 0, 0);
        s_rows[i] = r;
        if (!item_shown(i)) {
            lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN);   /* (a board without a call: no row) */
        }
    }

    /* Down to the hints' rule: a longer page scrolls (page_scroll). */
    s_page_box = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_page_box);
    lv_obj_set_size(s_page_box, w - 4 * pad - strip, h - hint_h - 1 - (title_h + pad));
    lv_obj_set_pos(s_page_box, 2 * pad, title_h + pad);
    lv_obj_set_scrollbar_mode(s_page_box, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(s_page_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_page_box, LV_OBJ_FLAG_HIDDEN);
    s_page = label(s_page_box, fine, COLOR_TEXT, "");
    lv_obj_set_width(s_page, lv_pct(100));
    lv_obj_set_style_text_line_space(s_page, small ? 3 : 8, 0);
    lv_label_set_long_mode(s_page, LV_LABEL_LONG_MODE_WRAP);

    /* The Networks pages: bigger rows than the settings list — a name and
     * what it is, at a size read across a counter — and the password wheel,
     * whose character is as large as the board's fonts allow. Built once,
     * hidden, like the rest of the menu; a board with the settings tile
     * never builds this menu at all (muse_ui.c). */
    const lv_font_t *net_font = muse_lang_montserrat(small ? &lv_font_montserrat_16 : &lv_font_montserrat_20);
    const lv_font_t *net_sub = muse_lang_montserrat(small ? FONT_COMPACT : &lv_font_montserrat_14);
#if LV_FONT_MONTSERRAT_48
    s_font_big = &lv_font_montserrat_48;
#else
    s_font_big = &lv_font_montserrat_28;
#endif
    s_font_mid = small ? &lv_font_montserrat_20 : &lv_font_montserrat_28;
    s_net_row_h = small ? 36 : 48;
    s_net_box_h = h - title_h - hint_h - 1;
    s_net_rows = s_net_box_h / s_net_row_h;
    if (s_net_rows > NET_ROWS_MAX) {
        s_net_rows = NET_ROWS_MAX;
    }
    if (s_net_rows < 1) {
        s_net_rows = 1;
    }
    int net_w = w - strip - 2 * pad;
    s_net_cells = net_w / (small ? 9 : 11);
    if (s_net_cells < 8) {
        s_net_cells = 8;
    }

    s_net_box = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_net_box);
    lv_obj_set_size(s_net_box, net_w, s_net_box_h);
    lv_obj_set_pos(s_net_box, pad, title_h);
    lv_obj_remove_flag(s_net_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_net_box, LV_OBJ_FLAG_HIDDEN);
    for (int r = 0; r < NET_ROWS_MAX; r++) {
        lv_obj_t *row = lv_obj_create(s_net_box);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, net_w, s_net_row_h);
        lv_obj_set_style_radius(row, small ? 4 : 8, 0);
        muse_theme_set_style_bg_color(row, lv_color_hex(COLOR_SELECTED), 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        s_net_name[r] = label(row, net_font, COLOR_TEXT, "");
        lv_obj_set_pos(s_net_name[r], small ? 4 : 10, 1);
        s_net_sub[r] = label(row, net_sub, COLOR_DIM, "");
        lv_obj_set_pos(s_net_sub[r], small ? 4 : 10, small ? 20 : 27);
        s_net_row[r] = row;
    }
    s_net_msg = label(s_net_box, net_font, COLOR_TEXT, "");
    lv_obj_set_width(s_net_msg, net_w);
    lv_obj_set_style_text_line_space(s_net_msg, small ? 3 : 6, 0);
    lv_label_set_long_mode(s_net_msg, LV_LABEL_LONG_MODE_WRAP);

    s_pick_box = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_pick_box);
    lv_obj_set_size(s_pick_box, net_w, s_net_box_h);
    lv_obj_set_pos(s_pick_box, pad, title_h);
    lv_obj_remove_flag(s_pick_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_pick_box, LV_OBJ_FLAG_HIDDEN);
    s_pick_ssid = label(s_pick_box, net_font, COLOR_ACCENT, "");
    lv_obj_set_width(s_pick_ssid, net_w);
    lv_obj_set_style_text_align(s_pick_ssid, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_pick_ssid, LV_LABEL_LONG_MODE_WRAP);
    s_pick_groups = label(s_pick_box, net_sub, COLOR_DIM, "");
    lv_obj_set_width(s_pick_groups, net_w);
    lv_obj_set_style_text_align(s_pick_groups, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_pick_groups, 0, s_net_box_h * 14 / 100);
    s_pick_char = label(s_pick_box, s_font_big, COLOR_TEXT, "");
    lv_obj_set_width(s_pick_char, net_w);
    lv_obj_set_style_text_align(s_pick_char, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_pick_char, 0, s_net_box_h * 24 / 100);
    s_pick_prev = label(s_pick_box, s_font_mid, COLOR_DIM, "");
    lv_obj_set_pos(s_pick_prev, 2, s_net_box_h * 36 / 100);
    s_pick_next = label(s_pick_box, s_font_mid, COLOR_DIM, "");
    lv_obj_align(s_pick_next, LV_ALIGN_TOP_RIGHT, -2, s_net_box_h * 36 / 100);
    s_pick_mask = label(s_pick_box, net_font, COLOR_TEXT, "");
    lv_obj_set_width(s_pick_mask, net_w);
    lv_obj_set_style_text_align(s_pick_mask, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_pick_mask, 0, s_net_box_h * 66 / 100);
    char help[128];
    if (muse_board->keyboard) {
        strlcpy(help, muse_lang_menu("Arrows step, <> group\nEnter adds, Esc done"), sizeof(help));
    } else {
        snprintf(help, sizeof(help), muse_lang_menu("Hold %s: group\nHold %s: done\nBoth at once: show/hide"),
                 muse_board->aux_button ? muse_board->aux_button : "aux",
                 muse_board->talk_button ? muse_board->talk_button : "talk");
    }
    s_pick_help = label(s_pick_box, net_sub, COLOR_DIM, help);
    lv_obj_set_width(s_pick_help, net_w);
    lv_obj_set_style_text_align(s_pick_help, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_pick_help, 0, s_net_box_h * 80 / 100);

    /* Hints sit next to their buttons, where the face shows their icons. */
    lv_obj_t *rule = lv_obj_create(s_root);
    lv_obj_remove_style_all(rule);
    lv_obj_set_size(rule, w, 1);
    muse_theme_set_style_bg_color(rule, lv_color_hex(COLOR_RULE), 0);
    lv_obj_set_style_bg_opa(rule, LV_OPA_COVER, 0);
    lv_obj_align(rule, LV_ALIGN_BOTTOM_MID, 0, -hint_h);
    int select = bar_slot(talk);
    s_hint_down = label(s_root, font, COLOR_TEXT, "");
    if (aux_side) {
        /* Reads downwards, the arrow pointing down; centred on the icon's
         * spot so it stays put as the text changes. */
        s_down_text = "Down " LV_SYMBOL_RIGHT;
        lv_obj_set_style_transform_rotation(s_hint_down, 900, 0);
        lv_obj_set_style_transform_pivot_x(s_hint_down, lv_pct(50), 0);
        lv_obj_set_style_transform_pivot_y(s_hint_down, lv_pct(50), 0);
        lv_obj_align(s_hint_down, LV_ALIGN_CENTER, (w - strip) / 2, aux->y);
    } else {
        s_down_text = muse_board->keyboard ? "Esc Back" : LV_SYMBOL_DOWN " Down";
        int down = aux->align == LV_ALIGN_RIGHT_MID ? -1 : bar_slot(aux);
        /* Two buttons on one side (the ATK-DNESP32S3-BOX's K1 and K0, both
         * top right) put Down one place left of Select. */
        if (down == select) {
            down = select > -1 ? select - 1 : 0;
        }
        align_on_bar(s_hint_down, down, pad);
    }
    s_hint_select = label(s_root, font, COLOR_TEXT, "");
    align_on_bar(s_hint_select, select, pad);
}

bool muse_menu_tick(float now)
{
    if (!s_root) {
        return false;
    }
    s_now = now;
    uint8_t k;
    while (xQueueReceive(s_keys, &k, 0) == pdTRUE) {
        s_last_key = now;
        handle((muse_menu_key_t)k);
    }
    if (s_view == VIEW_CLOSED) {
        return false;
    }
    /* A join or a scan in flight is bounded and answers for itself; typing
     * a password gets longer than picking a setting, and still closes —
     * wiped — rather than holding the panel lit all night. */
    bool busy = s_view == VIEW_NET_JOINING || (s_view == VIEW_NET_PAGE && s_net_page == NP_SCANNING);
    if (!busy && now - s_last_key > (net_view(s_view) ? NET_IDLE_S : IDLE_CLOSE_S)) {
        muse_menu_close();
        return false;
    }
    if (now >= s_next_refresh) {
        s_next_refresh = now + REFRESH_S;
        refresh();
    }
    return true;
}

void muse_menu_close(void)
{
    if (!s_root || s_view == VIEW_CLOSED) {
        return;
    }
    net_wipe();   /* a password never outlives the menu it was typed in */
    s_view = VIEW_CLOSED;
    s_open = false;
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
}
