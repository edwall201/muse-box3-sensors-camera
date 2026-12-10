# Archived diagnostic reference: historical addresses/ports/dependencies apply.
# Credentials have been redacted. Review the complete script before reuse.
if __name__ == "__main__":
    raise SystemExit("Reference copy only: use the original environment and explicitly review/enable before running.")

import time
import serial

port = serial.Serial()
port.port = "COM10"
port.baudrate = 115200
port.timeout = 0.2
port.dtr = False
port.rts = False
port.open()
try:
    port.reset_input_buffer()
    for command, prefix, timeout in [("distance_read", "@distance ", 12),
                                      ("camera_detect", "@camera_detect ", 22)]:
        print("Command: " + command, flush=True)
        port.write((">" + command + "\r\n").encode())
        end = time.monotonic() + timeout
        found = False
        while time.monotonic() < end:
            line = port.readline().decode("utf-8", errors="replace").strip()
            if any(word in line for word in [prefix, "No ACK", "Failed to wait for ACK", "link.grove.camera"]):
                print(line, flush=True)
            if prefix in line:
                found = True
                break
        if not found:
            print("No diagnostic reply before deadline", flush=True)
finally:
    port.close()
