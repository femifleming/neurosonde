# Tafel — how to build, install, test and fix it

Tafel is a touch audio suite for the 3rd-gen Kindle Fire HD 7 (KFSOWI "soho", Fire OS 4.5.5 = Android 4.4,
armv7 NEON, 1280x800). One native audio engine runs every app; each app is a "module" plus a Java screen.
This file is for fixing bugs later without having to rediscover how things fit together.

## Apps (Home tiles) and module ids

| Tile | Module id(s) | Native | Screen |
|---|---|---|---|
| Partials | 1 | `jni/mods/Partials.cpp` | `apps/PartialsActivity.java` |
| Grainfield (clouds + paths) | 2 + 5 | `Grainfield.cpp`, `Soundgrain.cpp` | `apps/GrainActivity.java` |
| Tantri | 3 | `Tantri.cpp`, `tantri/*` | `apps/TantriActivity.java` |
| Oneirophone | 4 | `Oneiro.cpp`, `oneiro/*` (`Listen.h` = pitch tracker) | `apps/OneiroActivity.java` |
| openprocess | 7 | `Openproc.cpp` | `apps/OpenprocActivity.java` |
| kt1 · Cassetter | 13 + 8 | `Kit.cpp` + `faltung/*`, `Cassetter.cpp` | `apps/KitCassetterActivity.java` |
| Neurosonde | 9 | `Neuro.cpp`, `NeuroConv.h`, `NeuroRadio.*`, `ns_radio/*`, `ns_weather/*`, `neuro_words/*` | `apps/NeuroActivity.java`, `NeuroRadioPage.java`, `Ikeda.java` |
| ObliqSound | 10 | `Obliq.cpp` | `apps/ObliqActivity.java` |
| Spreekbuis | 14 | `Spreek.cpp`, `spreek/*` | `apps/SpreekActivity.java` |

Ids 6 (ConvoSolution), 11 (Seaflake Grid) and 12 (Balloon Shop) were removed on 2026-12-03 and stay free.
Id 0 is the Tap (input), 15 the master. Module ids are also patch-bay node ids and preset folder names
(`assets/presets/<id>/`), so never renumber.

A tile can run two engines: the 5th column of `HomeActivity.APPS` lists the extra modules (Grainfield → 5,
kt1 → 8); rows with no activity are engines inside another app (the patch bay still lists them).
`ui/SendTo.java` is the "send to" strip (Tantri mix page, Spreekbuis): route this app into another one.
Tantri and Spreekbuis have a `lowpower` param (on by default, ~30-40% of their old cost); Grainfield's
clouds engine follows Roads' *Microsound* (envelopes, sync/async, selection order, cumulus/stratus, glissons,
grainlet links, granQ, time-frequency plot) and is allowed to use a lot of CPU.

## Signal flow

Tap (Mac link / internet radio / URL / browser-caught media / files) → route matrix → modules → master:
tone tilt → glue → volume → **limiter** (Neurosonde's, clean or soft, at the ceiling; Quell was removed
2026-12-03) → OpenSL output. `jni/core/Engine.cpp` (`processBlock`, `runModule`), `jni/core/Master.h`.

Output (`bqCallback` / `renderLoop` in Engine.cpp, Android only): the engine renders on its own thread
(nice -19) a few buffers ahead; the OpenSL callback only copies a finished buffer. Never render inside the
callback again: it blocks the AudioTrack thread that refills the fast mixer's 480-frame buffer, which caused
real underruns at ~45% load. Check real underruns with
`adb shell dumpsys media.audio_flinger` (the UndFrmCnt column of our track; it should not grow).

Overload guard (`Engine::guard`): under sustained load the quality level steps 1 → 0.75 → 0.5 → 0.25. Modules
read `EngineApi::quality()`, which is per app: every other app sheds first, ObliqSound from 0.5, Neurosonde
only at the last step (the user's priority). If dropouts continue, the hungriest app not on screen is stopped,
never Neurosonde or ObliqSound while another app could go instead.

Module rules (`jni/core/Module.h`): no allocation, locks or I/O on the audio thread; params by name via
`specs()` (append new params at the END so presets and scenes keep their indices); state out through `st[]`.

## Build

```
./build.sh                 # -> build/tafel.apk (NDK r25c, aapt2, javac -bootclasspath android-19, dx under JDK 17)
```
Needs `~/Library/Android/sdk` with build-tools 34.0.0 + 30.0.3 (dx), platforms/android-19, ndk/android-ndk-r25c,
and a JDK 17. The signing key is `debug.keystore` (gitignored, keep it: updates must be signed with the same key).

## Install

A new Kindle, once: Settings → Device Options → tap Serial Number 7 times → Developer Options → Enable ADB on;
plug it in and accept "Allow USB debugging" (tick Always allow). Then `dist/install-all.sh` (every connected Kindle,
starts the app). `adb devices` should list it as `device` (`unauthorized` = accept the prompt on the tablet).
Keep the screen on while plugged in: `adb -s <serial> shell settings put global stay_on_while_plugged_in 7`.
It shows in the conductor as `tafel-<last 3 of its serial>`. Tablets so far: HKM, FSK, JJN (GJJ is the UNIQLO kiosk: not Tafel).

```
adb devices                                 # tablets show as 00D2070834560xxx
adb -s <serial> install -r build/tafel.apk
dist/install-all.sh                         # every connected tablet
```
A fresh start: `adb shell am force-stop com.femi.tafel; adb shell rm /sdcard/Tafel/session.json`.
Files on the tablet: `/sdcard/Tafel/` (Sounds, Recordings, Neuro memories/notes/scenes/radio, session.json).

## Test

Host (on the Mac, fast): build only what you need — `host/build.sh` builds everything and takes >10 min.
```
CXX="clang++ -std=c++17 -O2 -g -Ijni/core"
$CXX host/hosttest.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/hosttest
host/out/hosttest all          # every module: params, fuzz, peak, cost per block (~tablet %)
host/out/neurorobust           # Neurosonde: NaN/inf storms, all 9 engines, ear-tone tracking (same build line)
host/out/oneirolisten          # Oneirophone listening (pitch tracker)
host/out/costbench <id>        # worst-case block cost; accepts norand and name=value
host/out/dsptest               # FFT, master chain (limiter, soft clip, NaN guard)
host/out/grainmerge            # Grainfield: one sound into clouds + paths, both sounding, 30 s cut, loads while playing
host/out/micro                 # Grainfield clouds after Roads: envelopes, patterns, density = pitch, glissons, presets, cost
```
On the tablets (`tests/kt.sh` has helpers; every script takes the tablet serial):
```
tests/ns-engines.sh <serial>          # internet radio into Neurosonde, every engine, two layers, master limiter
tests/ns-features.sh <serial>         # memories, snapshots, morph, timeline, route, dream, notes, ear, forget
tests/pair-neuro.sh <serial> <id>     # one instrument (3 tantri, 1 partials, 10 obliq, 14 spreek) only into Neurosonde
tests/stress.sh                       # touch storms, screen switching, all-on, presets, recording, restarts
tests/routing.sh                      # patch bay scenarios
```
Test hooks (intents to HomeActivity, see `TestHooks.java`): `--es setparam 9:gain:0`, `--es getparam 9:gain`,
`--es cmd 9:10:2` (module command), `--es getstate 9:5,6` (state values), `--es route 3:9:1`, `--es power 3,9`,
`--es note 3:60`, `--ez alloff true`, `--ez resetmaster true`. Results go to logcat tag `tafeltest`;
`tafelstat` logs cpu, peaks, routes and per-app cost every few seconds; `tafelradio` the radio.

## Several tablets from the Mac (conductor) — added 2026-12-03

- **Tablet side**: `Remote.java` = UDP 47802 text commands (one per line; `#id` prefix = resent until answered, run once),
  OSC too (`/tafel/<command> args`). Started in `TafelApp.onCreate` with the link server and the beacon.
  The beacon (UDP 47801, every 1.5 s, always on) says `TAFEL 47800 <model> remote=47802 name=<name> link=0|1`.
  Names default to `tafel-<last 3 of the serial>` (`tafel-HKM`), renamed with `name <text>`.
- **Audio**: the conductor opens one Mac-link TCP stream (47800) per tablet; a WiFi peer gets a 1 s jitter buffer
  and a high-performance WiFi lock (`Tap.linkTarget`), USB stays at 70 ms. Loose timing: tablets aren't sample-locked.
  ~1.4 Mbit/s per tablet; a tablet that falls >1 s behind drops its oldest audio, the others don't wait.
- **Mac side**: `link/make-conductor.sh` builds `link/Tafel Conductor.app` (Swift/AppKit, one file
  `link/tafel-conductor.swift`). First launch: allow Local Network (finding the tablets) and Microphone (capturing the
  input). `--stream <device>` starts streaming without a click. `link/tafel-say` is the shell version
  (`tafel-say find`, `tafel-say all set neuro gain -3`, `tafel-say tafel-HKM status`); `tests/remote.sh` checks it.
- **Drift** (conductor fader): every tablet wanders slowly from the values you set (its own two slow sines per
  parameter, 20-100 s, up to +-20 % of the range at full drift); only parameters moved from the conductor, never
  switches or engine choices; drift 0 sends everyone the exact value again. `--move <param> <v> --drift <0..1>` script it.
- **Older tablets** (no remote in their beacon) still get the audio from the conductor ("audio only").
- **macOS Local Network permission**: the conductor and tafel-link only see the tablets once macOS allows them
  (System Settings > Privacy & Security > Local Network). make-conductor.sh signs with the Apple Development
  certificate so the permission survives rebuilds; an ad-hoc build asks again every time. Python (tafel-say) is allowed.
- Tablets hold a high-performance WiFi lock for 2 min after any remote command (power save delayed packets ~1 s).
- The conductor's faders come from the lead tablet's `params 9` (all Neurosonde params, refreshed every 3 s); moves go
  to every tablet in the group (lossy while dragging, the final value confirmed).

## Where to look when something breaks

- Crash on a screen: `adb logcat -d | grep -E "FATAL|AndroidRuntime"` (Java), `signal 11|Abort message` (native).
- Silence: master volume / limiter (`MasterActivity`), routes (`tafelstat` "routes", `>m:off` = not to master),
  `takesInput()` / `tapByDefault()` of the module, Neurosonde sleeps until it hears something (`woke`).
- Clicks / dropouts: `tafelstat` xruns + `peakms` per app; System page; `EngineApi::quality()` users.
- Neurosonde radio: `tests/nsradio.txt`, `host/neuroradiotest`; radio + weather code is synced unchanged from
  `~/neural-instrument` with `tools/sync_ns_radio.sh` (check with `tools/check_ns_radio_sync.sh`).
- Fire OS quirks: one H.264 decoder; KitKat TLS needs `Net.java`'s bundled roots (https media goes through a
  local proxy); the lock screen can't be disabled without root.

## Known limits

- Android 4.4 can't capture other apps' audio: browser audio comes from the Mac (`link/tafel-link`) or from
  media the in-app browser catches. DRM / segmented players (Spotify, YouTube) only through the Mac link.
- `tafel-link` streams to one tablet; the conductor streams to all of them (WiFi).
- WiFi: Mac and tablets on the same network, client isolation off (some guest networks block tablet-to-tablet/Mac traffic).
- The per-app level in `tafelstat` (`mods id:peak`) decays to ~1% within a second: for plucked or spoken apps
  take the maximum over a run (tests/pair-neuro.sh does), not one reading.
- `adb logcat` output has CRLF line ends: strip `\r` before comparing values in scripts; and quote `;` lists
  for the device shell (`--es route "'a;b'"`).
- The Kindle USB links drop now and then (`adb devices` empty for a tablet): reseat the cable / use a powered hub.
