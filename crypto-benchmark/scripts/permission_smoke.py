#!/usr/bin/env python3
"""Focused approval tests. Requires SIGNER_HARDWARE_TEST; public fixtures only."""
import argparse,asyncio,json,ssl,time,subprocess
from pathlib import Path
import certifi,serial,websockets
from relay_smoke import pub,event,encrypt,decrypt,conversation,validate
async def run(a):
 a.output.parent.mkdir(parents=True,exist_ok=True)
 port=serial.Serial(a.port,115200,timeout=0);buffer=b'';status=None;policy=None
 log=a.output.open('w');cancelled=set();expected={}
 def record(value):print(value,flush=True);log.write(json.dumps(value)+'\n');log.flush()
 def command(value):port.write(value.encode());port.flush()
 async def serial_poll(seconds=.15):
  nonlocal buffer,status,policy
  end=time.monotonic()+seconds
  while time.monotonic()<end:
   buffer+=port.read(port.in_waiting or 1)
   while b'\n' in buffer:
    line,buffer=buffer.split(b'\n',1);line=line.decode(errors='replace').strip()
    if line.startswith(('TEST,','UI::showToast()')):
     record({'serial':line})
     if line.startswith('TEST,status,'):status=line.split(',')
     if line.startswith('TEST,policy,'):policy=json.loads(line[len('TEST,policy,'):])
   await asyncio.sleep(.01)
 async def ready():
  for i in range(80):
   command('t');await serial_poll(.3)
   if status and status[2]=='1' and len(status)>7 and int(status[7])>0:return
   await asyncio.sleep(.3)
  raise RuntimeError('board not ready')
 async def pending():
  for i in range(30):
   command('t');await serial_poll(.2)
   if status and status[4]=='1':return
   await asyncio.sleep(.1)
  raise RuntimeError('approval did not appear')
 async def get_policy():
  nonlocal policy
  policy=None;command('Q')
  for i in range(15):
   await serial_poll(.15)
   if policy is not None:return policy
  raise RuntimeError('no policy response')
 async def capture(name):
  if not a.capture_dir:return
  a.capture_dir.mkdir(parents=True,exist_ok=True)
  args=['/usr/local/bin/ffmpeg','-hide_banner','-f','avfoundation','-framerate','30','-i','FaceTime HD Camera:none','-vf','select=gte(n\,60)','-frames:v','1','-y',str(a.capture_dir/name)]
  await asyncio.to_thread(subprocess.run,args,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,check=True)
 await ready()
 async with websockets.connect(a.relay,ssl=ssl.create_default_context(cafile=certifi.where())) as ws:
  await ws.send(json.dumps(['REQ','approval-test',{'kinds':[24133],'#p':[pub(3),pub(5)],'since':int(time.time())-1}]))
  async def send(method='sign_event',kind=1,secret=3):
   rid='permission-'+str(time.time_ns());note=dict(created_at=int(time.time()),kind=kind,tags=[],content='synthetic approval fixture\n'*12)
   params=[json.dumps(note,separators=(',',':'))] if method=='sign_event' else [pub(2),'']
   expected[rid]=note
   wire=event(secret,pub(2),encrypt(json.dumps(dict(id=rid,method=method,params=params)),conversation(secret,pub(2))))
   validate(wire);await ws.send(json.dumps(['EVENT',wire]));return rid
  async def receive(rid,seconds=12):
   end=time.monotonic()+seconds
   while True:
    msg=json.loads(await asyncio.wait_for(ws.recv(),max(.01,end-time.monotonic())))
    if msg[0]!='EVENT':continue
    wire=msg[2]
    if wire['pubkey']!=pub(2):continue
    validate(wire);recipient=next(t[1] for t in wire['tags'] if t[0]=='p');secret=5 if recipient==pub(5) else 3
    reply=json.loads(decrypt(wire['content'],conversation(secret,pub(2))))
    if reply['id'] in cancelled:assert 'result' not in reply,'stale request succeeded'
    if reply['id']!=rid:continue
    if reply.get('result','').startswith('{'):
     signed=json.loads(reply['result']);validate(signed);assert signed['pubkey']==pub(1)
     assert all(signed[k]==v for k,v in expected[rid].items())
    return reply
  command('C');await asyncio.sleep(.5)
  rid=await send('connect');await pending();await capture('pairing-choices.jpg');command('a');assert (await receive(rid))['result']=='ack'
  p=await get_policy();assert p=={'authorized':True,'all':False,'allowed':'','kinds':''};record({'case':'pair_ask_each_time','passed':True})
  rid=await send();await pending();await capture('event-always-approve.jpg');command('x');assert 'result' in await receive(rid)
  p=await get_policy();assert p['kinds']=='1' and not p['all'] and p['allowed']==''
  rid=await send();assert 'result' in await receive(rid) # no UI action
  rid=await send(kind=2);await pending();command('d');assert 'error' in await receive(rid)
  record({'case':'always_current_kind_only','passed':True})
  rid=await send('connect',secret=5);await pending();command('a');assert (await receive(rid))['result']=='ack'
  rid=await send(secret=5);await pending();command('d');assert 'error' in await receive(rid);record({'case':'other_client_unaffected','passed':True})
  command('L');await asyncio.sleep(.5);assert (await get_policy())['kinds']=='1'
  command('c');await asyncio.sleep(.2);command('e');await asyncio.sleep(.2);await capture('client-kind-settings.jpg');command('s')
  command('R');await asyncio.sleep(3);await ready();assert (await get_policy())['kinds']=='1'
  rid=await send();assert 'result' in await receive(rid);record({'case':'per_kind_persists_across_reboot','passed':True})
  command('G');await asyncio.sleep(.3);rid=await send(kind=1);assert 'error' in await receive(rid);record({'case':'allowed_kind_denial_precedes_auto','passed':True})
  command('m');await asyncio.sleep(.3);rid=await send(kind=9);await pending();command('F');command('x');assert 'error' in await receive(rid)
  assert (await get_policy())['kinds']=='';record({'case':'kind_save_failure_signs_nothing','passed':True})
  rid=await send(kind=9);cancelled.add(rid);await pending();command('r');await asyncio.sleep(.3);command('x');command('n');await asyncio.sleep(.3)
  assert (await get_policy())['kinds']=='';rid=await send(method='ping');assert (await receive(rid))['result']=='pong';record({'case':'stale_dialog_cannot_grant_kind','passed':True})
  command('C');await asyncio.sleep(.3);command('b');await pending();command('F');command('x');assert 'error' in await receive('valid-secret-pairing')
  assert not (await get_policy())['authorized'];record({'case':'pair_save_failure_grants_nothing','passed':True})
  command('b');await pending();command('x');assert (await receive('valid-secret-pairing'))['result']=='ack'
  p=await get_policy();assert p['all'] and p['allowed']=='' and p['kinds']==''
  for kind in (1,2,30023):
   rid=await send(kind=kind);assert 'result' in await receive(rid)
  command('R');await asyncio.sleep(3);await ready();p=await get_policy();assert p['all'] and not p['allowed']
  rid=await send(kind=2);assert 'result' in await receive(rid);record({'case':'valid_secret_choice_auto_all_and_reboot','passed':True})
  command('P');await asyncio.sleep(.3);await capture('synthetic-keypad.jpg');record({'case':'keypad_ready_for_physical_test','passed':True})
  await serial_poll(3)
  record({'case':'complete','passed':True})
 port.close();log.close()
if __name__=='__main__':
 p=argparse.ArgumentParser(description=__doc__);p.add_argument('--port',default='/dev/cu.usbmodem1101');p.add_argument('--relay',default='wss://relay.nostrconnect.com');p.add_argument('--output',type=Path,default=Path('.local-validation/permission-smoke.jsonl'));p.add_argument('--capture-dir',type=Path);asyncio.run(run(p.parse_args()))
