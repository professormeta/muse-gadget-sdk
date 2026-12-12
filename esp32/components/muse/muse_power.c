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

/*
 * The shared low-battery state (muse_power.h): one muse_low_batt_t for
 * the gadget, stepped on every battery reading. The 20 % warning is
 * logged here; the 10 % warning is muse_battery_policy's toast, whose
 * once-per-discharge rule this state mirrors, so nothing warns twice.
 * The guard and its saver note are read elsewhere (muse_input.c's
 * Wi-Fi nap, muse_menu.c's Status page).
 */

#include "muse_power.h"

#include "esp_log.h"

static const char *TAG = "muse_power";

static muse_low_batt_t s_low;

void muse_power_note_reading(int pct, bool external)
{
    muse_low_batt_event_t e = muse_low_batt_step(&s_low, pct, external);
    if (e.warn20) {
        ESP_LOGI(TAG, "battery at %d%%: 20%% warning", pct);
    }
    if (e.guard_changed) {
        ESP_LOGI(TAG, "battery saver %s (%d%%)", e.guard_on ? "on: Wi-Fi may nap while asleep" : "off", pct);
    }
}

bool muse_power_guard_on(void)
{
    return s_low.guard_on;
}

bool muse_power_saver_note_take(void)
{
    return muse_low_batt_saver_note_take(&s_low);
}
