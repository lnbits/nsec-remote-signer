import csv,json,pathlib
p=pathlib.Path(__file__).resolve().parents[1]/'vectors';v=json.loads((p/'nip44.vectors.json').read_text())['v2']
q=lambda s:'"'+''.join('\\%03o'%b for b in s.encode('utf-8'))+'"' 
o=['// Generated from the adjacent official vector files. Do not hand edit.','static void conformanceTests() {']
for x in v['valid']['get_conversation_key']:
 o+=['{uint8_t key[32];check(nostr::crypto::conversationKey('+q(x['sec1'])+','+q(x['pub2'])+',key) && toHex(key,32)=='+q(x['conversation_key'])+',"nip44_official_conversation");}']
for x in v['invalid']['get_conversation_key']:
 o+=['{uint8_t key[32];check(!nostr::crypto::conversationKey('+q(x['sec1'])+','+q(x['pub2'])+',key),"nip44_official_invalid_key");}']
for group in [v['valid']['get_message_keys']]:
 for x in group['keys']:
  o+=['{uint8_t key[32],nonce[32],chacha[32],iv[12],mac[32];fromHex('+q(group['conversation_key'])+',key,32);fromHex('+q(x['nonce'])+',nonce,32);check(getMessageKeys(key,nonce,chacha,iv,mac) && toHex(chacha,32)=='+q(x['chacha_key'])+' && toHex(iv,12)=='+q(x['chacha_nonce'])+' && toHex(mac,32)=='+q(x['hmac_key'])+',"nip44_official_message_keys");}']
for length,padded in v['valid']['calc_padded_len']:
 o+=['check(calcPaddedLen('+str(length)+')=='+str(padded)+',"nip44_official_padding");']
for x in v['valid']['encrypt_decrypt']:
 o+=['{uint8_t nonce[32];fromHex('+q(x['nonce'])+',nonce,32);check(encryptMessageNip44('+q(x['plaintext'])+','+q(x['conversation_key'])+',true,nonce)=='+q(x['payload'])+',"nip44_official_encrypt");check(decryptMessageNip44('+q(x['payload'])+','+q(x['conversation_key'])+',true)=='+q(x['plaintext'])+',"nip44_official_decrypt");}']
for x in v['valid']['encrypt_decrypt_long_msg']:
 o+=['{String text;for(size_t i=0;i<'+str(x['repeat'])+';++i)text+='+q(x['pattern'])+';uint8_t nonce[32],hash[32];fromHex('+q(x['nonce'])+',nonce,32);sha256(text,hash);check(toHex(hash,32)=='+q(x['plaintext_sha256'])+',"nip44_official_long_plaintext");String payload=encryptMessageNip44(text,'+q(x['conversation_key'])+',true,nonce);sha256(payload,hash);check(toHex(hash,32)=='+q(x['payload_sha256'])+',"nip44_official_long_encrypt");check(decryptMessageNip44(payload,'+q(x['conversation_key'])+',true)==text,"nip44_official_long_decrypt");}']
for x in v['invalid']['decrypt']:
 o+=['check(decryptMessageNip44('+q(x['payload'])+','+q(x['conversation_key'])+',true).isEmpty(),"nip44_official_reject");']
for x in csv.DictReader((p/'bip340.csv').open()):
 if len(x['message'])!=64:
  o+=['{uint8_t pub[32],msg['+str(max(1,len(x['message'])//2))+'],sig[64];secp256k1_xonly_pubkey key;fromHex('+q(x['public key'])+',pub,32);fromHex('+q(x['message'])+',msg,'+str(len(x['message'])//2)+');fromHex('+q(x['signature'])+',sig,64);check((secp256k1_xonly_pubkey_parse(secp256k1_context_static,&key,pub) && secp256k1_schnorrsig_verify(secp256k1_context_static,sig,msg,'+str(len(x['message'])//2)+',&key))=='+str(x['verification result']=='TRUE').lower()+',"bip340_official_'+x['index']+'");}']
  continue
 o+=['{uint8_t pub[32],msg[32],sig[64];fromHex('+q(x['public key'])+',pub,32);fromHex('+q(x['message'])+',msg,32);fromHex('+q(x['signature'])+',sig,64);check(nostr::signing::verify(pub,msg,sig)=='+str(x['verification result']=='TRUE').lower()+',"bip340_official_'+x['index']+'");}']
 if x['secret key']:
  o+=['{uint8_t secret[32],msg[32],aux[32],sig[64];secp256k1_keypair pair;fromHex('+q(x['secret key'])+',secret,32);fromHex('+q(x['message'])+',msg,32);fromHex('+q(x['aux_rand'])+',aux,32);auto* ctx=secp256k1_context_create(SECP256K1_CONTEXT_NONE);check(secp256k1_keypair_create(ctx,&pair,secret) && secp256k1_schnorrsig_sign32(ctx,sig,msg,&pair,aux) && toHex(sig,64)==String('+q(x['signature'])+').substring(0),"bip340_sign_vector");secp256k1_context_destroy(ctx);}']
# uppercase toHex uses lowercase, adjust expected
for i,line in enumerate(o):
 if 'bip340_sign_vector' in line:
  # replace expected string uppercase with lower
  for x in csv.DictReader((p/'bip340.csv').open()):
   if x['secret key']:o[i]=o[i].replace(q(x['signature']),q(x['signature'].lower()))
o+=['}'];(p/'generated.h').write_text('\n'.join(o)+'\n')
