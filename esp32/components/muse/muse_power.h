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
 * Low battery, the second layer (Glint, StickS3 v6).
 *
 * muse_battery_policy.h already owns the first layer: the icon at
 * 15 %, the "Battery low" toast at 10 % and the clean shutdown at the
 * board's voltage. This header owns what v6 adds on top of it, as pure
 * logic in the same style so the host tests run it as it ships
 * (tests/test_muse_power.py):
 *
 *   - Warnings at 20 % and 10 %, each at most once per threshold per
 *     charge cycle. A warning re-arms only when charging is seen, or
 *     when the percentage climbs back above its threshold plus five —
 *     a gauge wobbling by a percent or two under load must not be able
 *     to warn twice, and a brief top-up that never really charged must
 *     not either.
 *   - A 15 % reserve guard with hysteresis. While unplugged, at or
 *     below 15 % the guard turns ON: the gadget is living on its
 *     reserve, so a sleeping gadget may let Wi-Fi nap even with a
 *     working connection (muse_wifi_nap.h's guarded want), trading
 *     reachability for the hours the reserve buys. The guard turns OFF
 *     when charging is seen, or when the percentage recovers to 20 %
 *     — five points of hysteresis, so it cannot flap at the boundary.
 *     This deliberately revisits v4's "no battery cutoff" for the
 *     reserve only: above 15 % a finder still never stops answering,
 *     and the guard never powers anything off, never blocks a wake,
 *     and never applies on USB power.
 *   - One "battery saver" note per guard episode: set when the guard
 *     turns on, taken (read once, then gone) by whoever shows it after
 *     a wake — the menu's Status page (muse_menu.c).
 *
 * pct is -1 when there is no battery or no reading: nothing changes.
 * external is USB power or charging — either one ends a discharge.
 */

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MUSE_POWER_WARN20_PCT 20
#define MUSE_POWER_WARN10_PCT 10
#define MUSE_POWER_GUARD_ON_PCT 15    /* at or below, unplugged: the guard turns on */
#define MUSE_POWER_GUARD_OFF_PCT 20   /* at or above: the guard turns off again */
#define MUSE_POWER_REARM_PCT 5        /* a warning re-arms this far above its threshold */

typedef struct {
    bool warned20;        /* the 20 % warning was given this charge cycle */
    bool warned10;        /* the 10 % warning was given this charge cycle */
    bool guard_on;        /* living on the reserve: Wi-Fi may nap connected */
    bool saver_note;      /* a guard episode no one has shown the note for yet */
} muse_low_batt_t;

typedef struct {
    bool warn20;          /* give the 20 % warning now (once) */
    bool warn10;          /* give the 10 % warning now (once) */
    bool guard_on;        /* the guard after this reading */
    bool guard_changed;   /* the guard turned on or off with this reading */
} muse_low_batt_event_t;

/* One reading. Returns what this reading asks for; the state remembers
 * the rest. */
static inline muse_low_batt_event_t muse_low_batt_step(muse_low_batt_t *s, int pct, bool external)
{
    muse_low_batt_event_t e = { false, false, s->guard_on, false };
    if (pct < 0) {
        return e;   /* no battery, no reading: nothing is low, nothing changes */
    }
    if (external) {
        /* Charging seen: a new charge cycle. Both warnings re-arm and
         * the guard is off — USB power was never the guard's business. */
        s->warned20 = s->warned10 = false;
        if (s->guard_on) {
            s->guard_on = false;
            e.guard_changed = true;
        }
        e.guard_on = s->guard_on;
        return e;
    }
    if (pct > MUSE_POWER_WARN20_PCT + MUSE_POWER_REARM_PCT) {
        s->warned20 = false;
    }
    if (pct > MUSE_POWER_WARN10_PCT + MUSE_POWER_REARM_PCT) {
        s->warned10 = false;
    }
    if (pct <= MUSE_POWER_WARN20_PCT && !s->warned20) {
        s->warned20 = true;
        e.warn20 = true;
    }
    if (pct <= MUSE_POWER_WARN10_PCT && !s->warned10) {
        s->warned10 = true;
        e.warn10 = true;
    }
    if (!s->guard_on && pct <= MUSE_POWER_GUARD_ON_PCT) {
        s->guard_on = true;
        s->saver_note = true;   /* shown once, after the next wake */
        e.guard_changed = true;
    } else if (s->guard_on && pct >= MUSE_POWER_GUARD_OFF_PCT) {
        s->guard_on = false;
        e.guard_changed = true;
    }
    e.guard_on = s->guard_on;
    return e;
}

/* The boot charging screen's condition (muse_splash.c): on USB power
 * with a battery under the 20 % warning. A board with charge dark
 * (muse_charge_dark.h) holds a low cell dark before the UI ever starts,
 * so this is for the boots that do reach the UI that low — charge dark
 * off or absent, or a cell that fell after boot. */
static inline bool muse_power_charging_screen(int pct, bool external)
{
    return external && pct >= 0 && pct < MUSE_POWER_WARN20_PCT;
}

/* Takes the saver note: true once per guard episode, then false until
 * the guard next turns on. */
static inline bool muse_low_batt_saver_note_take(muse_low_batt_t *s)
{
    bool note = s->saver_note;
    s->saver_note = false;
    return note;
}

/*
 * The shared state (muse_power.c): stepped from muse_battery.c on every
 * battery reading, read by the input task's Wi-Fi nap and by the menu's
 * Status page. Boards without a battery simply never step it.
 */
void muse_power_note_reading(int pct, bool external);
bool muse_power_guard_on(void);
bool muse_power_saver_note_take(void);

#ifdef __cplusplus
}
#endif
