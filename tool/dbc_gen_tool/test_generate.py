"""Regression tests for the shared generator, using only temporary outputs."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

import generate


class MatrixTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        sample = generate.ROOT.parents[1] / "project/can_rgb_dbc"
        self.config = root / "network.json"
        self.dbc = root / "can1.dbc"
        self.dbc.write_bytes((sample / "can1.dbc").read_bytes())
        (root / "can0.dbc").write_bytes((sample/"can0.dbc").read_bytes())
        self.cfg = json.loads((sample / "network.json").read_text(encoding="utf8"))
        self.save()

    def save(self):
        self.config.write_text(json.dumps(self.cfg), encoding="utf8")

    def add_rx(self, name, ident):
        with self.dbc.open("a", encoding="utf8") as f:
            f.write(f'\nBO_ {ident} {name}: 2 Buttons\n SG_ Input : 0|8@1+ (1,0) [0|255] "" BCM\n')
        self.save()

    def test_added_std_frame(self):
        self.add_rx("Extra", 321)
        files = generate.render(self.config)
        self.assertIn(b".rx_filter_num = 2U", files["cfg_can.c"])
        self.assertIn(b"HAL_CAN_ID_STD", files["cfg_can.c"])
        self.assertIn(b"on_can1_extra(&signals)", files["dbc_routes.c"])
        self.assertIn(b"CAN1_EXTRA_FRAME_ID", files["cfg_can.c"])

    def test_standalone_config(self):
        files = generate.render(self.config)
        self.assertEqual(set(files), {"can0.h", "can0.c", "can1.h", "can1.c", "resources.json", "cfg_can.c", "dbc_routes.c", "dbc_routes.h"})
        self.assertIn(b'#include "periph/cfg_can.h"', files["cfg_can.c"])
        self.assertNotIn(b'.inc"', files["cfg_can.c"])

    def test_resource_report(self):
        report = json.loads(generate.render(self.config)["resources.json"])
        self.assertEqual(report[0]["tx"], [1,2])
        self.assertEqual(report[1]["rx"], {"ButtonsCmd":0})
        self.assertEqual(report[1]["free"],14)

    def test_signal_range(self):
        self.cfg["channels"][1]["messages"]["ButtonsCmd"]["substitute"]["Btn1"] = 2
        self.save()
        with self.assertRaisesRegex(ValueError, "outside"):
            generate.render(self.config)

    def test_timeout_limit(self):
        self.cfg["channels"][1]["messages"]["ButtonsCmd"]["timeout_ms"] = 65536
        self.save()
        with self.assertRaisesRegex(ValueError, "65535"):
            generate.render(self.config)

    def test_independent_namespaces(self):
        self.add_rx("LedStatus", 2564431386)
        files = generate.render(self.config)
        self.assertIn(b"on_can1_led_status",files["dbc_routes.h"])
        self.assertIn(b"fill_can0_led_status",files["dbc_routes.h"])

    def test_ide_collision(self):
        self.add_rx("Extra", 321)
        self.add_rx("Other", 0x80000000 + 321)
        with self.assertRaisesRegex(ValueError, "ambiguous rx ID"):
            generate.render(self.config)

    def test_capacity(self):
        for i in range(14):
            self.add_rx("Extra" + str(i), i + 1)
        with self.assertRaisesRegex(ValueError, "mailbox overflow"):
            generate.render(self.config)

    def test_wrong_direction(self):
        self.cfg["ecu"] = "Monitor"
        self.cfg["channels"][0]["messages"] = {}
        self.save()
        with self.assertRaisesRegex(ValueError, "direction"):
            generate.render(self.config)

    def test_missing_assignment(self):
        self.cfg["channels"].pop()
        self.save()
        with self.assertRaisesRegex(ValueError, "Need both"):
            generate.render(self.config)

    def test_stale(self):
        cmd = [sys.executable, str(generate.ROOT / "generate.py"), str(self.config)]
        subprocess.run(cmd, check=True, capture_output=True)
        subprocess.run(cmd + ["--check"], check=True, capture_output=True)
        path = self.config.parent / "generated/dbc_routes.c"
        path.write_bytes(b"mutated")
        rc = subprocess.run(cmd + ["--check"], capture_output=True)
        self.assertNotEqual(rc.returncode, 0)
        self.assertIn(b"dbc_routes.c", rc.stderr)
        self.assertEqual(path.read_bytes(), b"mutated")


if __name__ == "__main__":
    unittest.main()
