"""The Neurosonde video manual: the script.

One chapter per page / topic of README.md. Each chapter is a title card
followed by segments; a segment is one spoken paragraph with what the camera
looks at while it is spoken:

  shot     which screenshot (page0..page6, from NeuroTest / NeurograndeTest --shots)
  focus    (x, y, w, h) in screenshot pixels (1280 x 800); None = the whole window
  marks    hairline bracket callouts: (x, y, w, h, "label", side) with side n / s / e / w
  point    the short lowercase line that lights up in the chapter list while it is spoken
  say      the narration (Kokoro speaks it as written; spelled for the ear)

Coordinates are measured from the screenshots and the layout in Source/Editor.cpp
(Editor::resized). Run build_video.py --overlay to draw every mark on the shots.
"""

S = "page0"  # constellation
N = "page1"  # network
Y = "page2"  # synthesis
P = "page3"  # patch notes
C = "page4"  # corpus
SP = "space/page5"  # space (NeurograndeTest)
L = "page6"  # lab
G = "page7"  # gain staging (1.1)
T = "page8"  # timeline (1.2)
RX = "radio-receiver"   # the radio (live, from NeuroTest --radio-live)
MT = "radio-match"      # the shortwave engine's match view (live)
ST = "radio-stations"   # the station browser (live)
SW = "space-weather"    # N0NBH and NOAA space weather (live)
WX = "weather"          # the weather page (live)

MAP = (408, 106, 464, 464)          # the 16 x 16 SOM grid
HUD = (420, 640, 440, 128)

CHAPTERS = [
    dict(title="neurosonde", sub="an audio effect that trains a neural network on what it hears", segs=[
        dict(shot=S, focus=None, point="audio in, audio out", marks=[],
             say="This is neurosonde. It is an audio effect: audio in, audio out, and no MIDI. "
                 "Put it on a track, and it learns from the sound that passes through it."),
        dict(shot=S, focus=(0, 776, 640, 24), point="analysis every 10 ms",
             marks=[(10, 782, 420, 14, "the data line: loss, replay, surprise, level, pitch", "n")],
             say="Every ten milliseconds it analyses the sound: sixty-four mel bands, chroma, pitch, voicing, "
                 "loudness, brightness and noisiness, plus the harmonic and noise targets a synthesiser needs."),
        dict(shot=N, focus=(330, 64, 620, 545), point="a conditional vae with film",
             marks=[(352, 72, 290, 520, "encoder q(z | x, notes)", "s"), (664, 100, 30, 486, "latent z, 16 dims", "n"),
                    (740, 72, 190, 520, "decoder", "s")],
             say="From those frames it trains a real neural network, while you play. At its heart is a conditional "
                 "variational autoencoder, with film layers conditioned on your patch notes. It squeezes each "
                 "moment of sound into sixteen numbers, and learns to rebuild the sound from them."),
        dict(shot=S, focus=(380, 40, 520, 590), point="gru, echo state network, som",
             marks=[MAP + ("self-organising map, 16 x 16", "n")],
             say="Around it: a G.R.U. that predicts the next latent, so it can dream forward; an echo state network, "
                 "a second dreamer; and a sixteen by sixteen self-organising map, which you see as the constellation. "
                 "A modern Hopfield memory recalls remembered moments."),
        dict(shot=S, focus=(10, 36, 270, 350), point="four engine layers",
             marks=[(18, 60, 252, 60, "layer 1: harmonic", "e"), (18, 120, 252, 60, "layer 2: grains", "e"),
                    (18, 180, 252, 60, "layer 3: strings", "e"), (18, 240, 252, 60, "layer 4: phantom", "e")],
             say="Then it resynthesises sound from what it has learned, through four engine layers, "
                 "into a stereo field and a reverb."),
        dict(shot=S, focus=(860, 0, 420, 60), point="one shared brain",
             marks=[(1086, 6, 182, 18, "learning or sleeping / steps / frames", "s")],
             say="There is one brain, shared by every instance in a host. Other processes, like the standalone app, "
                 "merge their learning into it through a brain file. Everything it hears teaches the same network."),
    ]),

    dict(title="hearing it", sub="real sound through the real plug-in: a fresh brain, in real time", kind="demo", segs=[
        dict(demo="01", play=["in"], point="the input",
             say="Before the tour, listen. This is what goes in: a spoken phrase. Every sound in this chapter is the real "
                 "plug-in, starting from an empty brain, fed in real time."),
        dict(demo="02", play=["out"], point="an empty brain",
             say="Its first hearing. The network knows nothing yet, so the engine follows the analysis, frame by frame: "
                 "pitch, loudness, the spectrum. A rough sketch of the voice."),
        dict(demo="03", play=["in", "out"], point="after a minute of listening",
             say="After about eighty seconds of listening it has trained for thousands of steps, and now every frame "
                 "goes through its sixteen numbers and back out. First the phrase as it went in, then as the network "
                 "rebuilds it."),
        dict(demo="04", play=["out"], point="lucidity 0: it dreams",
             say="Turn lucidity down to zero and it stops following the input. The recurrent network dreams forward from "
                 "what it has learned, here at a higher temperature."),
        dict(demo="05", play=["out"], point="grains: remembered moments",
             say="The grains engine plays back remembered moments of what it heard, chosen by Hopfield attention to "
                 "where the network is now."),
        dict(demo="06", play=["in", "out"], point="a new sound, learning paused",
             say="Now a different sound, a plucked melody, with learning paused. The network can only answer with what "
                 "it knows, so the pluck comes back shaped by the voice."),
        dict(demo="07", play=["out"], point="bowed (new in 1.1)",
             say="New in one point one: seven more engines. Bowed is a waveguide string with bow friction and a wooden "
                 "body; the network's loudness is the bow speed."),
        dict(demo="08", play=["out"], point="modal",
             say="Modal rings forty resonant modes tuned to the decoded spectrum. With the character turned up, they "
                 "spread into the inharmonic ratios of a bell."),
        dict(demo="09", play=["out"], point="membrane",
             say="Membrane is a struck drum skin, simulated in two dimensions. Every onset strikes it at a point the "
                 "latent space chooses, and a hard hit bends the pitch."),
        dict(demo="10", play=["out"], point="scanned",
             say="Scanned synthesis: a ring of sixty-four masses on springs, each pushed by one band of the decoded "
                 "spectrum. Its slowly moving shape is the waveform."),
        dict(demo="11", play=["out"], point="swarm",
             say="Swarm: forty-eight partials flocking in frequency, drawn to the peaks of the decoded spectrum and "
                 "kept apart from each other."),
        dict(demo="12", play=["out"], point="two layers, morphed",
             say="Layers combine. Here modal and swarm, morphed halfway."),
        dict(demo="13", play=["out"], point="a preset: hydrophone",
             say="And a preset, hydrophone, on the same phrase. Every clip here stayed under the output ceiling: the "
                 "new gain page shows each stage."),
    ]),

    dict(title="constellation", sub="the main page: the self-organising map, drawn as it is", segs=[
        dict(shot=S, focus=None, point="the main page",
             marks=[(14, 36, 262, 348, "layers", "e"), (14, 392, 262, 380, "dream", "e"),
                    (1004, 36, 262, 348, "overview", "w"), (1004, 392, 262, 380, "learning", "w"),
                    HUD + ("hud", "n")],
             say="The main page is the constellation. Layers and dream on the left, overview and learning on the right, "
                 "the hud at the bottom. Every page is mirror-symmetric about the centre line."),
        dict(shot=S, focus=MAP, point="16 x 16 nodes at their true grid",
             marks=[(408, 106, 29, 29, "node 000", "n"), (843, 541, 29, 29, "node 0ff", "s")],
             say="In the middle is what the network has learned, drawn as it is: a self-organising map, sixteen by "
                 "sixteen nodes that tile the sixteen-dimensional latent space. Each node sits at its true grid position."),
        dict(shot=S, focus=(560, 250, 312, 200), point="shade: the u-matrix",
             marks=[(784, 309, 88, 58, "light walls", "e"), (611, 280, 58, 29, "u-matrix", "n")],
             say="The shade of each cell is the U-matrix: the mean distance from a node's codebook vector to its four "
                 "neighbours. Light walls are boundaries between kinds of sound the network tells apart."),
        dict(shot=S, focus=(408, 100, 464, 160), point="dots: visits",
             marks=[(414, 112, 16, 16, "visited often", "s"), (559, 112, 16, 16, "", "s"), (849, 112, 16, 16, "", "s")],
             say="The dots are visits. The bigger and brighter the dot, the more often the sound has landed on that "
                 "node; the counts slowly decay."),
        dict(shot=S, focus=(700, 100, 200, 130), point="words from the notes",
             marks=[(862, 114, 26, 14, "a patch-note word", "s")],
             say="On the most visited nodes, a word appears: the patch-note word most often active when that node was hit."),
        dict(shot=S, focus=(408, 190, 464, 380), point="output and input latents",
             marks=[(850, 214, 15, 15, "output z, solid", "w"), (424, 542, 15, 15, "input z, hollow", "e")],
             say="The solid square is the output: the latent the network is playing, with its recent path. "
                 "The hollow square is the input's latent. The dashed line between them is how far the network moved the sound."),
        dict(shot=S, focus=(540, 270, 230, 140), point="the probe and gravity",
             marks=[(624, 322, 32, 32, "probe", "w"), (656, 343, 74, 12, "gravity 0%", "s")],
             say="The circle is the probe. Drag it to move it. Alt-drag sets its gravity: how hard it pulls the sound "
                 "toward that spot."),
        dict(shot=S, focus=(408, 40, 464, 80), point="route and autopilot",
             marks=[(522, 66, 236, 14, "route / autopilot", "s")],
             say="Shift-click nodes to build a route, and the autopilot travels it. Command-click clears the route. "
                 "Hover any node for its index, visits, decoded centroid and word."),
        dict(shot=S, focus=(388, 574, 500, 50), point="the read-outs",
             marks=[(392, 593, 200, 13, "output node, quantisation error", "n"),
                    (392, 608, 206, 13, "surprise", "s"), (738, 593, 136, 13, "input node, presence", "n"),
                    (734, 608, 140, 13, "latent distance in to out", "s")],
             say="Under the map, the read-outs. The output node and its quantisation error. Surprise: the echo state "
                 "network's prediction error. The input node and presence. And the latent distance from in to out."),
    ]),

    dict(title="around the map", sub="hud, layers, dream, overview, learning", segs=[
        dict(shot=S, focus=HUD, point="the hud: four sliders",
             marks=[(430, 676, 202, 28, "lucidity", "n"), (648, 676, 202, 28, "temperature", "n"),
                    (430, 720, 202, 28, "drift", "s"), (648, 720, 202, 28, "gravity", "s")],
             say="Below the map is the hud, four sliders. Lucidity is how much the input steers: the latent is a mix of "
                 "the input's latent and the dream, and lucidity sets the mix."),
        dict(shot=S, focus=HUD, point="temperature, drift, gravity",
             marks=[(648, 676, 202, 28, "temperature", "n"), (430, 720, 202, 28, "drift", "s"),
                    (648, 720, 202, 28, "gravity", "s")],
             say="Temperature is how freely it dreams: the G.R.U. samples its next latent at that temperature. "
                 "Drift adds a slow random walk. Gravity is the probe's pull."),
        dict(shot=S, focus=(10, 36, 270, 290), point="layers: engine, character",
             marks=[(22, 64, 30, 24, "on", "s"), (57, 62, 212, 28, "engine", "e"), (22, 94, 120, 26, "level", "s"),
                    (146, 94, 124, 26, "character", "s")],
             say="On the left, the layers. Each has an on switch, an engine, a level and a character, which every engine "
                 "reads in its own way: phase scatter, inharmonicity, grain density, the strings' bridge."),
        dict(shot=S, focus=(10, 36, 270, 290), point="eighteen engines",
             marks=[(57, 62, 212, 28, "harmonic: ddsp", "e"), (57, 122, 212, 28, "grains: cloudfin", "e"),
                    (57, 182, 212, 28, "strings: tantri", "e"), (57, 242, 212, 28, "phantom", "e")],
             say="Click an engine to choose one of eighteen: harmonic, phantom, partials, grains, mosaic, ear tones, "
                 "strings, voice, gendy, table and tape, and, new in one point one, modal, membrane, F.M., bowed, "
                 "scanned, pulsar and swarm."),
        dict(shot=S, focus=(14, 296, 262, 84), point="stack, morph, merge, imprint",
             marks=[(118, 304, 150, 18, "combine", "n"), (118, 358, 150, 18, "morph by", "s")],
             say="The layers combine by stack; by morph; by merge, a spectral log-magnitude interpolation; or by imprint, "
                 "one layer's envelope pressed onto another. Morph moves by hand, by the network, by the stars, "
                 "or by an L.F.O."),
        dict(shot=S, focus=(14, 392, 262, 88), point="dream with, autopilot",
             marks=[(118, 418, 150, 18, "gru / reservoir / both", "n"), (22, 444, 92, 26, "autopilot", "s"),
                    (122, 446, 146, 24, "speed", "s")],
             say="Below is the dream panel. Choose the dreamer: the G.R.U., the reservoir, or both. "
                 "Turn on the autopilot and set its speed, in stars per minute."),
        dict(shot=S, focus=(14, 474, 262, 296), point="the latent as binary cells",
             marks=[(48, 478, 40, 210, "value", "n"), (102, 478, 66, 210, "8 bits", "n"),
                    (174, 478, 96, 210, "input grey, sound white", "n"), (20, 736, 250, 30, "presence, surprise", "s")],
             say="Then the latent itself: sixteen dimensions, each as its value, as eight binary cells, and on a small "
                 "ruler where the grey tick is the input and the white tick is the sound. Presence and surprise sit below."),
        dict(shot=S, focus=(1000, 36, 270, 500), point="overview and learning",
             marks=[(1010, 62, 250, 136, "nearest remembered moments", "s"), (1010, 418, 250, 104, "learning", "s")],
             say="On the right, the overview lists the remembered moments nearest to the sound, with their strength, "
                 "note and level. The learning panel shows the steps, the losses, the replay, and whether the brain is "
                 "learning or sleeping."),
    ]),

    dict(title="network", sub="learning | the network diagram and training curves | memories", segs=[
        dict(shot=N, focus=(330, 64, 620, 545), point="drawn from its real weights",
             marks=[(345, 72, 48, 14, "features 84", "n"), (430, 72, 34, 14, "128 film", "n"),
                    (588, 72, 30, 14, "mu, sigma", "n"), (664, 72, 30, 14, "z 16", "s"), (894, 72, 34, 14, "out 164", "n")],
             say="The network page draws the model from its real weights. Eighty-four input features; a hundred and "
                 "twenty-eight units with film; sixty-four; the mean and spread of sixteen latents; the sampled latent z; "
                 "and the decoder, back up to a hundred and sixty-four outputs: features, harmonics and noise."),
        dict(shot=N, focus=(560, 90, 260, 300), point="bright positive, faint negative",
             marks=[(668, 100, 22, 290, "z: brightens with the sound", "e")],
             say="Bright lines are positive weights, faint lines negative. The latent column follows the current z."),
        dict(shot=N, focus=(330, 612, 620, 155), point="training curves, held out",
             marks=[(334, 628, 124, 124, "loss curves", "n"), (734, 616, 210, 44, "reconstruction, held out vs train", "n"),
                    (826, 666, 118, 42, "active latent units", "s")],
             say="Below are the training curves. Every tenth frame is held out and never trained on, so held-out error "
                 "against training error shows generalisation, not just fit. The bars count the active latent units: "
                 "the check against posterior collapse."),
        dict(shot=N, focus=(10, 40, 300, 270), point="learning: online / offline",
             marks=[(114, 72, 188, 20, "online / offline", "e"), (18, 100, 110, 28, "listen", "e"),
                    (18, 144, 284, 26, "plasticity", "e"), (18, 186, 284, 26, "sleep", "e"),
                    (18, 228, 284, 26, "kl weight beta", "e"), (18, 270, 284, 26, "listen above", "e")],
             say="On the left, learning. Online or offline. Listen, on or off. Plasticity scales the learning rate. "
                 "Sleep sets how much it consolidates from replay when it is quiet. Then the K.L. weight, beta, and the level the input must pass "
                 "to be learned."),
        dict(shot=N, focus=(966, 40, 304, 740), point="memories",
             marks=[(978, 740, 89, 28, "remember", "n"), (1075, 740, 89, 28, "recall", "n"), (1172, 740, 90, 28, "forget all", "n")],
             say="On the right, memories. Remember keeps the brain as it is now, as a named snapshot. Recall goes back "
                 "to the one you select. Forget all returns the shared brain to random weights; saved memories stay."),
    ]),

    dict(title="synthesis", sub="every sound parameter, in four mirrored columns", segs=[
        dict(shot=Y, focus=None, point="four columns",
             marks=[(10, 40, 306, 362, "layers 1 2", "s"), (326, 40, 306, 240, "dream", "s"),
                    (643, 40, 306, 240, "memory, grains", "s"), (961, 40, 310, 362, "spectral, stargate, nebula", "s")],
             say="The synthesis page holds every sound parameter, in four columns, each split at the same height as "
                 "its mirror."),
        dict(shot=S, focus=(14, 56, 262, 250), point="the engines' lineage",
             marks=[(57, 62, 212, 28, "harmonic: ddsp harmonic + noise", "e"), (57, 122, 212, 28, "grains: hopfield recall", "e"),
                    (57, 182, 212, 28, "strings: sympathetic + jawari", "e"), (57, 242, 212, 28, "phantom: magnitude only", "e")],
             say="The engines come from other instruments. Harmonic is D.D.S.P. additive synthesis plus noise. Phantom "
                 "resynthesises magnitudes only: the network's own artefacts. Grains recall remembered moments by "
                 "Hopfield attention. Strings are sympathetic strings with a [jawari](/ʤəwˈɑːɹi/) bridge."),
        dict(shot=S, focus=(14, 56, 262, 250), point="partials, mosaic, voice, gendy ...",
             marks=[(57, 62, 212, 28, "click: choose the engine", "e")],
             say="Partials are inharmonic additive peaks. Mosaic is concatenative, by point, ring or path. Ear tones "
                 "make difference tones. Voice is a glottal source through formants. Gendy is Xenakis's dynamic "
                 "stochastic synthesis. Table is a wavetable from the decoded spectrum. And tape skips micro-loops, with dust."),
        dict(shot=S, focus=(14, 56, 262, 250), point="seven more, new in 1.1",
             marks=[(57, 62, 212, 28, "modal, membrane, fm, bowed ...", "e")],
             say="New in one point one, seven more, each a whole model. Modal: forty resonant modes, from a string to a "
                 "bell. Membrane: a struck drum skin, simulated in two dimensions. F.M.: four operators whose ratios "
                 "come from the decoded harmonics. Bowed: a waveguide string with bow friction and a body. Scanned: a "
                 "ring of masses pushed by the spectrum, read as a wavetable. Pulsar: trains of pulsarets at the "
                 "formants. And swarm: partials flocking to the spectrum's peaks."),
        dict(shot=Y, focus=(10, 40, 306, 362), point="layers: level, pan, character",
             marks=[(18, 70, 100, 26, "layer on", "e"), (18, 108, 292, 26, "level", "e"), (18, 148, 292, 26, "pan", "e"),
                    (18, 188, 292, 26, "character", "e")],
             say="Layers one to four, each with an on switch, level, pan and character."),
        dict(shot=Y, focus=(326, 40, 306, 400), point="dream and pitch",
             marks=[(334, 78, 292, 26, "lucidity", "e"), (334, 118, 292, 26, "temperature", "e"),
                    (334, 238, 292, 26, "morph rate", "e"), (430, 322, 196, 20, "pitch from input / network", "s"),
                    (334, 400, 292, 26, "pitch follow", "s")],
             say="Dream: lucidity, temperature, drift, probe gravity and the morph rate. Pitch: take it from the input "
                 "or from the network, transpose it, and set how closely it follows."),
        dict(shot=Y, focus=(643, 40, 306, 345), point="grains, mosaic, similarity",
             marks=[(651, 78, 292, 26, "grain size", "e"), (651, 118, 292, 26, "spray", "e"),
                    (748, 322, 196, 20, "similarity", "s"), (748, 354, 196, 20, "mosaic: point / ring / path", "s")],
             say="Memory and grains: grain size, spray, recall focus and ring size. Then what similarity means, latent, "
                 "timbre, chroma or loudness, and how the mosaic plays: point, ring or path."),
        dict(shot=Y, focus=(961, 40, 310, 735), point="nebula, input, output",
             marks=[(968, 78, 294, 26, "imprint", "w"), (968, 158, 294, 26, "width", "w"), (968, 238, 294, 26, "nebula", "w"),
                    (968, 490, 294, 26, "gate", "w"), (968, 610, 294, 26, "notes influence", "w")],
             say="Spectral, stargate and nebula: imprint, tilt, the stereo width and spin, and the nebula, a feedback "
                 "delay network reverb, with its decay. Input and output: input gain, gate, dry and wet, output level, "
                 "and how strongly the patch notes act on the sound."),
    ]),

    dict(title="gain staging", sub="new in 1.1: every stage metered, and the output can't clip", segs=[
        dict(shot=G, focus=None, point="the gain page",
             marks=[(320, 40, 640, 734, "the meters", "s")],
             say="New in one point one: the gain page. Left: the input and the layers. In the middle, the signal at every "
                 "stage. Right: the output and the limiter."),
        dict(shot=G, focus=(320, 40, 640, 734), point="a meter at every stage",
             marks=[(392, 84, 36, 540, "input", "w"), (458, 84, 236, 540, "the four layers", "n"),
                    (722, 84, 36, 540, "synthesis", "n"), (788, 84, 36, 540, "to the limiter", "n"), (852, 84, 36, 540, "output", "e")],
             say="Each stage has a peak meter from minus sixty to plus six decibels, with its peak held: the input after "
                 "its gain, each layer, the synthesis after the output gain, what reaches the limiter, and what leaves. "
                 "The dashed line is the ceiling."),
        dict(shot=G, focus=(320, 660, 640, 110), point="headroom, reduction, overs",
             marks=[(334, 676, 600, 18, "limiter, ceiling, look-ahead, gain reduction", "n"),
                    (334, 716, 600, 18, "overs: before the limiter / at the output", "s")],
             say="Below, the numbers: the limiter, the ceiling and its look-ahead, the gain reduction, the output peak and "
                 "its headroom, loudness in and out, and two counts of overs: samples that reached the limiter above the "
                 "ceiling, and samples that left above zero decibels. With the limiter on, that second count stays at zero. "
                 "Click to reset."),
        dict(shot=G, focus=(970, 40, 300, 280), point="ceiling, limiter, auto gain",
             marks=[(978, 160, 284, 30, "ceiling", "w"), (978, 210, 284, 26, "clean / soft", "w"),
                    (978, 242, 110, 28, "auto gain", "s")],
             say="The ceiling, minus one decibel by default. The limiter looks one point three milliseconds ahead, so "
                 "nothing passes the ceiling and the gain never steps: clean is transparent, and soft saturates into the "
                 "ceiling first. It can't be switched off. Auto gain brings the synthesis to the input's loudness over a "
                 "few seconds."),
        dict(shot=G, focus=(10, 40, 300, 320), point="match engine levels",
             marks=[(18, 74, 284, 32, "input gain", "e"), (18, 120, 284, 170, "layer levels", "e"),
                    (18, 304, 190, 28, "match engine levels", "e")],
             say="And every engine is now matched to the loudness the network decodes, so any engine sits where the input "
                 "does and follows its dynamics. The footer of every page shows the output peak, and whether anything "
                 "clipped."),
    ]),

    dict(title="the words", sub="new in 1.2: a story moves the sound | the notes | the journal", segs=[
        dict(shot=P, focus=(320, 40, 640, 200), point="write a story",
             marks=[(334, 74, 600, 40, "the notes: a story", "s")],
             say="The notes are where you write. A story, a dream, a room. In one point two, almost every word you write "
                 "moves the sound, not only the network's conditioning."),
        dict(shot=P, focus=(10, 40, 300, 500), point="five thousand words, thirty-five axes",
             marks=[(18, 92, 280, 40, "the sentence being read", "e"), (18, 150, 280, 230, "35 axes of meaning", "e"),
                    (18, 400, 280, 110, "what the words push, and why", "e")],
             say="A lexicon of over five thousand words, built from the author's own dream journal and log and a wide "
                 "story vocabulary, reads every word into thirty-five axes: light and dark, warm, dense, slow, rough, "
                 "vast, wet, dreaming, heavy, metal, glass, stone, static, fire, memory, tension, sleep, pulse, drone, and more. "
                 "It understands negation, very and slightly, and plurals and tenses."),
        dict(shot=P, focus=(10, 400, 300, 130), point="the controls it pushes",
             marks=[(18, 410, 280, 100, "tilt, width: because of the words", "e")],
             say="The panel lists the controls the text pushes hardest, and the words responsible. The words choose the "
                 "engines for the four layers, and steer dreaming, the probe, the grains and the stereo field, and, in "
                 "neurogrande, the whole scene. They leave the effects after the synthesis alone, the nebula and the "
                 "convolution; and by default the gain, notes, timeline, corpus and radio pages too. Reach every page lets "
                 "them in. A small dot under each control shows where it really plays."),
        dict(shot=P, focus=(10, 532, 300, 246), point="read along",
             marks=[(18, 564, 284, 22, "whole text / read along", "e"), (18, 600, 284, 36, "speed, words per minute", "e"),
                    (18, 640, 284, 36, "attention, in words", "e"), (18, 750, 284, 22, "reach every page", "e")],
             say="Read the whole text at once, or read along: a cursor walks through the story at a reading speed, and the "
                 "sound follows it word by word, gliding, changing engines only at the end of a sentence."),
        dict(shot=P, focus=(970, 40, 300, 620), point="the journal",
             marks=[(978, 66, 284, 40, "an entry: notes and sound", "w"), (978, 582, 284, 64, "save, recall, overwrite, delete, init", "w")],
             say="The journal keeps entries: the notes and the sound they were written with. Save, recall, which glides "
                 "back to that sound, overwrite, delete, and init, a blank page with every control at its default."),
    ]),

    dict(title="presets and the timeline", sub="new in 1.2: presets, a morph, snapshots on a timeline, songs", segs=[
        dict(shot=T, focus=(10, 40, 300, 740), point="presets, and a morph",
             marks=[(18, 70, 284, 240, "the factory's and yours", "e"), (18, 578, 284, 28, "a and b", "e"), (18, 652, 284, 36, "a to b", "e")],
             say="Presets: the factory's and your own, saved as files. Every recall glides to the new sound over the "
                 "recall glide time. The preset morph blends any two presets, a to b, on one control you can automate."),
        dict(shot=T, focus=(320, 40, 640, 740), point="snapshots on a timeline",
             marks=[(330, 236, 120, 22, "a marker", "s"), (330, 578, 410, 34, "snapshots: drag them up", "n"),
                    (546, 450, 194, 18, "morph or cut", "s")],
             say="Snapshots capture the knobs. Drag them onto the timeline, and as it plays, on the host's clock or its "
                 "own, it morphs from one marker to the next, or cuts between them."),
        dict(shot=T, focus=(970, 40, 300, 740), point="songs",
             marks=[(978, 70, 284, 22, "a song", "w"), (978, 614, 284, 100, "what it holds", "w")],
             say="A song is every snapshot and the whole timeline, saved as one file, and recalled whole."),
    ]),

    dict(title="corpus", sub="memory | files | offline training", segs=[
        dict(shot=C, focus=(320, 40, 640, 250), point="drop to feed, process, train",
             marks=[(330, 112, 620, 140, "drop zone", "s")],
             say="The corpus page is for files. Drop audio files or folders here. A plain drop feeds them: the network "
                 "learns from them and remembers them. Alt-drop processes them, rendering through the network into "
                 "the neurosonde folder in your music folder. Shift-drop trains offline."),
        dict(shot=C, focus=(320, 40, 640, 250), point="buttons and jobs",
             marks=[(330, 74, 149, 30, "feed", "n"), (487, 74, 149, 30, "process", "n"), (644, 74, 149, 30, "train offline", "n"),
                    (801, 74, 149, 30, "open output folder", "n"), (330, 258, 620, 18, "jobs", "s")],
             say="The buttons do the same: feed, process, train offline, and open the output folder. "
                 "Jobs are listed below with their progress."),
        dict(shot=C, focus=(10, 40, 300, 300), point="memory: how moments are recalled",
             marks=[(114, 72, 188, 20, "similarity", "e"), (114, 106, 188, 20, "playback", "e"), (18, 266, 284, 26, "recall focus", "e")],
             say="On the left, memory: how remembered moments are found and played back. Similarity, playback, "
                 "ring size, grain size, spray, recall focus and pitch follow."),
        dict(shot=C, focus=(966, 40, 304, 300), point="batch learning, 2 s blocks",
             marks=[(978, 78, 284, 26, "offline epochs (max)", "s"), (978, 120, 284, 14, "epoch, train, validation, best", "s")],
             say="Offline training is batch learning. The shared brain is frozen while playing. Standardisation comes "
                 "from the whole set, and it is split into training and validation by contiguous two-second blocks, "
                 "so near-identical neighbouring frames never straddle the split."),
        dict(shot=C, focus=(966, 130, 304, 645), point="early stopping, best epoch",
             marks=[(1040, 536, 184, 62, "train, solid", "n"), (1040, 606, 184, 66, "validation, dashed", "s"),
                    (1220, 140, 14, 620, "best epoch", "w")],
             say="It trains in shuffled minibatch epochs and validates after each. The solid line is training loss, the "
                 "dashed line validation. After five epochs without improvement it stops early, restores the best "
                 "epoch's weights, and refits the constellation. Then switch back to online, or stay frozen."),
    ]),

    dict(title="lab", sub="the training, measured: objective, optimiser, layers", segs=[
        dict(shot=L, focus=None, point="seven panels",
             marks=[(10, 40, 306, 362, "objective", "s"), (10, 412, 306, 363, "optimiser", "n"),
                    (322, 40, 636, 258, "layers", "s"), (322, 308, 636, 204, "inside the network", "s"),
                    (322, 522, 636, 253, "training log", "n"), (966, 40, 304, 362, "latent to synthesis", "s"),
                    (966, 412, 304, 363, "held-out frame", "n")],
             say="The lab shows the training itself, measured from the real networks during the real optimisation. "
                 "Seven panels."),
        dict(shot=L, focus=(10, 40, 306, 362), point="objective, term by term",
             marks=[(16, 66, 294, 74, "the loss, written out", "e"), (16, 146, 294, 74, "value, weight, contribution, share", "e"),
                    (18, 224, 284, 158, "per step faint, ema bright", "e")],
             say="Objective: the loss, term by term. Reconstruction, plus a quarter of the harmonic cross-entropy, "
                 "plus the noise bands, plus beta times the K.L. divergence. Each term's value, weight, contribution "
                 "and share, and log-scale curves of the last six hundred steps."),
        dict(shot=L, focus=(10, 412, 306, 363), point="optimiser: adamw, clipping",
             marks=[(16, 440, 294, 36, "adamw, clip, learning rate, beta", "e"), (16, 480, 294, 122, "step, gradient, batch", "e"),
                    (18, 604, 284, 68, "gradient norm vs clip", "e"), (18, 684, 284, 68, "learning rate", "e")],
             say="Optimiser: Adam W, with decoupled weight decay and global-norm clipping at one. The learning rate "
                 "decays toward a floor, scaled by plasticity, and beta warms up over the first three thousand steps. "
                 "Below: Adam's step, the gradient norm before clipping, steps per second, and the batch: sixteen "
                 "recent frames and sixteen from replay when live, all replay offline."),
        dict(shot=L, focus=(322, 40, 636, 258), point="layers: one row per layer",
             marks=[(328, 88, 50, 176, "enc to gru", "s"), (666, 88, 76, 176, "update ratio, log", "n"),
                    (848, 88, 104, 176, "weight and gradient histograms", "s")],
             say="Layers: one row per layer of the V.A.E. and the G.R.U. Shape, activation, parameter count, the size "
                 "of the weights and gradients, and the update ratio, the change in the weights over their size, on a "
                 "log bar with a tick at one in a thousand, the usual healthy rate. Then activation statistics, the "
                 "share of leaky ReLU outputs below zero, and histograms of the weights and gradients."),
    ]),

    dict(title="inside the lab", sub="inside the network, the training log, latent to synthesis, the held-out frame", segs=[
        dict(shot=L, focus=(322, 308, 636, 204), point="weights as pixels, activations",
             marks=[(330, 350, 94, 142, "enc.1", "s"), (435, 350, 142, 142, "dec.2", "s"), (589, 350, 112, 142, "dec.out", "s"),
                    (714, 346, 238, 146, "batch activations", "s")],
             say="Inside the network: three weight matrices as pixels. White is positive, grey negative, brightness the "
                 "size. Beside them, the activations of the last batch, thirty-two frames by units, layer by layer."),
        dict(shot=L, focus=(322, 522, 636, 253), point="the training log",
             marks=[(328, 544, 40, 196, "prefixes", "n"), (328, 734, 500, 12, "== offline epochs and early stopping", "s")],
             say="The training log: one line per event, newest at the bottom. V.A.E. and offline optimiser steps with "
                 "every loss term, G.R.U. steps, held-out evaluations every two hundred steps, and the offline epochs. "
                 "The mouse wheel scrolls back; a double-click returns to live."),
        dict(shot=L, focus=(966, 40, 304, 362), point="latent to synthesis",
             marks=[(976, 70, 288, 22, "how z was made", "s"), (978, 150, 284, 38, "z, with z in and z dream", "s"),
                    (978, 270, 284, 30, "harmonic distribution", "w"), (978, 312, 284, 82, "noise bands", "w")],
             say="Latent to synthesis: how z was made. The input's latent and the dream, mixed by lucidity, pulled "
                 "toward the probe by gravity, then nudged by drift. Then what the decoder sends to the engines: the "
                 "harmonic distribution, the noise bands, pitch and where it comes from, voicing, loudness, centroid "
                 "and flatness. Until step two hundred the engines follow the analysis; after that, the network drives them."),
        dict(shot=L, focus=(966, 412, 304, 363), point="a frame never trained on",
             marks=[(978, 460, 284, 58, "mel: x solid, x-hat dashed", "w"), (978, 530, 284, 40, "harmonics", "w"),
                    (978, 686, 284, 38, "latent mu plus or minus sigma, kl", "w"), (978, 742, 284, 28, "error per output", "w")],
             say="Held-out frame: a frame never trained on, through the encoder's mean and the decoder. The mel bands, "
                 "harmonics and noise, target against prediction; its latent; the K.L. per dimension; and the error per "
                 "output: which parts of the sound it has learned."),
    ]),

    dict(title="space", sub="neurogrande: the same instrument, rendered into space", segs=[
        dict(shot=SP, focus=None, point="the same brain, in space",
             marks=[(10, 40, 340, 410, "scene", "s"), (360, 40, 560, 735, "field", "s"), (930, 40, 340, 410, "spatial network", "s"),
                    (930, 460, 340, 315, "input image", "n")],
             say="Neurogrande is the same instrument rendered into space, sharing the same brain."),
        dict(shot=SP, focus=(930, 40, 340, 410), point="24 stereo features",
             marks=[(938, 120, 326, 108, "level difference, 8 bands", "w"), (938, 228, 326, 106, "coherence, 8 bands", "w"),
                    (938, 334, 326, 108, "width, azimuth, diffuseness, motion", "w")],
             say="It listens to the stereo image: twenty-four features every ten milliseconds. Level difference and "
                 "coherence in eight bands, then width, correlation, balance, azimuth, diffuseness and motion."),
        dict(shot=SP, focus=(930, 40, 340, 410), point="the spatial network, beta-nll",
             marks=[(938, 70, 326, 44, "steps, nll, held out", "s"), (1018, 120, 246, 320, "thin measured, thick predicted", "w")],
             say="A spatial network learns to predict that image from the latent and the notes, as a Gaussian with its "
                 "own uncertainty, trained with beta N.L.L. The thin marks are measured; the thick ones are predicted, "
                 "plus or minus sigma."),
        dict(shot=SP, focus=(360, 40, 920, 735), point="the field, the input image",
             marks=[(408, 180, 464, 470, "the field: drag to turn", "e"), (976, 486, 248, 256, "goniometer", "w")],
             say="The field shows the result as a sphere you can turn: the sources, their stereo pairs, the reflections, "
                 "and the intensity vector. Beside it, the input's goniometer and correlation."),
        dict(shot=SP, focus=(10, 40, 340, 410), point="scene: ambisonics to binaural",
             marks=[(114, 72, 228, 20, "output", "e"), (114, 102, 228, 20, "order 1 to 7", "e"),
                    (18, 140, 324, 26, "follow the network", "e")],
             say="Scene: the output, Ambisonics up to seventh order, binaural, stereo, quad, five point one or "
                 "seven one four. How far to follow the network, the azimuth and elevation spans, layer spread, orbit, "
                 "distance, yaw and tilt."),
        dict(shot=SP, focus=(10, 450, 340, 330), point="room, binaural head",
             marks=[(18, 496, 324, 26, "room size", "e"), (18, 534, 324, 26, "early reflections", "e"),
                    (18, 572, 324, 26, "late field", "e"), (18, 610, 324, 26, "room decay", "e")],
             say="Room: its size, early reflections from an image-source shoebox, the late field, and its decay. "
                 "Binaural output goes through a structural head model, after Brown and Duda."),
        dict(shot=SP, focus=(360, 490, 370, 290), point="it learns the input's room",
             marks=[(368, 540, 350, 200, "measured / the network / used", "n")],
             say="New in one point two: a room network. It measures the input's room blind, from its decays, onsets and "
                 "reflections: reverb time per band, clarity, the first reflection, the size. It learns that room from the "
                 "latent, and learn the room recreates it: the late field gets that reverb time, its treble, a pre-delay, a size."),
        dict(shot=SP, focus=(10, 450, 340, 330), point="wander, weather drives space",
             marks=[(18, 648, 324, 26, "learn the room", "e"), (18, 686, 324, 26, "wander: never still", "e"),
                    (18, 724, 324, 26, "weather drives space", "e")],
             say="Wander keeps every source drifting with the latent's own motion, so it is never quite still. And live "
                 "weather drives space: the wind turns the scene so the sound comes from where the wind does, its speed spins "
                 "it, fog pushes it away, and rain makes the room longer."),
        dict(shot=SP, focus=(730, 490, 195, 290), point="spatial snapshots",
             marks=[(740, 520, 176, 100, "spatial snapshots", "s")],
             say="Spatial snapshots keep only the spatial controls. Recall one, and it glides there, and then keeps "
                 "wandering with the network."),
    ]),

    dict(title="the radio", sub="new in 1.2: a shortwave receiver on the KiwiSDR network", segs=[
        dict(shot=RX, focus=None, point="a receiver, inside",
             marks=[(14, 40, 460, 22, "receiver, match, stations, space weather", "s")],
             say="Neurosonde has a shortwave receiver built in. It listens through the public KiwiSDR network, eight "
                 "hundred receivers around the world, and it can be the input: learned from, resynthesised."),
        dict(shot=RX, focus=(10, 70, 290, 330), point="tuning, modes, passband",
             marks=[(18, 98, 274, 40, "the frequency", "e"), (88, 174, 204, 20, "am, sync, lsb, usb, cw, fm", "e"), (18, 290, 274, 22, "the passband", "e")],
             say="Type a frequency, or step with the arrows. Two V.F.O.s, A.M., synchronous A.M., the sidebands, C.W. and "
                 "F.M., and the passband. The demodulation, A.G.C., squelch, noise reduction, the autonotch and the noise "
                 "blanker all run inside the plug-in."),
        dict(shot=RX, focus=(310, 70, 660, 700), point="the waterfall",
             marks=[(318, 118, 644, 30, "the receiver's station labels", "s"), (318, 150, 644, 90, "spectrum", "e"), (318, 700, 644, 10, "band plan", "n")],
             say="The waterfall covers zero to thirty megahertz, down to the finest zoom. Click to tune, drag the passband "
                 "edges, scroll to zoom. Over it, the stations the receiver knows; under it, the band plan."),
        dict(shot=RX, focus=(980, 70, 290, 700), point="s-meter, memories, logbook",
             marks=[(988, 96, 274, 60, "the receiver", "w"), (988, 318, 274, 30, "hear it dry", "w"), (988, 420, 274, 160, "memories", "w"), (988, 610, 274, 140, "logbook", "w")],
             say="The S-meter and its plot, the receiver's details, memories, a logbook with times and call signs, and "
                 "recording. And hear it dry: the radio straight to the output, beside whatever the network makes of it."),
        dict(shot=ST, focus=None, point="every receiver",
             marks=[(18, 96, 874, 30, "search", "s"), (18, 160, 874, 560, "by distance, users, free slots", "e"), (918, 96, 344, 30, "websdr.org", "s")],
             say="The stations view lists every public receiver, sorted by distance, users, free slots or signal, with "
                 "favourites. If one is down or full, neurosonde moves to the next. The websdr.org directory opens in your "
                 "browser, with the nearest KiwiSDR offered instead."),
        dict(shot=SW, focus=None, point="space weather",
             marks=[(18, 100, 304, 340, "the sun and the field", "e"), (330, 100, 300, 80, "hf conditions", "s"), (957, 100, 306, 650, "kp, solar wind", "w")],
             say="Space weather: the N zero N B H solar-terrestrial data in full, solar flux, sunspots, the A and K indices, "
                 "x-rays, aurora, the solar wind, the band conditions by day and night, and NOAA's planetary K and solar wind as plots."),
    ]),

    dict(title="the shortwave engine", sub="new in 1.2: radios tuned live to match the sound", segs=[
        dict(shot=MT, focus=(10, 70, 960, 700), point="the input against the radios",
             marks=[(18, 120, 337, 520, "what it searches for", "e"), (365, 120, 337, 520, "what the radios make", "e")],
             say="The shortwave engine is a synthesis engine. It compares the spectrum of the sound with the band, live, "
                 "and tunes up to four receivers so that what they play adds up to it. Left, the target; right, the radios."),
        dict(shot=MT, focus=(10, 640, 960, 140), point="the score over the band",
             marks=[(18, 650, 944, 115, "match score over the search range", "n")],
             say="The band is scanned through the receiver's waterfall, and every frequency and sideband is scored. Inside a "
                 "receiver's own slice it retunes at once, with no network round trip; further away, the receiver is retuned "
                 "and the new sound crossfades in."),
        dict(shot=MT, focus=(712, 120, 560, 520), point="four voices, the network",
             marks=[(712, 124, 250, 126, "voice 1", "w"), (712, 254, 250, 126, "voice 2: the residual", "w"), (988, 230, 274, 40, "target: input to network", "w")],
             say="Each further voice matches what the others leave, and each is shaped toward its share. The target can be "
                 "the input, or what the network decodes, so dreaming, the probe and your words change what the radios hunt for."),
    ]),

    dict(title="live weather", sub="new in 1.2: the weather as data, a weather radio, weather on any control", segs=[
        dict(shot=WX, focus=(10, 40, 320, 740), point="now, in detail",
             marks=[(18, 100, 300, 40, "the place, the nws grid", "e"), (18, 200, 300, 40, "now", "e"), (18, 256, 300, 240, "and what follows from it", "e")],
             say="The weather page: the National Weather Service and Open-Meteo in technical detail. The observation and its "
                 "METAR, dew point, wet bulb, pressure and its tendency, cloud base, potential temperature, air density, CAPE, "
                 "the sun and the moon."),
        dict(shot=WX, focus=(330, 40, 620, 740), point="the week, the sounding",
             marks=[(338, 66, 604, 310, "a week of forecast", "s"), (338, 430, 196, 330, "the sounding", "e"), (552, 430, 390, 330, "forecast, alerts, discussion", "w")],
             say="A week of forecast as strips, the sounding from the ground to two hundred and fifty hectopascals, the forecast "
                 "in words, alerts, and the forecasters' own discussion."),
        dict(shot=WX, focus=(960, 40, 310, 300), point="noaa weather radio",
             marks=[(968, 70, 294, 90, "the nearest transmitters", "w"), (968, 190, 294, 70, "playing, alert decoder", "w")],
             say="NOAA Weather Radio, from the nearest transmitter, can be the input, or be heard dry. Its emergency alert "
                 "tones, the SAME headers and the warning tone, are decoded as they play."),
        dict(shot=WX, focus=(960, 350, 310, 320), point="weather on any control",
             marks=[(968, 380, 160, 22, "weather mapping", "w"), (968, 480, 294, 170, "eight maps", "w")],
             say="And the weather can play the instrument: forty-five live sources, pressure, wind, cloud, humidity, CAPE, "
                 "the sun's height, onto any control, live, hours ahead in the forecast, or as a time-lapse. Right-click any "
                 "control to map live weather there."),
    ]),

    dict(title="the neural convolution", sub="new in 1.2: a reverb whose impulse response the network writes", segs=[
        dict(shot=Y, focus=(962, 410, 308, 370), point="written by the network",
             marks=[(970, 440, 292, 82, "the response, as written", "w"), (970, 526, 292, 150, "mix, length, update, pre-delay", "w"), (970, 690, 292, 26, "freeze, write, save", "w")],
             say="On the master, next to the nebula, a convolution reverb whose impulse response nobody recorded. The "
                 "network writes it as it trains: its spectrum is the decoded sound, its decay is shaped band by band by "
                 "the latent, a voiced sound rings at its pitch, and the early reflections are placed by the latent."),
        dict(shot=Y, focus=(962, 410, 308, 370), point="freeze, save",
             marks=[(970, 690, 292, 26, "freeze", "w")],
             say="A new response every few seconds, crossfaded. Freeze holds the one you like; save it as a wav. In "
                 "neurogrande it is written in four channels, a first-order Ambisonic field."),
        dict(shot=Y, focus=(327, 280, 308, 500), point="ear tones track the input",
             marks=[(335, 430, 292, 24, "track input", "e"), (335, 460, 292, 24, "the interval", "e"), (335, 490, 292, 80, "glide, confidence, hold", "e")],
             say="And the ear tones, the difference tones made in the ear, now track the input's own pitch: an interval "
                 "above or below it, gliding, held through silence."),
    ]),


    dict(title="learning and sharing", sub="online or offline, one shared brain, memories", segs=[
        dict(shot=N, focus=(10, 40, 300, 100), point="online by default",
             marks=[(114, 72, 188, 20, "online / offline", "s")],
             say="To close: how it learns. Online is the default: it learns continuously from what it hears. In a D.A.W. "
                 "bounce it waits for the brain to take every frame, so a bounce teaches it what playing live would."),
        dict(shot=S, focus=(1004, 392, 262, 150), point="held out, replay, sleep",
             marks=[(1010, 480, 250, 14, "replay reservoir", "w"), (1010, 494, 250, 14, "sleeping / replay", "w")],
             say="A replay reservoir guards against forgetting, and when it is quiet, it sleeps: it consolidates "
                 "from replay."),
        dict(shot=S, focus=(1004, 392, 262, 150), point="one brain, merged",
             marks=[(1010, 508, 250, 14, "merges", "w")],
             say="The brain is shared. Every instance in a host uses the same one; other processes merge through a "
                 "brain file, by federated delta averaging under a file lock. Merges counts how often."),
        dict(shot=N, focus=(966, 40, 304, 740), point="memories, to go back to",
             marks=[(976, 64, 290, 30, "named snapshots", "s"), (978, 740, 89, 28, "remember", "n")],
             say="And memories are named snapshots of the brain to go back to, the way Empty Set built tracks from "
                 "earlier, rougher stages."),
        dict(shot=S, focus=None, point="neurosonde", marks=[],
             say="That is neurosonde, version one point two, and neurogrande, for the Mac, Windows and Linux: a network "
                 "that learns from what it hears, and from the radio, the weather and your words, and plays it back."),
    ]),
]
