# Archived diagnostic reference: historical addresses/ports/dependencies apply.
# Credentials have been redacted. Review the complete script before reuse.
if __name__ == "__main__":
    raise SystemExit("Reference copy only: use the original environment and explicitly review/enable before running.")

import serial,time
p=serial.Serial()
p.port='COM10';p.baudrate=115200;p.timeout=.2;p.write_timeout=2
p.dtr=p.rts=False
p.open()
try:
    p.write(b'>web\r\n')
    end=time.monotonic()+8
    while time.monotonic()<end:
        line=p.readline().decode('utf-8',errors='replace').strip()
        if '@web ' in line:
            print(line[line.index('@web '):],flush=True)
            break
    else: print('No web status response from COM10.')
finally: p.close()
