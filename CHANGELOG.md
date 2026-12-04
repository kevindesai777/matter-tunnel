# Changelog

## 2.0.0 (2026-12-04)

Changes the registration messages, so a 1.x client cannot register with a 2.0.0 device, and
moves the client key so that a factory reset clears it. See "Fixed in 2.0.0" in `SECURITY.md`.

### Fixed

- **RegisterAck replay ([#3](https://github.com/kevindesai777/matter-tunnel/issues/3)).**
  `RegisterClientKey` (`0x05`) now carries a 16-byte client nonce after the key:
  `u16 + client_pubkey, u8[16] client_nonce`. The device signs `client_nonce || stored_pubkey`
  under a new direction value, `kDirRegisterAck` (`0x06`), instead of signing the stored key
  alone as a counter-0 response. A request without exactly 16 nonce bytes gets
  `INVALID_COMMAND`, so there is no nonce-less form for a hub to fall back to. The
  `RegisterAck` (`0x06`) layout is unchanged; only what its signature covers changed.
- **Client key survived a factory reset ([#4](https://github.com/kevindesai777/matter-tunnel/issues/4)).**
  The key moves from the settings key `tunnel/clientkey` to Matter's key-value store, which
  every SDK factory-reset path erases. The replay ceiling stays where it was, at
  `tunnel/ceiling`, and survives a reset on purpose. A key stored by 1.x is deleted the
  first time the key store initialises, so upgraded devices need registering again.

Both fixes were exercised on the nRF52840-DK. The bench controller cannot recommission over BLE,
so the state after each factory reset was read from the settings partition over SWD, and the
replay of a pre-reset command after re-registration was checked against the stored ceiling
rather than sent live.

The complete lock build grows by 116 B of flash, to 797,804 B, and RAM is unchanged.

### Added

- `tools/register_client_key.py`: builds the registration request with a fresh nonce,
  checks the acknowledgement against it, and builds a signed request for manual checks.

## 1.2.0 (2026-11-22)

Fails closed when flash storage fails. Earlier versions failed open in the replay guard and
in client key registration. See "Fixed in 1.2.0" in `SECURITY.md`.

### Fixed

- **Replay guard ([#1](https://github.com/kevindesai777/matter-tunnel/issues/1)), reported by
  Farzam Zohdi.** `ReplayGuard::Init()` now returns an error when the settings subsystem
  cannot initialise, instead of running without persistence, and the server refuses signed
  commands until it succeeds. Two related paths are fixed with it: a stored ceiling that
  cannot be read back is now an error rather than a first boot, and `PersistCeiling()`
  raises the RAM ceiling only after the flash write succeeds.
- **Client key registration ([#2](https://github.com/kevindesai777/matter-tunnel/issues/2)),
  reported by Farzam Zohdi.** `ClientKeyStore::Register()` writes the key to flash before
  installing it in RAM. If the write fails, the registration is refused, the previous key
  stays in force, and the window closes, so a retry needs a new press.

These paths are reviewed and compiled but have not been exercised on hardware, which needs
an injected storage fault.

The complete lock build grows by 88 B of flash, to 797,688 B, and RAM is unchanged. The
footprint tables in the README and `docs/REPRODUCING.md` keep the 1.1.0 figures, the ones
the paper reports, and now say so.

### Documentation

- The README, the archive metadata, the cluster definition and a code comment said a relaying
  hub could not read tunnel payloads. They now say it can read them but cannot forge or alter
  them, as `SECURITY.md` already did.
- `SECURITY.md` adds what the tunnel does not cover: any administrator can still use the
  device's standard clusters. It also documents the registration trigger,
  `tunnel::GetClientKeyStore().OpenWindow()`.
- The cluster definition and README cite Matter Specification 1.4, §7.20 (Manufacturer
  Specific Extensions), replacing a wrong section number.
- The README labels the security layer's flash figure as an increment over the transport.
- `docs/REPRODUCING.md` gains "Cutting a release".
- `docs/REPRODUCING.md` creates `zap/generated/zap-generated/` before generating into it.
  A fresh clone does not have that directory, and `west zap-generate` refused the path.
- `CITATION.cff` lists the 1.1.0 version DOI.

## 1.1.0 (2026-08-20)

Makes the reported cost reproducible. No change to the shipped configuration: a default
build of 1.1.0 is byte-identical to 1.0.0 at 797,600 B of flash and 167,452 B of RAM.

### Added

- `examples/light_bulb`, the second device type. Same component, untouched: a different
  device class (On/Off and Level Control), a base application 21 KB larger, and a Full
  Thread Device rather than a Minimal End Device. Every flash delta is identical to the
  lock's, +20,212 B complete. RAM differs by 64 B of section alignment; the component's
  static RAM is 2,273 B in both images symbol for symbol.
- `lib/tunnel/Kconfig`, so the component carries its own configuration instead of each
  example redeclaring it. `CONFIG_TUNNEL_CRYPTO_BENCHMARK` moved here from
  `examples/lock/Kconfig`.
- `CONFIG_TUNNEL_SECURITY` and `CONFIG_TUNNEL_CLIENT_AUTH`, both defaulting to `y`.
  Turning them off builds the transport-only and unauthenticated-request stages of the
  cost table. Neither reduced build is for deployment.
- `examples/lock/footprint-stage2.conf` and `footprint-stage3.conf`, which select those
  stages, and a table of expected figures in `docs/REPRODUCING.md`.

### Changed (tooling)

`tools/fabric-unreachable-test.sh` assumed one ecosystem holding one fabric. It now:

- takes several fabric identifiers in `ECO_VIDS` and reports a verdict per fabric, so an
  ecosystem that releases one credential and keeps another is distinguishable from one that
  releases all or none;
- namespaces its output with `LABEL`, because without it a second run overwrites the evidence
  behind an already-published result;
- matches on Compressed FabricId rather than VendorId. The device emits VendorId last on the
  line and a concurrent log line can interleave and truncate it; a truncated record reads
  exactly like an absent fabric, which would report a retained credential as released;
- cross-checks the boot-record count against `CommissionedFabrics` and declines to issue a
  verdict when the two instruments disagree;
- no longer claims a fabric is orphaned after a 60-second settle. That only rules out a short
  deferral, and one ecosystem is known to defer for tens of seconds.

### Corrected

The 1.0.0 figures below were measured on 2026-08-17, before the core was extracted into
`tunnel::ProcessRequest` for the second transport adapter. That refactor shipped in 1.0.0
but the numbers were not re-derived against it. Rebuilt from this tree:

| | 1.0.0 said | Actual |
|---|---:|---:|
| Tunnel cluster, transport only | +612 B flash, 0 B RAM | **+808 B flash, +576 B RAM** |
| Complete security layer | +19,652 B flash, +3,840 B RAM | **+19,404 B flash, +3,008 B RAM** |

512 B of the transport stage's RAM is the response buffer `ProcessRequest` writes into. It is
a cost of the transport-agnostic core. 1.0.0 counted it against the security layer, because
the Matter-only handler it replaced had built its response inline.

### Changed

- `zap/add_tunnel_cluster.py` chose its endpoint by looking for a Door Lock cluster, which
  contradicted the device independence it exists to support. It now takes the first
  application endpoint, skipping the root device. Behaviour is unchanged for the lock.

### Fixed

- `EnsureReplay()` initialised the client key store, so the replay counter did not
  compile without client authentication. The two subsystems were coupled by a lazy-init
  shortcut rather than by design.
- `docs/REPRODUCING.md` gave one flash figure without saying that the boot banner carries
  the git description, so a build from the Zenodo archive is 4 B larger than one from a
  clone. Both are correct.
- `README.md` paired a +3,840 B RAM delta with a 167,452 B image, which did not reconcile
  against the base.

## 1.0.0 (2026-08-19)

First public release, archived with a DOI. This is the artifact accompanying a
measurement study of commercial Matter ecosystems and of removing the hub from the
device trust boundary.

### The component

- Manufacturer-specific Matter cluster `0xFFF1FC02` carrying an opaque bidirectional
  byte tunnel: `TunnelRequest` / `TunnelResponse`, `octet_string<512>` each way.
  **+612 B flash, 0 B RAM** for the transport alone. ⚠️ Corrected in 1.1.0.
- Application-layer signing in both directions, Ed25519 via PSA. Signature preimage
  binds a domain tag, direction, counter, cluster ID, command ID and a
  length-prefixed device key alongside the payload; each field verified bound by
  tampering with it.
- Anti-replay by monotonic counter with a *reserved ceiling* persisted before
  acceptance, so a reboot can lose an acceptance but never a reservation.
- Tunnel key bound to the device's own Matter DAC, validated DAC → PAI → PAA against
  public CSA roots. No out-of-band channel and no vendor backend.
- Client key registration gated on physical presence.
- Two transport adapters, the Matter vendor cluster and a direct BLE link, over one
  shared transport-agnostic core, so the measured difference between them is
  attributable to transport alone.
- Complete security layer: **+19,652 B flash, +3,840 B RAM**. ⚠️ Corrected in 1.1.0.

### Measurement

- Interleaved harness for the Matter and BLE conditions, and `analyse.py`, which
  regenerates every published figure from the raw CSVs.
- Three datasets at n=1000 with zero errors, plus a fourth retained as evidence for
  the link-margin finding.
- On-device DWT cycle-counter benchmark for the primitives.

### Notes for anyone reproducing

- `examples/lock/prj.conf` now states the non-sleepy MED configuration explicitly.
  It previously came from an overlay applied to a build directory and recorded in no
  tracked file, so a fresh build produced a *sleepy* device with a ~2.3 s polling
  floor, not the firmware the measurements were taken on. A clean build from this
  repository reproduces the measured configuration and footprint.
- `zap/generated/zap-generated/` is not tracked; regenerate it with the three
  commands in `docs/REPRODUCING.md`.
- `client_key.pem` is not and will not be tracked. Generate your own.

### Known gaps

Stated in full in [SECURITY.md](SECURITY.md). In brief: the swap-attack fingerprint
is specified and not implemented, one counter space means one client, and payloads
are authenticated but not encrypted.
