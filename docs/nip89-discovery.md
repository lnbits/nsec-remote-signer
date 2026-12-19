# Remote signer discovery proposal

The current firmware pairs with a device-specific `bunker://` link. It does
not publish a discovery event. [NIP-46](https://nips.nostr.com/46) also
describes how a client can find a signer application before pairing.

## Recommended approach

Publish one [NIP-89 handler](https://github.com/nostr-protocol/nips/blob/master/89.md#handler-information)
for the signer application, using a dedicated application key held by the
maintainer. This avoids linking an owner's signing identity, device routing
key or custom relay choices to a public directory. The firmware needs no
application private key.

The following unsigned example shows the fields of the handler. Use a stable
`d` value so the maintainer can update the same addressable event.

```json
{
  "kind": 31990,
  "tags": [
    ["d", "guition-remote-signer"],
    ["k", "24133"],
    ["relay", "wss://nrs.primal.net"],
    ["relay", "wss://relay.nip46.com"]
  ],
  "content": "{\"name\":\"Guition Nostr Remote Signer\"}"
}
```

Publish to public discovery relays that store kind 31990. The two relay tags
identify where clients can exchange kind 24133 messages. Never publish a
pairing link, secret, client list, private relay URL or WiFi credentials.

## Connection flow needed before launch

1. Host `/.well-known/nostr.json?name=_` on a maintained HTTPS domain. Map
   `names._` to the application public key and list the public defaults under
   `nip46.relays`. Include that domain in the application's metadata.
2. Clients query `{"kinds":[31990],"#k":["24133"]}`, verify signatures and
   check the author against the domain's NIP-05 record before generating a
   connection URI. Follow the [NIP-46 discovery appendix](https://github.com/nostr-protocol/nips/blob/master/46.md#remote-signer-discovery-via-nip-89).
3. Add a PIN-protected local import of a client-generated `nostrconnect://`
   URI. Validate the client public key, required secret, metadata, requested
   permissions and relay URLs. Show the client and relays for approval. The
   current AP mode takes the station offline, so stage the approved request
   in RAM with a short expiry and reconnect to WiFi before replying.
4. Send the encrypted connection response to the client on the agreed
   relays. Its result must contain the client's secret. Clear pending data
   on timeout, cancellation, completion or reboot. Keep normal on-device
   authorization and per-client signing policies.
5. Include a `nostrconnect_url` template only after a tested handoff exists
   that keeps the URI out of server logs, analytics and browser referrers.
   Keep QR pairing available for clients that cannot use discovery.

Test the complete flow with disposable identities on local relays, including
an unverified issuer, a declined request, repeated URIs, a relay outage and
an expired secret. Public announcement is a separate deployment decision.
