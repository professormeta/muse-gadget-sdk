/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License"); you may not
 * use this file except in compliance with the License. You may obtain a copy of
 * the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
 * WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied. See the
 * License for the specific language governing permissions and limitations
 * under the License.
 */
#pragma once

/*
 * When Wi-Fi may leave while the gadget sleeps (Glint, StickS3 v4: "ring
 * while asleep").
 *
 * Upstream left Wi-Fi after two minutes in low power, since keeping it
 * associated costs more than the rest of the chip — so nothing could reach
 * a sleeping gadget: no remote app.run, no finder ring, until a button
 * woke it. But the resting state that precedes that nap is already the
 * cheap way to stay reachable, and it needs almost no new machinery: the
 * voice task rests Wi-Fi at MUSE_WIFI_REST, the codecs are off, the
 * display is paused, the CPU light-sleeps at the crystal clock, and the
 * control session polls its socket every 100 ms in power save
 * (noise_control.cpp), which an inbound frame wakes at once. One thing
 * did change with this: REST is min modem sleep now, waking for every
 * DTIM the way phones do, not max modem sleep at ten beacons — upstream
 * only ever rested that way for the two minutes before the nap, and a
 * home router buffering all night for a station waking once a second is
 * exactly the unproven corner a finder must not live in (muse_link.c).
 * The keepalives that hold the session — a tunnel ping after 20 s idle,
 * dead at 65 s of silence; a WebSocket ping every 60 s, dead at 150 s —
 * are all far slower than a DTIM wake, and their traffic also keeps the
 * access point's and any middlebox's idle timers from ever seeing a
 * quiet station. A remote ask therefore lands within a few hundred
 * milliseconds, and wake-on-launch (muse_apps.c) lights the screen from
 * there.
 *
 * So the nap no longer ends a working connection. What it still ends is
 * the drain that buys nothing: low power with NO connection — the gadget
 * in a bag away from every saved network, or an access point it can see
 * but not join — where the keeper's scans and join retries (now looking
 * again within two minutes asleep, muse_glue.c) would run all night. Ten
 * continuous disconnected minutes in low power nap as before; a button or
 * USB power rejoins, also as before. Ten minutes, not two, so an access
 * point rebooting or a brief drop mid-sleep is ridden out by the keeper's
 * own retries instead of stranding the gadget offline until touched.
 *
 * Deliberately no setting and no network list: a finder that quietly
 * stops answering on some networks is a finder that fails exactly when
 * it is looked for. The escapes stay the obvious ones — Wi-Fi off in
 * Settings, or power off. On USB power nothing here ever applied (the
 * display only pauses on battery) and still doesn't. One battery
 * exception arrived with v6, and only in the reserve: the guarded want
 * below lets a gadget at or below 15 % unplugged nap while asleep
 * (muse_power.h) — above the reserve this paragraph stands as written.
 *
 * The bench's ">nap" still leaves Wi-Fi at once, connected or not, so the
 * napping draw can be measured against the reachable one. A voice note
 * recorded offline still vetoes the nap while it waits to go.
 *
 * Pure C, so the host tests run it. Times are the caller's ticks; the
 * unsigned difference rides out a wrap.
 */

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MUSE_WIFI_AWAY_NAP_MS (10 * 60 * 1000)   /* low power, no connection this long: Wi-Fi off until it ends */

typedef struct {
    bool away;            /* in low power with no connection, since away_since */
    uint32_t away_since;
} muse_wifi_nap_t;

/* One look: whether Wi-Fi should be napping now. connected is only read
 * in low power (the caller may pass true otherwise rather than ask the
 * radio); any connection, or leaving low power, starts the away clock
 * over. */
static inline bool muse_wifi_nap_want(muse_wifi_nap_t *s, uint32_t now, uint32_t away_ticks,
                                      bool paused, bool cpu_low, bool connected,
                                      bool notes_waiting, bool nap_now)
{
    if (!cpu_low || connected) {
        s->away = false;
    } else if (!s->away) {
        s->away = true;
        s->away_since = now;
    }
    bool away_long = s->away && now - s->away_since >= away_ticks;
    return paused && !notes_waiting && (nap_now || (cpu_low && away_long));
}

/*
 * The battery reserve guard's version (muse_power.h, v6): with the
 * guard on — unplugged at or below 15 % — a sleeping gadget in low
 * power naps at once, working connection or not, because the reserve
 * is worth more than reachability that spends it. Everything else is
 * the plain policy above, unchanged: the bench's ">nap", a waiting
 * voice note's veto, and every disconnected case behave exactly as
 * before, and with the guard off this is muse_wifi_nap_want itself.
 */
static inline bool muse_wifi_nap_want_guarded(muse_wifi_nap_t *s, uint32_t now, uint32_t away_ticks,
                                              bool paused, bool cpu_low, bool connected,
                                              bool notes_waiting, bool nap_now, bool battery_guard)
{
    if (battery_guard && paused && cpu_low && !notes_waiting) {
        return true;
    }
    return muse_wifi_nap_want(s, now, away_ticks, paused, cpu_low, connected, notes_waiting, nap_now);
}

#ifdef __cplusplus
}
#endif
