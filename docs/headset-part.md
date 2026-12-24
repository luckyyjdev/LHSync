# Headset parts

A headset part runs on the headset, reads the tracking cameras and serves the link below. A headset module is a
folder with a `headset.json` and the headset part's file: built in under `headsets/<id>/`, or added without building
LHSync in `%LOCALAPPDATA%\LHSync\modules\<id>\` (Linux: `~/.local/share/LHSync/modules/<id>/`).

## Adding a headset

The PC side needs no code when the headset part sends its calibration as `lhsync_rig` (below).

1. Write the headset part. It serves the [link](#link): answer `QLHS?`, send the hello, one `C` line with the
   calibration, and an `F` line per camera frame. To reuse LHSync's daemon, implement the functions of
   `headsets/common/headset.h` (`headsets/quest/device/quest.c` is the shortest example) and build with
   `headsets/common/device.cmake`.
2. Write `headset.json`.
3. Without building LHSync: put `headset.json` and the file `install.file` names in the modules folder above, as
   `<id>/`. The **Modules** tab lists the module, or the folder with the reason it is refused. Restart SteamVR (or
   `lhsync-monado`): the driver reads the folder when it starts.
4. Built in: add `headsets/<id>/headset.json`, and `headsets/<id>/rig.cpp` only for a calibration format of your own.
   CMake finds both; no list has to be edited. A `build` key (`toolchain`: a file of `cmake/toolchains/` without
   `.cmake`, `output`: the built file) makes `python tools/build_headsets.py --only <id>` build
   `headsets/<id>/device/`.
5. Check a built-in module: `lhsync_replay --list-headsets` prints it, and `python tools/check_headset_module.py` runs
   that check with the module of `tests/fixtures/headset_dummy/`. A `headsets/<id>/tests/rig_test.cpp` and
   `tests/payload.json` join `test_core_rig`.

## headset.json

```json
{ "id": "example",
  "version": "0.3.1",
  "models": [ { "name": "Example One", "codenames": ["exone"], "hmd_names": ["exampleone"] } ],
  "install": { "method": "adb_root_module", "file": "example-part.zip", "module_id": "example_part" } }
```

| Field | Content |
|---|---|
| `id` | the folder's name, `[a-z][a-z0-9_]*` |
| `version` | the headset part's version, as it reports it in `part=`; a built-in module takes LHSync's |
| `name`, `note` | optional: the Modules tab's title (default: the model names) and one line under it (120 bytes at most) |
| `author` | optional; read, not shown |
| `models[].name` | model name, as the hello reports it |
| `models[].codenames` | prefixes of the headset's `ro.product.device` |
| `models[].hmd_names` | optional: texts in SteamVR's headset strings that name the model |
| `install.method` | `adb_root_module` (a Magisk module installed over adb), `adb_apk` (an Android APK installed over adb without root) or `ssh_script`; a built-in module without `install` has no row on the Modules tab |
| `install.file` | the headset part's file in the folder |
| `install.module_id` | `adb_root_module`: the Magisk module's id; every model needs a codename |
| `install.replaces` | optional, `adb_root_module`: ids of Magisk modules this one replaces |
| `install.package` | `adb_apk`: the Android package name; every model needs a codename |
| `install.service` | optional, `adb_apk`: foreground service component started after install (default `.SyncService`) |
| `install.script` | `ssh_script`: the install script's path inside the unpacked file |
| `install.relay_key` | optional, `ssh_script`: the script's option that takes the path of the PC's relay key file, e.g. `--relay-key-file` |

A built-in module also has `headsets/<id>/rig.cpp` when its calibration has its own format. A headset part that sends
its calibration as `"kind": "lhsync_rig"` (`core/rig/parse_lhsync.cpp`) needs no PC code.

## lhsync_rig

The payload of the `C` line, JSON:

```json
{ "kind": "lhsync_rig", "version": 1,
  "headset": { "model": "Example One", "codename": "exone" },
  "frames": { "time": "exposure", "periods_s": [0.0333] },
  "cameras": [ { "id": 0, "size": [1280, 1024],
                 "lens": { "model": "kb4", "f": [450, 450], "c": [640, 512], "k": [0, 0, 0, 0] },
                 "head_from_camera": [1, 0, 0, 0.03,  0, 1, 0, 0,  0, 0, 1, 0] } ] }
```

| Field | Content |
|---|---|
| `cameras[].id` | 0 to 15, the `<cam>` of the `F` lines |
| `cameras[].size` | `[w, h]` in px |
| `cameras[].lens.model` | `fisheye62` (`k`: 6, `p`: 2), `kb4` (`k`: 4, no `p`), `pinhole_xy` (`k`: 6, `p`: 2) or `pinhole` (rectilinear, `k`: 0, no `p`) |
| `cameras[].lens.f`, `.c` | focal lengths and centre, px |
| `cameras[].head_from_camera` | 3 × 4, row by row: rotation, then translation in m |
| `cameras[].use` | optional: `false` leaves the camera out |
| `cameras[].ir_scale` | optional, default 1: the laser image lies this many times as far from the centre as the lens predicts |
| `frames.time` | optional: `exposure` when `t_us` is the exposure time; default `detection` |
| `frames.periods_s` | optional: the periods (s) the short frames can have; without it LHSync learns the period |
| `dots` | optional: `dim` when spots under the bright threshold count; default `bright` |
| `blob_px_max` | optional, default 400: larger blobs (px) are not spots |

`core/rig/parse_lhsync.cpp` is the reader; its error text names the field it refuses.

## Link

Text lines ended by `\n`; fields after the fixed ones are `key=value`; unknown keys and lines are ignored. A space in a
value is sent as `_` (`model=Example_One`); the PC reads every `_` as a space, except in `codename`.

| Direction | Line |
|---|---|
| PC → UDP 47281 (broadcast) | `QLHS?` |
| headset → PC | `QLHS 1 <serial> <tcp port> <model> <idle\|capturing> part=<version> peers=<addresses>` |
| PC → TCP 47280 | connect; the headset accepts addresses on its own subnets, up to 4 PCs |
| headset → PC | `H QuestLHSync 1 serial=<serial> model=<model> fw=<firmware> module=v<version> part=<version> codename=<codename> [update=1] [input=<0\|1>] [nonce=<32 hex digits>]` |
| headset → PC | `C <len> <name>`, then `<len>` bytes of camera calibration; again when the cameras the headset part reads change (the newest one applies) |
| headset → PC | `F <cam> <seq> <t_us> <mean10> <nblobs> [<x10> <y10> <npx> <peak>]...` per camera frame |
| headset → PC | `T <stats>`, `I <info>`, `W <warning>`, `E [<code>] <error>` |
| PC → headset | `P <seq> <pc_ns>` every 0.25 s |
| headset → PC | `Q <seq> <pc_ns> <mono_ns>` |
| PC → headset | `R update`, to a headset part whose hello says `update=1`: update to the latest release |
| headset → PC | `I update: <text>` per line of the update, `W update failed: <text>` when it fails |
| headset → PC | `N <nonce>` every second, from a headset part with a relay key: its new nonce (32 hex digits) |
| PC → headset | `K <code>`, to a headset part whose hello says `input=1`: the PC holds the relay key |
| headset → PC | `K 1` when the code matches the headset's relay key, else `K 0` |
| PC → headset | `M <px> <py> <pz> <qw> <qx> <qy> <qz> <code>`: pose of the PC runtime's HMD |
| PC → headset | `X <hand> <px> <py> <pz> <qw> <qx> <qy> <qz> <buttons> <trigger> <grip> <stick x> <stick y> <pad x> <pad y> <battery> <code>` per hand controller, at most every 8 ms |
| PC → headset | `D <hand> <code>`: the hand's controller left |

`F` fields: camera id, frame counter, frame time (µs, `CLOCK_MONOTONIC`), mean brightness × 10, spot count, then per
spot its centre (px × 10), pixel count and peak value. The camera reader runs while a PC is connected and stops 5 s
after the last one leaves.

`E <code> <error>`, with a first word that holds `_`, is a fault that keeps the camera reader from starting. The PC
shows it until the headset part's next `I lhsyncd: <text>` line (its camera reader started) or `F` line.

## Controller relay

A headset part that takes the PC's hand controllers returns a key file path from `hs_relay_key` (`headset.h`) and
gets the lines `M`, `X` and `D` through `hs_relay_line`. Its hello says `input=0` without a key file and `input=1`
with one. The key file holds the PC's relay key: 64 hex digits.

- `<code>`: 16 hex digits, the first 8 bytes of HMAC-SHA-256 under the relay key over the headset part's newest
  nonce (16 bytes: the hello's, then that of each `N` line), the count of relay lines the PC sent before this one
  under that nonce (8 bytes, most significant first) and the line's text before the code.
- The headset part takes a line whose code matches under its newest nonce or the one before it, and drops any other.
  `M`, `X` and `D` lines are taken after a `K` line that matched.
- The PC sends `K` again 1.2 s after a `K 0`, three times per connection.
- Numbers are digits with an optional sign and a point as the decimal mark.
- `X` fields: hand (0 left, 1 right), pose in the space of the PC runtime's HMD poses (m, unit quaternion), buttons
  (1 system, 2 A, 4 B, 8 thumbstick click, 16 trackpad click, 32 trigger click, 64 trackpad touch, 128 charging),
  trigger and grip (0 to 1), thumbstick and trackpad (-1 to 1), battery (0 to 1; -1 unknown).
