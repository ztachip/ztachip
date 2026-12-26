# SPDX-License-Identifier: Apache-2.0
"""Exercise managed and external launch paths without touching a USB adapter."""
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

if __package__:
    from . import launch
else:
    import launch


class BoardTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.enter(patch.dict(os.environ, {
            "XDG_CACHE_HOME": temp.name,
            "ZTA_TOOLCHAIN_HOME": temp.name,
        }, clear=True))
        self.popen = self.enter(patch.object(launch.subprocess, "Popen"))
        self.child = self.popen.return_value
        self.child.poll.return_value = None
        self.busy = self.enter(patch.object(launch, "occupied", return_value=False))
        self.ready = self.enter(patch.object(launch, "wait_ready"))

    def enter(self, mock):
        self.addCleanup(mock.stop)
        return mock.start()

    def test_defaults(self):
        with launch.server("localhost:3333") as process:
            self.assertIs(process, self.child)
            args = self.popen.call_args.args[0]
            self.assertEqual(args[0], str(self.root / "current/bin/openocd"))
            self.assertIn("usb_connect.cfg", args)
            self.assertIn("soc_init.cfg", args)
            self.assertIn("set MURAX_CPU0_YAML cpu0.yaml", args)
            self.assertEqual(self.popen.call_args.kwargs["cwd"], launch.CONFIG)
            self.ready.assert_called_once()
            self.child.terminate.assert_not_called()
        self.child.terminate.assert_called_once()

    def test_custom_file_and_failure_cleanup(self):
        file = self.root / "another board.cfg"
        file.touch()
        os.environ.update(ZTA_OPENOCD_CONFIG=str(file), ZTA_OPENOCD_BIN="/vendor/bin/openocd")
        self.ready.side_effect = RuntimeError("no board")
        with self.assertRaisesRegex(RuntimeError, "no board"):
            with launch.server("127.0.0.1:3340"):
                self.fail("Should not launch GDB")
        args = self.popen.call_args.args[0]
        self.assertEqual(args[0], "/vendor/bin/openocd")
        self.assertEqual(args[args.index("-f") + 1], str(file))
        self.assertIn("gdb_port 3340", args)
        self.assertEqual(self.popen.call_args.kwargs["cwd"], file.parent)
        self.child.terminate.assert_called_once()

    def test_invalid_adapter_preferences_never_start(self):
        for key, value in [("ZTA_JTAG_KHZ", "0"), ("ZTA_JTAG_SERIAL", "abc; exit")]:
            with patch.dict(os.environ, {key: value}), self.assertRaises(RuntimeError):
                with launch.server("localhost:3333"):
                    self.fail("Unexpected launch")
        self.popen.assert_not_called()

    def test_external_is_left_alone(self):
        with launch.server("lab-host:3333") as process:
            self.assertIsNone(process)
        self.busy.return_value = True
        with patch.object(launch, "existing_board", return_value=True):
            with launch.server("localhost:3333") as process:
                self.assertIsNone(process)
            with patch.dict(os.environ, {"ZTA_JTAG_KHZ": "1000"}), self.assertRaisesRegex(RuntimeError, "in use"):
                with launch.server("localhost:3333"):
                    self.fail("Ignored changed JTAG parameters")
        with patch.object(launch, "existing_board", return_value=False), self.assertRaisesRegex(RuntimeError, "busy"):
            with launch.server("localhost:3333"):
                self.fail("Accepted unknown server")
        self.popen.assert_not_called()
        self.child.terminate.assert_not_called()


if __name__ == "__main__":
    unittest.main()
