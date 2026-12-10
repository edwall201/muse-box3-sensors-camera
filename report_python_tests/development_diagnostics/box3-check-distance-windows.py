# Archived diagnostic reference: historical addresses/ports/dependencies apply.
# Credentials have been redacted. Review the complete script before reuse.
if __name__ == "__main__":
    raise SystemExit("Reference copy only: use the original environment and explicitly review/enable before running.")

"""Read only the distance diagnostic responses, without exposing other logs."""
import json
import time
import serial

port = serial.Serial()
port.port = "COM10"
port.baudrate = 115200
port.timeout = 0.2
port.write_timeout = 2
port.dtr = False
port.rts = False
port.open()
try:
    time.sleep(4)
    port.reset_input_buffer()
    for attempt in range(3):
        port.write(b">distance_read\r\n")
        port.flush()
        deadline = time.monotonic() + 15
        reply = None
        while time.monotonic() < deadline:
            line = port.readline().decode("utf-8", errors="replace")
            at = line.find("@distance ")
            if at >= 0:
                try:
                    reply = json.loads(line[at + len("@distance "):])
                except json.JSONDecodeError:
                    continue
                break
        if reply is None:
            print(f"Reading {attempt + 1}: no distance response within 15 seconds", flush=True)
        else:
            print(f"Reading {attempt + 1}: " + json.dumps(reply), flush=True)
        time.sleep(1)
finally:
    port.close()
