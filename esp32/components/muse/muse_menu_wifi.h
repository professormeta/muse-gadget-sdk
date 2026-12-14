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
#pragma once

/*
 * The thinking behind the button menu's Networks pages (muse_menu.c), kept
 * free of LVGL and ESP-IDF so the host tests can run it as it ships
 * (tests/test_muse_menu_wifi.py): the password picker, the lists'
 * stepping and window, a network name cut to fit a row without touching
 * the name itself, and watching a join to its honest end.
 *
 * The picker is a wheel, not a keyboard. Two buttons are all a board
 * without touch may have, so one steps the wheel (a hold moves to the
 * next group of characters) and the other takes the character showing
 * (a hold finishes). Four short groups rather than one wheel of ninety:
 * the furthest character is twenty-five taps away, and a group is a hold
 * away. Pressing both buttons together is the one spare gesture: it
 * shows the password as it is typed, or hides it again, without leaving
 * the wheel or losing a character. Nothing here ever logs, and the
 * buffer is wiped by muse_picker_wipe() on every way out that isn't the
 * join itself.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define MUSE_PICKER_MAX 64      /* MUSE_PASS_MAX; muse_menu.c holds them equal */
#define MUSE_PICKER_MIN 8       /* a WPA passphrase is 8 to 63 characters (64: a hex key) */
#define MUSE_NET_SAVED_MAX 8    /* MUSE_WIFI_SAVED_MAX, likewise */
#define MUSE_NET_SSID_MAX 32    /* MUSE_SSID_MAX, likewise */

/* In stepping order. Digits as a keypad says them; the symbols carry the
 * space last, where a password rarely wants it and a tap past ~ wraps. */
static const char *const MUSE_PICKER_GROUPS[] = {
    "abcdefghijklmnopqrstuvwxyz",
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ",
    "1234567890",
    "!@#$%^&*()-_=+[]{};:'\",.<>/?\\|`~ ",
};
static const char *const MUSE_PICKER_GROUP_NAMES[] = { "abc", "ABC", "123", "#?!" };
#define MUSE_PICKER_GROUP_COUNT 4

typedef struct {
    char buf[MUSE_PICKER_MAX + 1];
    int len;
    int group;
    int idx;            /* the character showing, within its group */
    bool reveal_last;   /* the character just taken, until the UI's moment passes */
    bool show_plain;    /* the whole of it in clear, while typing, where asked */
} muse_picker_t;

/* Wiped so the compiler may not decide the store was dead. */
static inline void muse_picker_wipe(muse_picker_t *p)
{
    volatile char *b = p->buf;
    for (size_t i = 0; i < sizeof(p->buf); i++) {
        b[i] = 0;
    }
    p->len = 0;
    p->reveal_last = false;
    p->show_plain = false;   /* never left showing by an earlier look */
}

static inline void muse_picker_init(muse_picker_t *p)
{
    muse_picker_wipe(p);
    p->group = 0;
    p->idx = 0;
}

static inline int muse_picker_group_len(int group)
{
    return (int)strlen(MUSE_PICKER_GROUPS[group % MUSE_PICKER_GROUP_COUNT]);
}

static inline char muse_picker_char(const muse_picker_t *p)
{
    return MUSE_PICKER_GROUPS[p->group][p->idx];
}

/* A character of the wheel offset from the one showing, wrapping: the
 * neighbours the screen dims either side of it. */
static inline char muse_picker_near(const muse_picker_t *p, int offset)
{
    int n = muse_picker_group_len(p->group);
    return MUSE_PICKER_GROUPS[p->group][((p->idx + offset) % n + n) % n];
}

static inline void muse_picker_step(muse_picker_t *p, int direction)
{
    int n = muse_picker_group_len(p->group);
    p->idx = ((p->idx + (direction < 0 ? -1 : 1)) % n + n) % n;
    p->reveal_last = false;
}

/* The next group (or the one before, for a keyboard's other arrow),
 * at its first character: a hold should land somewhere known. */
static inline void muse_picker_group_step(muse_picker_t *p, int direction)
{
    p->group = ((p->group + (direction < 0 ? -1 : 1)) % MUSE_PICKER_GROUP_COUNT +
                MUSE_PICKER_GROUP_COUNT) % MUSE_PICKER_GROUP_COUNT;
    p->idx = 0;
    p->reveal_last = false;
}

/* Takes the character showing; false when the password is already as
 * long as one may be, so the screen can say so instead of dropping it. */
static inline bool muse_picker_add(muse_picker_t *p)
{
    if (p->len >= MUSE_PICKER_MAX) {
        return false;
    }
    p->buf[p->len++] = muse_picker_char(p);
    p->buf[p->len] = '\0';
    p->reveal_last = true;
    return true;
}

static inline bool muse_picker_backspace(muse_picker_t *p)
{
    if (!p->len) {
        return false;
    }
    p->buf[--p->len] = '\0';   /* the character itself goes, not just the length */
    p->reveal_last = false;
    return true;
}

/*
 * Seeing what you have typed, without leaving the wheel: both buttons
 * together (the chord, below) flips this, and the mask then shows the
 * whole password as it grows, until it is flipped back. Masked at the
 * start — init and every wipe clear it — so a password is only ever in
 * clear while the person is standing there asking to see it.
 */
static inline void muse_picker_toggle_plain(muse_picker_t *p)
{
    p->show_plain = !p->show_plain;
}

/* Long enough to be a Wi-Fi password at all. An empty or short one is
 * refused on the screen, where it can be fixed, rather than saved and
 * failed against the access point twenty seconds later. */
static inline bool muse_picker_joinable(const muse_picker_t *p)
{
    return p->len >= MUSE_PICKER_MIN;
}

/*
 * The password as a row may show it: stars, the character just taken
 * while reveal_last holds, or the whole of it where the person asked to
 * see it. At most cells characters, the end of it kept (that is where
 * the typing is) behind "..." when the start had to go.
 */
static inline void muse_picker_mask(const muse_picker_t *p, char *out, size_t cap, int cells, bool plain)
{
    if (!cap) {
        return;
    }
    char whole[MUSE_PICKER_MAX + 1];
    for (int i = 0; i < p->len; i++) {
        whole[i] = plain || (p->reveal_last && i == p->len - 1) ? p->buf[i] : '*';
    }
    whole[p->len] = '\0';
    if (cells < 4) {
        cells = 4;
    }
    const char *from = whole;
    char cut[MUSE_PICKER_MAX + 4];
    if (p->len > cells) {
        memcpy(cut, "...", 3);
        memcpy(cut + 3, whole + p->len - (cells - 3), (size_t)(cells - 3) + 1);
        from = cut;
    }
    size_t n = strlen(from);
    if (n >= cap) {
        n = cap - 1;
    }
    memcpy(out, from, n);
    out[n] = '\0';
}

/* ---- two buttons at once: the chord ---- */

/*
 * The picker's four gestures (step, group, take, done) use every tap and
 * hold two buttons have, so show/hide is a chord: both buttons pressed
 * together. A second press landing while the first is still down —
 * within a quarter of a second of it, and before either press has
 * become a hold — is the two of them, not a quick one-two: stepping
 * through the wheel and taking a character are press-release-press,
 * which never overlaps, and a press begun after the other has become a
 * hold (a group change, say) is its own, so holding one button and
 * tapping the other still works. Once a chord has fired, both presses
 * are spent — the input layer marks them held, so neither takes its
 * character or its group on the way out — and no second chord lands
 * until both buttons have come up.
 */
#define MUSE_CHORD_WINDOW_US 250000

typedef struct {
    int64_t down_us[2];   /* when each press began, 0 with it up; 0 is aux, 1 is talk */
    bool held[2];         /* that press's hold has already gone */
    bool spent;           /* a chord fired; both must come up before another */
} muse_chord_t;

/* A press beginning. True when it completes a chord. */
static inline bool muse_chord_press(muse_chord_t *c, int btn, int64_t now_us)
{
    btn = btn ? 1 : 0;
    c->down_us[btn] = now_us;
    c->held[btn] = false;
    int other = btn ^ 1;
    if (c->spent || !c->down_us[other] || c->held[other]) {
        return false;
    }
    int64_t gap = now_us - c->down_us[other];
    if (gap < 0 || gap > MUSE_CHORD_WINDOW_US) {
        return false;
    }
    c->spent = true;
    return true;
}

/* A press's hold going: a press after this is its own, never a chord. */
static inline void muse_chord_hold(muse_chord_t *c, int btn)
{
    c->held[btn ? 1 : 0] = true;
}

/* A press ending, chord or not. */
static inline void muse_chord_release(muse_chord_t *c, int btn)
{
    btn = btn ? 1 : 0;
    c->down_us[btn] = 0;
    c->held[btn] = false;
    if (!c->down_us[0] && !c->down_us[1]) {
        c->spent = false;
    }
}

/* ---- the lists ---- */

/* Down or up a list of n, wrapping, as the menu's own list steps. */
static inline int muse_net_step(int sel, int n, int direction)
{
    if (n <= 0) {
        return 0;
    }
    return ((sel + (direction < 0 ? -1 : 1)) % n + n) % n;
}

/* The top row of a window of visible rows that holds sel, moved as
 * little as it must be, so no row is ever cut in half. */
static inline int muse_net_window(int sel, int first, int visible, int n)
{
    if (visible < 1) {
        visible = 1;
    }
    if (sel < first) {
        first = sel;
    } else if (sel >= first + visible) {
        first = sel - visible + 1;
    }
    if (first > n - visible) {
        first = n - visible;
    }
    return first < 0 ? 0 : first;
}

/*
 * Whether another network may be added. Saving a ninth would push the
 * oldest out without a word (op_wifi_set in muse_glue.c moves the new
 * one first and the list holds eight), so the pages ask for a forget
 * first instead. One already saved is never an add: its password is
 * replaced only by forgetting it and joining again, so a mistyped
 * password can never overwrite a working one in place.
 */
static inline bool muse_net_can_add(int saved, bool already_saved)
{
    return !already_saved && saved < MUSE_NET_SAVED_MAX;
}

/* A signal in words, for a row with no room to explain dBm. */
static inline const char *muse_net_signal(int rssi)
{
    return rssi >= -55 ? "strong" : rssi >= -70 ? "good" : "weak";
}

/*
 * A name cut to cells characters for a row, "..." saying it was cut.
 * Counted in UTF-8 characters and cut between them, so an accented name
 * is shortened, never mangled — and only the copy: the network is always
 * joined by its whole name.
 */
static inline void muse_net_trunc(char *out, size_t cap, const char *src, int cells)
{
    if (!cap) {
        return;
    }
    out[0] = '\0';
    if (!src || cells < 4) {
        cells = cells < 4 ? 4 : cells;
        if (!src) {
            return;
        }
    }
    int chars = 0;
    for (const char *s = src; *s; s++) {
        chars += (*s & 0xC0) != 0x80;
    }
    size_t o = 0;
    if (chars <= cells) {
        size_t n = strlen(src);
        if (n >= cap) {
            n = cap - 1;
            while (n && (src[n] & 0xC0) == 0x80) {
                n--;   /* the buffer, not the row, ran out: still between characters */
            }
        }
        memcpy(out, src, n);
        out[n] = '\0';
        return;
    }
    int keep = cells - 3;
    for (const char *s = src; *s && o + 4 < cap; s++) {
        if ((*s & 0xC0) != 0x80 && keep-- <= 0) {
            break;
        }
        out[o++] = *s;
    }
    memcpy(out + o, "...", 4);
}

/* ---- watching a join ---- */

/* muse_wifi_status_t's states, as this file may know them (muse_menu.c
 * holds the two enums equal). */
typedef enum {
    MUSE_NET_OFF,
    MUSE_NET_NO_NETWORK,
    MUSE_NET_CONNECTING,
    MUSE_NET_CONNECTED,
    MUSE_NET_FAILED,
    MUSE_NET_NOT_NEARBY,
} muse_net_state_t;

typedef enum {
    MUSE_JOIN_WAITING,
    MUSE_JOIN_JOINED,
    MUSE_JOIN_FAILED,       /* the keeper tried it and couldn't: a wrong password, usually */
    MUSE_JOIN_TIMED_OUT,    /* no answer in a minute; the keeper may still be trying */
} muse_join_t;

/* The keeper gives a chosen network twenty seconds (CONNECT_TIMEOUT_MS)
 * after a second or so of saving and leaving the old one, and says it
 * failed then; a minute is room for a slow access point and a busy gate
 * without leaving a person watching "Joining" for ever. */
#define MUSE_JOIN_TIMEOUT_MS 60000u

typedef struct {
    char target[MUSE_NET_SSID_MAX + 1];
    bool left;              /* seen off Wi-Fi since the save: the old connection is gone */
    uint32_t started_ms;
} muse_join_watch_t;

static inline void muse_join_watch_start(muse_join_watch_t *w, const char *target, uint32_t now_ms)
{
    size_t n = strlen(target);
    if (n > MUSE_NET_SSID_MAX) {
        n = MUSE_NET_SSID_MAX;
    }
    memcpy(w->target, target, n);
    w->target[n] = '\0';
    w->left = false;
    w->started_ms = now_ms;
}

/*
 * One look at the Wi-Fi status. Saving a network clears the keeper's
 * failure and drops the old connection, so: connected to the target is
 * joined (the target is always new here, so it can't be the connection
 * from before); a failure is this join's, never a stale one; connected
 * to something else only counts once the old connection was seen to go,
 * which is the keeper falling back to a saved network after this one
 * refused it. Why it refused — a wrong password, an access point that
 * won't have it, no address given out — the status does not say, and a
 * network behind a sign-in page joins like any other: the pages say
 * "couldn't join" and no more than they know.
 */
static inline muse_join_t muse_join_watch_poll(muse_join_watch_t *w, muse_net_state_t state,
                                               const char *ssid, uint32_t now_ms)
{
    if (state == MUSE_NET_CONNECTED && ssid && strcmp(ssid, w->target) == 0) {
        return MUSE_JOIN_JOINED;
    }
    if (state != MUSE_NET_CONNECTED) {
        w->left = true;
    }
    if (state == MUSE_NET_FAILED || state == MUSE_NET_NOT_NEARBY || state == MUSE_NET_NO_NETWORK ||
        state == MUSE_NET_OFF || (state == MUSE_NET_CONNECTED && w->left)) {
        return MUSE_JOIN_FAILED;
    }
    return now_ms - w->started_ms >= MUSE_JOIN_TIMEOUT_MS ? MUSE_JOIN_TIMED_OUT : MUSE_JOIN_WAITING;
}
