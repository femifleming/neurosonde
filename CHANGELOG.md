# changelog

## 1.3.0

**Reliability**
- The network no longer goes dead after a long session. The echo-state reservoir's RLS covariance overflowed float after
  20–30 minutes of learning and its NaN stayed in the audio side's dreamer states for good (black dream cells, silent
  models). The update is now bounded (double precision, symmetric, trace-limited); every carried state is checked and
  reset where it fails; a non-finite model is never published or saved; a damaged brain file is set aside, never
  overwritten; the output's DC filter and auto gain no longer latch a NaN.
- The 1.2 crash (the convolution's impulse view drawing a NaN response) is fixed, and every dashed line in the UI
  refuses non-finite paths.
- Radio: no SIGPIPE on macOS when a receiver hangs up mid-write (it could kill the host); on Windows a refused
  connection is known at once instead of after the whole timeout.
- Network health: a word in the footer on every page, and a health panel with training, inference, audio-thread load,
  memory, steps, frames, last update and save, validity, and every recovery.

**Gain staging**
- Per-engine level-match memory (an engine change no longer inherits the old engine's correction: +31 dB jumps), no
  boost built on a near-silent layer for more than 0.5 s, peak-aware matching, bursts taken back within 2 ms; the vocal
  tract, voice and cloud engines hold back resonance / cluster bursts.
- An engine's peaks are its own: after an engine that burst, the next engine on the same layer was held up to 50 dB
  down for seconds by the old engine's held peak (harmonic and partials went near silent after another engine).

**New controls**
- Network speed and dream speed (×0.001 to ×4) and master drift (amount, period 3 s – 4 h, random walk / brownian /
  correlated, direction, freeze, seed, per-control exclusion) in a 3 × 4 hud that never covers the map.
- Learning gates: voicing, activity, transients, a learn-gate trigger; the header says why it is not learning.
- Brain sizes: small / medium / large (medium is the 1.2 network, file-compatible byte for byte), each with its own
  brain file, measured costs on the network page.
- The slow dreamer (phrase-level structure, host-synced) and the autonomous mode (plays with no input: learned,
  imagined and live sources in balance).

**Engines** (34, grouped by family in the menu; saved sessions keep their engines)
- From Curtis Roads' *Microsound*: fof, glissons, trainlets, grainlets, wavesets.
- Physical: tract (Kelly-Lochbaum), reed, flute, resonators. Chaotic: lorenz, chua, rossler. Spectral: psola,
  dictionary (online NMF). reverse quell (Quell's own detection; what it would remove).
- grains, pulsar and bowed rebuilt in their slots (grains no longer allocates on the audio thread; pulsar in tune
  25 Hz–3.5 kHz with no denormals; bowed 2.0 cents vs 4.9).

**Words**
- Text sources (files, RSS / Atom, the NWS forecast discussion, SAME headers, the journal, local speech-to-text, an
  inbox for externally decoded CW / FT8 / RTTY), the personal lexicon learned from the journal, describe mode.

**Radio**
- Match mode: the both-sideband decision fixed (it judged the input over a wider band than the input had: 16 of 16
  random bands found now, 5 before) and a voice's score of staying measured where it is (voices moved without it);
  the threshold reads "lowest score to move" (what it is). The receiver and match pages keep their earlier, larger
  waterfalls (a rebuilt view was tried and taken back at the user's request).

**Tests**
- New: HealthCheck, GainCheck, ArchCheck, BrainBench, SlowCheck, the every-UI-element sweep and the hud-vs-map check
  in AcceptanceTest, drift / speed / gate / words / radio checks in NeuroTest; portable random numbers in the radio
  tests; WeatherTest no longer depends on the date.
- Removed: nothing. MIDI stays out (Neurosonde is an audio effect).

## 1.2.0
Words (5,216-word lexicon, 35 axes), scenes and the timeline, the shortwave radio and match mode, live weather and the
weather radio, the neural convolution, ear tones tracking the input; neurogrande (formerly neurosonde space); VST3 and
the apps only (no Audio Units).

## 1.1.0
Seven engines (modal, membrane, fm, bowed, scanned, pulsar, swarm), gain staging with a look-ahead limiter and the gain
page, Windows and Linux builds, CI.

## 1.0.0
The neural resynthesis effect: a conditional VAE with FiLM, the latent GRU and echo-state dreamers, the SOM, Hopfield
recall, online and offline learning, eleven engines in four layers, the lab.
