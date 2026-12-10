# Archived diagnostic reference: historical addresses/ports/dependencies apply.
# Credentials have been redacted. Review the complete script before reuse.
if __name__ == "__main__":
    raise SystemExit("Reference copy only: use the original environment and explicitly review/enable before running.")

from pathlib import Path
import base64, json, os, socket, struct, subprocess, tempfile, time, urllib.request
from urllib.parse import urlsplit
folder = Path(tempfile.mkdtemp(prefix='box3-simulation-live-check-'))
edge = r'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe'
port = 9238
p = subprocess.Popen([edge, '--headless=new', '--disable-gpu', '--no-first-run', '--disable-extensions', '--remote-debugging-port='+str(port), '--user-data-dir='+str(folder/'profile'), '--window-size=1440,1200', 'about:blank'], stdout=subprocess.DEVNULL, stderr=(folder/'browser.log').open('wb'))
def get(url, method='GET'):
    with urllib.request.urlopen(urllib.request.Request(url, method=method), timeout=3) as r: return json.load(r)
try:
    for _ in range(50):
        try:
            tab = get(f'http://127.0.0.1:{port}/json/new?http://127.0.0.1:8765/?timer', 'PUT'); break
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
    for _ in range(100):
        if js('typeof BoxCalibration')=='object': break
        time.sleep(.1)
    assert js('typeof BoxCalibration')=='object', js('({url:location.href,title:document.title,body:document.body?.innerText?.slice(0,500)})')
    for _ in range(100):
        state=js('({bridge:S.bridge, mode:S.mode, model:S.model, error:S.lastDetErr, count:S.boxes.length})')
        if state['bridge'].get('ok') and state['mode']=='live' and state.get('model'): break
        time.sleep(.2)
    assert state['bridge'].get('ok') and state['mode']=='live',state
    print('Actual camera through bridge into browser:',json.dumps(state),flush=True)
    def remote(command):
        req=urllib.request.Request('http://192.168.0.123:8765/remote/cmd',data=json.dumps({'key':'<SIMULATION_REMOTE_KEY>',**command}).encode(),headers={'Content-Type':'application/json'})
        with urllib.request.urlopen(req,timeout=2) as r:
            assert r.status==200
            return json.load(r)
    try:
        for i in range(20):
            reply=remote({'dirs':[]})
            assert reply['ok'] and reply['age_s'] is not None and reply['age_s']<1.5,reply
            time.sleep(.05)
        print('Remote endpoint: 20/20 complete HTTP 200 responses with fresh browser telemetry.',flush=True)
        remote({'drive':'remote','dirs':['left']})
        time.sleep(.15)
        state=js('({drive:S.drive,command:remoteLabel(),phone:R.phone.active})')
        assert state['drive']=='remote' and state['command']=='left' and state['phone'],state
        print('LAN remote command reached browser:',json.dumps(state),flush=True)
    finally:
        remote({'drive':'auto','dirs':[]})
    time.sleep(.3)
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
