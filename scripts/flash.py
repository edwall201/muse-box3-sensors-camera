#!/usr/bin/env python3
"""Flash the built BOX-3 profile through its native USB serial interface."""
import argparse
import subprocess
import sys

from prepare import SDK


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True, help="BOX-3 native USB port")
    args = parser.parse_args()
    from serial.tools import list_ports
    port = next((p for p in list_ports.comports() if p.device == args.port), None)
    if not port or (port.vid, port.pid) != (0x303A, 0x1001):
        raise SystemExit("Select the BOX-3 native USB Serial/JTAG port (303A:1001).")
    build = SDK / "esp32/build-box3"
    if not (build / "muse-gadget.bin").is_file():
        raise SystemExit("Build the firmware with scripts/build.py first.")
    subprocess.run([sys.executable, "-m", "esptool", "--chip", "esp32s3",
                    "--port", args.port, "--baud", "460800", "--before", "usb-reset",
                    "--after", "watchdog-reset", "--connect-attempts", "3",
                    "write-flash", "@flash_args"], cwd=build, check=True)


if __name__ == "__main__":
    main()
