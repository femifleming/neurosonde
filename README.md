# neurosonde

An **audio effect** for macOS (VST3, app), Windows (VST3, app) and Linux (VST3, app): it goes on an audio
track, learns from the audio that passes through it (live, or from files), and resynthesises generative sound from
what it has learned. No MIDI: audio in, audio out. Plus **neurogrande** (formerly *neurosonde space*), the same
instrument rendered into space, placed by networks that learn the stereo image and the room of what it hears.

**New in 1.2**
- **a story moves the sound**: the patch notes read 5,217 words (every content word of the author's dream journal and
  log, and a broad vocabulary for stories) into 35 axes of meaning, and steer almost every parameter: engines, layers,
  dreaming, space, the reverbs. Read the whole text at once, or **read along** word by word at a reading speed. The
  small dot under each control shows where the words (and everything else) push it.
- **the journal**: entries keep the notes and the sound they were written with: save, recall, overwrite, delete, init.
- **presets**: save, recall and delete your own beside the factory's; every recall **glides**; a **preset morph**
  between any two.
- **snapshots, a timeline, songs**: capture the knobs as snapshots, place them on a timeline (host clock or its own),
  morph between them or cut, and save the whole arrangement as a **song**.
- **the radio**: a built-in shortwave receiver on the public **KiwiSDR** network (about 820 receivers): tuning, VFOs,
  AM / sync AM / LSB / USB / CW / FM, passband edges, AGC, squelch, noise reduction, autonotch, noise blanker, a full
  0–30 MHz waterfall with the receivers' station labels and a band plan, the S-meter and its plot, memories, a
  logbook, recording, a station browser, the websdr.org directory, and **space weather** (the N0NBH solar-terrestrial
  data, Kp and the solar wind). It can be the input, and you can hear it **dry** (straight to the output).
- **the shortwave engine**: up to four receivers tuned live, with no network round trip inside their slice, so that
  their spectra add up to the input's, or to what the network decodes (matching pursuit, then shaping). A view shows
  the two spectrograms side by side.
- **live weather**: the National Weather Service and Open-Meteo in technical detail (observation and METAR, derived
  quantities, a week of forecast, the sounding, alerts, the forecasters' discussion), **NOAA Weather Radio** as an
  input with **SAME / EAS alert decoding**, and **45 weather sources mappable onto any parameter** (eight slots), live,
  ahead in the forecast or as a time-lapse.
- **the neural convolution reverb**, on the master next to the nebula: its impulse response is **written live by the
  network** as it trains (freeze holds it; save it as a wav). Stereo in neurosonde, first-order ambisonic in neurogrande.
- **ear tones track the input**: the difference-tone engine follows the input's pitch (YIN, a confidence gate, octave
  correction, a median, hold), at an interval, with a glide.
- **neurogrande**: a **room network** learns the input's room (reverb time per band, clarity, reflections, size) and
  recreates it; sources never stand quite still (**wander**); **spatial snapshots**; **live weather drives space**
  (wind turns and spins the scene, cloud and fog push it away, rain makes the room wetter).

**1.1**
- **seven more synthesis engines**, each a whole model: modal (40 resonant modes, string to bell), membrane (a struck
  2-D drum skin), fm (four operators), bowed (a bowed waveguide string), scanned (a ring of masses pushed by the
  spectrum), pulsar (pulsarets at the formants) and swarm (partials flocking to the peaks). Eighteen in all.
- **gain staging**: a new gain page with a meter at every stage, a look-ahead limiter at a ceiling (no sample
  leaves above it), auto gain, and every engine level-matched to the loudness the network decodes. The footer of
  every page shows the output peak and whether anything clipped.
- **Windows and Linux** builds, with the same sound as the Mac (the FFT and the matrix products are held to Apple's
  Accelerate by tests), and a Homebrew cask.
- fixes: the harmonic engine's noise follows how loud the noise really is (tonal sounds were buried in hiss); the
  phantom engine no longer starts as a click train; the bowed string plays its highest notes; the voice engine sat
  far under the others; brain files on Windows; the plug-in loads on macOS 12 again.

![the main page: the self-organising map over the latent space](docs/img/constellation.png)

![the lab page: the training, measured](docs/img/lab.png)

## what it really does
- **analysis** every 10 ms: 64 log-mel bands, chroma, pitch (YIN), voicing, loudness, centroid, spread, flatness,
  flux, rolloff; plus DDSP-style targets (harmonic distribution at k·f0, 32-band noise residual).
- **the brain** (one per process, shared by every instance and the app; other processes merge through
  `~/Library/Application Support/Neurosonde/brain.nsb` with federated delta averaging under a file lock):
  - a conditional **VAE** (84 → 128 → 64 → z16 → 128 → 128 → 164 in the medium brain; small and large are half and
    twice as wide: see *brain sizes*) with **FiLM** layers conditioned on the patch notes,
  - a **GRU** that predicts the next latent (Gaussian, sampled at a temperature): it dreams forward,
  - an **echo state network** with an RLS readout (a second dreamer),
  - a 16 × 16 **self-organising map**: the constellation,
  - modern-**Hopfield** recall over remembered moments (grains, mosaic, tape),
  - online Adam with a learning-rate floor, gradient clipping, running standardisation, a **replay reservoir**
    against catastrophic forgetting, KL warm-up, NaN rollback, and **sleep** (replay consolidation when quiet),
  - **evaluation**: every 10th frame is held out (never trained on). Every 200 steps the eval-mode reconstruction
    on training and held-out frames is plotted side by side (generalisation, not just fit), with the **active latent
    units** (Cov_x E_q[z_u] > 0.01, Burda et al. 2016: the posterior-collapse check) and, for the spatial network, the
    held-out NLL and the **coverage** of its ±1σ interval (68% when calibrated; tested ≈71%),
  - **memories**: named snapshots to go back to (Empty Set built tracks from earlier, rougher stages).
- **patch notes**: hashed character n-grams (fastText-style, random projection) and the lexicon's 35 axes of meaning
  (see *the words*) → a 32-d vector that conditions the network and names the stars; the words also steer the
  sound's parameters directly. The journal is shared by every instance and the app.
- **synthesis**: four layers, each one of 34 engines (15 added in 1.3: see *the 1.3 engines*), all driven by what the network decodes every 10 ms (the
  spectral envelope, the harmonic distribution, the noise bands, pitch, loudness, brightness, noisiness, onsets and
  the latent itself). `character` is each engine's own extra dimension.

  | engine | what it is | character |
  |---|---|---|
  | harmonic | DDSP: 48 harmonics at the decoded distribution + 32 filtered noise bands (Engel et al. 2020) | more noise |
  | phantom | magnitude-only inverse STFT, phase propagated (imprintable on the live input) | phase scatter |
  | partials | 32 additive peaks: the envelope's peaks + a stretched harmonic series | inharmonicity |
  | grains | granular recall of remembered moments by modern-Hopfield attention (after Cloudfin) | density |
  | mosaic | concatenative point / ring / path (after Coalescence) | unit length |
  | ear tones | difference-tone primaries: the ear makes the pitch (after Oneirophone) | primaries' region |
  | strings | 24 sympathetic Karplus–Strong strings with a jawari bridge (after Tantri) | buzz |
  | voice | glottal source through five formants found in the envelope (after Spreekbuis) | formant shift |
  | gendy | Xenakis' dynamic stochastic synthesis | roughness |
  | table | a wavetable rebuilt each hop from the decoded harmonics, wavefolded (after disting EX) | fold |
  | tape | skipping micro-loops and dust (after openprocess / Oval) | skipping |
  | **modal** (1.1) | 40 resonant modes (decaying phasors) at the envelope's peaks + a partial series, struck on onsets, stirred by the noise; higher modes die faster (after Rings) | string → bell (free-bar ratios), longer ring |
  | **membrane** (1.1) | a 2-D finite-difference wave equation on a 14 × 14 skin (after Bilbao), run at the rate that tunes it to the decoded pitch; tension modulation bends the pitch on hard hits; struck where the latent says, two pickups | sustain |
  | **fm** (1.1) | four operators (Chowning): modulator ratios = the strongest decoded harmonics, indices from brightness and noisiness, held under Carson's rule | stack → two pairs, feedback |
  | **bowed** (1.1) | a bowed string: two waveguides joined by a friction table (McIntyre, Schumacher & Woodhouse; Smith), three body resonances; bow speed = loudness, position = the latent | bow pressure (scratch) |
  | **scanned** (1.1) | scanned synthesis (Verplank, Mathews & Shaw): a ring of 64 masses on springs, each pushed by one mel band, moving at 1 kHz; its shape read as a band-limited wavetable | looser springs, more motion |
  | **pulsar** (1.1) | pulsar synthesis (Roads): Hann-windowed pulsarets at the two strongest formants, one per period; noisiness masks pulsars at random | shorter duty, wider formants |
  | **swarm** (1.1) | 48 partials as boids in log-frequency (Reynolds; Blackwell): drawn up the envelope's slope, kept apart, aligned | turbulence |

  Layers combine by **stack**, **morph** (by hand, network, stars or lfo), **merge** (one spectrum built from every
  live layer: a power mean of their magnitudes, so what the layers share is reinforced and what only one has is kept,
  softened; the morph tilts the balance, about equal at 0.5, never leaving a layer out; each frame keeps the layers'
  energy) or **imprint** (one layer's spectral envelope on the others' detail; with two layers the morph turns it round:
  0 puts the first layer's envelope on the second, 1 the second's on the first; with three or four, the first layer's
  envelope goes onto all the others). Both come back at the layers' own level; the bar on each layer row shows how
  much it counts. Then stargate (stereo field) and nebula (FDN
  reverb).
- **gain staging** (1.1): every layer is level-matched to the loudness the network decodes (over about 300 ms, only
  while there is sound to match, never boosting near-silence; −24 to +18 dB; *match engine levels*, on by default), so
  any engine sits where the input does and follows its dynamics. Then the output gain (and optional **auto gain**,
  which brings the synthesis to the input's loudness over a few seconds, ±24 dB), the dry / wet mix, and a
  **look-ahead limiter** at the **ceiling** (−12 to 0 dBFS, default −1): for every sample the gain that keeps the
  loudest channel under the ceiling, a minimum over the 1.3 ms look-ahead, an 80 ms release and a moving average over
  the same window, applied to the delayed signal — no sample leaves above the ceiling, and the gain never steps.
  *Clean* is transparent (bit-exact below the ceiling); *soft* saturates into the ceiling first. It can't be turned
  off. Its 1.3 ms is reported to the host as latency. In neurogrande it is linked across every output channel.
- **files**: drop to feed (learn + remember), alt-drop to process (render through the network → ~/Music/Neurosonde),
  shift-drop (or "train offline...") to train offline.
- **learning: online or offline**.
  - *online* (default): it learns continuously from what it hears, as above. In a DAW bounce (non-realtime) it
    waits for the brain to take every frame, so a bounce learns what playing it live would (tested: 2999 / 3000
    frames at ~10x real time).
  - *offline*: the shared brain is frozen while playing; it is trained on a set of files instead, as batch learning:
    standardisation from the whole set, a train / validation split by contiguous 2 s blocks (so near-identical
    neighbouring frames never straddle it), shuffled minibatch epochs, validation each epoch, early stopping (patience
    5), the best epoch's weights restored, the constellation refitted. The corpus page shows train / validation loss
    per epoch and the best epoch. Then switch back to online, or stay frozen.

## the window
Every page is laid out mirror-symmetrically about the vertical centre line: the tabs centred in the header, presets
on the left and rec in the mirrored place on the right, side columns of equal width split at matching heights.
The window **resizes** (drag the corner, in the app and in every host) and the app goes **fullscreen** (*full* in the
header, F11, or ctrl-cmd-f; on macOS also the green button). The layout scales to the window: 1280 x 800 is the
smallest canvas, and a wider or taller window gives the pages more room. The size is kept with the session.

- **constellation** (the main page): layers and dream on the left (the dream panel shows the 16 latent dimensions
  as 8-bit binary cells; 1.3: under the autopilot, **slow dreamer** | **free tempo**, then **autonomous** and the
  balance of learned | imagined | live: see *the slow dreamer and the autonomous ecology*), overview and learning on
  the right (1.3: the slow dreamer's clock, bar / phrase / form, next region and skill; the ecology's heading), the hud at the bottom (1.3: three columns, mirror-
  symmetric): lucidity | **network speed** | temperature, drift | **master drift** | gravity, **dream speed** | drift
  period | drift behaviour, then drift direction | freeze drift | seed (see *network health, speeds and master
  drift*). In the middle, what the network has learned, drawn as it is: the **self-organising map** (Kohonen) that
  tiles the 16-d latent space with 16 × 16 nodes, each at its true grid position (node at row r, column c sits at
  (c / 15, r / 15), the same coordinates the probe uses).
  - cell shade: the **U-matrix**, the mean latent distance from a node's codebook vector to its four neighbours
    (light walls = boundaries between kinds of sound the network tells apart),
  - dot size and brightness: how often the sound has landed on the node (decaying hit counts),
  - words: the patch-note word most often active when a node was hit (on the 8 most visited named nodes),
  - the **output** latent z (solid square) with its recent path, and the **input**'s latent z_in (hollow square),
    each at its soft best-matching position, joined by a dashed line,
  - the **probe** (circle): drag to move it, alt-drag to set its gravity (how hard it pulls z to its spot);
    shift-click nodes to build an autopilot **route**, cmd-click clears it; hover a node for its index, visits,
    decoded centroid and word,
  - read-outs: the output node and its **quantisation error** ‖z − w_bmu‖, **surprise** (the echo state network's
    prediction error), the input node, presence, and the **latent distance in → out** ‖z − z_in‖ (how far the
    network moved the sound).
- **network**: learning (with the brain's size at its foot) | the network diagram and training curves | memories.
- **synthesis**: four columns, each split at the same height as its mirror column: layers 1 2 / layers 3 4,
  dream / pitch (with the ear tones' tracking), memory · grains / mosaic · tape, spectral · stargate · nebula / neural
  convolution.
- **gain** (1.1): input · layers | gain staging | output · limiter. In the middle, a peak meter (−60 to +6 dBFS, 1.5 dB
  cells, peak held) for every stage: the input after its gain, each of the four layers, the synthesis after the
  output gain, what reaches the limiter, and the output, with the 0 dBFS line, the ceiling (dashed) and the limiter's
  gain reduction. Under it: the limiter and its look-ahead, the output peak and headroom, loudness in and out, auto
  gain, and two counts of overs — samples that reached the limiter above the ceiling, and samples that left above
  0 dBFS (zero, always). Click to reset. Left: input gain, the four layer levels, match engine levels. Right: output,
  dry / wet, ceiling, limiter (clean / soft), auto gain. The footer of every page shows the output peak (held), the
  gain reduction and whether anything clipped.
- **notes**: what the words do (the sentence being read, the 35 axes, the controls the text pushes and the words
  responsible) and reading | the notes | the journal and an entry's buttons (save, recall, overwrite, delete, init).
  1.3: the centre panel's tabs switch it to **describe**, **sources** and **lexicon** (see *outside text, your lexicon,
  describe*).
- **timeline**: presets and the preset morph | the timeline and the snapshots | songs.
- **corpus**: memory | files (feed, process, train offline, the drop zone, jobs) | offline training (epochs and
  the train / validation curves).
- **radio**: receiver · match · stations · space weather (below).
- **weather**: place, now, sun · moon | the forecast, the sounding, the nws forecast, alerts · discussion | noaa
  weather radio, weather → parameters, sources (below).
- **space** (neurogrande only): scene / room | the field, room acoustics, spatial snapshots | spatial network / input image.
- **lab**: the training, measured in depth (below).

### lab
Everything here is measured from the real networks during the real optimisation (ml/Lab.h, written by the trainer
thread under its own lock; ui/LabView.h draws it). Seven panels:
- **objective**: the loss, term by term,
  L = rec + 0.25 harm + noise + β KL, with
  rec = Σ_i w_i (x̂_i − x_i)² / 84 (w: mel 1, chroma 0.5, scalars 1),
  harm = −v Σ_k h_k log softmax(ĥ)_k (48 partials, v = voicing),
  noise = Σ_b (n̂_b − n_b)² / 32 (standardised dB),
  KL = −½ Σ_j (1 + log σ_j² − μ_j² − σ_j²) / 16, and z = μ + σ ⊙ ε (reparameterised). Each term's value, weight,
  contribution and share of L, and log-scale curves of the last 600 steps (per step faint, EMA 0.95 bright).
- **optimiser**: AdamW (β1 0.9, β2 0.999, ε 1e-8, decoupled weight decay 1e-5) with global-norm clipping at 1.0;
  learning rate max(2e-4, 1e-3 · e^(−t/60000)) × plasticity; β = β_max · min(1, t/3000) (KL warm-up). Adam's step t,
  the gradient norm before clipping (plotted against the clip line, with the share of clipped steps), the learning
  rate (plotted), steps per second and µs per step, the batch (32 = 16 recent + 16 replay live, all replay offline;
  how many voiced), the GRU (truncated BPTT over 25 frames: NLL and gradient norm), the spatial network (β-NLL), and
  the snapshots handed to the audio threads.
- **layers**: one row per layer — enc.1, film.enc, enc.2, enc.head, dec.1, film.dec, dec.2, dec.out, gru.Wx, gru.Uh,
  gru.head — with in × out, activation, parameter count, |W| rms, |∂L/∂W| rms, **|ΔW| / |W|** for the last optimiser
  step on a log bar (tick at 1e-3, the usual healthy rate), activation mean and spread, the share of LeakyReLU
  outputs below zero in the batch, a histogram of the weights (−max…+max) and of log10 |gradient| (1e-9…1e-1).
  Measured every 10th VAE step (GRU rows when the GRU steps).
- **inside the network**: three weight matrices as pixels — enc.1 (128 × 84), dec.2 (128 × 128), dec.out
  (164 × 128): white = positive, grey = negative, brightness = |w| / 2.5 rms — and the activations of the last batch
  (32 frames × units) in enc.1, enc.2, μ, σ, dec.1, dec.2.
- **training log**: one line per event, newest at the bottom. Prefixes: `vae` / `off` an optimiser step of the VAE
  (live / offline) with every loss term, the gradient norm, learning rate, Adam t and time; `gru` a GRU step; `spat`
  every 10th spatial-network step; `deep` the per-layer update ratios and LeakyReLU negatives; `eval` the held-out
  evaluation every 200 steps (train vs held-out MSE, the gap, active units); `held` a held-out frame through the
  network every 25 steps; `in` every 100 frames taken in (replay and held-out sizes, SOM σ and η, ESN error,
  surprise); `pub` a snapshot to the audio threads; `==` offline epochs, the split and early stopping; `!!` a
  non-finite step and the restore. Mouse wheel scrolls back; double-click returns to live.
- **latent → synthesis**: how z was made — z = λ z_in + (1 − λ) z_dream, then z += g (z_probe − z), then z += drift
  (an Ornstein–Uhlenbeck step) — with λ, g, the drift amount and the size of each part; the 16 dimensions of z with
  z_in and z_dream marked; and what the decoder sends to the engines: the harmonic distribution (48, to the additive
  engine), the noise bands (32, dB), f0 and where it comes from (network or input), voicing, loudness,
  centroid and flatness. Until step 200 the engines follow the analysis; after that the network drives them.
- **held-out frame**: a frame never trained on, through the encoder's mean and the decoder: the 64 mel bands x vs x̂,
  the 48 harmonics (target vs softmax), the 32 noise bands, the 8 scalars, its latent μ ± σ, the KL per latent
  dimension (batch EMA), and the squared error per output (84 features | 48 harmonics | 32 noise, batch EMA, log
  scale): which parts of the sound it has learned.

## network health, speeds and master drift (1.3)

**Why the network used to go dead.** In 1.2 the network went dark after a long session: black cells in the dream
panel, silence from the processing models, until the plug-in was reloaded. The cause, measured: the echo-state
reservoir learns its readout by recursive least squares with a forgetting factor (λ = 0.9995). Its inverse-correlation
matrix P is divided by λ every frame, and in every direction the input does not excite (a held note, a drone,
silence, and most of a reservoir's 257 correlated dimensions) nothing pulls it back, so it grows as e^(0.0005 n): past
the range of a float after **20–30 minutes** of learning at 100 frames a second. The readout became NaN; the NaN
reached the dream (reservoir or both engines) and from there stayed for good in the audio side's GRU memory, the
reservoir state, the drift and the previous latent, none of which was ever reset. A NaN reaching the output's DC
filter silenced it permanently too, and one reaching the auto gain froze it. The 1.2 crash (the app quitting on the
synthesis page) was the convolution view drawing the network's NaN response with a dashed line.

**What 1.3 does about it.**
- The RLS update is done in double, P kept symmetric, its trace bounded (constant-trace RLS, Lozano 1983). Tested: 40
  minutes of a constant latent and of a held note stay finite; a well-excited reservoir learns exactly as before.
- Every state carried from hop to hop is checked each hop and reset only where it fails; the decoder's output, the
  control frame and every engine's output are checked (an engine that produces a non-finite sample restarts); the DC
  filter and auto gain recover; the host's input is cleared of non-finite samples before anything hears it.
- The trainer refuses non-finite frames, repairs a non-finite SOM node from its neighbours, restarts a non-finite
  statistic, and **never publishes a model that is not all finite** (the audio keeps the last good one while it is
  repaired). The brain file is never written with a non-finite value, and a damaged brain.nsb is never loaded or
  overwritten: it is kept beside it as `brain-damaged-<time>.nsb` and a fresh brain starts.
- `HealthCheck` plays 40 minutes of audio (a slowly changing drone, the reservoir dreaming, the parameters changed
  every 5 s) faster than real time and checks every minute for sound and finite latents; injects NaN frames, NaN /
  inf input and a poisoned model; loads and unloads 12 instances on one brain; and damages the brain file.

**network health.** The header shows the network's state on every page: *network ok* (filled square), *network ok
(recovered)* (hollow), *no updates*, *brain replaced* (hollow) or *model invalid* / *training stalled* (crossed).
Click it for the health panel: training (learning, consolidating, or off), steps, the last training step and its
duration, frames seen and learned, the last frame, the last weights sent to the audio, the last save, whether every
weight is finite, replay and held-out sizes; inference (running every 10 ms or idle), the audio thread's load (its
processing time over the block's duration, average and peak), blocks processed, the process's resident memory, the
brain's structures (an estimate summed from their sizes: the only estimate on the panel, and labelled so), non-finite
input samples silenced, convolution responses refused, the brain file's state; then every recovery by kind and the
last failures from the training log, with what to do about each state.

**speeds.** *network speed* (×0.001 to ×4, ×1 in the middle of the slider) is how fast the latent itself moves: at
×0.01 it goes a hundredth of the way to where lucidity, gravity and the dream pull it each hop, and the drift and the
autopilot slow with it. *dream speed* (same range) is how often the dreamer (GRU and reservoir) takes a step: at ×1 a
step every 10 ms as before, at ×0.001 one every 10 s, gliding in between; above ×1 up to four steps each hop. Learning
speed is *plasticity*. The audio's sample rate never changes. Tested: the latent travels 0.2 times as far or less in
10 s at ×0.01, and less again at ×0.001.

**master drift.** The instrument wanders by itself. *master drift* (0 = off) is how far: at full, half a control's
travel either way. *drift period* (3 s to 4 h) is how slowly. *drift behaviour*: random walk (reflected at the ends),
brownian (an Ornstein–Uhlenbeck walk with a pull back to the knob), correlated (three shared slow walks that every
control follows with its own fixed weights, so the controls move together). *drift direction*: both ways, upward only,
downward only. *freeze drift* holds the drift where it is; release to go on. *seed* makes it repeat: the same seed
drifts the same way. It moves only the musical controls (the ones the words may move: never the gain, mix, ceiling,
learning, timeline or radio), never takes temperature past 1.5, and fades out over a few seconds when turned to 0.
Right-click any control: *master drift moves this* excludes it or lets it back (kept with the session). The ghost
marks on the controls show where the drift has taken them.

**gain staging (1.3).** Measured with `GainCheck` (scenarios in 100 ms windows): switching a layer's engine kept the
old engine's level correction (up to +18 dB for a quiet one) on the new one, a +31 dB jump; engines that wait for an
excitation (modal, membrane, voice) had a boost built up on their silence that let the next strike out 14–31 dB too
loud. Now the correction is remembered per engine, a new engine starts 12 dB down and is measured fast for 150 ms, no
boost is built on a layer more than 30 dB under its target, an overshoot falls in 100 ms, and a block more than 6 dB
over the target is brought down in that block. Tested: no burst over 9 dB above the input in any scenario, never more
than 12 dB over the input for more than 300 ms, all 19 engine changes in a row.

## brain sizes

The brain comes in three sizes: **small**, **medium** and **large**. They are the same networks at different widths.
Everything the rest of the instrument depends on stays fixed at every size: the 84 analysed features, 48 harmonics,
32 noise bands, the 32-dim notes vector, the 16-dim latent and the 16 × 16 constellation. Only the inside grows:

| | small | medium (= 1.3) | large |
|---|---:|---:|---:|
| VAE encoder (features → … → μ, σ) | 84 → 64 → 32 | 84 → 128 → 64 | 84 → 256 → 128 |
| VAE decoder (z → … → features, harmonics, noise) | 16 → 64 → 64 → 164 | 16 → 128 → 128 → 164 | 16 → 256 → 256 → 164 |
| dreaming GRU (hidden) | 48 | 96 | 192 |
| reservoir (echo state neurons) | 128 | 256 | 512 |
| spatial / room networks (hidden) | 32 | 64 | 128 |
| learned parameters | 58,300 | 146,492 | 413,500 |

**Choosing.** Use the **brain size** block at the foot of the network page's *learning* column. Its choice row sits
level with the memories' buttons opposite. Choosing another size asks first and tells you what will happen:

- every instance and every program using the brain folder switches too;
- the current size's brain is saved, as it is, in its own file, so nothing is lost and choosing it again loads it;
- the other size's own file is loaded, or a new brain of that size starts, which knows nothing yet and learns from
  what it hears next.

The sound carries on while the brain switches. The audio keeps playing the old networks until the new ones are
published, and only the dream's short memory (the GRU's hidden state and the reservoir's state) starts again. A switch
is refused while offline training runs: that training keeps its own best weights. The size is not a session or
preset setting. It belongs to the brain folder, in `brain-size.txt`. Every other process using the folder follows a
change within about a second, and with no such file the size is medium. A 1.3 build ignores the file and stays on
the medium brain.

**Files.** Each size keeps its own brain and its own memories:

| | small | medium | large |
|---|---|---|---|
| brain | `brain-small.nsb` | `brain.nsb` | `brain-large.nsb` |
| memories | `memories-small/` | `memories/` | `memories-large/` |
| lock | `brain-small.lock` | `brain.lock` | `brain-large.lock` |

The brain file format is version 3. Version 3 adds the size after the shape hash. A medium brain is still written as
version 2, byte for byte the 1.3 layout: a version-2 file has no size field and is medium by definition. So 1.3 and
earlier builds sharing the folder keep reading, locking and merging `brain.nsb` as before, and never open the other
sizes' files. A brain is never read as another size, and federated sync only ever merges brains of the same size.
A file in a size's place that is not that size's brain (another size, a newer format, cut short) is never loaded and
never overwritten: it is renamed beside itself (`brain-unreadable-<time>.nsb`) and the size starts fresh, as a damaged
brain is. The memories list shows the current size's memories only. A memory of another size never loads into this
one.

**What each size costs and learns**, measured by `BrainBench` (shown on the network page next to the choice, labelled
with the machine and date, together with the numbers this computer measures live for the size in use):

<!-- brainbench:start -->
| measured on Apple M2 Max, 2026-12-03 | small | medium | large |
|---|---:|---:|---:|
| learned parameters | 58k | 146k | 414k |
| trainer memory (heap in use) | 27.3 MB | 33.2 MB | 51.7 MB |
| brain file | 0.33 MB | 0.87 MB | 2.69 MB |
| one training step | 537 µs | 1269 µs | 3211 µs |
| one frame taken in | 38 µs | 134 µs | 549 µs |
| trainer CPU, learning live | 3.2 % of a core | 7.8 % of a core | 23.1 % of a core |
| inference per 10 ms hop (median) | 41.4 µs | 121.7 µs | 423.9 µs |
| inference per hop (99th pct) | 48.0 µs | 136.4 µs | 446.0 µs |
| held-out error after 30 s | 0.227 | 0.211 | 0.190 |
| held-out error after 2 min | 0.137 | 0.105 | 0.086 |
| held-out error after 10 min | 0.100 | 0.086 | 0.076 |

(Load average while measuring: 11.4 over the last minute, 24.4 over 5 minutes, on 12 hardware threads. Other
programs were running; the timings are CPU time for that reason.)
<!-- brainbench:end -->

How it was measured: `BrainBench` drives each size's brain directly, with no trainer thread of its own, so every
cost is timed in the measuring thread's own CPU time. Other programs' load does not inflate CPU time, but it still
shares the caches. The timings are taken on the brains after all their learning, in five rounds that interleave the
three sizes, and the median round is reported. On the Mac the program runs at the user-interactive QoS, so on a
performance core.

- **Memory** is the heap the brain holds: the allocator's bytes in use, before and after. It includes the weights,
  gradients, Adam moments, the 20,000-frame replay (about 19 MB at every size), the held-out frames, the reservoir's
  RLS matrix and the two published snapshots.
- **Training step** is one gradient step as the trainer takes them: the VAE on 32 frames, the spatial network every
  2nd step, the GRU on 8 × 25 frames every 4th.
- **Trainer cpu** is learning live, per instance that learns: 100 frames taken in and 50 steps per second of audio,
  plus 10 publishes.
- **Inference** is the network's own work in one 10 ms hop on the audio thread, timed inside `Instance::hop` on the
  real code path: encode, both dreamers, decode, the map and the spatial network.
- **Held-out error** is the eval-mode feature error (1.0 = knows nothing) on 2-s blocks never heard. The material is
  the same 2 minutes for every size (a melody, a drone, noise swells, FM bells, plucked strings, a voice), learned
  live in the same order. Online learning leans towards whatever it heard last, so each error figure is the mean over
  the second half of its window (15–30 s, 60–120 s, 540–600 s). Accelerate's matrix products are not bit-reproducible
  from run to run, so the errors move by a few per cent between runs (medium after 60 s: 0.142–0.148 over three runs).

Regenerate the table with `build/BrainBench --header Source/ml/ArchMeasured.h --markdown table.md` (about 10 minutes;
`--quick` is a one-minute run, also run by ctest).

**The trade-offs, in these numbers.**
- *Complexity:* large has 2.8 times medium's parameters, and medium 2.5 times small's.
- *Cost:* the cost grows faster than the parameter count, because the reservoir's RLS update for each frame grows with
  the square of its size (38, 134 and 549 µs a frame).
  - On the audio thread, large costs 3.5 times medium: 424 against 122 µs a hop, which is 4.2 % against 1.2 % of each
    10 ms hop, per instance.
  - To learn live, large costs 3 times medium's trainer CPU: 23 % against 8 % of a core per instance that learns.
  - Small costs a third of medium on the audio thread and 3 % of a core.
  - Memory is 27, 33 and 52 MB. About 19 MB of that, at every size, is the replay of what was heard.
- *Learning:* on this material, the bigger brain has the lower held-out error at every point measured.
  - After 2 minutes: 0.137, 0.105 and 0.086. After 10 minutes: 0.100, 0.086 and 0.076.
  - Large after 2 minutes is as good as medium after 10.
  - Small is the cheapest, but it settles higher.
- *Several instances:* the trainer cpu above is for one instance learning. It grows with every instance learning at
  once: four learning into a large brain would need about a whole core (4 × 23 %, worked out from the table, not
  measured). When the trainer cannot keep up, frames that do not fit the feed ring are left out: the brain learns from
  fewer frames, never wrongly.
- *Responsiveness:* every size plays in the same 10 ms hop, so no size adds latency, only CPU.

`ArchCheck` covers the sizes:

- each size's widths and parameter counts against the formula;
- each size learns (held-out error from about 0.98 untrained to under 0.03), saves and loads back bit for bit;
- a file of another size is refused in every place and set aside unchanged, and a memory of another size is never
  loaded;
- a brain written by the unmodified 1.3 code (`tests/data/brain/brain-v2-medium.nsb`) loads into the medium brain,
  computes exactly what 1.3 computed from it (1,488 values over four frames, difference 0, the same stars) and is
  written back byte for byte;
- small and large leave a 1.3 folder's `brain.nsb` untouched, and a 1.3 memory is listed and recalled;
- two brains on one folder: one switches and the other follows; the large brains merge with each other and never
  into `brain.nsb`; switching back loads what was saved; a switch is refused during offline training;
- 15 switches (small, medium and large in turn) while three instances play on their own threads and a fourth comes and
  goes. Each switch holds every lock it takes for an extra 600 ms, and every instance keeps playing through that hold.
  There is no non-finite sample and no silent block, and every instance plays the new size within its next hops.
## the slow dreamer and the autonomous ecology (1.3)

**The slow dreamer** (ml/SlowDreamer.h, Autonomy.h). The GRU dreams 10 ms ahead: texture. The slow dreamer works a
beat at a time. Every beat — the host's while it plays (its tempo and time signature, beat-exact from the playhead's
position), its own **free tempo** otherwise — the latent of that beat is summarised: its mean (16), its spread, where it
sits on the map, its loudness. A second GRU over those summaries, told where the next beat falls (beat in the bar, bar
in the 4-bar phrase, phrase in the 4-phrase form), predicts the next beat's summary as a Gaussian, starting out as "the
same again". It is trained on the trainer thread from what each instance hears (four frames a beat, kept raw and
re-encoded as the encoder learns; 25-beat windows; every 10th window held out; one step every 8th VAE step, about 2 ms).
At every beat the last 24 summaries of what was played go through it; its prediction becomes a slowly moving target
the fast dreamer is pulled toward each dream step (**slow dreamer**, 0 = not at all; it takes over gradually as it
learns), and its predicted spread scales the dream's temperature. It runs with or without input. The constellation
marks the region it predicts for the next beat (a dashed square, *next*); the learning panel shows its clock, the beat
in the bar / phrase / form, the next region, the lead in effect, and how it does against repeating the last beat. Its
weights are an optional trailer in brain.nsb (older files load; older builds ignore it).

Measured (`SlowCheck`, an AABA piece at 120 bpm: A a bright arpeggio a note a beat, B a dark drone with breaths, each
section one 4-bar phrase), on a fresh pass never heard, over three runs: the next beat's mean latent is predicted with
an error of 0.002–0.006 against 0.32–0.35 for repeating the last beat (+98–99 %); at the section boundaries 0.001–0.06
against 0.51–0.53 (+88–100 %); and +92–96 % against a stronger baseline, the same beat one bar earlier. With its clock
moved 5 beats off it still does +80–92 % (+68–89 % at the boundaries): most of the skill comes from the run of
summaries, the clock adds the rest. Generating alone from 24 heard beats for 168 more, it stays 1.0–1.7 from the
piece in latent distance (holding the last heard beat: 2.1–2.3). Honestly: this piece is very regular, so these
numbers are a ceiling, not what to expect from real music; and leading a dream with no input (the host playing), the
slow dreamer brings the played latent 20–40 % closer to the piece's form beat by beat (1.49 against 2.06 in the last
run), but the dream does not replay the piece (it lands on the piece's own node on almost no beat).

**autonomous** (the ecology). A mode in which the instance plays with or without input, from a **balance** (the bar in
the dream panel: learned | imagined | live; drag the dividers):
- *live*: the input's latent while there is input (in silence its share goes to the other two),
- *imagined*: the dreamers from the current latent, led by the slow dreamer,
- *learned*: remembered moments, chosen by modern-Hopfield recall over the corpus (the query is the slow dreamer's
  prediction), or the map's most visited nodes when nothing is remembered, reached by walking the constellation (a
  SOM path), or your route when one is drawn (its direction turns now and then).
It keeps evolving: a new destination every phrase or two (away from where it has been in the last two minutes,
toward regions that decode audibly), slow moods over minutes (temperature, balance, walking pace). Safeguards: 40 s
in one region and it heads somewhere far with a hotter dream; 2 s decoded under −50 dB and it heads somewhere audible
(in a rescue the walk takes 85 % for a phrase and carries the dream along);
a loudness floor at −40 dB while there is no input; strikes on the beats for the engines that wait for one; and the
corpus is not overwritten by silence, so the remembered moments stay playable. The constellation shows where it is
heading (a dashed circle) and the walker (a hollow diamond). Measured (`SlowCheck`, an hour with no input after 2.5
minutes of learning; harmonic + grains + modal; two runs): 216–229 of 256 nodes visited, 54–181 different nodes in
every 5 minutes, never longer than 35–37 s within two nodes, the level per minute within 1.3–2.1 dB (about −16 to −14.5
dBFS), the quietest 10 s at −17 to −18 dBFS, nothing non-finite, 5–7 % of one core. Dreaming without it (lucidity 0)
over 20 minutes: 72–81 nodes. In those hours the stall and silence guards never had to act; provoked (a cold, still,
imagined-only dream), the stall guard rescues it every 40 s or so and it never stays longer than about 45 s.

## the 1.3 engines

Fifteen engines join the 19 (appended after *shortwave*, so every saved session, preset and song recalls the engine it
had). The engine menu is grouped by family: spectral and additive, physical models, microsound and granular,
stochastic / chaotic / modulation, and the live input transformed. Each follows what the network decodes every 10 ms;
`character` is its own extra dimension. Measured in `EngineCheck` (level-matched within 0.5 dB of the harmonic engine,
no silent runs, every combine mode with every other engine, CPU per engine at 48 kHz), plus each engine's own tests.

**Microsound** (after Curtis Roads, *Microsound*, MIT Press 2001; page numbers are the book's):
- **fof** — formant particles (pp. 163–168). Each hop 3–5 formants are read off the decoded spectral envelope (centre,
  −6 dB bandwidth → decay, level); voiced, one FOF grain per formant every period of the decoded f0 (to 0.05 cents);
  unvoiced, grains at random with a density from the noise band at each formant. `character`: FOF (0) → Vosim pulse
  trains (0.45, pp. 165–166) → past 0.6 the particle rate falls from the pitch to 3 Hz and the tone becomes the
  "rhythmic pops" of p. 168, each decoded onset kicking a pop.
- **glissons** — clouds of glissandi (pp. 121–125). Grains start on the decoded spectrum ("cumulus") or on the
  harmonics of f0 ("stratus"); onsets and noise give chirps under 10 ms (woodblock ~400 Hz, claves ~1.5 kHz), voiced
  sound 25–100 ms "tweets" and over 200 ms cascades; flux and pitch movement deepen the sweeps, the pitch slope sets
  their direction, the latent chooses converging on / diverging from f0 or the centroid. Density by Roads' fill-factor
  rule (pp. 105–106). `character`: sweep depth and magnetisation; above 0.75 an endless Shepard glissando.
- **trainlets** — clouds of band-limited impulse trains (pp. 129–137): N harmonics from a lowest L with chroma c
  (harmonic L+n at c^n), all fitted each hop to the decoded harmonics; pulse rate = f0 (in tune, 0.7 cents),
  40–100 ms trainlets, attacks 50 → 5 ms with onsets and flux, density 1–300/s with loudness. `character`: the Q and
  mix of a constant-Q formant on the strongest decoded peak.
- **grainlets** — a cloud of sine grains whose durations are counted in cycles of their own frequency (1–20) with an
  attractor at f0 that lengthens the grains near it (pp. 125–129); a matrix of direct / inverse links between
  duration, amplitude, position and depth (a send into a short dark echo) is set by the latent, and flux sets the
  cloud's degree of order (p. 304). `character`: fill factor 0.3 (pointillist) to 4 (packed).
- **wavesets** — Trevor Wishart's waveset distortions as a live processor (pp. 205–209): the input is cut as it
  arrives into wavesets (zero crossing to the third) and replayed transformed: repeats (beat streams) from voicing and
  steadiness, omission from noisiness, reversal / inversion / shuffling / transposition / squaring from the latent,
  each waveset replaced by one cycle built from the decoded harmonics (the input's micro-rhythm, the network's
  timbre), harmonic distortion, averaging, and "fireworks" at onsets. `character`: depth (0 ≈ the input, 5–20 ms
  late; 1 fully transformed). With listening off it works on the last second it heard.

**grains and pulsar, refined after the book** (same slots, same controls; saved sessions play them):
- **grains** keeps its Hopfield recall and gains Roads' fill-factor rule (density = fill / grain length: a solid
  cloud, fill ≥ 2, on sustained sound; pointillist, fill ≤ 0.5, on percussive sound below character 0.5),
  asynchronous start times, grain lengths aware of the 40 ms identity threshold (longer on voiced steady sound,
  shorter at onsets), an envelope chosen per grain (expodec at onsets, Gaussian voiced, Tukey unvoiced, sinc "frying"
  on noisy sound above character 0.6, rexpodec while the loudness falls; all energy-matched), "statistical evolution"
  through the recalled memory (p. 199), and from character 0.5 a constant-Q band-pass per grain on the decoded peaks
  (GranQ, pp. 203–204). It no longer allocates memory on the audio thread (the 1.2 grains did, per grain).
- **pulsar** now has three pulsaret generators sharing one fundamental, each on its own decoded formant with its own
  wandering pan (pp. 147–149); pulsaret envelope and length from how peaked the spectrum is; overlapping pulsarets
  (OPulWM) when voiced, cut ones (PulWM) when not (p. 142); and masking only where the decoded sound is rough
  (noisy and unvoiced): stochastic at an emission probability of 0.9–0.8, burst masking with a b:r ratio from the
  latent, channel masking above character 0.6 (pp. 149–151). Voiced sound is never masked, so it stays in tune: now
  from 25 Hz to 3.5 kHz (the 1.2 pulsar was far off outside 55–880 Hz). No more denormals after silence.
  Sound changes on purpose: percussive input is sparse at the default character; with no clear peaks the formants
  sit around the centroid instead of at fixed 700 / 1500 Hz.

**Physical models** (every filter in the loop linear-phase, so each bore and string is exactly harmonic):
- **tract** — a Kelly-Lochbaum vocal tract, 44 sections glottis to lips, its area function fitted to the decoded
  formants (F1–F4 from the envelope, Story's sensitivity functions, Newton steps against the tube's own formants);
  a Rosenberg glottal pulse at f0 (0.2 cents), aspiration and frication from the noise bands. `character`: speaker
  size, a 19.5 cm (0) to a 12.5 cm (1) tract.
- **reed** — a clarinet: bore waveguide, reed reflection table, radiating bell (Smith; Cook). Breath from loudness and
  voicing, onsets tongue, noisiness is breath. `character`: soft and dark to stiff and bright. In tune to 0.1 cents.
- **flute** — an air-jet flute (Cook after Fletcher): jet delay, biased tanh at the labium, open-open bore. Breath =
  loudness, noisiness = turbulence. `character`: soft and round to driven; above 0.55 a hard breath overblows to the
  octave (by design: it fails a pitch check on purpose there).
- **resonators** — 32 resonators on the decoded harmonic series (weighted by the decoded harmonics) and a tuned comb,
  rung by noise shaped by the 32 decoded noise bands, struck at onsets. `character`: longer ring, the comb, then
  partials stretched toward a bell. In tune to 5 cents up to character 0.6 (stretched, inharmonic above).
- **bowed** (replaced in its own slot): two waveguides meeting at the bow, a hyperbolic friction curve solved exactly
  each sample with stick / slip hysteresis (McIntyre, Schumacher & Woodhouse), an 8-mode violin body sliding toward
  viola / cello for low notes, a player model (bow speed from loudness, force inside Schelleng's range, a bite at each
  stroke). Pitch 2.0 cents worst (the 1.2 string: 4.9), always bounded (the 1.2 string reached 4.95 at 192 kHz).
  Honest limits: a slow pitch servo (±70 cents at most, like a player's finger) keeps it in tune at high bow force,
  and below about 110 Hz the string is in Helmholtz motion only 55–75 % of the time (rougher, still at f0).

**Chaotic** (all ran 10 minutes at extreme settings with no escape and no reset):
- **lorenz** — the Lorenz system at audio rate, its loops turning at the decoded pitch (each a little longer or
  shorter than the last: a rough, living pitch); the latent shapes σ, β, ρ (all within the verified chaotic region).
  `character`: the steady orbit toward the wings' irregular switching. Follows f0, not pitched.
- **chua** — Chua's circuit with the real diode's saturation (it cannot run away). `character` walks the route to
  chaos: periodic spiral (0), single scroll (~0.2), double scroll (0.35 up). Follows f0, drifts ±40 cents in chaos.
- **rossler** — Rössler's spiral, phase-coherent chaos: in tune (1 cent) with the chaos in each turn's size, its two
  outputs a quarter-cycle apart (wide). `character`: periodic orbit through period doubling into chaos.

**Spectral and corpus**:
- **psola** — pitch-synchronous overlap-add of what it heard (Moulines & Charpentier; Roads' pitch-synchronous
  granular synthesis): the latent picks a remembered moment, its periods are pitch-marked a little each hop, and
  two-period grains are laid at the decoded f0 (0.65 cents) keeping the source's formants (within 0.9–2.5 dB);
  unvoiced, time-domain granular. `character`: scatter across the region. Limit: where the source has nothing near
  the asked pitch, the grains are transposed and the formants move with them.
- **dictionary** — 12 spectral atoms learned online by NMF (Lee & Seung) from the decoded envelopes; each hop the
  decoded spectrum is split into their activations and each atom plays as its own voice (noise shaped by it, and
  partials at f0 it weights), drifting slowly in space and detune. `character`: noise (0) to tonal (1). Learns in
  under a second; a timbre heard before is explained at once when it comes back.
- **reverse quell** — everything Quell would take out of the input, and only that: Quell's own analysis, ported from
  its source and checked against it (with the network's influence off it plays exactly input − Quell(input): −115 to
  −146 dB). The network decides what is taken: noisiness sets Quell's depth, flux its attack / release, the latent
  draws Quell's depth curve with eight of Quell's bells, and a voiced decode lays a harmonic sieve over it so the
  resonances on the decoded pitch are taken whole; the result wears the decoded envelope at the decoded loudness.
  `character` is Quell's Detail. Latency: Quell's own (43 ms at 48 kHz). Not yet: the network does not learn from the
  removed sound itself (it shapes it); that needs the removed sound as the network's input, like the radio.

## the words
The notes are read by a lexicon of **5,217 words** (Source/words: generated from tools/words; every content word of the
author's public dream journal and log, a broad story vocabulary, typo aliases), each a vector over **35 axes**: bright,
warm, dense, motion, rough, wide, wet, dream, heavy, loud, fast, chaos, repeat, machine, organic, human, metal, glass,
wood, stone, noise, air, fire, far, memory, tension, joy, sleep, glitch, pulse, drone, swirl, rise, spirit, side.
Words also carry affinities for the 33 engines (all but the shortwave receiver) and for the combine, dream, mosaic, similarity, pitch and autopilot
choices. Endings are folded (plurals, -ing, -ed, about 200 irregular forms), "not / never / without / un- / -less"
negate the next words, "very / so / extremely" strengthen and "slightly / barely" soften, numbers set the ring size,
and a word the lexicon does not know still moves the sound a little (a vector from its letters).
- **whole text**: everything written counts. **read along**: a cursor moves through the text at the reading speed
  (words per minute), a Hann window over the last *attention* words is what counts, and the sound glides word by word;
  choices change only at word boundaries, the layer engines only at sentence boundaries. *loop* starts again at the end.
- what it reaches: the sound's parameters (layers on / level / pan / character / engine, combine, morph and its source
  and rate, lucidity, temperature, drift, dream engine, the probe, the autopilot, transpose, pitch source, grains,
  recall focus, pitch follow, imprint, tilt, width, spin, learned width; in neurogrande the whole scene and room).
  Offsets are bounded (±0.6 of a control's range), and *words steer* sets how much. "a dark, slow, vast cathedral in
  the fog" lowers the tilt by 0.38 and raises the width by 0.40; a dense paragraph moves 41 of the 65 sound parameters.
- what it leaves alone: the effects after the synthesis (the **nebula** and the **neural convolution**) always; and by
  default everything on the **gain, notes, timeline, corpus and radio** pages. *reach every page* (on the notes page)
  lets the words move those pages too (never the nebula or the convolution).
- a small dot under a control shows where it really plays when something moves it (the words, a preset morph, the
  timeline, a glide, the weather).
- the network still hears the notes as before (a 32-d vector into its FiLM layers), so it learns what they sound like.

## outside text, your lexicon, describe (1.3)
The notes page's centre panel has four views (tabs in its title row): **notes** (as before), **describe**, **sources**
and **lexicon**. All of it runs on the message thread and two background threads; the audio thread only reads a
compiled text (no allocation, no locks). Code: Source/words/TextSources.h, Personal.h, Describe.h (JUCE-free, tested
in WordsCheck), Source/words/WordsHub.h and Source/ui/WordsView.h.

**sources: outside text into the words.** Every source ends as plain text in **the wire**: a short rolling text (the
newest items, up to 240 words, 30 minutes) that the word engine reads exactly like the notes — the same lexicon, 35
axes and mapping onto the parameters — as a second layer under them (the notes have the last word on choices). Each
source has an **influence** (its words' weight in the wire) and a **rate** (items per minute into the wire); the wire
has *sources steer* (like *words steer*), *read along* (a cursor at its own reading speed and attention; after the last
word it fades over *fade after the last word*) or the whole wire at once, *may switch engines* (off: only continuous
controls move; engines and the other choices stay the notes' and the knobs'), and *condition the network* (off by
default: the wire's newest 80 words join the notes in the network's 32-d condition vector and the star names; the shared
brain then learns under a condition that changes with the news, so it is a choice). The wire leaves the same pages
alone as the notes do. So outside text reaches the sound by the notes' two routes: the parameters (and through the
probe's position and gravity, the latent code itself), and, when asked, the network's condition.

| source | what is read | how |
|---|---|---|
| text files | a file or a folder of .txt / .md / .log | read whole at first, then whatever is appended (polled every 2 s) |
| rss feeds | RSS 2.0, RSS 1.0, Atom: each item's title and description | addresses (fetched every 15 minutes on a background thread, the weather's polite user agent) or saved .xml files; an item is taken once |
| nws discussion | the Area Forecast Discussion for the weather page's place (US only) | from the weather service (it starts it); each new issue, section by section; the header, the watches / warnings list, zone codes, numbers and the forecasters' initials left out |
| same headers | SAME events decoded from a NOAA Weather Radio relay (weather page) | the event as words (*tornado: a violent turning storm, roaring wind …*), its level and who sent it, at once; county codes and places are left out; the 1050 Hz alarm tone too |
| journal | your journal entries | one at a time, newest first, at the rate |
| speech | the last 8 s of the input, through **a local command you set** | written as a 16 kHz mono WAV (deleted after), the command's standard output is the transcript (whisper.cpp's timings removed). Nothing is built in and nothing goes to the cloud: e.g. `whisper-cli -m ggml-base.en.bin -nt -np -f {wav}`, or `python3 tools/words/transcribe.py {wav}` (mlx-audio, faster-whisper or openai-whisper, whichever is installed). *listen* now, or so many listens a minute |
| decoded inbox | **an interface, not a decoder**: neurosonde decodes no CW, FT8 or RTTY. A folder (default `inbox/` next to the brain) or one file that an outside decoder writes into | new lines only (what was there before is left alone): WSJT-X's `ALL.TXT` lines (`261203_120015  14.074 Rx FT8  -12  0.2 1234 CQ DX K1ABC FN42`: the exchange as words — CQ *calling*, DX *distant*, 73 *parting*, RR73 *heard*, the SNR as *faint* / *clear*; call signs and locators dropped), `CW: …`, `RTTY: …`, `[psk31] …` (fldigi or any program; the text as it is) and plain lines |

Numbers, links and codes are taken out of feeds, the discussion, SAME and the inbox (in the words, numbers set the ring
size). The session keeps every source's settings.

**your lexicon: what the journal teaches the words.** A journal entry saved from 1.3 on keeps the sound it was written
with (`HEARD` in journal.xml: the measured axes below and the engines heard; and a 4 s recording of the input as
`journal/<id>.flac`, plus the latest capture's path when one was made in the last 30 minutes). Each word the entries use is
nudged toward their sounds:

    target_a(w) = mean over the entries using w of the sound's axis a      (only axes the sound measured)
    η(n)        = 0.5 · n / (n + 3)                                       (n entries: 1 → 0.125, 3 → 0.25, many → 0.5)
    Δ_a(w)      = clamp (η(n) · (target_a − built-in_a), ±0.5)
    Δ_e(w)      = clamp (η(n) · (½ share_e − built-in_e), ±0.3)          (engines; not from negated uses)

Each entry counts a word once; a negated use ("not bright") counts with the opposite sign. Unknown words learn the same
way (from their hash vector) and then count fully. It is recomputed from the whole journal at every save, overwrite or
delete (deterministic; deleting an entry takes its influence away), kept apart from the built-in lexicon
(`lexicon-personal.txt` next to the brain, in the lexicon's own `axis+value | engine+value` syntax, shared by every
instance) — the built-in lexicon is never changed. The view: *keep learning*, *use my words* (this instance reads the
built-in vocabulary when off), *learn now*, *whole journal* (learn again from every entry, undoing a reset), *export* /
*import* (an imported lexicon pauses learning so the next save does not replace it), *reset* (back to the built-in
vocabulary; only entries written after it teach again); the learned words by size of change; a word inspector (its 35
axes, learned as bars and built-in as hollow ticks, the engines that changed, its nearest words before and after, how
far it moved); and **how meanings moved**: the whole lexicon on its two principal axes, each learned word an arrow from
its built-in meaning (hollow) to the learned one (solid). The network's own condition vector (TextEmbed) is unchanged.

**describe: the notes in reverse.** The network says, in the lexicon's words, what it is playing — an approximate
interpretation (a reading of measurements through a vocabulary), not an objective account of the sound. From what it
decodes (centroid, flatness, flux, loudness, voicing, pitch, the mel envelope), the latent code's speed and the echo-state
network's surprise, a listener keeps a few seconds and measures the 13 axes that have a measurable counterpart: bright
(centroid), warm, dense (bands near the loudest), motion (latent speed), rough, heavy (pitch, or centroid), loud, fast
(flux, onsets), chaos (surprise), noise (flatness), pulse (onsets per second), drone (steady loudness, voicing), rise
(centroid trend). The other 22 (dream, memory, joy, spirit …) are left unmeasured, not guessed. Shown: the line
(*light, dense, thin-high — tweeter, hf, square*), the **closest words** with their similarity (the cosine between the
measured axes and each word's whole axis vector, so a word mostly about unmeasured things scores low; synonyms with the
same vector shown once; with *use my words*, as your lexicon has them), the **measured axes**, the **latent** z with the
four dimensions furthest from zero, **the map** (the output's and the input's nodes, the words written at that node and
next to it, the nodes where the closest words were written), **confidence** = presence × best similarity / (1 + map
error), the engines heard, and **over time**: a column a second for the last three minutes (solid +, hollow −), the top
word where it changes, and a line of how much the description changed (1 − cosine between successive ones).

## presets, snapshots, the timeline, songs
Every control is one normalised value; the instrument plays, block by block: the knobs → the **preset morph** (when
on) → the **timeline** (while it plays) → a **recall glide** → the words → the weather maps. Choices change at the
midpoint of a blend; everything else moves continuously. The timeline works like openprocess's.
- **presets**: the ten factory presets and your own (files next to the brain: `presets/*.nspreset`, the knobs and the
  notes; when there are snapshots, the snapshots with their audio and the whole timeline too, and recalling the preset
  brings them back). Recall glides over *recall glide* seconds. **Preset morph**: choose a and b, and *a — b* blends them.
- **snapshots**: *capture* keeps every parameter (all but the timeline's and the preset morph's own controls, the
  output format and order, and the words' own controls — influence and reading — so the words stay a layer on top)
  and a **loop of the last 4 s of the input** the network heard (after the radio; made seamless with a 50 ms crossfade
  at the seam; nothing is kept when the input was silent). Each chip shows its audio (length and outline) or *no
  audio*. Recall (double-click), update (the knobs and the input again), rename, delete.
- **the timeline** is in **seconds** (*length* 4–600 s, a ruler in seconds, a 0.5 s grid; shift: off the grid). Drop a
  snapshot on it (or click the lane to place the selected one) and it becomes a **segment**: drag it to move it, drag
  its right end to resize it, alt-drag copies it, drag it off the lane (well above or below) to delete it. Each segment
  either **cuts** to its scene (a hard edge) or **glides** into it (a ramp): drag its left end to set the glide time —
  the scene before it (the segment that ends where it starts, or up to 0.5 s before) morphs into it over that time;
  double-click toggles glide / cut; right-click: glide / cut, change snapshot, delete. *new segments* (glide / cut) is
  only how newly placed ones start. **Gaps**: as in openprocess, where nothing is on the timeline nothing of it plays —
  the knobs do (they hold where the timeline left them, see below; a glide after a gap starts from them).
  **Clock**: *host*: the DAW's time position is the timeline's (1:30 in the song is 1:30 on the timeline; past the
  end it comes round) and it plays while the DAW plays; *free*: *play* and *rewind*. Stopped, the knobs play.
  **The knobs follow**: while the timeline plays, every parameter a snapshot keeps is set to what the timeline plays
  (about 30 times a second), so every control visibly moves with it; stopped, nothing is written. **The words** stay a
  separate layer on top: they move the parameters from where the timeline has them (the small dots under the controls
  show where they push).
  **Snapshot audio** (*off* / *as the input* / *with the input*): while the timeline plays, the segments' loops are
  what the network hears (instead of, or on top of, the live input): crossfaded across a glide, switched at a cut
  (over one block); a loop starts with its segment; a segment whose snapshot has no audio, or a gap, passes the live
  input.
- **songs**: every snapshot (with its audio: FLAC, 24 bit, in the file) and the whole timeline (its segments, length,
  new-segment mode, clock, snapshot audio) saved as one file (`songs/*.nssong`), recalled whole; a loop recorded at
  another sample rate is resampled. The session keeps all of it too, and the morph ends. Old songs and sessions
  (markers on beats) load as segments in seconds (at their tempo, a segment from each marker to the next; *morph*
  becomes a glide over each segment's first half).
- **the journal** (`journal.xml` next to the brain, shared by every instance and the app; the old journal.txt is read
  in): *save* writes the notes and the knobs; *recall* brings both back (gliding); *overwrite*, *delete*; *init* clears
  the notes and puts every sound parameter back to its default.

## the radio
A shortwave receiver on the public **KiwiSDR** network. (The radio page was asked for after the University of
Twente's WebSDR; its client software's licence does not allow reuse, so neurosonde speaks the open KiwiSDR protocol.
WebSDR sites are listed and open in the browser.) Nothing connects until you press *listen*, choose the radio as the
input, or put the shortwave engine on a layer. *listen* also makes the radio what the network hears (if it was hearing
the plug-in's input); **the network hears**, at the top of the radio page and on the weather page, chooses: the input,
the shortwave, the weather radio, or the input with either. To hear the radio itself as well, turn up *hear it dry*.
- **receiver**: the frequency (type it, or j / k and the arrows; shift fine, cmd coarse), two VFOs (t toggles,
  T copies), AM, sync AM, LSB, USB, CW and FM (a s l u c f), the passband (drag its edges on the waterfall; W / w
  wider / narrower), band presets (broadcast, amateur, time signals, utility). The receiver sends IQ; demodulation, AGC
  (fast / slow / manual), squelch, noise reduction (spectral subtraction with minimum statistics), the autonotch (an LMS
  line enhancer), the noise blanker and the resampling to the host rate happen here (Source/radio/RadioDsp.h).
- **the waterfall** (1.3): 0–30 MHz down to the receiver's finest zoom. Under the spectrum, a kHz scale whose ticks
  follow the zoom carries the passband (filled), the dial, the other VFO (hollow) and, in match mode, every voice; on
  the left of the waterfall the seconds since each row arrived, on the right the brightness legend in dB. Brightness
  rises evenly in perceived lightness (CIE L*) from the floor (black) to the ceiling (white); *auto levels* puts the
  floor under the noise and the ceiling over the strongest signals, *10 db steps* draws the levels as bands you can
  read off the legend. One pixel row per received row (it scrolls with the data, not with the screen), each pixel the
  strongest bin under it, so a carrier narrower than a pixel stays visible; where nothing was received it shows a dot
  grid, never black (black is a level), and it says "not connected" or "no waterfall data yet" when it has nothing.
  Zoom with the wheel or a pinch about the pointer (or the buttons, about the dial; z centres), pan by dragging the
  scale or scrolling sideways; after a zoom the rows already received are redrawn at the new scale at once, as coarse
  as they came. Point anywhere for the frequency, the level and how long ago; click to tune there (the passband you
  would get is drawn on the scale), drag a passband edge to set it. Speed, the spectrum (average and dotted peak)
  on the same dB scale, the receiver's own station labels (or EiBi, or the community list), and the band plan under
  it.
- **s-meter** in S units and dBm with its peak, and its plot over the last minute; **memories** (store, recall, reorder,
  delete), the **logbook** (time, frequency, mode, receiver, a call and a comment; export as CSV), **recording** (a wav
  of what you hear).
- **hear it dry**: the radio straight to the output, at any level, beside (or instead of) what the network makes of it;
  *radio level* sets how loud it reaches the network as an input.
- **stations**: every public KiwiSDR (name, place, antenna, listeners), searched and sorted by distance, users, free
  slots or SNR, with favourites; a receiver that does not answer, is full, or (in match mode) has no free waterfall
  is left for the nearest other one. The websdr.org directory opens its receivers in your browser, with the nearest
  KiwiSDR offered instead. A receiver that does not answer, is full or offline, sends no audio within 8 s (or, in
  match mode, no waterfall) is left for the next one likely to work, and the failure is remembered for the session
  (marked in the list; choosing it again gives it another chance). What the link is doing is shown over the waterfall
  and on the stations page: connecting and for how long, no audio yet, which receiver was given up on and why.
- **space weather**: N0NBH's solar-terrestrial data in full: solar flux, sunspots, A and K, X-ray, 304 Å, proton and
  electron flux, aurora and its latitude, Bz, solar wind, geomagnetic field, noise, MUF; the HF conditions by band day
  and night, the VHF phenomena, the condition legend, every field of the feed; and NOAA SWPC's Kp and solar wind as plots.

## the shortwave engine
A synthesis engine (choose *shortwave* on a layer) that plays receivers tuned live so their spectra add up to the
sound: the input's spectrum, or what the network decodes (*target*: input — network), so lucidity, dreaming, the probe
and the words change what the radios search for.
- **the atlas**: the band (the *search range*) is scanned through the receiver's waterfall at 28.6 Hz resolution and
  kept current; each receiver also analyses its own live IQ slice (±5.9 kHz).
- **matching**: voice 1 finds the frequency and sideband (USB, LSB) whose spectrum best matches the target (normalised
  cross-correlation, energy-weighted); *radios use* chooses sidebands (matched to 3 kHz), **AM** (broadcast carriers
  on the 5 / 9 / 10 kHz raster, both sidebands folded as an envelope detector hears them, matched and played to
  4.5 kHz: content above 3 kHz) or both (each voice whichever matches best, sidebands then also to 4.5 kHz); voices 2–4 match what is left (matching pursuit); their gains are fitted
  together (non-negative least squares) and each voice is shaped by a short-STFT EQ toward its share. (1.3) With AM
  or both, the width matched follows the target: up to where it has content (never under 3 kHz), so a target with
  nothing above 3 kHz is not also judged on 3–4.5 kHz, which it says is silent (that made "both" miss the very stretch
  an input came from on 11 of 16 test bands; now none). The voices still play and are shaped to the mode's full width.
- **when a voice moves** (every 10 ms): to the best place, if that place scores at least the *lowest score to move*
  (0.15–0.65), beats staying by the margin *follow speed* sets (0.16 sticky .. 0.01 eager), and the voice last moved
  longer ago than the dwell *follow speed* sets (1 s .. 20 ms); places in a voice's own live slice count 0.03 more
  (no server round trip). (1.3) The score of staying is measured where the voice is (on its live slice, or the atlas
  where it has seen it); before, a place not among the atlas' best counted as "not judged" and anything beat it, so
  voices left places they had just chosen.
- **retuning**: inside a receiver's slice the retune happens here, at once (a crossfade of a few milliseconds); outside
  it the receiver is retuned and the new audio crossfades in when it arrives (about 50 ms after the decision).
- while match mode scans, the receiver view's waterfall and spectrum show the whole search range, put together from
  the scan's views (each part as last seen) at the speed set, with each voice marked where it is tuned.
- the **match** view (1.3) says what match mode is doing in a word (matching, holding, scanning, no receiver, off) and
  why (a silent or flat target holds the voices still), the width matched and what the radios may use. Then: the
  target's spectrogram against the radios'; each voice: where it is and for how long, the score of staying and of
  the best place now, and why it holds or moves, in the rule's own numbers; the target against the stretch voice 1
  plays, as the shapes the score compares, with each cell's weight; voice 1's best places now (where each was seen:
  its live slice or the atlas, and how old); and the score over the whole search range, usb above a centre line and
  lsb below it, am on carriers across it, with the lowest score to move, the candidates, the voices, voice 1's live
  slice and the parts not seen yet. Beside the controls: the rules in force and the latest retunes (from where to
  where, the score against staying, in the slice or a server retune). *jump threshold* is now called what it is,
  *lowest score to move*, and shows that score; *follow speed* shows the margin and the dwell it sets. *search range*
  shows the range and offers the ±150 kHz around the dial as well as the bands.

## live weather
The **weather** page and the weather maps start the weather service; nothing is fetched before. A place is found by
name (Open-Meteo geocoding); the default is Washington, DC.
- **sources**: the National Weather Service (api.weather.gov: the forecast office and grid, forecasts, the raw forecast
  grid, nearby stations and the latest observation with its METAR, a day of observations, alerts with their VTEC, the
  Area Forecast Discussion, what the weather radio is broadcasting) and Open-Meteo (current, 15-minute, hourly to 7
  days, pressure levels, air quality, marine), cached, refreshed politely (observations every 10 min, alerts every 2,
  forecasts hourly), each source's state shown on the page.
- **now**: temperature, dew point and depression, humidity, wet bulb, wind and gusts, Beaufort, pressure (sea level and
  station) and its 3-hour tendency, visibility, cloud base, mixing ratio, absolute humidity, vapour pressure deficit,
  θ and θe, air density and density altitude, CAPE / LI / CIN, stability, freezing level, boundary layer, UV, air
  quality, the cloud layers, the METAR; the sun (elevation, azimuth, declination, equation of time, dawns and dusks)
  and the moon (phase, illumination, age, the next phases).
- **forecast**: a week of strips (temperature / dew point / feels like, precipitation probability and amount, wind and
  gusts with direction, pressure, cloud low / mid / high, CAPE), "now" and the time the maps read; the **sounding**
  (1000–250 hPa: temperature, dew point, wind, K index, total totals, lapse rates, shear); the NWS forecast in words;
  alerts and the forecasters' discussion.
- **noaa weather radio**: the nearest internet relays of NWR transmitters (wxradio.us volunteers), decoded (MP3), as
  the input, or heard **dry** (*hear it dry*, on this page and the radio page: the radio straight to the output, at any
  level, whatever the network does with it); **SAME** headers (originator, event, counties, purge time, station) and the **1050 Hz warning tone** are
  decoded from what plays.
- **weather → parameters**: 45 sources (temperature, feels like, dew point, humidity, dew spread, wet bulb, pressure
  and its trend, wind, gust, direction and its east / north parts, Beaufort, wind aloft, cloud total / low / mid / high,
  cloud base, visibility, precipitation probability and rate, snowfall, CAPE, lifted index, CIN, freezing level,
  boundary layer, UV, solar radiation, sunshine, sun elevation and azimuth, daylight, moon illumination and phase, air
  quality, PM2.5, waves, thunder, alert severity and count, temperature trend, storminess), each 0..1, onto any
  parameter with a depth (eight slots; or right-click any control: *map live weather here*; a badge shows the slot).
  *forecast look-ahead* reads the forecast hours ahead; *time-lapse* sweeps the next 48 hours at so many hours a minute.

## the neural convolution
A convolution reverb on the master, next to the nebula, whose impulse response nobody recorded: the network writes it,
live, from what it decodes — the tail's spectrum is the decoded mel envelope, each band decays over the *length* (the
highs sooner, less so when the sound is bright, bent band by band by the latent), a voiced sound rings at its decoded
pitch and harmonics, and six early reflections are placed and signed by the latent. A new response every *update*
seconds, crossfaded (no clicks); **freeze** holds it, *write one now* forces one, *save as wav* keeps it. Uniformly
partitioned convolution (256-sample blocks, up to 4 s); stereo in neurosonde (two decorrelated responses), first-order
ambisonics in neurogrande (W Y Z X, a diffuse field into the scene before decoding).

## ear tones track the input
The ear tones (difference tones, after Oneirophone) follow the input's own pitch: YIN every 10 ms, a confidence gate,
octave slips folded back to the held pitch, a five-frame median, and the pitch held through silence (or released).
*ear tones*: follow the pitch source, **track input**, or track + harmonies (the other two difference tones a fifth
and an octave above); the ear tone can sit at an interval from the input (unison, octave below or above, fifth,
fourth, thirds); *ear glide* sets how fast the primaries follow; transpose applies. Tested to 0.01 cents against the
tracked pitch.

## neurogrande
The same source built with `NS_SPATIAL=1` (plug-in code `Nssp`, so sessions made with *neurosonde space* load it),
sharing the same brain.
- **listening to the image**: every 10 ms, 24 stereo features from smoothed cross-spectra (dsp/Stereo.h): level
  difference and magnitude-squared coherence in 8 bands, width (side / (mid + side)), correlation, balance, a
  tangent-law azimuth, diffuseness, motion, width tilt, phase spread. Bit-identical pairs (a mono source duplicated)
  are not learned from.
- **the spatial network**: an MLP p(image | z, notes), a diagonal Gaussian over the 24 standardised features, trained in
  the brain's trainer on replayed stereo frames. Its input is the encoder's latent mean, detached, so learning space
  never bends the timbre model. Loss: **β-NLL** (Seitzer et al. 2022, β = 0.5) with a softplus variance and a floor.
  Plain Gaussian NLL let the variance collapse on near-deterministic features and the mean stopped learning, so the
  predicted σ is the network's real uncertainty. It is checked by gradient tests, by a heteroscedastic test (σ = 1 vs
  σ = 0.1 targets) and end to end: a dark tone panned left and a wide noise are learned apart (predicted azimuth
  +0.82…+0.85 against +0.84 measured).
- **placing the sound**: the constellation position of the current latent gives each layer's base direction (azimuth
  span, elevation span, layer spread). "Follow the network" blends in the predicted azimuth, width, diffuseness and
  motion; the smoothing is slower where the network is uncertain. Each layer is a stereo pair, width apart.
- **rendering** (dsp/Spatial.h): Ambisonics ACN / SN3D up to 7th order. Distance gain and air absorption; diffuseness
  fades the higher orders. Shoebox early reflections by the image-source method (Allen & Berkley), encoded at order
  ≤ 3. A late field from an 8-line FDN encoded at the cube's corners. Scene yaw and tilt.
- **decoding**: AmbiX passthrough (the order follows the bus); stereo, quad, 5.1 and 7.1.4 by a max-rE sampling
  decoder (Zotter & Frank). Binaural uses virtual speakers on a Fibonacci sphere, each through the Brown & Duda (1998)
  structural model: Woodworth ITD as a fractional delay, the one-pole/one-zero head shadow and an elevation-dependent
  pinna notch. Tested (pink noise): ILD ±7.8 dB at ±90°, ITD 0.52 ms, level steady within 2.2 dB round the head
  below 1.5 kHz (above 3 kHz 6.7 dB: the head-shadow model's own lateral boost is 5.5 dB).
- **levels**: a source in front, at the default distance (2 m), plays at the level it was given, so the engines sit
  where they do in neurosonde; nearer is louder and farther quieter (1/r, the room keeping its balance with them).
  Each side of a source's pair carries half (the same signal on both sides is a point source of it: AmbiX W = the
  signal, SN3D); stereo puts a front source on each speaker at unity, quad / 5.1 / 7.1.4 give it the stereo pair's
  power; binaural is at unity in the lows and has a high shelf fitted to the decoder's own front response (spectral
  equalisation as Ben-Hur et al. 2017: the virtual speakers' differing delays cost 13 to 25 dB above about 2 kHz,
  more at higher orders). Tested: within 0.1 dB (stereo, speakers, AmbiX) and ±2 dB to 2 kHz, the 3–12 kHz average
  within 1 dB (binaural, orders 2–7). The dry / wet mix leaves the input as it is: at 0 the output is the input,
  delayed only by the limiter (bit-exact on stereo, binaural and the speakers' front pair); in AmbiX the dry input is
  encoded plainly as a stereo pair at ±30° in front. Auto gain measures what the scene makes of the synthesis
  (distance, room and decoder included), so the output comes to the input's loudness.
- **recording**: rec writes every output channel (64 for 7th-order AmbiX; the file name gives format, order, ACN/SN3D).
- **the room network** (1.2): the input's room is measured blind every 10 ms (dsp/Room.h): RT60 broadband, below
  500 Hz and above 2 kHz from free decays (the lower envelope, so tonal beating does not cut them short), EDT,
  direct-to-reverberant ratio and C50 from onsets, the first reflection's delay and strength and the reflection density
  from the autocorrelation, the tails' diffuseness and roughness, and a size estimate. A second Gaussian network learns
  them from the latent (saved as a trailer to the brain file: older brain files load unchanged). *learn the room* moves
  the room toward it — the late field gets that RT60 (each line's feedback from its length), its high-frequency decay
  ratio, a pre-delay at the first reflection and a size, the early reflections that strength — so the room breathes with
  the sound. Tested: a 1.2 s room measures 1.34 s and the renderer follows it; asked for 0.4 / 1.0 / 2.5 s, the late field
  measures 0.39 / 0.93 / 2.23 s.
- **wander** (1.2): every layer drifts on a smooth random walk whose strength follows how fast the latent moves, with a
  floor: the sources are never quite still, also after a spatial snapshot is recalled.
- **spatial snapshots** (1.2): capture, recall (gliding) and delete only the spatial controls; the network and the
  wander keep it moving afterwards.
- **weather drives space** (1.2): the wind turns the scene so the sound comes from where the wind comes from, its
  speed spins it, gusts stir the sources, cloud and fog push them away and blur them, a rising or falling glass lifts
  or lowers the scene, rain makes the room longer and wetter.
- **space page**: the field as a probe sphere you can turn (sources, pairs, reflections, the DirAC intensity vector,
  diffuseness), room acoustics (measured / the network's prediction ± σ / what the renderer uses), spatial snapshots,
  the input's goniometer and correlation, and the spatial network's prediction (± σ) against what it measures.

## validation
- `HostCheck` loads the **installed** VST3 binaries like a DAW and runs, per plug-in: identity (effect, no
  MIDI), bus layouts, 6 sample rates x 6 block sizes (1 to 4096) x 7 signals (silence, music, DC, full-scale square,
  impulses, denormal-level, noise), random block sizes, random and ramped automation of every parameter, parameter
  text round trips, state round trip into a fresh instance, corrupt state, prepare / release / reset cycles, bypass,
  non-realtime rendering, the editor opened and closed while audio runs, four instances at once on four threads,
  real-time factor, and a soak (`--soak seconds`: finiteness, memory growth, cpu creep). Since 1.1 every one of these
  must keep the output at or under 0 dBFS (79 checks over the four plug-ins, all pass).
- `EngineCheck` (1.1; 1.3: 34 engines): every engine alone, at 4 pitches × tonal / noisy × character 0 / 0.5 / 1 — finite, bounded,
  audible, level-matched to within about 1 dB of the decoded loudness, under 3 % of real time each; the pitched
  engines' pitch by autocorrelation (110 to 880 Hz, worst 4.4 cents); the limiter (input up to +24 dBFS never leaves
  above the ceiling, bit-transparent below it, latency exact, 64 channels at 96 kHz).
- `FFTCheck` and `GemmCheck` (1.1): the portable FFT and matrix product (Windows, Linux) against Apple's vDSP and
  cblas_sgemm on the Mac (agreement to 3e-7 / within float rounding over 324 shapes), and against their definitions in
  double precision elsewhere, so the analysis, the networks and the spectral engines sound the same everywhere.
- 1.2: `WordsCheck` (coverage of the journals, negation, intensifiers, every steerable parameter reached, reading
  smoothness, no allocation, determinism, speed), `ConvCheck` (the output equals the network's response exactly at
  256 samples' latency, it follows the network, freeze, rings at the pitch, decorrelated channels, no clicks, no
  allocation, under 8 % of real time at 4 s and four channels), `RadioDspCheck` and `RadioTest` (every demodulator,
  sideband rejection, AGC, squelch, NR, notch, blanker, the resampler's drift tracking, a fake KiwiSDR server end to
  end, matching pursuit), `WeatherCheck` and `WeatherTest` (SAME decoding down to 8 dB SNR, the 1050 Hz tone, sun and
  moon against the NWS, every API response parsed, a local MP3 stream end to end), the room and wander checks in
  `SpatialCheck` / `CoreCheck`, and the scenes, journal, words and convolution checks in `NeuroTest`. `NeuroTest
  --radio-live dir` runs the radio, match mode, the solar feed, the weather and the weather radio live.
- 1.3 radio: `RadioDspCheck` also checks "both" on 16 random bands, the width matched, the match view's explanation
  against the tuner's rules after every update, the staying score, and the waterfall model (kHz to pixel at every zoom,
  zoom about the pointer, ticks, the brightness map's evenness, rows scrolled by data, peaks kept, no data marked).
  `NeuroTest` draws the waterfall from a fake KiwiSDR on localhost (tests/FakeKiwi.h, shared with `RadioTest`):
  empty states, rows at the receiver's pace, a carrier where it is, click-to-tune, zoom, the cost of a frame.
  `NeuroTest --radio-shots dir` screenshots the radio page from that fake receiver's band, offline.
- 1.3: `HealthCheck` (the network never goes dead: 40 minutes, faults injected, many instances, a damaged brain
  file; `NS_HEALTH_MINUTES` sets the length), `GainCheck` (levels against the input across silence, level steps,
  lucidity, every engine change, the combine modes), and master drift / speeds in `NeuroTest`.
- brain sizes: `ArchCheck` (each size learns, saves, loads; no size reads another's file; a 1.3 brain file loads,
  computes the same and writes back byte for byte; the setting is shared; switching while instances play) and
  `BrainBench` (the measured table; see *brain sizes*).
- 1.3 words: `WordsCheck` (each source's parser on fixtures in tests/data/words and the weather's AFD: RSS, Atom, the
  forecast discussion, SAME headers from text and from audio, the inbox; the wire's weighting and its reader — no
  allocation, the cursor, the fade; the personal lexicon's rule — exact, bounded, only measured axes, negation, reset
  = built-in, export / import round trip, the built-in lexicon untouched; describe — deterministic, ordered, the
  similarity is the cosine) and `NeuroTest` (every source through the hub, a stand-in transcriber while the audio
  thread keeps time, a watched inbox, the session, the journal's sound and recording, export / reset / import, the three
  views' screenshots; `NS_WORDS13_ONLY=1` runs just these, `NS_STT_COMMAND` + `NS_STT_WAV` add a real local recogniser).
  lucidity, every engine change, the combine modes), and master drift / speeds in `NeuroTest`. `SlowCheck` (the slow
  dreamer against repeating the last beat on an AABA piece, host sync, the ecology an hour with no input
  (`--minutes m`), the brain file with and without the slow dreamer's trailer).
- ASan fuzz (`NS_FUZZ=1`); the component checks below; every check runs on macOS, Windows and
  Linux in CI on every push.
- pluginval (Tracktion) can be run on the installed bundles as well:
  `pluginval --strictness-level 10 --validate ~/Library/Audio/Plug-Ins/VST3/Neurosonde.vst3`

## install
Download from the [releases page](https://github.com/femifleming/neurosonde/releases):
- **macOS** 12 or later (Apple silicon and Intel): `Neurosonde-macOS.zip`, or with Homebrew:

      brew tap femifleming/tap
      brew install --cask femifleming/tap/neurosonde

  The builds are signed ad hoc, not notarised; the cask clears the download quarantine. By hand: copy the
  `.vst3` to `~/Library/Audio/Plug-Ins/VST3` and the apps to `/Applications`.
- **Windows** 10 or later (x64): `Neurosonde-Windows.zip`; copy the `.vst3` folders to
  `C:\Program Files\Common Files\VST3`, run the `.exe` apps from anywhere.
- **Linux** (x64, glibc 2.35 or later): `Neurosonde-Linux.tar.gz`; copy the `.vst3` folders to `~/.vst3` and run
  the apps from anywhere.

The shared brain lives in the user's application data folder: `~/Library/Application Support/Neurosonde` on the
Mac, `%APPDATA%\Neurosonde` on Windows, `~/.config/Neurosonde` on Linux (brain.nsb, the other sizes' brain-small.nsb /
brain-large.nsb and brain-size.txt, the journal, memories, presets, songs, and the radio's and the weather's caches).

**The network**: neurosonde only goes online when asked (the radio, the weather page or maps, the weather radio; 1.3:
the rss and nws discussion sources, once turned on). It
then talks to public KiwiSDR receivers, hamqsl.com and NOAA SWPC (space weather), api.weather.gov and Open-Meteo, and
wxradio.us relays, with a generic user agent and no personal data.

### build from source
CMake 3.22+, a C++20 compiler (Xcode command line tools, Visual Studio 2022, or GCC 11+ with the JUCE Linux
packages), Ninja on the Mac and Linux.

    git clone https://github.com/femifleming/neurosonde && cd neurosonde
    cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release     # fetches JUCE 9.0.5 (or -DJUCE_DIR=/path/to/JUCE)
    cmake --build build
    # macOS: configure with -DNS_COPY_AFTER_BUILD=ON to install on every build, or copy from build/*_artefacts/Release

The Mac uses Apple's Accelerate (the vDSP FFT and cblas_sgemm); Windows and Linux use a portable radix-2 FFT and a
portable matrix product, which tests hold to Accelerate's results (see validation).

## screenshots
| | |
|---|---|
| ![network](docs/img/network.png) network | ![synthesis](docs/img/synthesis.png) synthesis |
| ![patch notes](docs/img/patch-notes.png) patch notes | ![corpus](docs/img/corpus.png) corpus |
| ![space](docs/img/space.png) neurogrande | ![lab](docs/img/lab.png) lab |
| ![gain](docs/img/gain.png) gain staging | ![timeline](docs/img/timeline.png) timeline |
| ![radio](docs/img/radio.png) radio | ![match](docs/img/radio-match.png) the shortwave engine (match) |
| ![stations](docs/img/radio-stations.png) stations | ![space weather](docs/img/space-weather.png) space weather |
| ![weather](docs/img/weather.png) weather | ![describe](docs/img/describe.png) describe (1.3) |
| ![sources](docs/img/sources.png) text sources (1.3) | ![lexicon](docs/img/lexicon.png) your lexicon (1.3) |

## build / test
    cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build
    build/NeuroTest_artefacts/Release/NeuroTest --shots shots        # host test + screenshots (own temp brain;
                                                                     # NS_TEST_BRAIN_NAME=x gives a run its own folder)
    build/NeurograndeTest_artefacts/Release/NeurograndeTest --shots s # the same for neurogrande (+ 7th-order bus)
    build/NeuroTest_artefacts/Release/NeuroTest --radio-live dir     # the radio, match mode, space weather, weather and weather radio, live
    build/NeuroTest_artefacts/Release/NeuroTest --radio-shots dir    # the radio page from a fake receiver on localhost (offline)
    NS_FUZZ=1 build/NeuroTest_artefacts/Release/NeuroTest            # + random rates, blocks, parameters, MIDI (run under ASan too)
    cd build && ctest                                                # the component checks: AnalysisCheck, BrainCheck, CoreCheck,
                                                                     # GradCheck, OfflineCheck, SpatialCheck, StereoCheck, FFTCheck,
                                                                     # GemmCheck, EngineCheck, WordsCheck, ConvCheck, ArchCheck,
                                                                     # BrainBench --quick, RadioDspCheck, RadioTest, WeatherCheck,
                                                                     # WeatherTest
    build/BrainBench --header Source/ml/ArchMeasured.h --markdown t.md  # measure the brain sizes again (the network page's table)
    build/HostCheck_artefacts/Release/HostCheck --soak 300           # validate the installed plug-ins

Look: after Ryoji Ikeda, black and white only: a measuring grid, hairlines, white points and squares, binary
cells of the latent code, ruler ticks, tiny lowercase type. No colour, glow or gradients, and nothing decorative:
everything drawn is a measured quantity. Fonts: Inter, IBM Plex Mono (OFL), Saira / Share Tech Mono
(OFL, unused). Research notes: docs/research-notes.md.

## license
AGPL-3.0 (see LICENSE), as required by JUCE's open-source license. Fonts: SIL Open Font License (Resources/fonts).
minimp3 (third_party/minimp3): CC0.

Data and services, with thanks: KiwiSDR (open source) and the volunteers who run the public receivers;
solar-terrestrial data N0NBH, hamqsl.com; Kp and solar wind NOAA SWPC; National Weather Service (api.weather.gov);
Open-Meteo.com (CC BY 4.0; air quality: CAMS / Copernicus; geocoding: GeoNames); NOAA Weather Radio relays by
wxradio.us / NOAAWeatherRadio.org volunteers; station labels from the receivers' own lists and EiBi.

Every feature request over the project, in order: [docs/requests/Neurosonde-Requests.pdf](docs/requests/Neurosonde-Requests.pdf).
