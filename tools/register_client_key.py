#!/usr/bin/env python3
"""
Client side of VendorTunnel key registration, and a signed-request builder.

Registration (from 2.0.0):

  register_client_key.py request            # prints the 0x05 payload hex and its nonce
  # press Button 4, then send the payload with chip-tool:
  #   any command-by-id 0xFFF1FC02 0xFFF10000 '{"0":"hex:<payload>"}' 1 1
  register_client_key.py check --nonce <hex> --response <hex>

`check` accepts the ack only if the device's signature covers THIS request's
nonce and the key the device stored is this client's own. It rejects:

  - an ack whose signature does not cover the nonce: a replayed ack, or one
    from a 1.x device, which signed a fixed preimage with no nonce;
  - an ack naming a different key: a hub registered its own key in the window;
  - an AuthReject (0x07) or anything else.

  register_client_key.py signed --counter N [--payload unlock]

prints one signed request (0x02), for checking by hand whether the device holds
this client's key.

Keys: --client-key (default client_key.pem in the repo root) and --device-pub,
the device's 32-byte tunnel public key (default tunnel_pub.bin in the repo
root), as measure/harness.py uses them.

SPDX-License-Identifier: Apache-2.0
"""
import argparse
import os
import re
import secrets
import struct
import sys

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

CLUSTER = 0xFFF1FC02
COMMAND = 0xFFF10000
DIR_REQUEST = 0x02
DIR_REGISTER_ACK = 0x06
NONCE_LEN = 16


def preimage(direction, counter, device_pub, payload):
    return (b"MTUNv1" + bytes([direction]) + struct.pack('>I', counter)
            + struct.pack('>I', CLUSTER) + struct.pack('>I', COMMAND)
            + struct.pack('>H', len(device_pub)) + device_pub + payload)


def load(args):
    priv = serialization.load_pem_private_key(
        open(args.client_key, "rb").read(), password=None)
    pub = priv.public_key().public_bytes(
        serialization.Encoding.Raw, serialization.PublicFormat.Raw)
    return priv, pub


def unhex(s):
    """Accept plain hex, or chip-tool's '0x05, 0x00, ...' byte listing."""
    if '0x' in s:
        return bytes(int(b, 16) for b in re.findall(r'0x([0-9a-fA-F]{2})', s))
    return bytes.fromhex(re.sub(r'[^0-9a-fA-F]', '', s))


def cmd_request(args):
    _, pub = load(args)
    nonce = secrets.token_bytes(NONCE_LEN)
    payload = b"\x05" + struct.pack('>H', len(pub)) + pub + nonce
    print(f"nonce   {nonce.hex()}")
    print(f"payload {payload.hex()}")
    return 0


def cmd_check(args):
    _, own = load(args)
    device_pub = open(args.device_pub, "rb").read()
    nonce = unhex(args.nonce)
    r = unhex(args.response)

    if len(nonce) != NONCE_LEN:
        print(f"REJECT: nonce is {len(nonce)} bytes, expected {NONCE_LEN}")
        return 1
    if not r:
        print("REJECT: empty response")
        return 1
    if r[0] == 0x07:
        print("REJECT: AuthReject (window closed, or the request was malformed)")
        return 1
    if r[0] != 0x06 or len(r) < 3:
        print(f"REJECT: response type 0x{r[0]:02x}, expected RegisterAck 0x06")
        return 1

    klen = struct.unpack('>H', r[1:3])[0]
    stored = r[3:3 + klen]
    slen = struct.unpack('>H', r[3 + klen:5 + klen])[0]
    sig = r[5 + klen:5 + klen + slen]
    if len(stored) != klen or len(sig) != slen or 5 + klen + slen != len(r):
        print("REJECT: truncated or overlong RegisterAck")
        return 1

    try:
        Ed25519PublicKey.from_public_bytes(device_pub).verify(
            sig, preimage(DIR_REGISTER_ACK, 0, device_pub, nonce + stored))
    except InvalidSignature:
        print("REJECT: signature does not cover this request's nonce "
              "(replayed ack, 1.x device, or wrong device key)")
        return 1

    if stored != own:
        print(f"REJECT: device stored a DIFFERENT key {stored.hex()}; "
              "a hub registered its own key in the window")
        return 1

    print("OK: device stored this client's key, ack bound to this nonce")
    return 0


def cmd_signed(args):
    priv, _ = load(args)
    device_pub = open(args.device_pub, "rb").read()
    payload = args.payload.encode()
    sig = priv.sign(preimage(DIR_REQUEST, args.counter, device_pub, payload))
    out = (b"\x02" + struct.pack('>I', args.counter) + struct.pack('>H', len(payload))
           + payload + struct.pack('>H', len(sig)) + sig)
    print(out.hex())
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--client-key", default=os.path.join(REPO, "client_key.pem"))
    ap.add_argument("--device-pub", default=os.path.join(REPO, "tunnel_pub.bin"))
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("request")
    c = sub.add_parser("check")
    c.add_argument("--nonce", required=True)
    c.add_argument("--response", required=True)
    s = sub.add_parser("signed")
    s.add_argument("--counter", type=int, required=True)
    s.add_argument("--payload", default="unlock")
    args = ap.parse_args()
    return {"request": cmd_request, "check": cmd_check, "signed": cmd_signed}[args.cmd](args)


if __name__ == "__main__":
    sys.exit(main())
