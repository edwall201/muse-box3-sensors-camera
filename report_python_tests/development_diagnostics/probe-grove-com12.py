# Archived diagnostic reference: historical addresses/ports/dependencies apply.
# Credentials have been redacted. Review the complete script before reuse.
if __name__ == "__main__":
    raise SystemExit("Reference copy only: use the original environment and explicitly review/enable before running.")

import json,time
import serial
from serial.tools import list_ports
p=next((p for p in list_ports.comports() if p.device=='COM12'),None)
if not p or (p.vid,p.pid)!=(0x1a86,0x55d3):
    raise SystemExit('COM12 is not the expected Grove CH343 USB-serial device')
print('COM12: Grove-compatible CH343 USB-serial bridge detected.',flush=True)
s=serial.Serial()
s.port='COM12';s.baudrate=921600;s.timeout=.1;s.write_timeout=2
s.dtr=s.rts=False
s.open()
try:
    for baud in [921600,115200]:
        s.baudrate=baud
        received=bytearray()
        until=time.monotonic()+2
        while time.monotonic()<until:
            received.extend(s.read(min(max(s.in_waiting,1),8192)))
        print('Baud %d: %d unsolicited bytes.'%(baud,len(received)),flush=True)
        s.write(b'AT+INFO?\r\n');s.flush()
        response=bytearray()
        until=time.monotonic()+5
        while time.monotonic()<until:
            response.extend(s.read(min(max(s.in_waiting,1),8192)))
            if len(response)>32768:break
        print('AT+INFO? response (%d bytes): %s'%(len(response),response.decode('utf-8',errors='replace')[:4096]),flush=True)
        if b'{' in response and b'}' in response:
            print('Structured serial response received; main firmware is responding.',flush=True)
            break
finally:
    s.close()
