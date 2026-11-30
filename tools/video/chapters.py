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
D2 = "live-page2"       # synthesis with the editor's timer run: the dots under the controls, the weather badges
FULL = "app-full"       # the constellation in the app (standalone): the 'full' button in the header
WIDE = "app-wide"       # synthesis in the app at 1920 x 1080, scaled into 1280 x 720 (y 40 .. 760)
SL = "space/live-page5"  # neurogrande's space page, live: spatial snapshots listed, dots under the scene
SY = "space/live-page2"  # neurogrande's synthesis page: the four-channel neural convolution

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
        dict(shot=FULL, focus=(380, 0, 520, 34), point="the pages, and what is new",
             marks=[(406, 8, 470, 16, "the pages", "s")],
             say="Across the top are the pages: constellation, network, synthesis, gain, notes, timeline, corpus, radio, "
                 "weather and the lab; neurogrande adds space. Version one point two adds a great deal: a story in the notes "
                 "that moves the sound, a journal, presets with a morph, a timeline of snapshots, a shortwave radio, live "
                 "weather, a reverb the network writes, and ear tones that follow the input. Each has its own chapter."),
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
        dict(shot=S, focus=(10, 36, 270, 290), point="nineteen engines",
             marks=[(57, 62, 212, 28, "harmonic: ddsp", "e"), (57, 122, 212, 28, "grains: cloudfin", "e"),
                    (57, 182, 212, 28, "strings: tantri", "e"), (57, 242, 212, 28, "phantom", "e")],
             say="Click an engine to choose one of nineteen: harmonic, phantom, partials, grains, mosaic, ear tones, "
                 "strings, voice, gendy, table and tape; from one point one, modal, membrane, F.M., bowed, "
                 "scanned, pulsar and swarm; and, new in one point two, shortwave, which plays real radios."),
        dict(shot=S, focus=(14, 296, 262, 84), point="stack, morph, merge, imprint",
             marks=[(118, 304, 150, 18, "combine", "n"), (118, 358, 150, 18, "morph by", "s")],
             say="The layers combine in four ways. Stack plays them all at once. Morph crossfades along them. Merge and "
                 "imprint work on their spectra. Morph moves by hand, by the network, by the stars, or by an L.F.O."),
        dict(shot=S, focus=(14, 296, 262, 84), point="merge: all four spectra in one sound",
             marks=[(118, 304, 150, 18, "merge", "n")],
             say="Merge cuts every live layer into short slices and builds one new spectrum from all of them: what the "
                 "layers share is reinforced, and what only one layer has is softened but kept, so you hear one fused "
                 "sound with every layer's colour in it. Every live layer always takes part. The morph only tilts the "
                 "balance: at the middle they count about equally; at an end that layer leads, and the others stay in it. "
                 "The small bar on each layer row shows how much it counts."),
        dict(shot=S, focus=(14, 296, 262, 84), point="imprint: one envelope, another's detail",
             marks=[(118, 304, 150, 18, "imprint", "n")],
             say="Imprint takes the overall shape of one layer's spectrum, where it is bright and where it is dark, and "
                 "presses it onto the fine detail of the others. With two layers the morph turns it round: at zero the "
                 "first layer's shape on the second, at one the second's on the first. With three or four, the first "
                 "layer's shape goes onto all the others. Both modes come back at the layers' own level, and they sound "
                 "most different with engines that sound most different."),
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
        dict(shot=Y, focus=(961, 40, 310, 270), point="spectral, stargate, nebula",
             marks=[(968, 78, 294, 26, "imprint", "w"), (968, 118, 294, 26, "tilt", "w"), (968, 158, 294, 26, "width", "w"),
                    (968, 198, 294, 26, "spin", "w"), (968, 238, 294, 26, "nebula", "w"), (968, 278, 294, 26, "nebula decay", "w")],
             say="Spectral, stargate and nebula: imprint, the spectral tilt, the stereo width and spin, and the nebula, a "
                 "feedback delay network reverb, with its decay."),
        dict(shot=Y, focus=(961, 40, 310, 740), point="the master, and where things moved",
             marks=[(968, 238, 294, 60, "nebula", "w"), (968, 418, 294, 300, "neural convolution (1.2)", "w")],
             say="Under it, new in one point two, the neural convolution, which has its own chapter. The input gain, dry "
                 "and wet and the output level now live on the gain page; the gate is listen above, on the network page; "
                 "and how strongly the words act is words steer, on the notes page."),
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

    dict(title="the window", sub="new in 1.2: resize, fullscreen, the dots", segs=[
        dict(shot=WIDE, focus=None, point="every window resizes",
             marks=[(4, 72, 314, 640, "wider columns", "e"), (957, 72, 318, 640, "", "w")],
             say="New in one point two: every window resizes. Drag the corner, in the app or in any host, and the layout "
                 "scales to it. Twelve eighty by eight hundred is the smallest canvas; a wider or taller window gives the "
                 "pages more room, like this one at nineteen twenty by ten eighty. The size is kept with the session."),
        dict(shot=FULL, focus=(860, 0, 420, 40), point="fullscreen: full, f11, ctrl-cmd-f",
             marks=[(944, 5, 44, 20, "full", "s")],
             say="The apps go fullscreen. Press full in the header, or F eleven, or control command F, or, on the Mac, the "
                 "green button. Full is only in the apps: in a plug-in, the host owns the window, though it still resizes."),
        dict(shot=FULL, focus=(190, 0, 900, 34), point="presets and rec, in the header",
             marks=[(210, 5, 76, 20, "presets", "s"), (994, 5, 76, 20, "rec", "s")],
             say="The header is mirrored too. Presets, on the left, opens the preset menu on any page: the factory's, "
                 "yours, save, and delete. Rec, on the right, records what leaves the plug-in to a wave file, every channel "
                 "of it, and shows you the file when you stop."),
        dict(shot=D2, focus=(961, 40, 310, 280), point="a dot: where it really plays",
             marks=[(968, 118, 294, 30, "tilt: plays darker", "w"), (968, 158, 294, 30, "width: plays wider", "w")],
             say="A control can be moved by more than your hand. When something moves it, a tiny dot under the slider "
                 "shows where it really plays. Here the words have pushed the tilt darker, and the width wider, than the "
                 "knobs say. The knob stays where you put it; the dot is the sound."),
        dict(shot=D2, focus=(10, 40, 625, 370), point="what moves the dots",
             marks=[(334, 78, 292, 30, "lucidity", "e"), (334, 118, 292, 30, "temperature", "e"),
                    (18, 108, 292, 30, "level", "e"), (18, 188, 292, 30, "character", "e")],
             say="The dots show everything that moves a control: the words, the preset morph, the timeline, a recall "
                 "glide, and the weather. Here the timeline and the words together move almost every slider on the page. "
                 "Without the dots you would see the knobs, and hear something else."),
        dict(shot=FULL, focus=(14, 110, 262, 280), point="on choices and switches too",
             marks=[(22, 124, 30, 24, "layer 2: on, or not", "e"), (156, 360, 114, 18, "morph by: plays stars", "n")],
             say="Choices and switches have them too: a dot under the choice that really plays, here stars, while the knob "
                 "says network; and a dot in a switch that plays the other way from how it is set."),
        dict(shot=D2, focus=(320, 40, 960, 280), point="right-click: map live weather",
             marks=[(358, 155, 28, 14, "wx 2", "s"), (986, 115, 28, 14, "wx 3", "s"), (1003, 235, 28, 14, "wx 1", "s")],
             say="Right-click any slider for its menu: map live weather here, with every weather source; change the source, "
                 "remove the map, or open the weather page. A new map takes the first free slot of eight, and turns weather "
                 "mapping on. A small badge, W X and the slot, marks every control the weather plays."),
    ]),

    dict(title="the words", sub="new in 1.2: a story moves the sound", segs=[
        dict(shot=P, focus=(320, 40, 640, 300), point="write a story",
             marks=[(334, 74, 610, 52, "the notes", "s")],
             say="The notes page is where you write: a story, a dream, a room. In one point two, almost every word you "
                 "write moves the sound. Here: I was on a space expedition, an abandoned ship humming in the dark. Long "
                 "corridors, a cold draft. Static and fog, a slow drone under the floor."),
        dict(shot=P, focus=(10, 40, 300, 130), point="the sentence being read",
             marks=[(18, 72, 210, 10, "words, that count, known", "n"), (18, 88, 284, 30, "the sentence being read", "s")],
             say="On the left, what the words do. At the top, the count: forty-seven words, twenty-nine that count, all of "
                 "them known, and where the reading is. Under it, the sentence being read. The word in the box is being read "
                 "now; the faint ones, like from and an, carry no meaning of their own."),
        dict(shot=P, focus=(10, 140, 300, 250), point="five thousand words, 35 axes",
             marks=[(18, 150, 140, 235, "bright to glass", "e"), (164, 150, 140, 222, "wood to side", "w")],
             say="The lexicon holds five thousand two hundred and seventeen words: every content word of the author's dream "
                 "journal and log, and a wide vocabulary for stories. Each word is a vector over thirty-five axes: bright, "
                 "warm, dense, motion, rough, wide, wet, dream, heavy, loud, fast, chaos, repeat, machine, organic, human, "
                 "metal, glass, wood, stone, noise, air, fire, far, memory, tension, joy, sleep, glitch, pulse, drone, swirl, "
                 "rise, spirit and side. The bars show where the text sits on each, now."),
        dict(shot=P, focus=(320, 40, 640, 140), point="not, very, slightly",
             marks=[(338, 80, 606, 46, "", "s")],
             say="It reads like a reader. Endings are folded, so plurals and tenses count: corridors is corridor. Not, never "
                 "and without, the prefix un and the suffix less, negate the words that follow. Very, so and extremely "
                 "strengthen; slightly and barely soften. A number sets the ring size. And a word it does not know still "
                 "moves the sound a little, by a vector made from its letters."),
        dict(shot=P, focus=(10, 390, 300, 130), point="pushes: what moves, and why",
             marks=[(18, 406, 284, 84, "pushes", "e"), (18, 500, 200, 14, "the strongest meanings", "e")],
             say="Pushes lists the controls the text moves hardest, and the words responsible. Ship chose grains for layer "
                 "one. Corridor, abandoned and long widen the field. Dark, ship and humming lower the tilt. Ship, expedition "
                 "and corridor turn the autopilot on. Under the list, the text's strongest meanings: far, vast, and a "
                 "sustained drone."),
        dict(shot=D2, focus=None, point="what the words reach",
             marks=[(10, 40, 306, 362, "layers", "s"), (326, 40, 306, 240, "dream", "s"), (643, 40, 306, 240, "grains", "s"),
                    (961, 40, 310, 240, "tilt, width, spin", "s")],
             say="What the words reach: the four layers, on or off, their engine, level, pan and character; how they combine "
                 "and morph; lucidity, temperature, drift and the dreamer; the probe and the autopilot; transpose and the "
                 "pitch source; the grains, recall focus and pitch follow; imprint, tilt, width and spin; and in neurogrande, "
                 "the whole scene and the room. Words also lean toward certain engines and choices."),
        dict(shot=P, focus=(10, 690, 300, 90), point="words steer: how much",
             marks=[(18, 696, 284, 40, "words steer", "e")],
             say="Every push is bounded, at most six tenths of a control's range, and words steer sets how far they move at "
                 "all. A dark, slow, vast cathedral in the fog lowers the tilt by nearly four tenths, and widens the field by "
                 "as much. A dense paragraph moves forty-one of the sixty-five sound parameters."),
        dict(shot=P, focus=(10, 690, 300, 90), point="never the nebula or the convolution",
             marks=[(18, 745, 160, 22, "reach every page", "e")],
             say="What the words leave alone: the effects after the synthesis, the nebula, its decay, and the neural "
                 "convolution, always. And by default everything on the gain, notes, timeline, corpus and radio pages, so "
                 "the words never ride your levels, your reading or your transport. Reach every page lets them in there too, "
                 "but never into the nebula or the convolution."),
        dict(shot=P, focus=(10, 532, 300, 180), point="whole text, or read along",
             marks=[(114, 564, 188, 20, "whole text / read along", "e"), (18, 600, 284, 24, "speed", "e"),
                    (18, 640, 284, 24, "attention", "e"), (18, 674, 218, 26, "loop, from the start", "e")],
             say="Reading. Whole text counts everything written, at once. Read along moves a cursor through the story at the "
                 "reading speed, in words per minute, and only the last few words count, softly weighted: attention sets how "
                 "many. The sound glides word by word; choices change only between words, and the layer engines only at the "
                 "end of a sentence. Loop starts again at the end; from the start goes back to the first word."),
        dict(shot=P, focus=(320, 40, 640, 740), point="the network hears them too",
             marks=[(330, 756, 620, 12, "", "n")],
             say="And the network still hears the notes as before, as thirty-two numbers into its film layers, so it learns "
                 "what your words sound like, and names the stars of the constellation after them."),
    ]),

    dict(title="the journal", sub="new in 1.2: save, recall, overwrite, delete, init", segs=[
        dict(shot=P, focus=(970, 40, 300, 500), point="an entry: notes and sound",
             marks=[(978, 72, 284, 36, "an entry", "w"), (978, 114, 284, 32, "an older one", "w")],
             say="On the right of the notes page, the journal. An entry keeps the notes and the sound they were written "
                 "with, every knob, with the date and how far the brain had trained. The journal is one file next to the "
                 "brain, shared by every instance and the app."),
        dict(shot=P, focus=(970, 530, 300, 110), point="save, recall",
             marks=[(978, 566, 138, 28, "save", "n"), (1124, 566, 138, 28, "recall", "n")],
             say="Save writes the notes and the knobs as a new entry. Recall brings both back, and the sound glides there "
                 "over the recall glide time, so you can turn back to an old page of the journal in the middle of playing."),
        dict(shot=P, focus=(970, 530, 300, 110), point="overwrite, delete, init",
             marks=[(978, 602, 89, 28, "overwrite", "s"), (1075, 602, 89, 28, "delete", "s"), (1172, 602, 90, 28, "init", "s")],
             say="Overwrite replaces the selected entry with what is here now. Delete removes it. Init is a blank page: it "
                 "clears the notes and puts every sound parameter back to its default, to start a new story from nothing."),
    ]),

    dict(title="presets", sub="new in 1.2: yours, a glide, a morph", segs=[
        dict(shot=T, focus=(10, 40, 300, 500), point="the factory's and yours",
             marks=[(18, 70, 284, 218, "ten factory presets", "e"), (18, 292, 284, 20, "yours", "e")],
             say="The timeline page starts with presets. Ten from the factory: first light, hydrophone, glass folding, "
                 "tungsten room, probe sweep, ear in the dark, tanpura memory, skipping archive, wormhole and uncanny valley. "
                 "Below them, your own: here, dream ship. A preset keeps every knob and the notes, as a file next to the brain."),
        dict(shot=T, focus=(10, 470, 300, 80), point="recall, save as, delete",
             marks=[(18, 504, 90, 28, "recall", "n"), (115, 504, 89, 28, "save as", "n"), (212, 504, 89, 28, "delete", "n")],
             say="Recall, save as, and delete, which only deletes your own. The same list is in the presets menu in the "
                 "header, on every page; and the factory presets are the host's programs."),
        dict(shot=T, focus=(10, 680, 300, 60), point="every recall glides",
             marks=[(18, 696, 284, 24, "recall glide", "e")],
             say="Every recall glides. Recall glide sets how long, from nothing to twenty seconds: the sliders move "
                 "continuously, and a choice, like an engine, switches at the midpoint. The same glide carries snapshots, "
                 "journal entries and spatial snapshots."),
        dict(shot=T, focus=(10, 548, 300, 150), point="a preset morph, a to b",
             marks=[(18, 578, 138, 28, "a", "n"), (160, 578, 142, 28, "b", "n"), (18, 614, 130, 26, "morph a - b", "e"),
                    (18, 654, 284, 24, "a - b", "e")],
             say="The preset morph blends any two presets. Choose a, here first light, and b, wormhole. Turn on morph a to b, "
                 "and the a to b slider moves between them, every knob at once. It is one parameter, so the host can automate "
                 "it: a whole piece can travel from one preset to another."),
        dict(shot=T, focus=None, point="the order things play in",
             marks=[(10, 40, 300, 740, "presets, morph", "e"), (320, 40, 640, 500, "the timeline", "s")],
             say="Every control is one value, and the instrument plays them in a fixed order, block by block: the knobs, then "
                 "the preset morph, then the timeline, then a recall glide, then the words, then the weather. Choices change "
                 "at the midpoint of a blend; everything else moves continuously. The dots show the result."),
    ]),

    dict(title="the timeline", sub="new in 1.2: snapshots, markers, songs", segs=[
        dict(shot=T, focus=(320, 548, 640, 230), point="snapshots: capture the knobs",
             marks=[(330, 578, 408, 34, "snapshots", "n"), (330, 740, 117, 28, "capture", "n")],
             say="Snapshots capture the knobs. Press capture, and the sound as it is now becomes a snapshot: here three, "
                 "corridor, night sky, and static, fog."),
        dict(shot=T, focus=(320, 548, 640, 230), point="recall, update, rename, delete",
             marks=[(455, 740, 117, 28, "recall", "n"), (580, 740, 117, 28, "update", "n"), (705, 740, 117, 28, "rename", "n"),
                    (830, 740, 117, 28, "delete", "n")],
             say="Recall glides to the selected one; so does a double-click. Update replaces it with the knobs as they are "
                 "now. Rename and delete do what they say."),
        dict(shot=T, focus=(320, 40, 640, 420), point="markers on a lane",
             marks=[(334, 74, 612, 14, "bars", "s"), (334, 238, 58, 18, "a marker", "s"), (832, 238, 58, 18, "night sky again", "s")],
             say="Above them, the timeline: a lane, measured in bars. Drag a snapshot up onto it, or click the lane to place "
                 "the selected one. Each marker calls up its snapshot. Drag a marker to move it; it snaps to the grid, unless "
                 "you hold shift. Right-click a marker to delete it or change its snapshot. A snapshot can come back: night "
                 "sky returns near the end."),
        dict(shot=T, focus=(320, 40, 640, 500), point="morph or cut",
             marks=[(330, 446, 110, 26, "timeline on", "s"), (546, 450, 194, 18, "between markers: morph / cut", "s"),
                    (487, 92, 152, 310, "a morph: the dashed ramp", "n")],
             say="Turn the timeline on, and as it plays it moves through the markers. Between markers it morphs: a ramp from "
                 "one snapshot to the next, drawn as the dashed line, with the white line as the playhead. Or it cuts: a hard "
                 "switch at each marker, nothing in between."),
        dict(shot=T, focus=(320, 400, 640, 140), point="host clock or its own",
             marks=[(752, 450, 196, 18, "clock: host / free", "n"), (332, 486, 296, 24, "length, in bars", "s"),
                    (652, 486, 296, 24, "tempo", "s"), (334, 408, 120, 12, "where it is", "n")],
             say="The clock. Host follows the bars and beats of your D.A.W., so the timeline plays with the song. Free runs on "
                 "its own clock, at this tempo, in the app or when the host has none. Length sets the loop, from one to "
                 "sixty-four bars. The status line shows where it is: playing, bar four, four markers."),
        dict(shot=T, focus=(970, 40, 300, 500), point="songs",
             marks=[(978, 72, 284, 20, "a song", "w"), (978, 504, 284, 28, "recall, save as, delete", "n")],
             say="On the right, songs. A song is every snapshot and the whole timeline, its markers, length, tempo and mode, "
                 "saved as one file, and recalled whole. Recall, save as, delete."),
        dict(shot=T, focus=(970, 550, 300, 230), point="the song in use, new",
             marks=[(978, 582, 89, 28, "new", "e"), (978, 620, 284, 76, "what it holds", "w")],
             say="Below, the song in use: its name, how many snapshots and markers, its length, and morph or cut. New clears "
                 "the snapshots and the timeline for a new song. The session also keeps the snapshots, the timeline and the "
                 "morph's two presets, so nothing is lost when you close the project."),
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

    dict(title="the radio", sub="new in 1.2: a shortwave receiver, inside", segs=[
        dict(shot=RX, focus=None, point="a receiver, inside",
             marks=[(14, 40, 460, 22, "receiver, match, stations, space weather", "s"), (494, 46, 370, 10, "what it is on", "s")],
             say="Neurosonde has a shortwave receiver built in. It listens through the public KiwiSDR network, about eight "
                 "hundred and twenty receivers around the world, and it can be the input: learned from and resynthesised. "
                 "Four views: the receiver, match, stations and space weather. Nothing connects until you press listen, "
                 "choose the radio as the input, or put the shortwave engine on a layer."),
        dict(shot=RX, focus=(10, 70, 290, 170), point="the frequency",
             marks=[(18, 98, 274, 40, "the frequency", "e"), (20, 142, 272, 24, "step", "e")],
             say="Tuning. Type a frequency, in kilohertz, or step with the arrows, or with J and K on the keyboard; shift "
                 "steps finer, command coarser. A click on the waterfall tunes too."),
        dict(shot=RX, focus=(10, 160, 290, 110), point="modes, two vfos, bands",
             marks=[(88, 174, 204, 20, "am sync lsb usb cw fm", "e"), (88, 200, 204, 24, "vfo a, b, a = b", "e"),
                    (18, 242, 274, 24, "bands", "e")],
             say="The mode: A.M., synchronous A.M., lower and upper sideband, C.W. and F.M.; or the keys A, S, L, U, C and F. "
                 "Two V.F.O.s, A and B, with the other one shown below: T swaps them, and a equals b copies. Bands opens the "
                 "presets: broadcast, amateur, time signals and utility."),
        dict(shot=RX, focus=(10, 260, 290, 70), point="the passband",
             marks=[(18, 276, 200, 10, "passband edges, width", "e"), (20, 286, 272, 24, "wider, narrower, reset", "e")],
             say="The passband: its two edges, in hertz, and its width. Drag the edges on the waterfall, or press wider and "
                 "narrower, or W; reset returns to the mode's own."),
        dict(shot=RX, focus=(980, 70, 290, 330), point="the receiver and its dsp",
             marks=[(988, 98, 274, 56, "the receiver", "w"), (988, 156, 274, 20, "agc", "w"), (988, 182, 274, 22, "manual gain", "w"),
                    (988, 212, 274, 80, "squelch, noise reduction, blanker", "w")],
             say="The receiver sends raw I Q samples, and everything else happens inside the plug-in. At the top, the "
                 "receiver: its name, place, antenna and software. Then A.G.C.: off, fast, slow, or manual, with the manual "
                 "gain. Squelch. Noise reduction, a spectral subtraction with minimum statistics. And the noise blanker, "
                 "for clicks and pulses."),
        dict(shot=RX, focus=(980, 280, 290, 120), point="volume, autonotch, record",
             marks=[(988, 298, 274, 22, "volume", "w"), (988, 328, 274, 22, "hear it dry", "w"),
                    (990, 356, 270, 26, "autonotch, mute, record", "w")],
             say="Volume. Hear it dry, the radio straight to the output, of which more in the next chapter. The autonotch, an "
                 "L.M.S. line enhancer, takes out whistles and carriers. Mute. And record, which writes what you hear to a "
                 "wave file."),
        dict(shot=RX, focus=(310, 70, 660, 700), point="the waterfall",
             marks=[(318, 100, 644, 16, "0 to 30 mhz", "s"), (318, 118, 644, 30, "station labels", "s"),
                    (318, 152, 644, 88, "spectrum", "s"), (318, 274, 644, 56, "waterfall", "s"), (318, 704, 644, 8, "band plan", "n")],
             say="The waterfall covers zero to thirty megahertz, down to the receiver's finest zoom. At the top, the stations "
                 "the receiver itself knows; then the spectrum, its average and its peak; then the waterfall, scrolling down; "
                 "and at the bottom, the band plan. Click to tune, drag the passband edges, and scroll to zoom where you point."),
        dict(shot=RX, focus=(310, 700, 660, 75), point="zoom, speed, labels, floor",
             marks=[(318, 724, 218, 22, "zoom, centre", "n"), (546, 724, 200, 22, "speed", "n"), (756, 724, 206, 22, "labels", "n"),
                    (318, 748, 644, 20, "floor and ceiling", "s")],
             say="Below it: zoom out and in, and centre on the frequency, or Z. The waterfall's speed, one to four. The labels: "
                 "the receiver's own list, the ee-bee broadcast schedule, or the community list. And the floor and ceiling, "
                 "in decibels, which set its contrast."),
        dict(shot=RX, focus=(10, 400, 290, 375), point="the s-meter",
             marks=[(18, 436, 274, 50, "s units, dbm, peak", "e"), (18, 492, 274, 276, "the last minute", "e")],
             say="The S-meter, in S units and in decibels relative to a milliwatt, with its peak and the passband's level; "
                 "and under it, its plot over the last sixty seconds."),
        dict(shot=RX, focus=(980, 400, 290, 375), point="memories and the logbook",
             marks=[(988, 416, 274, 170, "memories", "w"), (988, 606, 274, 166, "logbook", "w")],
             say="Memories keep a frequency, mode and passband: store, move up, delete, and double-click to recall. The "
                 "logbook notes the time, frequency, mode and receiver, with a call sign and a comment; export it as C.S.V."),
    ]),

    dict(title="radio as input", sub="routing the radio into neurosonde", segs=[
        dict(shot=RX, focus=(850, 34, 430, 36), point="listen: the network hears it",
             marks=[(866, 42, 300, 18, "the network hears", "s"), (1174, 40, 96, 22, "listen", "s")],
             say="How the radio gets into the network. At the top right of the radio page: listen, and the network hears. "
                 "Press listen, and the receiver connects, and the radio becomes what the network hears: the analysis, the "
                 "training and every engine now follow the radio instead of your track."),
        dict(shot=RX, focus=(850, 34, 430, 36), point="the chooser",
             marks=[(963, 43, 202, 16, "input, shortwave, weather radio, input + either", "s")],
             say="The network hears chooses what goes in: the input, the plug-in's own audio; the shortwave; the weather "
                 "radio; or the input with either one mixed in. Here it still says input: the receiver is connected, but the "
                 "network is hearing the track. Choose shortwave, and the radio goes in."),
        dict(shot=MT, focus=(980, 90, 290, 150), point="listen to, radio level",
             marks=[(1059, 133, 202, 18, "listen to", "s"), (988, 168, 274, 24, "radio level", "w")],
             say="The same choice sits on the match view, as listen to, and on the weather page. Radio level sets how loud "
                 "the radio reaches the network, from minus to plus twenty-four decibels, so a quiet station is heard as well "
                 "as a loud one."),
        dict(shot=MT, focus=(980, 90, 290, 150), point="hear it dry",
             marks=[(988, 212, 274, 24, "radio, dry", "w")],
             say="Hear it dry sends the radio itself straight to the output, at any level, beside whatever the network makes "
                 "of it, or instead of it. At zero you hear only the resynthesis; turn it up to hear the station too. It works "
                 "for the shortwave and the weather radio, on the radio and weather pages."),
        dict(shot=RX, focus=None, point="step by step",
             marks=[(246, 40, 112, 22, "1  stations", "s"), (18, 98, 274, 40, "2  tune", "e"), (963, 43, 202, 16, "4  shortwave", "s"),
                    (1174, 40, 96, 22, "3  listen", "s")],
             say="So, step by step. Choose a receiver on the stations view. Tune to something you like. Press listen. Check "
                 "that the network hears shortwave. Then choose the engines: grains, for instance, now recall moments of the "
                 "radio. The network learns from it like from any input."),
    ]),

    dict(title="stations", sub="every receiver, and the space weather", segs=[
        dict(shot=ST, focus=(10, 70, 890, 700), point="every public kiwisdr",
             marks=[(18, 98, 874, 26, "search", "s"), (18, 158, 874, 48, "name, place, antenna, listeners", "s")],
             say="The stations view lists every public KiwiSDR receiver, about eight hundred and twenty, each with its name, "
                 "place, antenna, and how many people are listening. Search by name, place or antenna."),
        dict(shot=ST, focus=(10, 120, 890, 220), point="sort and show",
             marks=[(18, 130, 524, 18, "sort: name, place, distance, users, free, snr", "s"),
                    (623, 130, 268, 18, "all, free, favourites", "s"), (22, 318, 120, 14, "the one you are on", "e")],
             say="Sort by name, place, distance from you, users, free slots, or signal to noise. Show all of them, only those "
                 "with a free slot, or your favourites. The small square marks the one you are on."),
        dict(shot=ST, focus=(10, 690, 890, 85), point="listen here, favourite, fallback",
             marks=[(20, 728, 286, 26, "listen here", "n"), (311, 728, 286, 26, "favourite", "n"), (602, 728, 288, 26, "refresh", "n")],
             say="Listen here connects to the selected receiver; so does a double-click. Favourite keeps it at hand; refresh "
                 "reloads the list. If a receiver does not answer, is full, or in match mode has no free waterfall, neurosonde "
                 "moves to the nearest other one by itself."),
        dict(shot=ST, focus=(910, 70, 360, 700), point="websdr.org",
             marks=[(918, 96, 344, 16, "the websdr.org directory", "s"), (920, 728, 168, 26, "open in the browser", "n"),
                    (1092, 728, 168, 26, "nearest kiwisdr", "n")],
             say="On the right, the websdr.org directory. Those receivers run their own web player, whose licence does not "
                 "allow it to be built in, so they open in your browser; nearest KiwiSDR offers the closest receiver that "
                 "plays inside neurosonde instead."),
        dict(shot=SW, focus=(10, 90, 320, 350), point="space weather: the sun",
             marks=[(18, 100, 200, 14, "the time of the report", "e"), (18, 124, 304, 310, "solar-terrestrial data", "e")],
             say="Space weather decides which bands are open. The N zero N B H solar-terrestrial data, in full: the solar "
                 "flux and sunspot number, the A and K indices, x-rays, the three hundred and four angstrom flux, proton and "
                 "electron flux, the aurora and how far south it reaches, Bz, the solar wind, the geomagnetic field, the "
                 "noise level, and the maximum usable frequency."),
        dict(shot=SW, focus=(325, 90, 320, 220), point="hf conditions, day and night",
             marks=[(330, 100, 250, 84, "hf bands, day and night", "s"), (330, 198, 305, 96, "vhf phenomena", "s")],
             say="The H.F. conditions, band by band, by day and by night: poor, fair or good. Then the V.H.F. phenomena: "
                 "the aurora, and sporadic E over Europe and North America."),
        dict(shot=SW, focus=(640, 90, 320, 420), point="the legend, every field",
             marks=[(644, 100, 304, 116, "the k scale", "w"), (644, 232, 304, 265, "every field of the feed", "w")],
             say="The condition legend, from quiet to severe storm, with the K and A ranges of each, the current one lit; "
                 "and every field of the feed, as it came."),
        dict(shot=SW, focus=(955, 90, 315, 670), point="kp and the solar wind",
             marks=[(958, 98, 304, 160, "planetary k", "w"), (958, 262, 304, 160, "solar wind speed", "w"),
                    (958, 428, 304, 160, "density", "w"), (958, 594, 304, 160, "bz", "w")],
             say="And from NOAA's Space Weather Prediction Center, as plots: the planetary K index, the solar wind's speed "
                 "and density, and Bz, the north-south part of its field. A storm shows here before the bands go quiet."),
    ]),

    dict(title="shortwave engine", sub="new in 1.2: radios tuned to match the sound", segs=[
        dict(shot=MT, focus=None, point="radios as a synthesis engine",
             marks=[(18, 120, 684, 520, "the target and the radios", "s"), (712, 122, 250, 516, "four voices", "s"),
                    (980, 90, 290, 320, "its controls", "w")],
             say="The shortwave engine is a synthesis engine: choose shortwave on a layer. It compares the spectrum of the "
                 "sound with the radio band, live, and tunes up to four receivers so that what they play adds up to it. "
                 "The match view shows it at work."),
        dict(shot=MT, focus=(10, 90, 700, 40), point="the status line",
             marks=[(18, 100, 580, 12, "voices, fit, atlas, retunes, latency", "s")],
             say="Across the top: match mode on, two voices, the fit error, how much of the search range the atlas has "
                 "seen, the retunes, here and on the server, how soon a retune was heard, and the buffer."),
        dict(shot=MT, focus=(10, 115, 700, 530), point="what it searches for",
             marks=[(18, 120, 337, 520, "the target", "e"), (365, 120, 337, 520, "what the radios make", "w")],
             say="Left, what it searches for: the target's spectrum now, and as a spectrogram under it. Right, the same for "
                 "what the radios make. Here the target is sixty percent the network's spectrum. When the match is good, the two "
                 "pictures rhyme."),
        dict(shot=MT, focus=(980, 90, 290, 50), point="the atlas, the search range",
             marks=[(988, 98, 274, 24, "search range", "w")],
             say="The atlas. The search range is scanned through the receiver's own waterfall, at twenty-eight point six "
                 "hertz resolution, and kept current; each receiver also analyses its own live slice, almost twelve "
                 "kilohertz wide. Search range chooses the stretch of band: a broadcast band, an amateur band, any span."),
        dict(shot=MT, focus=(705, 115, 265, 530), point="matching pursuit",
             marks=[(712, 122, 250, 126, "voice 1", "w"), (712, 252, 250, 126, "voice 2: what is left", "w")],
             say="Voice one finds the frequency and sideband whose spectrum best matches the target, by a normalised "
                 "cross-correlation weighted by energy. Voices two to four match what is left: matching pursuit. Their gains "
                 "are fitted together, by non-negative least squares, and each voice is shaped by a short equaliser toward "
                 "its share. Each panel shows its frequency, score, gain, receiver and shaped spectrum."),
        dict(shot=MT, focus=(10, 640, 960, 135), point="the score, and retuning",
             marks=[(18, 650, 944, 115, "match score over the search range", "n")],
             say="Below, the score over the whole search range, with the candidates and where each voice sits. Inside a "
                 "receiver's own slice, a retune happens here, at once, with a crossfade of a few milliseconds. Further "
                 "away, the receiver is retuned on the server, and the new sound crossfades in when it arrives, about fifty "
                 "milliseconds later."),
        dict(shot=MT, focus=(980, 240, 290, 170), point="voices, target, follow, jump",
             marks=[(988, 252, 274, 18, "voices", "w"), (988, 286, 274, 24, "target: input - network", "w"),
                    (988, 330, 274, 24, "follow speed", "w"), (988, 374, 274, 24, "jump threshold", "w")],
             say="The controls. Voices, one to four: more voices, a finer resynthesis. Target, from the input to the network: "
                 "toward the network, lucidity, dreaming, the probe and your words change what the radios hunt for. Follow "
                 "speed, how readily the receivers move to a better match; and the jump threshold, how much better it must "
                 "be."),
        dict(shot=MT, focus=None, point="clean, no crackle", marks=[],
             say="Every layer's level is matched to the decoded loudness, and in one point two that gain glides sample by "
                 "sample, so four radios retuning many times a second stay clean, with no clicks or crackle."),
    ]),

    dict(title="live weather", sub="new in 1.2: the weather in technical detail", segs=[
        dict(shot=WX, focus=(10, 40, 320, 120), point="a place",
             marks=[(18, 68, 294, 24, "find a place", "e"), (18, 98, 294, 48, "grid, zones, radar, same code", "e")],
             say="The weather page. Nothing is fetched until you open it or turn on the weather maps. Find a place by name; "
                 "the default is Washington, D.C. Below it, what the National Weather Service knows about the place: its "
                 "coordinates and elevation, the forecast office and grid, the zones and county, the radar, and the weather "
                 "radio with its SAME code."),
        dict(shot=WX, focus=(10, 160, 320, 100), point="now",
             marks=[(18, 196, 150, 30, "temperature", "e"), (18, 226, 294, 24, "the observation", "e")],
             say="Now: the temperature, the sky, and how it feels, from the latest observation at the nearest station, here "
                 "Reagan National Airport. Each value says where it came from."),
        dict(shot=WX, focus=(10, 250, 320, 270), point="and what follows from it",
             marks=[(18, 256, 294, 96, "dew point to pressure", "e"), (18, 352, 294, 160, "cloud base to the metar", "e")],
             say="Then what follows from it: the dew point and its depression, humidity, the wet bulb, wind and gusts, "
                 "Beaufort, the pressure and its three-hour tendency, visibility, the cloud base, mixing ratio, the vapour "
                 "pressure deficit, potential and equivalent potential temperature, air density and density altitude, CAPE, "
                 "the lifted index and C.I.N., stability, the freezing level, the boundary layer, U.V. and air quality, the "
                 "cloud layers, and the raw METAR."),
        dict(shot=WX, focus=(10, 680, 320, 100), point="the sun and the moon",
             marks=[(18, 700, 294, 70, "sun, moon", "e")],
             say="The sun: its elevation and azimuth, declination and the equation of time, sunrise, noon and sunset, the "
                 "civil, nautical and astronomical dawns, and the length of the day. The moon: its phase, illumination and age."),
        dict(shot=WX, focus=(330, 40, 620, 370), point="a week of forecast",
             marks=[(338, 66, 604, 50, "temperature, dew point, feels like", "s"), (338, 120, 604, 50, "precipitation", "s"),
                    (338, 172, 604, 50, "wind and gusts", "s"), (338, 224, 604, 154, "pressure, cloud, cape", "s")],
             say="The forecast, the next seven days, as strips: temperature, dew point and feels like; the chance and amount "
                 "of precipitation; wind and gusts, with their direction; pressure; cloud, low, middle and high; and CAPE. "
                 "The vertical line is now, the time the weather maps read."),
        dict(shot=WX, focus=(330, 410, 215, 370), point="the sounding",
             marks=[(338, 430, 196, 336, "the sounding", "e")],
             say="The sounding: the air above the place, from a thousand hectopascals at the ground up to two hundred and "
                 "fifty. Temperature and dew point by height, the wind, the K index and total totals, lapse rates and shear: "
                 "whether the air is stable, or ready to storm."),
        dict(shot=WX, focus=(545, 410, 410, 370), point="forecast, alerts, discussion",
             marks=[(552, 436, 190, 330, "nws forecast", "e"), (758, 436, 184, 330, "alerts, discussion", "w")],
             say="The forecast in words, from the National Weather Service; alerts, with their codes; and the forecasters' "
                 "own discussion, where they explain what they expect, and why."),
        dict(shot=WX, focus=(960, 680, 310, 100), point="the sources",
             marks=[(968, 688, 294, 80, "each source's state", "w")],
             say="At the bottom right, the sources: the National Weather Service and Open-Meteo, cached and refreshed "
                 "politely, the observation every ten minutes, alerts every two, forecasts every hour, each one's state shown. "
                 "Nothing else is asked for, and no personal data is sent."),
    ]),

    dict(title="weather radio", sub="new in 1.2: noaa weather radio, decoded", segs=[
        dict(shot=WX, focus=(960, 40, 310, 130), point="the nearest transmitters",
             marks=[(968, 68, 294, 90, "transmitters", "w")],
             say="NOAA Weather Radio: the nearest transmitters, through internet relays that volunteers run, each with its "
                 "call sign, frequency, place and distance. Here K H B thirty-six, Manassas, Virginia, is playing."),
        dict(shot=WX, focus=(960, 170, 310, 100), point="what is playing",
             marks=[(968, 184, 294, 48, "the stream", "w")],
             say="What is playing: the stream, its bit rate and sample rate, the buffer, the level, the clock drift and any "
                 "underruns. The audio is decoded here, in the plug-in."),
        dict(shot=WX, focus=(960, 170, 310, 100), point="same, and the 1050 hz tone",
             marks=[(968, 232, 294, 24, "same decoder, alarm tone", "w")],
             say="As it plays, its emergency alerts are decoded: the SAME headers, the bursts of data before a warning, with "
                 "the originator, the event, the counties, how long it lasts and the station; and the ten fifty hertz warning "
                 "tone. Here the decoder is listening: no alarm tone, and no messages so far."),
        dict(shot=WX, focus=(960, 270, 310, 110), point="as the input, or dry",
             marks=[(968, 286, 294, 18, "the network hears: weather radio", "w"), (968, 316, 294, 22, "hear it dry", "w"),
                    (970, 340, 290, 24, "listen, stop, refresh all", "w")],
             say="Like the shortwave, it can be the input: here the network hears the weather radio. Listen starts it, stop "
                 "ends it, refresh all reloads the stations and the data. Hear it dry sends it straight to the output. A voice "
                 "reading the forecast becomes something the network learns from."),
    ]),

    dict(title="weather maps", sub="new in 1.2: weather on any control", segs=[
        dict(shot=WX, focus=(960, 380, 310, 300), point="weather mapping",
             marks=[(968, 408, 160, 24, "weather mapping", "w")],
             say="And the weather can play the instrument. Weather mapping turns it on: live values of the weather move the "
                 "controls, slowly, as the weather does."),
        dict(shot=WX, focus=(960, 380, 310, 300), point="forty-five sources",
             marks=[(968, 510, 180, 14, "source to parameter", "w")],
             say="There are forty-five sources, each scaled from nothing to one: temperature, feels like, dew point, humidity "
                 "and wet bulb; the pressure and its trend; wind, gusts, direction and its east and north parts, Beaufort, and "
                 "the wind aloft; cloud, total, low, middle and high, the cloud base and visibility; the chance and rate of "
                 "rain, and snowfall; CAPE, the lifted index and C.I.N.; the freezing level and boundary layer; U.V., solar "
                 "radiation, sunshine, the sun's height and azimuth, and daylight; the moon; air quality; waves; thunder; "
                 "alerts; and storminess."),
        dict(shot=WX, focus=(960, 380, 310, 300), point="eight slots, a depth each",
             marks=[(968, 508, 172, 154, "eight slots", "w"), (1146, 508, 116, 154, "depth", "w")],
             say="Eight slots, each a source onto a parameter, with a depth from minus one to plus one, which the host can "
                 "automate. Here slot one puts the pressure onto the nebula: the words never touch the nebula, but the "
                 "weather may. Choose them here, or right-click any slider and map live weather there."),
        dict(shot=WX, focus=(960, 380, 310, 300), point="look-ahead, time-lapse",
             marks=[(968, 444, 294, 24, "forecast look-ahead", "w"), (968, 478, 294, 24, "time-lapse", "w")],
             say="Forecast look-ahead reads the forecast up to a week ahead instead of now: play tomorrow's storm today. "
                 "Time-lapse sweeps the next forty-eight hours at so many hours a minute, so a day of weather passes over the "
                 "sound in a few minutes."),
        dict(shot=D2, focus=(961, 40, 310, 280), point="a badge on every mapped control",
             marks=[(986, 115, 28, 14, "wx 3: tilt", "s"), (1003, 235, 28, 14, "wx 1: nebula", "s")],
             say="Every mapped control wears a badge with its slot, and its dot shows where the weather has moved it. In "
                 "neurogrande, the weather drives space as well: that comes at the end."),
    ]),

    dict(title="neural convolution", sub="new in 1.2: a reverb the network writes", segs=[
        dict(shot=Y, focus=(961, 410, 310, 370), point="on the master",
             marks=[(969, 440, 292, 86, "the response", "w")],
             say="On the master, after the synthesis and next to the nebula: a convolution reverb whose impulse response "
                 "nobody recorded. It is not an engine but an effect on everything the layers make, and the network writes "
                 "its response, live, as it trains."),
        dict(shot=Y, focus=(961, 410, 310, 370), point="how it is written",
             marks=[(969, 444, 292, 10, "responses written, length, channels", "w"), (969, 455, 292, 70, "", "w")],
             say="The tail's spectrum is the decoded spectral envelope. Each band decays over the length, the highs sooner, "
                 "less so when the sound is bright, and the latent bends the decay band by band. A voiced sound rings at its "
                 "decoded pitch and harmonics. And six early reflections are placed, and signed, by the latent. The plot is "
                 "the response as written: three so far, two seconds, two channels."),
        dict(shot=Y, focus=(961, 410, 310, 370), point="mix, length, update, pre-delay",
             marks=[(969, 538, 292, 24, "mix", "w"), (969, 576, 292, 24, "impulse length", "w"), (969, 614, 292, 24, "impulse update", "w"),
                    (969, 652, 292, 24, "pre-delay", "w")],
             say="Neural convolution is the mix. Impulse length, from a tenth of a second to four. Impulse update, how often "
                 "a new response is written, from a quarter of a second to twenty; each new one crossfades in, with no clicks. "
                 "And the pre-delay, up to a hundred and fifty milliseconds."),
        dict(shot=Y, focus=(961, 410, 310, 370), point="freeze, write one now, save",
             marks=[(969, 684, 92, 26, "freeze", "n"), (1068, 684, 92, 26, "write one now", "n"), (1167, 684, 92, 26, "save as wav", "n")],
             say="Freeze holds the response you like, while the network keeps learning. Write one now forces a new one at "
                 "once. Save as wav keeps it as a file, for any convolution reverb."),
        dict(shot=Y, focus=(961, 40, 310, 740), point="after the sound, never the words",
             marks=[(968, 238, 294, 60, "nebula", "w"), (969, 420, 292, 300, "neural convolution", "w")],
             say="Underneath, it is a uniformly partitioned convolution in blocks of two hundred and fifty-six samples, up to "
                 "four seconds, stereo from two decorrelated responses; in neurogrande, four channels. Like the nebula, it "
                 "comes after the sound, and the words never move it."),
    ]),

    dict(title="ear tones", sub="new in 1.2: tracking the input's pitch", segs=[
        dict(shot=Y, focus=(327, 290, 308, 340), point="difference tones, in the ear",
             marks=[(335, 434, 140, 12, "what they hear", "e")],
             say="The ear tones engine, after Oneirophone, plays pairs of primary tones whose difference is the pitch: the "
                 "tone you hear is made in your own ear. In one point two it can follow the input's own pitch. The small line "
                 "says what the ear tones hear: here a hundred and eighty-four hertz, F sharp three."),
        dict(shot=Y, focus=(327, 290, 308, 340), point="track input",
             marks=[(432, 449, 193, 20, "pitch source, track input, track + harmonies", "s")],
             say="Ear tones: pitch source follows whatever pitch the synthesis uses. Track input follows the input itself. "
                 "Track and harmonies adds the other two difference tones, a fifth and an octave above."),
        dict(shot=Y, focus=(327, 290, 308, 340), point="the interval",
             marks=[(432, 479, 193, 18, "ear interval", "s")],
             say="The ear tone can sit at an interval from the input: unison, an octave below or above, a fifth, a fourth, "
                 "or a major or minor third. Transpose still applies."),
        dict(shot=Y, focus=(327, 290, 308, 340), point="glide, confidence, hold",
             marks=[(335, 514, 292, 24, "ear glide", "e"), (335, 554, 292, 24, "tracking confidence", "e"),
                    (335, 592, 170, 26, "hold in silence", "e")],
             say="Ear glide sets how fast the primaries follow, from two milliseconds to a second. Tracking confidence is the "
                 "gate: below it, a pitch is not trusted. Hold in silence keeps the last pitch through the gaps, or lets it go."),
        dict(shot=Y, focus=(327, 290, 308, 340), point="how it tracks", marks=[],
             say="Underneath: the YIN pitch detector every ten milliseconds, the confidence gate, octave slips folded back to "
                 "the pitch it holds, and a five-frame median. Tested, it lands within a hundredth of a cent of the pitch it "
                 "tracks."),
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
             marks=[(410, 80, 460, 400, "the field: drag to turn", "e"), (976, 486, 248, 256, "goniometer", "w")],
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
    ]),

    dict(title="room and wander", sub="neurogrande 1.2: the room it hears, wander, weather", segs=[
        dict(shot=SL, focus=(360, 495, 365, 285), point="the input's room, measured",
             marks=[(368, 526, 112, 200, "what it measures", "n"), (486, 526, 60, 200, "measured", "n")],
             say="New in neurogrande one point two: it hears the room. Every ten milliseconds it measures the input's room "
                 "blind, with no test signal: the reverb time, overall, below five hundred hertz and above two kilohertz, "
                 "from free decays; the early decay time; the direct to reverberant ratio and the clarity, from onsets; the "
                 "first reflection, its strength, and how dense the reflections are; how diffuse and rough the tails are; and "
                 "the size of the room."),
        dict(shot=SL, focus=(360, 495, 365, 285), point="the room network",
             marks=[(550, 526, 62, 200, "the network, plus or minus sigma", "n"), (650, 540, 66, 186, "", "n")],
             say="A second network, like the spatial one, learns that room from the latent, as a Gaussian with its own "
                 "uncertainty: the network column, plus or minus sigma. So it learns which sounds came with which rooms. It "
                 "is saved with the brain; older brain files still load."),
        dict(shot=SL, focus=(10, 625, 715, 150), point="learn the room",
             marks=[(18, 650, 324, 22, "learn the room", "e"), (368, 730, 350, 12, "what the renderer uses", "n")],
             say="Learn the room moves neurogrande's own room toward it: the late field gets that reverb time and its treble "
                 "decay, a pre-delay at the first reflection, and a size; the early reflections get that strength. The line "
                 "below shows what the renderer uses now. Asked for rooms of point four, one, and two and a half seconds, the "
                 "late field measures point three nine, point nine three, and two point two three. The room breathes with "
                 "the sound."),
        dict(shot=SL, focus=(10, 625, 715, 150), point="wander: never still",
             marks=[(18, 688, 324, 22, "wander", "e"), (368, 744, 60, 12, "wander now", "s")],
             say="Wander keeps every layer drifting on a smooth random walk. Its strength follows how fast the latent moves, "
                 "with a floor, so the sources are never quite still, even when the sound is."),
        dict(shot=SL, focus=(730, 495, 190, 285), point="spatial snapshots",
             marks=[(742, 528, 170, 46, "wide hall, close and dry", "s"), (742, 742, 168, 28, "capture, recall, delete", "n")],
             say="Spatial snapshots keep only the spatial controls: follow, the spans, orbit, distance, layer spread, the room, "
                 "its reflections and decay, yaw and tilt, learn the room, wander, width and spin. Capture one; recall it, and "
                 "it glides there, and then the network and the wander keep it moving. It never stays truly still."),
        dict(shot=SL, focus=(10, 690, 345, 85), point="weather drives space",
             marks=[(18, 726, 324, 22, "weather drives space", "e")],
             say="Weather drives space makes the live weather a spatial tool. The wind turns the scene, so the sound comes "
                 "from where the wind comes from, and its speed spins it. Gusts stir the sources. Cloud and fog push them "
                 "away and blur them. A rising or falling glass lifts or lowers the scene. Rain makes the room longer and wetter."),
        dict(shot=SL, focus=(10, 40, 345, 600), point="weather and words on the scene",
             marks=[(68, 367, 26, 14, "scene yaw: weather slot 4", "e"), (59, 571, 26, 14, "late field: slot 5", "e"),
                    (18, 140, 324, 32, "a dot: the words", "e")],
             say="And every weather source can be mapped onto any spatial control, like any other: here the scene yaw and the "
                 "late field each have a weather slot. The dots under the scene's sliders are the words: in neurogrande, a "
                 "story moves the whole scene, and the room."),
        dict(shot=SY, focus=(961, 410, 310, 370), point="a four-channel convolution",
             marks=[(969, 444, 292, 10, "4 ch: w y z x", "w"), (969, 455, 292, 70, "", "w")],
             say="And the neural convolution is written in four channels, W, Y, Z and X: a first-order Ambisonic field, a "
                 "diffuse room fed into the scene before decoding, so the reverb surrounds you in every output format."),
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
