# SPDX-License-Identifier: Apache-2.0
"""Drive both pushbutton levels and check LED state and binary UART echo."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from devices import prepare

for button, led in ((0, 2), (1, 13)):
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        prepare(root)
        (root / "button").write_text(str(button))
        payload = bytes([0x5a, 0, 0xa5])
        (root / "uart.in").write_bytes(payload)
        subprocess.run(["build/zta-sim", "--elf", "build/devices/test.elf",
                        "--cycles", "100000", *sys.argv[1:]], check=True,
                       env=dict(os.environ, ZTA_SIM_DEVICES=folder))
        if int((root / "led").read_text()) != led:
            sys.exit("Pushbutton or LED mismatch")
        received = (root / "uart.out").read_bytes()
        if received != payload:
            sys.exit("UART mismatch, received " + repr(received[:32]))
        print("PASS button %d, LEDs %d, UART 5a 00 a5" % (button, led))
