// Run against an ephemeral localhost TLS server and disposable identities.
import assert from 'node:assert/strict'
import { spawn } from 'node:child_process'
import { createRequire } from 'node:module'
import { withRelay } from '../../.pio/libdeps/esp32-s3-n16r8v/Nostr/tests/relay/loopback.mjs'

const require = createRequire(new URL('../../.pio/libdeps/esp32-s3-n16r8v/Nostr/tests/relay/package.json', import.meta.url))
const { finalizeEvent, getPublicKey, verifyEvent } = require('nostr-tools/pure')
const { v2 } = require('nostr-tools/nip44')
const key = n => Uint8Array.from([...Array(31).fill(0), n])
const user = getPublicKey(key(1)), device = getPublicKey(key(2)), peer = key(3)
const conversation = v2.utils.getConversationKey(peer, device)
const created_at = Math.floor(Date.now() / 1000)
const note = { kind: 1, created_at, tags: [['t', '🚀'], ['a', 'b', 'c']], content: 'line\n"quoted" ' + 'z'.repeat(12000) }

await withRelay(async ({ base, wss, cert }) => {
  let replies = 0, visits = 0
  const path = '/signer?x=1&y=2'
  wss.on('connection', (ws, req) => {
    ++visits
    assert.equal(req.url, path)
    let sub
    const request = () => {
      if (replies === 1) note.content = 'z'.repeat(70000)
      const rpc = { id: String(replies), method: 'sign_event', params: [JSON.stringify(note)] }
      const content = v2.encrypt(JSON.stringify(rpc), conversation)
      const sign = pub => finalizeEvent({ kind: 24133, created_at, tags: [['p', pub]], content }, peer)
      const event = sign(device)
      if (!replies) {
        ws.send(JSON.stringify(['EVENT', sub, { ...event, content: 'tampered' }]))
        ws.send(JSON.stringify(['EVENT', sub, sign(user)]))
      }
      const wire = JSON.stringify(['EVENT', sub, event])
      ws.send(wire.slice(0, 100), { fin: false })
      ws.ping('fragment')
      ws.send(wire.slice(100), { fin: true })
      ws.send(wire) // replay
    }
    ws.on('message', raw => {
      const [cmd, value, filter] = JSON.parse(raw)
      if (cmd === 'REQ') {
        assert.deepEqual(filter, { kinds: [24133], '#p': [device], limit: 0 })
        sub = value
        ws.send(JSON.stringify(['EOSE', sub]))
        return request()
      }
      assert.equal(cmd, 'EVENT')
      assert.ok(verifyEvent(value))
      assert.equal(value.kind, 24133)
      assert.equal(value.pubkey, device)
      assert.deepEqual(value.tags, [['p', getPublicKey(peer)]])
      const rpc = JSON.parse(v2.decrypt(value.content, conversation))
      assert.equal(rpc.id, String(replies))
      const signed = JSON.parse(rpc.result)
      assert.ok(verifyEvent(signed))
      assert.equal(signed.pubkey, user)
      for (const field in note) assert.deepEqual(signed[field], note[field])
      if (++replies === 3) return // simulate a lost OK
      ws.send(JSON.stringify(['OK', value.id, replies === 1, '']))
      if (replies === 1) return ws.close() // automatic reconnect and live-only resubscription
      request()
    })
  })
  await new Promise((resolve, reject) => {
    const child = spawn(process.argv[2], [cert, base + path], { stdio: 'inherit' })
    child.once('error', reject)
    child.once('exit', (code, signal) => code === 0 ? resolve() : reject(Error('Signer exited ' + (signal || code))))
  })
  assert.equal(replies, 3)
  assert.equal(visits, 2)
})

await withRelay(async ({ base, wss, cert }) => {
  const urls = [base + '/first', base + '/second']
  const sockets = new Map()
  const replies = []
  function request(id) {
    const content = v2.encrypt(JSON.stringify({ id, method: 'switch_relays', params: [] }), conversation)
    const event = finalizeEvent({ kind: 24133, created_at, tags: [['p', device]], content }, peer)
    for (const { ws, sub } of sockets.values()) ws.send(JSON.stringify(['EVENT', sub, event]))
  }
  wss.on('connection', (ws, req) => {
    const path = req.url
    if (path === '/first' && replies.length >= 2) return ws.terminate()
    ws.on('message', raw => {
      const [cmd, event, filter] = JSON.parse(raw)
      if (cmd === 'REQ') {
        assert.deepEqual(filter, { kinds: [24133], '#p': [device], limit: 0 })
        sockets.set(path, { ws, sub: event })
        ws.send(JSON.stringify(['EOSE', event]))
        if (sockets.size === 2) request('both')
        return
      }
      assert.equal(cmd, 'EVENT')
      assert.ok(verifyEvent(event))
      assert.equal(event.pubkey, device)
      const rpc = JSON.parse(v2.decrypt(event.content, conversation))
      assert.deepEqual(JSON.parse(rpc.result), urls)
      assert.equal(rpc.id, replies.length < 2 ? 'both' : 'survivor')
      replies.push(event.id)
      ws.send(JSON.stringify(['OK', event.id, path === '/second', '']))
      if (replies.length === 2) {
        assert.equal(replies[0], replies[1])
        sockets.get('/first').ws.close()
        sockets.delete('/first')
        setTimeout(() => request('survivor'), 200)
      }
    })
  })
  await new Promise((resolve, reject) => {
    const child = spawn(process.argv[2], [cert, ...urls], { stdio: 'inherit' })
    child.once('error', reject)
    child.once('exit', code => code === 0 ? resolve() : reject(Error('Multi-relay client failed')))
  })
  assert.equal(replies.length, 3)
  assert.notEqual(replies[1], replies[2])
})
