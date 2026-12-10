# Archived diagnostic reference: historical addresses/ports/dependencies apply.
# Credentials have been redacted. Review the complete script before reuse.
if __name__ == "__main__":
    raise SystemExit("Reference copy only: use the original environment and explicitly review/enable before running.")

import serial,time,json
s=serial.Serial();s.port='COM10';s.baudrate=115200;s.timeout=.2;s.write_timeout=2;s.dtr=False;s.rts=False
try:
 s.open();s.reset_input_buffer()
 for command,prefix in [('follow','@follow '),('motor','@motor ')]:
  s.write(('>'+command+'\r\n').encode());s.flush();end=time.monotonic()+5
  while time.monotonic()<end:
   line=s.readline().decode(errors='replace')
   if prefix in line:
    print(line[line.index(prefix):].strip(),flush=True);break
  else:print(command+': no status reply',flush=True)
finally:
 if s.is_open:s.close()
