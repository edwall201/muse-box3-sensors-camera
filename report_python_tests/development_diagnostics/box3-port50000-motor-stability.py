# Archived diagnostic reference: historical addresses/ports/dependencies apply.
# Credentials have been redacted. Review the complete script before reuse.
if __name__ == "__main__":
    raise SystemExit("Reference copy only: use the original environment and explicitly review/enable before running.")

import base64,http.client,json,time,serial,threading,statistics
stop=threading.Event()
def logs():
 s=serial.Serial();s.port='COM10';s.baudrate=115200;s.timeout=.1;s.dtr=False;s.rts=False
 try:
  s.open()
  while not stop.is_set():
   line=s.readline().decode(errors='replace').strip()
   if any(x in line.lower() for x in ['panic','brownout','httpd','no info reply','no invoke','detection failed','detection attempt','wifi disconnected']):print('LOG',line[:300],flush=True)
 except Exception as e:print('LOG unavailable',str(e),flush=True)
 finally:
  if s.is_open:s.close()
t=threading.Thread(target=logs,daemon=True);t.start()
auth='Basic '+base64.b64encode(b'box3:<BOX3_WEB_PASSWORD>').decode()
conn=http.client.HTTPConnection('192.168.0.130',port=50000,timeout=2)
camera_results=[]
def camera_load():
 c=http.client.HTTPConnection('192.168.0.130',timeout=22)
 try:
  while not stop.is_set():
   start=time.monotonic()
   try:
    c.request('GET','/photo.jpg' if not camera_results else '/detect',headers={'Authorization':auth})
    r=c.getresponse();r.read();camera_results.append((r.status,round(time.monotonic()-start,3)))
   except Exception as e:
    camera_results.append((str(e),round(time.monotonic()-start,3)));c.close();c=http.client.HTTPConnection('192.168.0.130',timeout=22)
 finally:c.close()
ct=threading.Thread(target=camera_load,daemon=True);ct.start()
end=time.monotonic()+25;times=[];errors=0;count=0
try:
 while time.monotonic()<end:
  start=time.monotonic();count+=1
  try:
   conn.request('POST','/motor/remote',body=json.dumps({'dirs':[],'speed':60}),headers={'Authorization':auth,'X-BOX3':'1','Content-Type':'application/json'})
   r=conn.getresponse();data=r.read();dt=time.monotonic()-start
   times.append(dt)
   if r.status!=200:errors+=1
   if dt>.3 or r.status!=200:print('STOP',count,r.status,round(dt,3),'s',data[:150],flush=True)
  except Exception as e:
   errors+=1;print('STOP',count,type(e).__name__,str(e),flush=True);conn.close();conn=http.client.HTTPConnection('192.168.0.130',port=50000,timeout=2)
  time.sleep(.1)
finally:
 conn.close();stop.set();t.join(1);ct.join(24)
print('SUMMARY',json.dumps({'requests':count,'errors':errors,'median_ms':round(statistics.median(times)*1000) if times else None,'max_ms':round(max(times)*1000) if times else None}),flush=True)

print('CAMERA_LOAD',json.dumps(camera_results),flush=True)
assert errors==0, 'Motor request failed during camera load'
assert any(s==200 for s,_ in camera_results), 'Camera load did not succeed'
