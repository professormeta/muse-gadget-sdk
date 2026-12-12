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

#include <stdbool.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * The boot splash (Glint, StickS3 v6): a transparent overlay, so the
 * first thing the display shows once it is up is the avatar's face —
 * the same face as the home screen, in its waking pose — while the
 * session comes up behind it. The splash adds only a semi-opaque
 * caption band along the bottom of the screen.
 *
 * Two variants, picked from the power reading at build time
 * (muse_power_charging_screen):
 *   - waking: the face, with "WAKING UP" in the band;
 *   - charging: the face, with a big percentage over "CHARGING" in
 *     the band, for a boot on USB power with the battery under 20 %.
 *     Its percentage updates on every tick while it shows.
 *
 * Honest limits: there is no pre-boot charging screen here. Code
 * cannot draw before the display is up, and a board with charge dark
 * (muse_charge_dark.h) holds a low cell dark — display off — before
 * the UI ever starts, by design. This splash is what a boot that does
 * reach the UI shows: charge dark off or absent, a cell that fell
 * below 20 % after boot on the way here, or a plug-in the person is
 * watching. It adds no delay: built in muse_ui_start() right after the
 * face, dismissed by muse_splash_tick() the moment the mode leaves
 * MUSE_MODE_BOOT (the session is ready, or has given up to idle), or
 * at once by a button press through muse_splash_dismiss().
 */

/* LVGL task only, like the rest of the UI's builders. */
void muse_splash_build(lv_obj_t *parent, int w, int h);
/* Every frame (muse_ui.c's frame tick): updates a charging splash's
 * percentage and dismisses the splash when it should go. True while
 * the splash is still on show. */
bool muse_splash_tick(void);
bool muse_splash_active(void);
/* A button press (any task; takes effect on the next frame tick). */
void muse_splash_dismiss(void);

#ifdef __cplusplus
}
#endif
