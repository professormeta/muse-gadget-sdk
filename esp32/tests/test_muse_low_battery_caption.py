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

"""The home's low-battery caption (muse_home.c's muse_ui_notify_low_battery):
"Low battery" at 10 %, cleared when the battery recovers — but only while
the caption showing is still the one the warning set.

A plain caption never expires, so before this fix the warning outlived
the battery (Dec 16: drained past 10 %, charged back to 97 %, still
"Low battery" the next morning). The functions under test are extracted
from muse_home.c as they ship and run against a fake muse_state with the
real one's plain-caption semantics (tests/muse_low_batt_caption_harness.c).
The trigger side — the battery policy calling the notify on the recovery
steps too — is covered by test_muse_battery.py's warnings test.
"""

import os
import shlex
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))   # its helpers
from host_sanitizers import sanitizer_flags  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
MUSE = ROOT / "components" / "muse"

OK, WARN15, WARN10, CRITICAL = 0, 1, 2, 3   # muse_battery_policy.h's levels


def extract_header(out: Path) -> None:
    """muse_home.c's low-battery caption (its state and its three
    functions) as a host header, in the style of test_muse_subs.py's
    home_geom_header."""
    src = (MUSE / "muse_home.c").read_text()

    def func(start: str) -> str:
        i = src.index(start)
        return src[i:src.index("\n}\n", i) + 3]

    i = src.index("static char s_low_caption[")
    j = src.index("static bool s_low_caption_ours;", i)
    statics = src[i:src.index("\n", j) + 1]
    out.write_text(
        "#pragma once\n"
        "#include <stdbool.h>\n#include <stddef.h>\n#include <stdint.h>\n#include <string.h>\n"
        '#include "muse_battery_policy.h"\n'
        "#define MUSE_CAPTION_MAX 400\n"   # this board's; the logic is size-agnostic
        "void muse_state_set_caption(const char *fmt, ...);\n"
        "bool muse_state_caption(char *out, size_t out_len, uint32_t *version);\n"
        + statics + "\n"
        + func("static void low_caption_set(const char *text)") + "\n"
        + func("static void low_caption_clear(void)") + "\n"
        + func("void muse_ui_notify_low_battery(int pct, muse_battery_level_t level)"))


class LowBatteryCaptionTest(unittest.TestCase):
    def run_script(self, *commands: str) -> list[str]:
        cc = shlex.split(os.environ.get("CC", "cc"))
        with tempfile.TemporaryDirectory() as tmp:
            extract_header(Path(tmp) / "low_batt_caption_extract.h")
            exe = Path(tmp) / "lowbatt"
            cmd = cc + ["-std=gnu11", "-O1", "-g", *sanitizer_flags(),
                        "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
                        "-I", tmp, "-I", str(MUSE),
                        str(ROOT / "tests" / "muse_low_batt_caption_harness.c"),
                        "-o", str(exe)]
            r = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            r = subprocess.run([str(exe)], input="\n".join(commands) + "\n",
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            return [l for l in r.stdout.splitlines() if l.startswith("caption=")]

    def test_set_at_warn10_then_cleared_on_recovery(self) -> None:
        # The climb out of WARN10 steps to WARN15 (the policy's hysteresis).
        out = self.run_script(f"n {WARN10}", "c", f"n {WARN15}", "c")
        self.assertEqual(out, ["caption=[Low battery]", "caption=[]"])

    def test_cleared_on_usb_recovery(self) -> None:
        # USB power steps the policy straight to OK.
        out = self.run_script(f"n {WARN10}", "c", f"n {OK}", "c")
        self.assertEqual(out, ["caption=[Low battery]", "caption=[]"])

    def test_a_foreign_caption_is_never_stomped(self) -> None:
        # A voice reply lands after the warning; recovery must not clear it.
        out = self.run_script(f"n {WARN10}", "f A voice reply", f"n {OK}", "c")
        self.assertEqual(out, ["caption=[A voice reply]"])

    def test_critical_is_cleared_if_usb_steps_it_back(self) -> None:
        out = self.run_script(f"n {CRITICAL}", "c", f"n {OK}", "c")
        self.assertEqual(out, ["caption=[Battery empty, turning off]", "caption=[]"])

    def test_recovery_without_a_warning_touches_nothing(self) -> None:
        out = self.run_script("f Ready", f"n {WARN15}", f"n {OK}", "c")
        self.assertEqual(out, ["caption=[Ready]"])

    def test_a_second_warning_owns_the_line_again(self) -> None:
        # Warn, recover, warn again: the new warning is the one cleared,
        # and a foreign caption after it is still safe.
        out = self.run_script(f"n {WARN10}", f"n {WARN15}", f"n {WARN10}", "c",
                              "f Other", f"n {WARN15}", "c")
        self.assertEqual(out, ["caption=[Low battery]", "caption=[Other]"])

    def test_recovery_happens_once(self) -> None:
        # After the clear, a later recovery step has nothing of ours to
        # clear — a caption set in between survives it.
        out = self.run_script(f"n {WARN10}", f"n {WARN15}", "f Later news", f"n {OK}", "c")
        self.assertEqual(out, ["caption=[Later news]"])


if __name__ == "__main__":
    unittest.main()
