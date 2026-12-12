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

/* The boot splash (muse_splash.h). A full-screen black panel over the
 * face with two big labels; nothing is allocated per frame, and the
 * charging percentage is rewritten only when it changes. */

#include "muse_splash.h"

#include <stdatomic.h>
#include <stdio.h>

#include "muse_board.h"
#include "muse_lang.h"
#include "muse_power.h"
#include "muse_state.h"
#include "muse_theme_lvgl.h"

static lv_obj_t *s_root;
static lv_obj_t *s_big;      /* "MUSE", or the charging percentage */
static lv_obj_t *s_small;    /* "WAKING UP", or "CHARGING" */
static bool s_charging;
static int s_shown_pct = -2;
static atomic_bool s_dismissed;

static lv_obj_t *big_label(lv_obj_t *parent, const lv_font_t *font, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    muse_theme_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(l, text);
    return l;
}

void muse_splash_build(lv_obj_t *parent, int w, int h)
{
    muse_power_t p = muse_state_power();
    if (p.battery_pct < 0 && muse_board->read_power) {
        /* The UI starts before the input task's first reading
         * (muse_app.c), so at boot the state may know nothing yet:
         * ask the board directly, once, for the variant decision. */
        muse_power_t direct = { .battery_pct = -1 };
        if (muse_board->read_power(&direct) == ESP_OK) {
            p = direct;
        }
    }
    s_charging = muse_power_charging_screen(p.battery_pct, p.usb || p.charging);
    s_shown_pct = -2;
    atomic_store(&s_dismissed, false);

    s_root = lv_obj_create(parent);
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, w, h);
    lv_obj_set_pos(s_root, 0, 0);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);
    muse_theme_set_style_bg_color(s_root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);

    /* Big type where the fonts allow it: Montserrat 28 is in every Muse
     * build (devices/sdkconfig.muse); a smaller panel falls back to 20. */
    const lv_font_t *big = w >= 120 && h >= 160 ? &lv_font_montserrat_28 : &lv_font_montserrat_20;
    char pct[8];
    const char *big_text = "MUSE";
    if (s_charging) {
        snprintf(pct, sizeof(pct), "%d%%", p.battery_pct);
        s_shown_pct = p.battery_pct;
        big_text = pct;
    }
    s_big = big_label(s_root, big, big_text);
    lv_obj_align(s_big, LV_ALIGN_CENTER, 0, -18);
    s_small = big_label(s_root, &lv_font_montserrat_20, muse_lang_menu(s_charging ? "CHARGING" : "WAKING UP"));
    lv_obj_align(s_small, LV_ALIGN_CENTER, 0, 18);
    lv_obj_move_foreground(s_root);
}

bool muse_splash_active(void)
{
    return s_root != NULL;
}

void muse_splash_dismiss(void)
{
    atomic_store(&s_dismissed, true);
}

bool muse_splash_tick(void)
{
    if (!s_root) {
        return false;
    }
    if (s_charging) {
        muse_power_t p = muse_state_power();
        if (p.battery_pct >= 0 && p.battery_pct != s_shown_pct) {
            char pct[16];
            snprintf(pct, sizeof(pct), "%d%%", p.battery_pct);
            lv_label_set_text(s_big, pct);
            s_shown_pct = p.battery_pct;
        }
    }
    /* Ready is the mode leaving BOOT: the session is up (or idle after
     * giving up), so the face behind the splash is the honest screen.
     * A press dismisses either variant at once. */
    if (atomic_load(&s_dismissed) || muse_state_mode(NULL) != MUSE_MODE_BOOT) {
        lv_obj_delete(s_root);
        s_root = s_big = s_small = NULL;
        return false;
    }
    return true;
}
