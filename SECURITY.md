# Security

This is research code accompanying a measurement paper. It has not been audited,
and it is not a product. Every entry below is a gap we went looking for and found,
and each one is stated in the paper. Read it before building anything on this.

## What the mechanism does establish

Verified on hardware, each by tampering with the field in question and confirming
rejection:

- **Origin.** A payload was produced by a holder of the device's tunnel private
  key, or of the registered client's private key. Forged signatures are rejected.
- **Freshness.** A captured payload cannot be presented again. Replayed and stale
  counters are rejected; the reserved-ceiling guard means a reboot cannot move the
  floor backwards and reopen the window.
- **Binding.** The signature covers a domain tag, direction, counter, cluster ID,
  command ID, a length-prefixed device key and the payload. Altering any of them
  is rejected, so a signed message cannot be redirected to another command, another
  cluster or another device, and a response cannot be replayed as a request.
- **Key authenticity against the hub.** The device's tunnel public key is signed by
  its Matter Device Attestation Certificate key, and the DAC chains to a public CSA
  root. The hub holds no DAC private key, so it cannot substitute its own key
  undetected, which is what makes it safe to fetch the bundle through the hub-relayed
  tunnel itself, with no out-of-band channel.

## What it does not establish

### 1. The swap attack, specified but not implemented

DAC validation proves *a* genuine device of the expected VID/PID. It does not prove
*the user's* device. A hostile hub could substitute a different genuine unit of the
same model and every check above still passes.

The fix is a short fingerprint of the tunnel public key, printed beside the setup QR
code and checked by the client at setup. That is the same trust root as the
commissioning passcode, which the user already transcribes from the device. **This is specified
and not implemented here.** Do not read the DAC binding as a defence against it.

### 2. One counter space means one client

The replay guard keeps a single monotonic counter, so two clients would reject each
other's commands. Production needs a counter per client keyed by the client's public
key. No wire-format change is required for that; it was left out because the
measurement needed one client.

### 3. Client registration trusts physical presence

The device accepts a client public key only during a short window opened by a
physical action at the device. The component exposes the trigger,
`tunnel::GetClientKeyStore().OpenWindow()`, and leaves the action to the
manufacturer: a reset-pin gesture, setup over a direct link, or whatever the product
offers. This repository wires it to Button 4 on the nRF52840-DK, in
`lib/tunnel/tunnel_client_key.cpp`, and no shipping product has that button.

The registration message still travels through the hub. While the 60-second window
is open, a hostile hub can drop the client's key and register its own. The device
answers with the key it stored, signed with its tunnel key, so the client can detect
the substitution but cannot prevent it. The signature also covers a random nonce the
client sends with its request, so the hub cannot answer with an acknowledgement saved
from an earlier registration (from 2.0.0; see below). `tools/register_client_key.py`
is the reference client check.

A registered key can be replaced only inside a new window, and a factory reset clears
it (from 2.0.0; see below). The replay ceiling is not cleared, so commands signed before
a reset stay rejected if the same client key is registered again.

Physical presence is the same assumption Matter's own commissioning makes, and it
fails in the same circumstances: an attacker with physical access to the device can
register their own key.

### 4. Test attestation, not production

Builds here use the Matter development PKI (VID `0xFFF1`) and test attestation
credentials. A shipping device carries a production DAC. The identity binding is
structurally identical; the trust root is not. Certificates under
`evidence/test-vectors/` are public test material and confer nothing.

### 5. The tunnel is confidential to the hub, not to the network

Payloads are authenticated end to end, not encrypted. A hub cannot forge or alter
them; it *can* read them. Matter's own CASE session encrypts the link, so the hub is
the observer of interest. If payload confidentiality against the hub is required, the
envelope needs an AEAD layer, which this does not have.

### 6. The tunnel protects only what is sent through it

Every ecosystem that commissions the device becomes a Matter administrator, and an
administrator can invoke any cluster on it, including this one. The device acts on a
tunnel payload only when it is signed by the registered client key, so another
administrator can reach the vendor cluster but cannot use it. The unsigned message
types fetch the device's public identity, register a key while the window is open,
or echo bytes for the latency baseline, and carry no authority.

None of this covers the device's standard clusters. In `examples/lock` the standard
Door Lock cluster is still present, so any commissioned hub can lock and unlock the
device directly without touching the tunnel. Which operations travel only on the
signed path is the manufacturer's decision. Taking an operation off the standard
clusters withdraws it from every ecosystem's control, voice assistants and
automations included, as well as from a hostile hub.

## Fixed in 2.0.0

- **A saved registration acknowledgement could be replayed ([#3](https://github.com/kevindesai777/matter-tunnel/issues/3)).**
  Up to 1.2.0 the device signed its RegisterAck over a fixed preimage: counter 0 and the
  stored key, nothing from the request. A hub that had kept the ack from an earlier
  registration of key K could, when the client registered K again, drop the request,
  register its own key in the window and return the saved ack. Every check the client
  could make passed, and the device then trusted the hub's key. From 2.0.0 the client
  sends a 16-byte random nonce in RegisterClientKey, the device signs the nonce with the
  stored key under its own direction value, and the client rejects an ack that does not
  verify against its own nonce. The nonce-less request is no longer accepted.
- **A factory reset did not clear the client key ([#4](https://github.com/kevindesai777/matter-tunnel/issues/4)).**
  The key was stored at the settings key `tunnel/clientkey`. On builds without
  `CONFIG_CHIP_FACTORY_RESET_ERASE_SETTINGS`, which includes the examples here because
  they keep the DAC private key in PSA ITS, the SDK's factory reset deletes only Matter's
  own settings subtree, so the key survived and the next owner's device still accepted
  commands signed by the previous client. From 2.0.0 the key is kept in Matter's
  key-value store, which every SDK factory-reset path erases. A key registered under an
  earlier version is deleted at first use and must be registered again.

Both were found in a code review of 1.2.0.

## Fixed in 1.2.0

Versions 1.0.0 and 1.1.0 failed open when flash storage failed.

- **Replay guard ([#1](https://github.com/kevindesai777/matter-tunnel/issues/1)).** If the
  settings subsystem failed to initialise, the guard ran without persistence and reported
  success, so a reboot reset the floor to zero and any command already accepted could be
  replayed. A stored ceiling that could not be read back was treated as a first boot, with
  the same result. And the ceiling was raised in RAM before it was written, so a failed
  write left later counters accepted with no reservation on flash.
- **Client key registration ([#2](https://github.com/kevindesai777/matter-tunnel/issues/2)).**
  A key that failed to save was still installed in RAM and acknowledged to the client. After
  a reboot the device went back to the previous key.

Farzam Zohdi reported the first replay-guard path and the registration bug. The other two
replay-guard paths came up while fixing them. From 1.2.0 the device writes to flash before
it changes state in RAM. It refuses signed commands when the replay ceiling cannot be written
or read, and it refuses a registration it cannot save, keeping the previous key. These paths
have been reviewed and compiled but not exercised on hardware, which needs an injected
storage fault.

## Reporting a vulnerability

Open an issue, or email kevindesai777@gmail.com. There is no coordinated-disclosure
process and no security-fix SLA; treat this as research code.
