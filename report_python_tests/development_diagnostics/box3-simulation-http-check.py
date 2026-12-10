# Archived diagnostic reference: historical addresses/ports/dependencies apply.
# Credentials have been redacted. Review the complete script before reuse.
if __name__ == "__main__":
    raise SystemExit("Reference copy only: use the original environment and explicitly review/enable before running.")

from pathlib import Path
import base64, json, os, socket, struct, subprocess, tempfile, time, urllib.request
from urllib.parse import urlsplit
folder = Path(tempfile.mkdtemp(prefix='box3-simulation-http-check-'))
edge = r'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe'
port = 9238
p = subprocess.Popen([edge, '--headless=new', '--disable-gpu', '--no-first-run', '--disable-extensions', '--remote-debugging-port='+str(port), '--user-data-dir='+str(folder/'profile'), '--window-size=1440,1200', 'about:blank'], stdout=subprocess.DEVNULL, stderr=(folder/'browser.log').open('wb'))
def get(url, method='GET'):
    with urllib.request.urlopen(urllib.request.Request(url, method=method), timeout=3) as r: return json.load(r)
try:
    for _ in range(50):
        try:
            tab = get(f'http://127.0.0.1:{port}/json/new?http://127.0.0.1:8876/?timer', 'PUT'); break
        except OSError: time.sleep(.1)
    else: raise RuntimeError('Browser debugger unavailable')
    u = urlsplit(tab['webSocketDebuggerUrl'])
    s = socket.create_connection((u.hostname,u.port), timeout=5)
    key = base64.b64encode(os.urandom(16)).decode()
    s.sendall(f'GET {u.path} HTTP/1.1\r\nHost: {u.netloc}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n'.encode())
    header = b''
    while not header.endswith(b'\r\n\r\n'): header += s.recv(1)
    assert header.split(b' ')[1] == b'101', header
    def read(n):
        data=b''
        while len(data)<n:
            part=s.recv(n-len(data))
            if not part: raise RuntimeError('Debugger disconnected')
            data+=part
        return data
    seq=0
    def cdp(method,params=None):
        global seq
        seq+=1
        data=json.dumps({'id':seq,'method':method,'params':params or {}}).encode(); n=len(data); mask=os.urandom(4)
        head=bytes([129,128|n]) if n<126 else bytes([129,254])+struct.pack('!H',n)
        s.sendall(head+mask+bytes(v^mask[i%4] for i,v in enumerate(data)))
        while True:
            first,length=read(2); size=length&127
            if size==126: size=struct.unpack('!H',read(2))[0]
            elif size==127: size=struct.unpack('!Q',read(8))[0]
            data=read(size)
            if first&15!=1: continue
            msg=json.loads(data)
            if msg.get('id')==seq:
                assert 'error' not in msg, msg
                return msg.get('result',{})
    def js(expression):
        result=cdp('Runtime.evaluate',{'expression':expression,'returnByValue':True})
        assert 'exceptionDetails' not in result,result
        return result['result'].get('value')
    for _ in range(30):
        if js('document.readyState')=='complete': break
        time.sleep(.1)
    assert js('typeof BoxCalibration')=='object'
    assert js('document.getElementById("calib-status").textContent').startswith('Person · Demo geometry'), js('document.body.innerText')
    print('HTTP bridge: page and external calibration.js initialized in Edge.')
    for label,distance in [('person',2.5),('face',1.2),('human',3)]:
        expression='''(() => {setMode("live",true); const label=LABEL; onDetect("box3",{ok:true,payload:{units:"fraction",objects:[{label,score:90,x:.5,y:.5,w:.2,h:.5}]}},10); const enabled=!$("calib").disabled; $("calib-distance").value=DISTANCE; $("calib-distance").dispatchEvent(new Event("input")); $("calib").click(); onDetect("box3",{ok:true,payload:{units:"fraction",objects:[{label,score:90,x:.5,y:.5,w:.2,h:.5}]}},10); return {enabled,distance:S.meas.d,status:$("calib-status").textContent};})()'''.replace('LABEL',json.dumps(label)).replace('DISTANCE',json.dumps(str(distance)))
        result=js(expression)
        assert result['enabled'] and abs(result['distance']-distance)<1e-8,result
        assert 'Calibrated' in result['status'],result
        print(f'Live DOM calibration: {label} -> {distance} m passed (synthetic detection).')
    js('setMode("demo",true)')
    time.sleep(1)
    screenshot=cdp('Page.captureScreenshot',{'format':'png'})
    (folder/'simulation.png').write_bytes(base64.b64decode(screenshot['data']))
    print('Screenshot:',folder/'simulation.png')
    try:
        with urllib.request.urlopen('http://127.0.0.1:8765/calibration.js',timeout=2) as response:
            print('Existing bridge port 8765: calibration helper HTTP',response.status)
    except OSError as error: print('Existing bridge port 8765:',str(error))
    cdp('Browser.close')
finally:
    try: p.wait(timeout=5)
    except subprocess.TimeoutExpired:
        subprocess.run(['taskkill','/PID',str(p.pid),'/T','/F'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
