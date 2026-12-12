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

"""Low battery, the second layer (components/muse/muse_power.h, StickS3
v6): warnings at 20 % and 10 % at most once per threshold per charge
cycle (re-armed by charging, or by climbing back above the threshold
plus five — never by a gauge wobbling at the line), the 15 % reserve
guard with its five points of hysteresis (on at or below 15 unplugged,
off on charging or at 20), one saver note per guard episode, and the
boot charging screen's condition (USB power and under 20 %)."""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MUSE = ROOT / "components" / "muse"


class MusePower(unittest.TestCase):
    def test_warnings_guard_and_note(self) -> None:
        harness = r"""
#include <stdio.h>
#include "muse_power.h"

static int bad;
static muse_low_batt_event_t step(muse_low_batt_t *s, int pct, bool external)
{
    return muse_low_batt_step(s, pct, external);
}

int main(void)
{
    muse_low_batt_t s = { 0 };
    muse_low_batt_event_t e;
    /* A healthy discharge: nothing until 20, and the 20 % warning once. */
    e = step(&s, 80, false); bad += e.warn20 || e.warn10 || e.guard_on;
    e = step(&s, 21, false); bad += e.warn20 || e.guard_on;
    e = step(&s, 20, false); bad += !e.warn20 || e.guard_on;
    e = step(&s, 19, false); bad += e.warn20;
    /* Wobbling around 20 (19, 20, 21, 20) never warns again: re-arming
     * needs 26, not just a step back over the line. */
    e = step(&s, 21, false); bad += e.warn20;
    e = step(&s, 20, false); bad += e.warn20;
    e = step(&s, 26, false); bad += e.warn20;            /* re-armed, silently */
    e = step(&s, 20, false); bad += !e.warn20;           /* and so it warns again */
    /* The guard turns on at 15, not before, and its note is set. */
    e = step(&s, 16, false); bad += e.guard_on || e.guard_changed;
    e = step(&s, 15, false); bad += !e.guard_on || !e.guard_changed;
    bad += !s.saver_note;
    /* The 10 % warning once, below the guard's line as well. */
    e = step(&s, 11, false); bad += e.warn10 || !e.guard_on;
    e = step(&s, 10, false); bad += !e.warn10 || !e.guard_on;
    e = step(&s, 9, false);  bad += e.warn10;
    /* Recovery inside the hysteresis band (16..19) changes nothing:
     * the guard stays on, the 10 % warning stays spent (re-arm is 16
     * for it — so at 16 it re-arms, and only a fresh drop warns). */
    e = step(&s, 16, false); bad += !e.guard_on || e.warn10;
    e = step(&s, 19, false); bad += !e.guard_on || e.guard_changed;
    e = step(&s, 10, false); bad += !e.warn10;           /* re-armed at 16, warns again */
    /* At 20 the guard turns off, once. */
    e = step(&s, 20, false); bad += e.guard_on || !e.guard_changed;
    e = step(&s, 21, false); bad += e.guard_on || e.guard_changed;
    /* The saver note: taken once for the whole episode, then gone,
     * until the guard next turns on. */
    bad += !muse_low_batt_saver_note_take(&s);
    bad += muse_low_batt_saver_note_take(&s);
    e = step(&s, 14, false); bad += !e.guard_on;
    bad += !muse_low_batt_saver_note_take(&s);
    bad += muse_low_batt_saver_note_take(&s);
    /* Charging ends everything at any percentage: guard off, warnings
     * re-armed, and nothing warns while external power is there. */
    e = step(&s, 14, true);  bad += e.guard_on || !e.guard_changed || e.warn20 || e.warn10;
    e = step(&s, 5, true);   bad += e.warn20 || e.warn10 || e.guard_on;
    e = step(&s, 5, false);  bad += !e.warn20 || !e.warn10 || !e.guard_on;  /* unplugged low: all fire */
    /* No battery / no reading (-1) changes nothing, on or off USB. */
    muse_low_batt_t n = { 0 };
    e = step(&n, -1, false); bad += e.warn20 || e.warn10 || e.guard_on || e.guard_changed;
    e = step(&n, -1, true);  bad += e.warn20 || e.warn10 || e.guard_on || e.guard_changed;
    bad += n.warned20 || n.warned10 || n.guard_on || n.saver_note;
    /* The charging screen: USB power and a battery under 20 only. */
    bad += !muse_power_charging_screen(19, true);
    bad += !muse_power_charging_screen(0, true);
    bad += muse_power_charging_screen(20, true);
    bad += muse_power_charging_screen(19, false);
    bad += muse_power_charging_screen(-1, true);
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
