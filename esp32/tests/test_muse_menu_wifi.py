# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

"""The button menu's Networks pages, the thinking half
(components/muse/muse_menu_wifi.h): a two-button password picker (one
button steps a wheel of four character groups, a hold changes group, the
other takes the character, both together show or hide what has been
typed), the lists' stepping and window, a network name cut to a row
without mangling it, eight saved networks and no silent ninth, and
watching a join to joined, failed or timed out — a stale connection
never counted, a fall-back to a saved network read as the failure it
is. The passwords here are made up for the tests."""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from host_sanitizers import sanitizer_flags

ROOT = Path(__file__).resolve().parents[1]
MUSE = ROOT / "components" / "muse"

HARNESS = r"""
#include <stdio.h>
#include <string.h>
#include "muse_menu_wifi.h"

static int bad;

/* Types a password the way the buttons do: holds to its group, taps to
 * the character, takes it. Nothing reaches the buffer any other way. */
static void type(muse_picker_t *p, const char *want)
{
    for (const char *c = want; *c; c++) {
        int guard = 0;
        while (!strchr(MUSE_PICKER_GROUPS[p->group], *c) && guard++ < 8) {
            muse_picker_group_step(p, 1);
        }
        guard = 0;
        while (muse_picker_char(p) != *c && guard++ < 64) {
            muse_picker_step(p, 1);
        }
        bad += muse_picker_char(p) != *c;
        bad += !muse_picker_add(p);
    }
}

static int groups(void)
{
    muse_picker_t p;
    muse_picker_init(&p);
    bad += muse_picker_char(&p) != 'a' || p.len != 0;
    /* A hold lands at the first character of the next group, in order,
     * and wraps: abc, ABC, 123, symbols, abc again. */
    const char first[] = { 'A', '1', '!', 'a' };
    for (int i = 0; i < 4; i++) {
        muse_picker_step(&p, 1);
        muse_picker_step(&p, 1);          /* wherever the wheel was */
        muse_picker_group_step(&p, 1);
        bad += muse_picker_char(&p) != first[i];
    }
    muse_picker_group_step(&p, -1);       /* a keyboard's other arrow */
    bad += muse_picker_char(&p) != '!';
    /* Every character a WPA password may hold is on some wheel, once:
     * printable ASCII, the space included, nothing twice. */
    int seen[128] = { 0 };
    for (int g = 0; g < MUSE_PICKER_GROUP_COUNT; g++) {
        for (const char *c = MUSE_PICKER_GROUPS[g]; *c; c++) {
            seen[(unsigned char)*c]++;
        }
    }
    for (int c = 32; c < 127; c++) {
        bad += seen[c] != 1;
    }
    return bad;
}

static int wraparound(void)
{
    muse_picker_t p;
    muse_picker_init(&p);
    bad += muse_picker_near(&p, -1) != 'z' || muse_picker_near(&p, 1) != 'b';
    muse_picker_step(&p, -1);
    bad += muse_picker_char(&p) != 'z';
    muse_picker_step(&p, 1);
    bad += muse_picker_char(&p) != 'a';
    for (int i = 0; i < 26; i++) {
        muse_picker_step(&p, 1);          /* the whole wheel is itself again */
    }
    bad += muse_picker_char(&p) != 'a';
    muse_picker_group_step(&p, 1);
    muse_picker_group_step(&p, 1);
    muse_picker_step(&p, -1);
    bad += muse_picker_char(&p) != '0' || muse_picker_near(&p, 1) != '1';
    return bad;
}

static int typing(void)
{
    muse_picker_t p;
    muse_picker_init(&p);
    type(&p, "Fox-2026! den");            /* every group, a space included */
    bad += strcmp(p.buf, "Fox-2026! den") != 0 || p.len != 13;
    bad += !muse_picker_joinable(&p);
    /* The wheel stays on the character taken, so a double letter is two
     * presses of the same button. */
    muse_picker_init(&p);
    type(&p, "ee");
    bad += strcmp(p.buf, "ee") != 0;
    return bad;
}

static int backspace(void)
{
    muse_picker_t p;
    muse_picker_init(&p);
    bad += muse_picker_backspace(&p);     /* nothing to take back */
    type(&p, "abcX");
    bad += !muse_picker_backspace(&p);
    bad += strcmp(p.buf, "abc") != 0 || p.buf[3] != '\0';   /* the X itself is gone */
    bad += p.reveal_last;                 /* and nothing of it shows */
    while (muse_picker_backspace(&p)) {
    }
    bad += p.len != 0 || p.buf[0] != '\0';
    return bad;
}

static int lengths(void)
{
    muse_picker_t p;
    muse_picker_init(&p);
    bad += muse_picker_joinable(&p);      /* empty joins nothing */
    type(&p, "short7!");
    bad += muse_picker_joinable(&p);      /* seven: no WPA password is */
    type(&p, "8");
    bad += !muse_picker_joinable(&p);
    while (p.len < MUSE_PICKER_MAX) {
        bad += !muse_picker_add(&p);
    }
    bad += p.len != 64 || muse_picker_add(&p);   /* full says so, drops nothing */
    bad += p.len != 64 || p.buf[64] != '\0';
    return bad;
}

static int wipe(void)
{
    muse_picker_t p;
    muse_picker_init(&p);
    type(&p, "Fox-2026! den");
    muse_picker_wipe(&p);                 /* cancel, a closed menu, a join done */
    bad += p.len != 0 || p.reveal_last;
    for (size_t i = 0; i < sizeof(p.buf); i++) {
        bad += p.buf[i] != 0;             /* no tail of it anywhere in the buffer */
    }
    return bad;
}

static int mask(void)
{
    muse_picker_t p;
    char out[80];
    muse_picker_init(&p);
    muse_picker_mask(&p, out, sizeof(out), 16, false);
    bad += out[0] != '\0';
    type(&p, "Fox-2026");
    muse_picker_mask(&p, out, sizeof(out), 16, false);
    bad += strcmp(out, "*******6") != 0;  /* the one just taken, for its moment */
    muse_picker_step(&p, 1);              /* stepping on hides it */
    muse_picker_mask(&p, out, sizeof(out), 16, false);
    bad += strcmp(out, "********") != 0;
    muse_picker_mask(&p, out, sizeof(out), 16, true);   /* asked to see it */
    bad += strcmp(out, "Fox-2026") != 0;
    type(&p, "morelettershere");          /* longer than the row: the end is kept */
    muse_picker_step(&p, 1);
    muse_picker_mask(&p, out, sizeof(out), 10, false);
    bad += strcmp(out, "...*******") != 0;
    muse_picker_mask(&p, out, sizeof(out), 10, true);
    bad += strcmp(out, "...rshere") != 0 && strcmp(out, "...ershere") != 0;
    bad += strlen(out) != 10;
    return bad;
}

static int plain(void)
{
    muse_picker_t p;
    char out[80];
    muse_picker_init(&p);
    bad += p.show_plain;                  /* masked as it starts */
    type(&p, "Fox-2026");
    muse_picker_toggle_plain(&p);         /* both buttons together: see it */
    bad += !p.show_plain;
    muse_picker_mask(&p, out, sizeof(out), 16, p.show_plain);
    bad += strcmp(out, "Fox-2026") != 0;
    type(&p, "!");                        /* and it grows in clear as you type */
    muse_picker_mask(&p, out, sizeof(out), 16, p.show_plain);
    bad += strcmp(out, "Fox-2026!") != 0;
    muse_picker_toggle_plain(&p);         /* and hides again, nothing lost */
    bad += p.show_plain || strcmp(p.buf, "Fox-2026!") != 0 || p.len != 9;
    muse_picker_mask(&p, out, sizeof(out), 16, p.show_plain);
    bad += strcmp(out, "********!") != 0;
    muse_picker_toggle_plain(&p);
    muse_picker_wipe(&p);                 /* a wipe never leaves it showing */
    bad += p.show_plain;
    muse_picker_init(&p);
    bad += p.show_plain;                  /* nor does a fresh start */
    return bad;
}

static int chord(void)
{
    muse_chord_t c = { 0 };
    /* One button alone is never a chord, however long it is held. */
    bad += muse_chord_press(&c, 0, 1000000);
    muse_chord_hold(&c, 0);
    bad += muse_chord_press(&c, 1, 2000000);   /* the other, long after: its own */
    muse_chord_release(&c, 1);
    muse_chord_release(&c, 0);
    /* Both together: the second landing within the window, neither held. */
    bad += muse_chord_press(&c, 0, 3000000);
    bad += !muse_chord_press(&c, 1, 3100000);
    /* Spent until both are up: no second chord from the same overlap. */
    muse_chord_release(&c, 1);
    bad += muse_chord_press(&c, 1, 3150000);
    muse_chord_release(&c, 1);
    muse_chord_release(&c, 0);
    /* Together the other way round chords too. */
    bad += muse_chord_press(&c, 1, 4000000);
    bad += !muse_chord_press(&c, 0, 4249999);
    muse_chord_release(&c, 0);
    muse_chord_release(&c, 1);
    /* Just past the window is a quick one-two, not a chord: stepping and
     * taking a character stay press-release-press, which never overlaps,
     * and this is the overlap that came too late to be together. */
    bad += muse_chord_press(&c, 0, 5000000);
    bad += muse_chord_press(&c, 1, 5000000 + MUSE_CHORD_WINDOW_US + 1);
    muse_chord_release(&c, 0);
    muse_chord_release(&c, 1);
    /* Holding one and tapping the other is no chord either. */
    bad += muse_chord_press(&c, 0, 6000000);
    muse_chord_hold(&c, 0);
    bad += muse_chord_press(&c, 1, 6100000);
    muse_chord_release(&c, 1);
    muse_chord_release(&c, 0);
    /* And after all that, a clean chord still lands. */
    bad += muse_chord_press(&c, 0, 7000000);
    bad += !muse_chord_press(&c, 1, 7000100);
    muse_chord_release(&c, 0);
    muse_chord_release(&c, 1);
    return bad;
}

static int lists(void)
{
    bad += muse_net_step(0, 5, 1) != 1 || muse_net_step(4, 5, 1) != 0;
    bad += muse_net_step(0, 5, -1) != 4 || muse_net_step(0, 1, 1) != 0;
    bad += muse_net_step(0, 0, 1) != 0;
    /* The window moves as little as it must, and never past either end. */
    bad += muse_net_window(0, 0, 5, 12) != 0;
    bad += muse_net_window(4, 0, 5, 12) != 0;
    bad += muse_net_window(5, 0, 5, 12) != 1;
    bad += muse_net_window(11, 1, 5, 12) != 7;
    bad += muse_net_window(0, 7, 5, 12) != 0;    /* wrapped to the top */
    bad += muse_net_window(11, 0, 5, 12) != 7;   /* wrapped to the bottom */
    bad += muse_net_window(2, 0, 5, 3) != 0;     /* a list shorter than its window */
    bad += muse_net_window(2, 2, 5, 3) != 0;
    return bad;
}

static int full(void)
{
    bad += !muse_net_can_add(0, false) || !muse_net_can_add(7, false);
    bad += muse_net_can_add(8, false);    /* a ninth would push the oldest out, unsaid */
    bad += muse_net_can_add(9, false);
    bad += muse_net_can_add(2, true);     /* saved already: forget it first, never overwrite */
    bad += strcmp(muse_net_signal(-40), "strong") != 0;
    bad += strcmp(muse_net_signal(-55), "strong") != 0;
    bad += strcmp(muse_net_signal(-56), "good") != 0;
    bad += strcmp(muse_net_signal(-70), "good") != 0;
    bad += strcmp(muse_net_signal(-71), "weak") != 0;
    return bad;
}

static int trunc_case(void)
{
    char out[64];
    muse_net_trunc(out, sizeof(out), "strawberry", 13);
    bad += strcmp(out, "strawberry") != 0;
    muse_net_trunc(out, sizeof(out), "a-very-long-network-name-indeed", 13);
    bad += strcmp(out, "a-very-lon...") != 0 || strlen(out) != 13;
    /* Accents count once and are never cut in half. */
    muse_net_trunc(out, sizeof(out), "caf\xc3\xa9-montr\xc3\xa9" "al-wifi", 10);
    bad += strcmp(out, "caf\xc3\xa9-mo...") != 0;
    muse_net_trunc(out, sizeof(out), "caf\xc3\xa9", 4);
    bad += strcmp(out, "caf\xc3\xa9") != 0;
    /* The name itself is untouched, whatever the row showed. */
    char ssid[] = "a-very-long-network-name-indeed";
    muse_net_trunc(out, sizeof(out), ssid, 8);
    bad += strcmp(ssid, "a-very-long-network-name-indeed") != 0;
    char tiny[6];
    muse_net_trunc(tiny, sizeof(tiny), "caf\xc3\xa9-montr\xc3\xa9" "al", 13);
    bad += strlen(tiny) >= sizeof(tiny);
    return bad;
}

static int join_joined(void)
{
    muse_join_watch_t w;
    muse_join_watch_start(&w, "hotspot", 1000);
    /* Still on the old network while the keeper saves: not a failure. */
    bad += muse_join_watch_poll(&w, MUSE_NET_CONNECTED, "home", 1200) != MUSE_JOIN_WAITING;
    bad += muse_join_watch_poll(&w, MUSE_NET_CONNECTING, "hotspot", 2000) != MUSE_JOIN_WAITING;
    bad += muse_join_watch_poll(&w, MUSE_NET_CONNECTED, "hotspot", 6000) != MUSE_JOIN_JOINED;
    /* From nothing saved, straight there. */
    muse_join_watch_start(&w, "cafe", 0);
    bad += muse_join_watch_poll(&w, MUSE_NET_CONNECTING, "cafe", 500) != MUSE_JOIN_WAITING;
    bad += muse_join_watch_poll(&w, MUSE_NET_CONNECTED, "cafe", 3000) != MUSE_JOIN_JOINED;
    return bad;
}

static int join_failed(void)
{
    muse_join_watch_t w;
    muse_join_watch_start(&w, "hotspot", 0);
    bad += muse_join_watch_poll(&w, MUSE_NET_CONNECTED, "home", 500) != MUSE_JOIN_WAITING;
    bad += muse_join_watch_poll(&w, MUSE_NET_CONNECTING, "hotspot", 1500) != MUSE_JOIN_WAITING;
    /* The keeper tried the chosen one for its twenty seconds and said so:
     * this join's failure, the save having cleared any older one. */
    bad += muse_join_watch_poll(&w, MUSE_NET_FAILED, "hotspot", 22000) != MUSE_JOIN_FAILED;
    /* Or its retry landed back on a saved network before a look caught
     * the failure: connected elsewhere, the old connection seen to go. */
    muse_join_watch_start(&w, "hotspot", 0);
    bad += muse_join_watch_poll(&w, MUSE_NET_CONNECTING, "hotspot", 1500) != MUSE_JOIN_WAITING;
    bad += muse_join_watch_poll(&w, MUSE_NET_CONNECTED, "home", 30000) != MUSE_JOIN_FAILED;
    /* Nothing nearby any more, or Wi-Fi turned off under it. */
    muse_join_watch_start(&w, "gone", 0);
    bad += muse_join_watch_poll(&w, MUSE_NET_NOT_NEARBY, "gone", 25000) != MUSE_JOIN_FAILED;
    muse_join_watch_start(&w, "gone", 0);
    bad += muse_join_watch_poll(&w, MUSE_NET_OFF, "", 2000) != MUSE_JOIN_FAILED;
    return bad;
}

static int join_timeout(void)
{
    muse_join_watch_t w;
    muse_join_watch_start(&w, "slow", 10000);
    bad += muse_join_watch_poll(&w, MUSE_NET_CONNECTING, "slow", 10000 + 59999) != MUSE_JOIN_WAITING;
    bad += muse_join_watch_poll(&w, MUSE_NET_CONNECTING, "slow", 10000 + 60000) != MUSE_JOIN_TIMED_OUT;
    /* The clock wrapping mid-join neither ends it early nor never. */
    muse_join_watch_start(&w, "slow", 0xFFFFF000u);
    bad += muse_join_watch_poll(&w, MUSE_NET_CONNECTING, "slow", 0xFFFFF000u + 30000) != MUSE_JOIN_WAITING;
    bad += muse_join_watch_poll(&w, MUSE_NET_CONNECTING, "slow", 0xFFFFF000u + 60000) != MUSE_JOIN_TIMED_OUT;
    /* A join that lands at the last moment is joined, not timed out. */
    muse_join_watch_start(&w, "slow", 0);
    bad += muse_join_watch_poll(&w, MUSE_NET_CONNECTED, "slow", 60000) != MUSE_JOIN_JOINED;
    return bad;
}

int main(int argc, char **argv)
{
    static const struct { const char *name; int (*run)(void); } cases[] = {
        { "groups", groups }, { "wraparound", wraparound }, { "typing", typing },
        { "backspace", backspace }, { "lengths", lengths }, { "wipe", wipe },
        { "mask", mask }, { "plain", plain }, { "chord", chord },
        { "lists", lists }, { "full", full }, { "trunc", trunc_case },
        { "join_joined", join_joined }, { "join_failed", join_failed },
        { "join_timeout", join_timeout },
    };
    if (argc < 2) {
        return 2;
    }
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        if (!strcmp(argv[1], cases[i].name)) {
            int n = cases[i].run();
            printf("%s %d\n", argv[1], n);
            return n != 0;
        }
    }
    return 2;
}
"""


class MenuWifi(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.dir = tempfile.TemporaryDirectory()
        src, cls.exe = Path(cls.dir.name, "h.c"), Path(cls.dir.name, "h")
        src.write_text(HARNESS)
        r = subprocess.run(
            [os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
             *sanitizer_flags(), "-I", str(MUSE), str(src), "-o", str(cls.exe)],
            capture_output=True, text=True)
        if r.returncode != 0:
            raise AssertionError(r.stdout + r.stderr)

    @classmethod
    def tearDownClass(cls) -> None:
        cls.dir.cleanup()

    def case(self, name: str) -> None:
        r = subprocess.run([str(self.exe), name], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_groups_and_every_character_once(self) -> None:
        self.case("groups")

    def test_wheel_wraparound_and_neighbours(self) -> None:
        self.case("wraparound")

    def test_typing_across_groups(self) -> None:
        self.case("typing")

    def test_backspace_takes_the_character_itself(self) -> None:
        self.case("backspace")

    def test_empty_short_and_full_passwords(self) -> None:
        self.case("lengths")

    def test_wipe_leaves_no_tail(self) -> None:
        self.case("wipe")

    def test_mask_stars_last_character_and_plain(self) -> None:
        self.case("mask")

    def test_show_plain_while_typing(self) -> None:
        self.case("plain")

    def test_chord_both_buttons_together(self) -> None:
        self.case("chord")

    def test_list_stepping_and_window(self) -> None:
        self.case("lists")

    def test_eight_saved_and_already_saved(self) -> None:
        self.case("full")

    def test_name_cut_between_characters(self) -> None:
        self.case("trunc")

    def test_join_joined(self) -> None:
        self.case("join_joined")

    def test_join_failed_and_fall_back(self) -> None:
        self.case("join_failed")

    def test_join_timeout_and_clock_wrap(self) -> None:
        self.case("join_timeout")


if __name__ == "__main__":
    unittest.main()
