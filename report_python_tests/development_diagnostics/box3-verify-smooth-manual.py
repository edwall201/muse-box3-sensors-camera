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
    else:assert result['ready'] and not result['busy'] and result['pwm_hz']==20000 and result['pwm_a']==0 and result['pwm_b']==0
    break
  else:raise RuntimeError(command+' status did not answer')
finally:s.close()
auth='Basic '+base64.b64encode(b'box3:<BOX3_WEB_PASSWORD>').decode()
for command,expected in [({'dirs':[], 'action':'stop'},200), ({'dirs':[], 'action':'heartbeat'},200), ({'dirs':['up'], 'drive':'auto'},400), ({'dirs':[], 'drive':'remote'},200), ({'dirs':[], 'action':'stop'},200)]:
 req=urllib.request.Request('http://192.168.0.130:50000/motor/remote',data=json.dumps({**command,'speed':60}).encode(),headers={'Authorization':auth,'X-BOX3':'1','Content-Type':'application/json'})
 try:
  with urllib.request.urlopen(req,timeout=5) as r:
   body=r.read();status=r.status
 except urllib.error.HTTPError as e:status=e.code;body=e.read()
 assert status==expected,(status,body)
 print('POST /motor/remote:',status,body.decode()[:300],flush=True)
 if status==200:
  result=json.loads(body)
  if command.get('action')=='stop' or command.get('drive')=='remote':
   assert result['telemetry']['motor_control']=='pwm' and result['telemetry']['command_timeout_ms']==500,result
   assert result['telemetry']['pwmL']==0 and result['telemetry']['pwmR']==0,result
  assert result['ok'] and result['telemetry']['state'] in ['STOP','off'] and result['telemetry']['drive']=='remote'
print('Verified boot, motors idle, following off, and authenticated STOP/validation requests. Auto was never enabled and no movement commands were sent.',flush=True)

latencies=[]
for i in range(24):
 req=urllib.request.Request('http://192.168.0.130:50000/motor/remote', data=b'{"dirs":[],"speed":20}', headers={'Authorization':auth,'X-BOX3':'1','Content-Type':'application/json'})
 began=time.monotonic()
 with urllib.request.urlopen(req,timeout=2) as r:
  result=json.load(r)
 assert result['ok'] and result['telemetry']['state']=='STOP',result
 assert result['telemetry']['command_timeout_ms']==500,result
 assert result['telemetry']['pwmL']==0 and result['telemetry']['pwmR']==0,result
 latencies.append(round((time.monotonic()-began)*1000))
 time.sleep(.1)
print('Manual endpoint: 24 STOP-only refreshes passed; max response ms:',max(latencies),flush=True)
