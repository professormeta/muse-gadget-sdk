# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# Licensed under the Apache License, Version 2.0 (the "License"); you may not
# use this file except in compliance with the License. You may obtain a copy of
# the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
# WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied. See the
# License for the specific language governing permissions and limitations
# under the License.

"""Asleep but reachable (components/muse/muse_wifi_nap.h, StickS3 v4): a
working Wi-Fi connection never naps, however long the gadget sleeps in low
power, so a remote app.run can still land and wake it. Only low power with
no connection at all naps, after ten continuous minutes (the keeper's scans
and retries buying nothing), and any connection or leaving low power starts
that clock over. The bench's ">nap" still leaves Wi-Fi at once, and a voice
note waiting to go still vetoes the nap. The guarded want (v6) is in
tests/test_muse_power.py's companion cases here: under the battery
reserve guard a sleeping gadget naps at once, connected or not."""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MUSE = ROOT / "components" / "muse"


class WifiNap(unittest.TestCase):
    def test_reachable_asleep_and_what_still_naps(self) -> None:
        harness = r"""
#include <stdio.h>
#include "muse_wifi_nap.h"
#define MIN 60000u            /* ticks are the caller's; here, milliseconds */
#define AWAY ((uint32_t)MUSE_WIFI_AWAY_NAP_MS)
/* paused, cpu_low, connected, notes_waiting, nap_now */
static bool want(muse_wifi_nap_t *s, uint32_t now, bool p, bool low, bool c, bool n, bool bench)
{
    return muse_wifi_nap_want(s, now, AWAY, p, low, c, n, bench);
}
int main(void)
{
    int bad = 0;
    bad += AWAY != 10 * MIN;
    muse_wifi_nap_t s = { 0 };
    /* Connected in low power: never naps — not at upstream's two minutes,
     * not overnight. */
    bad += want(&s, 0, true, true, true, false, false);
    bad += want(&s, 2 * MIN, true, true, true, false, false);
    bad += want(&s, 12 * 60 * MIN, true, true, true, false, false);
    /* The access point drops mid-sleep: the keeper gets ten minutes of
     * retries before the nap, and the nap lands on the minute. */
    uint32_t drop = 13 * 60 * MIN;
    bad += want(&s, drop, true, true, false, false, false);
    bad += want(&s, drop + AWAY - 1, true, true, false, false, false);
    bad += !want(&s, drop + AWAY, true, true, false, false, false);
    /* A connection back (or the screen waking) ends it and starts over. */
    bad += want(&s, drop + AWAY + MIN, true, true, true, false, false);
    bad += want(&s, drop + AWAY + 2 * MIN, true, true, false, false, false);
    bad += want(&s, drop + 2 * AWAY + MIN, true, true, false, false, false);
    bad += !want(&s, drop + 2 * AWAY + 2 * MIN, true, true, false, false, false);
    bad += want(&s, drop + 2 * AWAY + 3 * MIN, false, false, true, false, false);  /* awake */
    /* Awake or unpaused time never counts toward the away clock, however
     * disconnected: it only runs in low power. */
    muse_wifi_nap_t t = { 0 };
    bad += want(&t, 0, false, false, false, false, false);
    bad += want(&t, 60 * MIN, true, false, false, false, false);   /* paused, CPU up (USB host) */
    bad += want(&t, 61 * MIN, true, true, false, false, false);
    bad += want(&t, 61 * MIN + AWAY - 1, true, true, false, false, false);
    bad += !want(&t, 61 * MIN + AWAY, true, true, false, false, false);
    /* A voice note waiting vetoes even a long-away nap; once it goes (or
     * gives up), the nap it held off lands. */
    bad += want(&t, 61 * MIN + AWAY + MIN, true, true, false, true, false);
    bad += !want(&t, 61 * MIN + AWAY + 2 * MIN, true, true, false, false, false);
    /* The bench's ">nap" leaves Wi-Fi at once, connected or not, CPU at
     * full speed on USB included — but only paused, and never over a note. */
    muse_wifi_nap_t b = { 0 };
    bad += !want(&b, 0, true, false, true, false, true);
    bad += !want(&b, MIN, true, true, true, false, true);
    bad += want(&b, 2 * MIN, false, false, true, false, true);
    bad += want(&b, 3 * MIN, true, true, true, true, true);
    /* The tick count wrapping mid-sleep neither naps early nor never. */
    muse_wifi_nap_t w = { 0 };
    uint32_t near = 0xFFFFFFFFu - 5 * MIN;
    bad += want(&w, near, true, true, false, false, false);
    bad += want(&w, near + AWAY - 1, true, true, false, false, false);
    bad += !want(&w, near + AWAY, true, true, false, false, false);
    /* v6: the battery reserve guard naps at once in low power, working
     * connection or not — but never awake, never unpaused, and never
     * over a waiting voice note. With the guard off it is the plain
     * policy: a connected gadget still never naps. */
    muse_wifi_nap_t g = { 0 };
    bad += !muse_wifi_nap_want_guarded(&g, 0, AWAY, true, true, true, false, false, true);
    bad += !muse_wifi_nap_want_guarded(&g, MIN, AWAY, true, true, false, false, false, true);
    bad += muse_wifi_nap_want_guarded(&g, 2 * MIN, AWAY, false, true, true, false, false, true);
    bad += muse_wifi_nap_want_guarded(&g, 3 * MIN, AWAY, true, false, true, false, false, true);
    bad += muse_wifi_nap_want_guarded(&g, 4 * MIN, AWAY, true, true, true, true, false, true);
    bad += muse_wifi_nap_want_guarded(&g, 5 * MIN, AWAY, true, true, true, false, false, false);
    bad += muse_wifi_nap_want_guarded(&g, 12 * 60 * MIN, AWAY, true, true, true, false, false, false);
    printf("%s\n", bad ? "BAD" : "ok");
    return bad;
}
"""
        with tempfile.TemporaryDirectory() as t:
            src, exe = Path(t, "h.c"), Path(t, "h")
            src.write_text(harness)
            r = subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
                                "-I", str(MUSE), str(src), "-o", str(exe)],
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            r = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout)


if __name__ == "__main__":
    unittest.main()
