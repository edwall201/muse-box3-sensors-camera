# Archived diagnostic reference: historical addresses/ports/dependencies apply.
# Credentials have been redacted. Review the complete script before reuse.
if __name__ == "__main__":
    raise SystemExit("Reference copy only: use the original environment and explicitly review/enable before running.")

import json, time
from pathlib import Path
import serial
port=serial.Serial()
port.port,port.baudrate='COM10',115200
port.timeout,port.write_timeout=.2,2
port.dtr=port.rts=False
port.open()

def request(command,tag,seconds=35):
    port.write(('>'+command+'\r\n').encode())
    until=time.monotonic()+seconds
    while time.monotonic()<until:
        line=port.readline().decode('utf-8',errors='replace')
        if 'Guru Meditation' in line: raise RuntimeError('Device panic')
        at=line.find(tag+' ')
        if at<0: continue
        try: return json.loads(line[at+len(tag)+1:])
        except json.JSONDecodeError: continue
    return {'ok':False,'error':'No diagnostic reply within timeout'}
try:
    result=request("camera_detect", "@camera_detect")
    print("@camera_detect "+json.dumps(result),flush=True)
finally:
    port.close()
