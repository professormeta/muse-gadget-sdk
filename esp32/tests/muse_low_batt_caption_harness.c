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

/* Drives muse_home.c's low-battery caption (extracted into
 * low_batt_caption_extract.h by test_muse_low_battery_caption.py)
 * against a fake muse_state with the real one's caption semantics.
 * One command a line:
 *   n <level>   muse_ui_notify_low_battery(10, level): the battery policy's word
 *   f <text>    a foreign caption, set as a voice reply sets it
 *   c           prints caption=[<text>]: the line as it stands, a forced read */
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "low_batt_caption_extract.h"

/* The fake muse_state's caption: muse_state.c's plain-caption semantics
 * (stored whole; the version moves only when the text changes), minus
 * hints and the language pass — neither is in play for the strings
 * driven here. */
static char s_caption[MUSE_CAPTION_MAX];
static uint32_t s_caption_version;

void muse_state_set_caption(const char *fmt, ...)
{
    char buf[sizeof(s_caption)];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (strcmp(buf, s_caption) != 0) {
        size_t n = strlen(buf);
        if (n >= sizeof(s_caption)) {
            n = sizeof(s_caption) - 1;
        }
        memcpy(s_caption, buf, n);
        s_caption[n] = '\0';
        s_caption_version++;
    }
}

bool muse_state_caption(char *out, size_t out_len, uint32_t *version)
{
    if (*version == s_caption_version) {
        return false;
    }
    size_t n = strlen(s_caption);
    if (n >= out_len) {
        n = out_len - 1;
    }
    memcpy(out, s_caption, n);
    out[n] = '\0';
    *version = s_caption_version;
    return true;
}

int main(void)
{
    char line[512];
    while (fgets(line, sizeof(line), stdin)) {
        if (line[0] == 'n' && line[1] == ' ') {
            muse_ui_notify_low_battery(10, (muse_battery_level_t)atoi(line + 2));
        } else if (line[0] == 'f' && line[1] == ' ') {
            char *text = line + 2;
            text[strcspn(text, "\n")] = '\0';
            muse_state_set_caption("%s", text);
        } else if (line[0] == 'c') {
            char cur[MUSE_CAPTION_MAX];
            uint32_t v = UINT32_MAX;   /* a forced read */
            muse_state_caption(cur, sizeof(cur), &v);
            printf("caption=[%s]\n", cur);
        }
    }
    return 0;
}
