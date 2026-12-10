# Archived diagnostic reference: historical addresses/ports/dependencies apply.
# Credentials have been redacted. Review the complete script before reuse.
if __name__ == "__main__":
    raise SystemExit("Reference copy only: use the original environment and explicitly review/enable before running.")

from pathlib import Path
import subprocess,tempfile,urllib.request,shutil
url='http://127.0.0.1:8876/?timer'
with urllib.request.urlopen(url,timeout=4) as r:assert b'calibration.js' in r.read()
folder=Path(tempfile.mkdtemp(prefix='box3-simulation-check-'))
image=folder/'simulation.png'
source=Path(r'\\wsl.localhost\Ubuntu\home\leowe\ece655\muse-box3-sensors-camera\simulation')
for name in ['index.html','calibration.js']:shutil.copyfile(source/name,folder/name)
url=(folder/'index.html').as_uri()+'?timer' 
edge=Path(r'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe')
args=[str(edge),'--headless=new','--disable-gpu','--no-first-run','--disable-extensions',
      '--user-data-dir='+str(folder/'profile'),'--window-size=1440,1200','--virtual-time-budget=2000',
      '--timeout=15000','--screenshot='+str(image),'--dump-dom',url]
dom_file=folder/'rendered.html';error_file=folder/'browser.log'
out_handle=dom_file.open('wb');err_handle=error_file.open('wb')
p=subprocess.Popen(args,stdout=out_handle,stderr=err_handle)
try:
    p.wait(timeout=25)
    out_handle.close();err_handle.close()
    out=dom_file.read_bytes()
except subprocess.TimeoutExpired:
    subprocess.run(['taskkill','/PID',str(p.pid),'/T','/F'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    out_handle.close();err_handle.close()
    print(error_file.read_text(encoding='utf-8',errors='replace')[-3500:])
    raise RuntimeError('Browser smoke check timed out')
dom=out.decode('utf-8',errors='replace')
(folder/'rendered.html').write_text(dom,encoding='utf-8')
assert 'Demo geometry; live calibration is unchanged' in dom, 'Calibration helper did not initialize'
assert 'id="calib"' in dom and 'Calibrate person box' in dom
assert image.is_file(),'Screenshot was not produced'
print('Browser loaded calibration.js and initialized the Person demo controls.')
print('Screenshot:',image)
print('Rendered DOM:',folder/'rendered.html')
