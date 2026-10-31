#!/usr/bin/env python3
"""Short real-relay test of the opt-in SIGNER_HARDWARE_TEST image. Synthetic keys only."""
import argparse,asyncio,base64,hashlib,hmac,json,math,os,time
from pathlib import Path
import serial,websockets,ssl,certifi
from cryptography.hazmat.primitives.ciphers import Cipher,algorithms
from ecdsa import SECP256k1
from verify import verify
G=SECP256k1.generator;N=SECP256k1.order;P=SECP256k1.curve.p()
def pub(secret):return f'{(secret*G).x():064x}'
def tagged(tag,data):
 t=hashlib.sha256(tag.encode()).digest();return hashlib.sha256(t+t+data).digest()
def sign(secret,digest):
 point=secret*G;d=secret if point.y()%2==0 else N-secret
 aux=os.urandom(32);t=bytes(a^b for a,b in zip(d.to_bytes(32,'big'),tagged('BIP0340/aux',aux)))
 k=int.from_bytes(tagged('BIP0340/nonce',t+point.x().to_bytes(32,'big')+digest),'big')%N
 R=k*G;k=k if R.y()%2==0 else N-k
 r=R.x().to_bytes(32,'big');e=int.from_bytes(tagged('BIP0340/challenge',r+point.x().to_bytes(32,'big')+digest),'big')%N
 return (r+((k+e*d)%N).to_bytes(32,'big')).hex()
def canonical(event):return json.dumps([0,event['pubkey'],event['created_at'],event['kind'],event['tags'],event['content']],separators=(',',':'),ensure_ascii=False).encode()
def event(secret,recipient,content):
 e=dict(pubkey=pub(secret),created_at=int(time.time()),kind=24133,tags=[['p',recipient]],content=content)
 e['id']=hashlib.sha256(canonical(e)).hexdigest();e['sig']=sign(secret,bytes.fromhex(e['id']));return e
def conversation(secret,peer):
 x=int(peer,16);y=pow((x*x*x+7)%P,(P+1)//4,P);y=y if y%2==0 else P-y
 from ecdsa.ellipticcurve import Point
 raw=(secret*Point(SECP256k1.curve,x,y,N)).x().to_bytes(32,'big')
 return hmac.digest(b'nip44-v2',raw,'sha256')
def message_keys(key,nonce):
 block=b'';out=b''
 for i in range(1,4):block=hmac.digest(key,block+nonce+bytes([i]),'sha256');out+=block
 return out[:32],out[32:44],out[44:76]
def crypt(key,nonce,data):return Cipher(algorithms.ChaCha20(key,b'\0'*4+nonce),mode=None).encryptor().update(data)
def encrypt(text,key,nonce=None):
 data=text.encode();length=len(data);power=1<<(length-1).bit_length();chunk=32 if power<=256 else power//8
 padded=32 if length<=32 else chunk*math.ceil(length/chunk)
 nonce=nonce or os.urandom(32);chacha,iv,mac=message_keys(key,nonce)
 cipher=crypt(chacha,iv,length.to_bytes(2,'big')+data+b'\0'*(padded-length))
 return base64.b64encode(b'\2'+nonce+cipher+hmac.digest(mac,nonce+cipher,'sha256')).decode()
def decrypt(payload,key):
 data=base64.b64decode(payload,validate=True);assert data[0]==2
 nonce,cipher,mac=data[1:33],data[33:-32],data[-32:];chacha,iv,mkey=message_keys(key,nonce)
 assert hmac.compare_digest(mac,hmac.digest(mkey,nonce+cipher,'sha256'))
 plain=crypt(chacha,iv,cipher);length=int.from_bytes(plain[:2],'big');return plain[2:2+length].decode()
def validate(e):
 digest=hashlib.sha256(canonical(e)).hexdigest();assert digest==e['id'] and verify(e['pubkey'],digest,e['sig'])
async def run(a):
 key=conversation(3,pub(2));counter=0;records=[];expected={};cancelled=set();last_connected=False
 port=serial.Serial(a.port,115200,timeout=0)
 log=a.output.open('w')
 def record(item):print(item,flush=True);log.write(json.dumps(item)+'\n');log.flush();records.append(item)
 def command(c):port.write(c.encode());port.flush()
 async def serial_lines(duration=.2):
  nonlocal last_connected
  end=time.monotonic()+duration;buf=b''
  while time.monotonic()<end:
   buf+=port.read(port.in_waiting or 1)
   while b'\n' in buf:
    line,buf=buf.split(b'\n',1);line=line.decode(errors='replace').strip()
    if line.startswith(('TEST,','Guru Meditation','assert failed','UI::showToast()','RemoteSigner::handle')):
     record({'serial':line})
     if line.startswith('TEST,status,'):last_connected=line.split(',')[2]=='1' 
   await asyncio.sleep(.01)
 for attempt in range(210):
  command('t');await serial_lines(.4)
  if last_connected:break
  await asyncio.sleep(.6)
 else:raise RuntimeError('Board did not connect to the relay within 210 seconds')
 async with websockets.connect(a.relay,ping_interval=20,ssl=ssl.create_default_context(cafile=certifi.where())) as ws:
  await ws.send(json.dumps(['REQ','responses',{'kinds':[24133],'#p':[pub(3)],'since':int(time.time())-1}]))
  async def send(method='sign_event',kind=1,content='x'*256):
   nonlocal counter
   counter+=1;rid=f'smoke-{time.time_ns()}-{counter}'
   note=dict(created_at=int(time.time()),kind=kind,tags=[],content=content)
   params=[json.dumps(note,separators=(',',':'))] if method=='sign_event' else []
   request=dict(id=rid,method=method,params=params)
   if method=='sign_event':expected[rid]=note
   e=event(3,pub(2),encrypt(json.dumps(request,separators=(',',':')),key))
   validate(e)
   start=time.perf_counter();await ws.send(json.dumps(['EVENT',e]));return rid,start,e
  async def receive(ids,timeout=12):
   found={};end=time.monotonic()+timeout
   while ids-found.keys():
    try:message=json.loads(await asyncio.wait_for(ws.recv(),max(.01,end-time.monotonic())))
    except asyncio.TimeoutError:
     await serial_lines(.4);raise
    arrived=time.perf_counter()
    if message[0]=='OK' and not message[2]:record({'relay_rejection':message[3]})
    if message[0]=='CLOSED':record({'relay_closed':message[2]})
    if message[0]=='EVENT':
     e=message[2]
     if e['pubkey']!=pub(2):continue
     validate(e);result=json.loads(decrypt(e['content'],key));rid=result['id']
     if rid in cancelled:assert 'result' not in result,'Stale cancelled request produced a result' 
     if rid in ids:
      if result.get('result','').startswith('{'):
       note=json.loads(result['result']);validate(note);assert note['pubkey']==pub(1)
       assert all(note[field]==value for field,value in expected[rid].items())
      found[rid]=(arrived,result)
   return found
  async def overload_check():
   command('m');await asyncio.sleep(.5)
   old=await send();cancelled.add(old[0]);await asyncio.sleep(.7)
   for i in range(8):
    queued=await send();cancelled.add(queued[0])
   for attempt in range(12):
    await asyncio.sleep(.4);command('t');await serial_lines(.3)
    if not last_connected:break
   assert not last_connected,'Overload should close the relay session'
   for attempt in range(210):
    await asyncio.sleep(1);command('t');await serial_lines(.3)
    if last_connected:break
   else:raise RuntimeError('Board did not recover after queue overload')
   command('a');rid,_,_=await send(method='ping');assert (await receive({rid}))[rid][1]['result']=='pong'
   record({'case':'queue_overload_cancels_and_recovers','passed':True})
  if a.overload_only:
   await overload_check();record({'case':'overload_complete','passed':True});return
  await asyncio.sleep(3);command('t');await serial_lines()
  for i in range(0 if a.controls_only else 21):
   rid,start,_=await send();received=await receive({rid});when,result=received[rid];assert 'result' in result
   record({'case':'individual_sign_256','iteration':i,'ms':round((when-start)*1000,3)})
  command('t');await serial_lines()
  if a.timing_only:
   record({'case':'timing_complete','passed':True});port.close();log.close();return
  jobs=[await send() for _ in range(4)];received=await receive({x[0] for x in jobs})
  assert all('result' in r[1] for r in received.values());record({'case':'overlap_four','responses':len(received)})
  command('p');await asyncio.sleep(.5)
  rid,_,_=await send(kind=2);result=(await receive({rid}))[rid][1];assert 'error' in result
  record({'case':'kind_restriction','result':result['error']})
  command('m');await asyncio.sleep(.5)
  rid,_,_=await send();await asyncio.sleep(.7);command('t');await serial_lines();command('d')
  assert 'error' in (await receive({rid}))[rid][1];record({'case':'approval_deny','passed':True})
  rid,_,_=await send();await asyncio.sleep(.7);command('a');assert 'result' in (await receive({rid}))[rid][1]
  record({'case':'approval_accept','passed':True})
  # A later request must not overwrite the request currently displayed for approval.
  first=await send(content='first approval');second=await send(content='second approval')
  await asyncio.sleep(.7);command('a');assert 'result' in (await receive({first[0]}))[first[0]][1]
  await asyncio.sleep(.7);command('d');assert 'error' in (await receive({second[0]}))[second[0]][1]
  record({'case':'overlapping_approvals','passed':True})
  rid,_,_=await send();cancelled.add(rid);await asyncio.sleep(.7);command('r');await asyncio.sleep(.3);command('a')
  await asyncio.sleep(.3);new,_,_=await send();assert 'error' in (await receive({new}))[new][1]
  record({'case':'revoke_pending_approval','passed':True})
  command('n');command('p');await asyncio.sleep(.5)
  outage=time.monotonic();command('o');await asyncio.sleep(1);command('t');await serial_lines()
  assert not last_connected
  for attempt in range(210):
   await asyncio.sleep(1);command('t');await serial_lines(.3)
   if last_connected:break
  else:raise RuntimeError('Board did not recover from WiFi outage')
  recovered=time.monotonic()-outage
  rid,start,_=await send();when,result=(await receive({rid},20))[rid];assert 'result' in result
  record({'case':'after_five_second_outage','recovery_seconds':round(recovered,3),'ms':round((when-start)*1000,3)})
  # Authentication rejects altered events before decrypting; a valid request still works.
  rid,_,e=await send(method='ping');await receive({rid});e['content']=e['content'][:-1]+'A'
  await ws.send(json.dumps(['EVENT',e]));await asyncio.sleep(.4)
  rid,_,_=await send(method='ping');assert (await receive({rid}))[rid][1]['result']=='pong'
  record({'case':'invalid_event_then_valid_ping','passed':True})
  command('m');await asyncio.sleep(.4)
  old=await send();cancelled.add(old[0]);await asyncio.sleep(.7);command('k');await asyncio.sleep(.3);command('a');command('j');await asyncio.sleep(.4)
  rid,_,_=await send(method='get_public_key');assert (await receive({rid}))[rid][1]['result']==pub(1)
  record({'case':'key_change_cancels_approval','passed':True})
  old=await send();cancelled.add(old[0]);await asyncio.sleep(.7);command('o');await asyncio.sleep(1);command('a')
  for attempt in range(210):
   await asyncio.sleep(1);command('t');await serial_lines(.3)
   if last_connected:break
  else:raise RuntimeError('Board did not reconnect during stale-approval test')
  rid,_,_=await send(method='ping');assert (await receive({rid}))[rid][1]['result']=='pong'
  record({'case':'session_change_cancels_approval','passed':True})
  await overload_check()
  command('c');await asyncio.sleep(.3);command('t');await serial_lines();command('s')
  record({'case':'complete','passed':True})
 port.close();log.close()
if __name__=='__main__':
 p=argparse.ArgumentParser(description=__doc__);p.add_argument('--timing-only',action='store_true');p.add_argument('--controls-only',action='store_true');p.add_argument('--overload-only',action='store_true');p.add_argument('--port',default='/dev/cu.usbmodem1101');p.add_argument('--relay',default='wss://relay.nostrconnect.com');p.add_argument('--output',type=Path,default=Path('.local-validation/relay-smoke.jsonl'));a=p.parse_args();asyncio.run(run(a))
