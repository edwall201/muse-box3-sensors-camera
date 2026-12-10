# Archived diagnostic reference: historical addresses/ports/dependencies apply.
# Credentials have been redacted. Review the complete script before reuse.
if __name__ == "__main__":
    raise SystemExit("Reference copy only: use the original environment and explicitly review/enable before running.")

import serial,time,json,urllib.request,urllib.error,base64
s=serial.Serial();s.port='COM10';s.baudrate=115200;s.timeout=.2;s.dtr=False;s.rts=False
for attempt in range(20):
 try:s.open();break
 except serial.SerialException:time.sleep(.5)
else:raise RuntimeError('COM10 did not reconnect')
try:
 end=time.monotonic()+15;boot=[]
 while time.monotonic()<end:
  line=s.readline().decode(errors='replace').strip()
  if any(v in line.lower() for v in ['panic','guru meditation','abort()']):raise RuntimeError(line)
  if any(v in line for v in ['link.l298n','motor remote on port','starting','app_main','muse: board']):boot.append(line)
 for line in boot:print('BOOT',line[:250],flush=True)
 for command,prefix in [('follow','@follow '),('motor','@motor ')]:
  s.write(('>'+command+'\r\n').encode());s.flush();end=time.monotonic()+5
  while time.monotonic()<end:
   line=s.readline().decode(errors='replace')
   if prefix in line:
    result=json.loads(line[line.index(prefix)+len(prefix):]);print(prefix.strip(),json.dumps(result),flush=True)
    assert result['ok']
    if command=='follow':assert not result['enabled'] and not result['running']
    else:assert result['ready'] and not result['busy']
    break
  else:raise RuntimeError(command+' status did not answer')
finally:s.close()
auth='Basic '+base64.b64encode(b'box3:<BOX3_WEB_PASSWORD>').decode()
for dirs,expected in [([],200),(['invalid-direction'],400),([],200)]:
 req=urllib.request.Request('http://192.168.0.130:50000/motor/remote',data=json.dumps({'dirs':dirs,'speed':60}).encode(),headers={'Authorization':auth,'X-BOX3':'1','Content-Type':'application/json'})
 try:
  with urllib.request.urlopen(req,timeout=5) as r:
   body=r.read();status=r.status
 except urllib.error.HTTPError as e:status=e.code;body=e.read()
 assert status==expected,(status,body)
 print('POST /motor/remote:',status,body.decode()[:300],flush=True)
 if status==200:
  result=json.loads(body);assert result['ok'] and result['telemetry']['state']=='STOP'
print('Verified boot, motors idle, following off, and authenticated STOP/validation requests. No movement commands sent.',flush=True)
