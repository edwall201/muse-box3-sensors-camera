# Archived diagnostic reference: historical addresses/ports/dependencies apply.
# Credentials have been redacted. Review the complete script before reuse.
if __name__ == "__main__":
    raise SystemExit("Reference copy only: use the original environment and explicitly review/enable before running.")

import base64,json,time,urllib.request,urllib.error
host='http://192.168.0.130:50000/motor/remote'
auth='Basic '+base64.b64encode(b'box3:<BOX3_WEB_PASSWORD>').decode()
def send(command):
 req=urllib.request.Request(host,data=json.dumps({'dirs':[],'speed':60,**command}).encode(),headers={'Authorization':auth,'X-BOX3':'1','Content-Type':'application/json'})
 with urllib.request.urlopen(req,timeout=2) as r:
  result=json.load(r)
  assert r.status==200 and result['ok'],result
  return result
samples=[];checks=0;shown=False;states={}
try:
 send({'action':'stop'})
 # Preview reserves the motors but its firmware never publishes motor drive goals.
 result=send({'drive':'preview'})
 assert result['telemetry']['drive']=='preview',result
 end=time.monotonic()+12
 while time.monotonic()<end:
  result=send({'action':'heartbeat'});checks+=1
  assert result['telemetry']['drive']=='preview',result
  follow=result['follow'];assert follow['preview'] and follow['distance_source']=='camera_box',follow
  assert follow['motor_control']=='pwm' and follow['pwm_hz']==20000 and follow['control_period_ms']==20,follow
  assert follow['startup_boost_ms']==100,follow
  assert follow['pwm_left']==0 and follow['pwm_right']==0,follow
  assert result['telemetry']['pwmL']==0 and result['telemetry']['pwmR']==0,result
  state=follow.get('state');states[state]=states.get(state,0)+1
  if follow.get('box_width'):
   sample={k:follow.get(k) for k in ['state','distance_mm','box_label','box_width','calibration_ready','calibrated']}
   samples.append(sample)
   if not shown:print('CAMERA SAMPLE',json.dumps(sample),flush=True);shown=True
  time.sleep(.1)
finally:
 result=send({'action':'stop'})
 assert result['telemetry']['drive']=='remote',result
 print('Preview stopped; auto-follow was never started and no movement commands were sent.',flush=True)
print('PREVIEW SUMMARY',json.dumps({'heartbeats':checks,'states':states,'samples_with_box':len(samples),'last_box':samples[-1] if samples else None}),flush=True)
