"""The Neurosonde 1.3 video: what is new (the introductory manual is chapters.py; this one does not repeat it).
Same format as chapters.py: each chapter is a title card and segments; a segment is one spoken paragraph with the
screenshot the camera looks at (from NeuroTest --shots), a focus box and hairline callouts in screenshot pixels
(1280 x 800), the short point lit in the chapter list, and the narration (spelled for the ear: Kokoro reads it as
written). Demo segments play renders made through the installed plug-in (render_demos.py --v13).
  NS_VIDEO_CHAPTERS=chapters13 NS_VIDEO_DEMOS=demos13 python3 tools/video/build_video.py \
      --out ~/Desktop/Neurosonde-1.3-Whats-New.mp4
"""
S = "page0"            # constellation (hud, dream panel)
N = "page1"            # network (learning gates, brain sizes)
Y = "page2"            # synthesis
P = "page3"            # notes
PD = "page3-describe"  # notes: describe
PS = "page3-sources"   # notes: text sources
PL = "page3-lexicon"   # notes: personal lexicon
G = "page7"            # gain
RX = "radio-receiver"  # radio: the receiver (NeuroTest --radio-shots, a fake receiver on localhost)
MT = "radio-match"     # radio: match mode
H = "live-health"      # the health panel open
A = "live-autonomous"  # autonomous mode on, the map's markers
NL = "live-page1-large"  # the network page with the large brain

MAP = (440, 106, 400, 400)       # the 16 x 16 SOM grid
HUD = (310, 588, 660, 182)       # the hud under it
DREAM = (14, 392, 262, 380)      # the dream panel
LEARN = (1004, 392, 262, 380)    # the learning panel

CHAPTERS = [
    dict(title="neurosonde 1.3", sub="what is new: a network that never goes dead, fifteen engines, and more", segs=[
        dict(shot=S, focus=None, point="what this video covers", marks=[],
             say="This is Neurosonde one point three. The first video introduced the instrument; this one only covers what "
                 "is new. A network that can no longer go dead, steadier levels, new ways to steer and slow it down, fifteen "
                 "new synthesis engines, five of them from Curtis Roads' book Microsound, and an instrument that can play on its own."),
    ]),
    dict(title="the network never goes dead", sub="what killed it, what keeps it alive, and the health panel", segs=[
        dict(shot=S, focus=MAP, point="what went wrong", marks=[MAP + ("the map, and the dream beside it", "n")],
             say="In one point two, after twenty or thirty minutes of listening, the network could go dark: black cells in the "
                 "dream panel, and silence. The cause was the echo state reservoir. Its learning rule divides a matrix by a "
                 "number just below one, every frame, and on a held note that matrix grows until it overflows. One bad number "
                 "then stayed in the dreamer's memory for good."),
        dict(shot=S, focus=(500, 770, 280, 30), point="the health word", marks=[(560, 782, 160, 14, "network ok", "n")],
             say="Now the learning is bounded, every state the dreamer carries is checked each step and reset only where it "
                 "fails, a broken model is never sent to the audio or saved, and a damaged brain file is set aside, never "
                 "overwritten. In the middle of the footer, on every page, the network's health: a filled square when all is well."),
        dict(shot=H, focus=(190, 124, 900, 560), point="the health panel",
             marks=[(198, 230, 430, 160, "training and the model", "e"), (650, 230, 430, 160, "inference, load, memory", "w")],
             say="Click it for the health panel. On the left, the training: steps, the last step and how long it took, frames "
                 "seen and learned, the last update sent to the audio, the last save, and whether every weight is a real number. "
                 "On the right, this instance: whether it is running, the audio thread's load, memory, and anything refused."),
        dict(shot=H, focus=(190, 520, 900, 160), point="every recovery, named", marks=[],
             say="At the bottom, every recovery by kind, and the last failures from the training log. Each recovery resets only "
                 "the part that failed, so the rest of what it learned is kept. The panel tells you what to do about each state."),
    ]),
    dict(title="gain staging", sub="no more jumps when an engine changes", segs=[
        dict(shot=G, focus=None, point="what was weird", marks=[],
             say="The levels were sometimes strange. Measured, switching a layer's engine kept the old engine's level "
                 "correction, and a quiet engine's boost landed on a loud one: a jump of more than thirty decibels. Struck "
                 "engines, like modal and membrane, had a boost built up on their silence that let the next strike out too loud."),
        dict(shot=G, focus=None, point="what it does now", marks=[],
             say="Now each layer remembers its correction per engine, a new engine starts cautiously and is measured quickly, "
                 "a boost never lifts a layer's peaks too far, and a burst is taken back within two milliseconds. A test plays "
                 "every engine change in a row and checks for bursts."),
    ]),
    dict(title="speed and master drift", sub="slowing the network down, and letting it wander", segs=[
        dict(shot=S, focus=HUD, point="the new hud", marks=[(330, 618, 200, 36, "network speed", "n"), (548, 656, 200, 36, "master drift", "n")],
             say="The hud is now three by four. In the middle column, network speed: how fast the latent itself moves, from "
                 "four times as fast down to a thousandth, almost geological. Below the left column, dream speed: how often the "
                 "dreamer takes a step, from four times every ten milliseconds down to once every ten seconds. Learning speed "
                 "is still plasticity, and the audio rate never changes."),
        dict(shot=S, focus=HUD, point="master drift", marks=[(548, 656, 200, 36, "amount", "n"), (548, 696, 200, 36, "period", "s")],
             say="Master drift makes the whole instrument wander on its own. The amount, a period from three seconds to four "
                 "hours, a random walk, a Brownian walk that is pulled home, or correlated walks that move controls together, "
                 "a direction, a freeze, and a seed that makes it repeat. It only moves the musical controls, never the gain or "
                 "the mix. Right-click any control to keep it out of the drift."),
    ]),
    dict(title="learning gates and brain sizes", sub="what it learns from, and how big a brain", segs=[
        dict(shot=N, focus=(10, 300, 300, 170), point="learning gates", marks=[(18, 318, 284, 40, "voiced above", "e"), (18, 360, 284, 40, "moving above", "e")],
             say="On the network page, under listen above, new learning gates keep silence, bleed and room tone out of the brain: "
                 "learn only when the sound is voiced enough, only when it is moving, only near onsets or never near them, and "
                 "a learn gate you can automate from the host. The header says why it is not learning, when it is not."),
        dict(shot=N, focus=(10, 530, 300, 260), point="small, medium, large", marks=[(14, 552, 290, 140, "measured on this machine", "e")],
             say="Below them, the brain's size: small, medium or large. Medium is exactly the network you had, and your brain "
                 "file loads and saves byte for byte. Each size keeps its own brain file, so nothing is lost when you switch. The "
                 "table shows what each costs and how fast it learns, measured: the large brain learns faster and further, at "
                 "about three and a half times the cost on the audio thread."),
        dict(shot=NL, focus=(320, 40, 640, 580), point="the diagram follows the size", marks=[],
             say="The network diagram draws the brain's own widths, so a large brain looks larger."),
    ]),
    dict(title="the words, both ways", sub="text sources, describe, and your own lexicon", segs=[
        dict(shot=PS, focus=(320, 40, 640, 720), point="text sources",
             marks=[(560, 44, 160, 14, "notes, describe, sources, lexicon", "s")],
             say="The notes page has four views now. Sources: text from outside, read into the words as a second layer under "
                 "your notes. Text files, R.S.S. feeds, the National Weather Service forecast discussion, emergency alert "
                 "headers from the weather radio, your journal, and speech, through a local recogniser you choose. There is an "
                 "inbox for decoded Morse, F.T. eight and teletype text from another program: Neurosonde does not decode them itself."),
        dict(shot=PD, focus=(320, 40, 640, 720), point="describe", marks=[],
             say="Describe turns the notes around: the network describes the sound it is making. The closest words, the axes "
                 "it can actually measure, the latent dimensions that stand out, the map node and its words, with a confidence, "
                 "and how the description changes over time. It is an approximate interpretation, not an objective account."),
        dict(shot=PL, focus=(320, 40, 640, 720), point="your lexicon", marks=[],
             say="Lexicon: your journal teaches the words. Entries now keep the sound they were written with, and each word you "
                 "use moves a bounded step toward the sounds you used it for. The built-in lexicon is never changed; you can "
                 "compare, see how meanings moved, export, import, or reset."),
    ]),
    dict(title="the receiver's match mode", sub="two fixes underneath; the pages as they were", segs=[
        dict(shot=RX, focus=(310, 70, 660, 650), point="the receiver, as it was",
             marks=[(318, 150, 644, 90, "spectrum", "n"), (318, 240, 644, 450, "waterfall", "s")],
             say="The receiver keeps its big waterfall. A new view was tried, with more scales around it, and taken back: "
                 "the waterfall is the point of the page, and it is as large as before."),
        dict(shot=MT, focus=(10, 70, 960, 700), point="what match mode fixed",
             marks=[(18, 120, 336, 520, "what it searches for", "n"), (365, 120, 336, 520, "what the radios make", "n")],
             say="Match mode had two real flaws, now fixed. In both-sideband mode it judged the input over a wider band than "
                 "the input had, so quiet places won; it now matches only as wide as the input reaches, and finds the right "
                 "stretch in sixteen random bands out of sixteen, where it found five before. And a voice now measures the place "
                 "it is already on before it moves. The slider that sets how good a place must be now says what it is: "
                 "lowest score to move."),
    ]),
    dict(title="the slow dreamer and the autonomous mode", sub="phrase-level structure, and an instrument that plays itself", segs=[
        dict(shot=S, focus=DREAM, point="the slow dreamer", marks=[(18, 478, 254, 30, "slow dreamer, free tempo", "e")],
             say="The G.R.U. dreams ten milliseconds ahead. The slow dreamer dreams in beats, bars and phrases: once a beat it "
                 "summarises where the sound has been, learns how phrases move, and leads the fast dreamer toward where the "
                 "next one goes. It follows the host's tempo when the host plays, or its own free tempo when it does not."),
        dict(shot=A, focus=MAP, point="autonomous", marks=[MAP + ("next region, heading", "n")],
             say="Autonomous mode plays with no input at all. It balances three sources: what it learned, remembered moments "
                 "recalled and walked to across the map; what it imagines, the dreamers led by the slow one; and live input, when "
                 "there is any. It picks a new destination every phrase or two, away from where it has just been. In an hour of "
                 "silence it visited more than two hundred of the two hundred and fifty six nodes, and never went quiet."),
        dict(shot=A, focus=DREAM, point="the balance", marks=[(18, 512, 254, 30, "learned, imagined, live", "e")],
             say="The balance bar sets the shares: learned solid, imagined hatched, live hollow, with dots for the shares "
                 "actually in effect. The learning panel shows the clock, the beat, the bar and the phrase, and where it is heading."),
    ]),
    dict(title="fifteen new engines", sub="each played alone, through the real plug-in", kind="demo", segs=[
        dict(demo="21", play=["out"], point="fof",
             say="From Roads' Microsound, F.O.F.: formant particles. The formants are read off the decoded spectrum, and one "
                 "grain per formant is launched every period of the pitch."),
        dict(demo="22", play=["out"], point="fof, into pops",
             say="Turn its character up and the particle rate falls from the pitch toward three per second, until the tone "
                 "becomes rhythmic pops."),
        dict(demo="23", play=["out"], point="glissons",
             say="Glissons: a cloud in which every grain is a glissando. Onsets give short chirps, held notes give longer "
                 "tweets and cascades, pulled toward the pitch."),
        dict(demo="24", play=["out"], point="trainlets",
             say="Trainlets: short trains of band-limited impulses, their harmonics fitted to the decoded spectrum, with a formant."),
        dict(demo="25", play=["out"], point="grainlets",
             say="Grainlets: grains whose length is counted in cycles of their own frequency, with the latent linking their "
                 "length, level, position and depth."),
        dict(demo="26", play=["out"], point="wavesets",
             say="Wavesets: Trevor Wishart's waveset distortions of the live input. The input is cut at its zero crossings "
                 "and replayed repeated, reversed, left out or rebuilt with the network's own timbre."),
        dict(demo="27", play=["out"], point="tract",
             say="Physical models. A Kelly Lockbaum vocal tract: forty four tube sections, shaped to the decoded formants."),
        dict(demo="28", play=["out"], point="reed", say="A single-reed bore, like a clarinet."),
        dict(demo="29", play=["out"], point="flute", say="An air jet and a bore: a flute that overblows at high character."),
        dict(demo="30", play=["out"], point="resonators",
             say="A bank of thirty two resonators on the harmonic series, rung by the decoded noise."),
        dict(demo="31", play=["out"], point="lorenz", say="Chaos. The Lorenz attractor, at audio rate, its loops turning near the pitch."),
        dict(demo="32", play=["out"], point="chua", say="Chwah's circuit: the double scroll."),
        dict(demo="33", play=["out"], point="rossler", say="Rossler's spiral: chaotic, and still in tune."),
        dict(demo="34", play=["out"], point="psola",
             say="Pee-sola: the input's own periods, laid down at the decoded pitch, keeping its formants."),
        dict(demo="35", play=["out"], point="dictionary",
             say="Dictionary: twelve spectral atoms the instrument learns as it listens, each playing as its own drifting voice."),
        dict(demo="36", play=["out"], point="reverse quell",
             say="Reverse Quell: everything Quell would take out of the input, and only that, with the network choosing which "
                 "resonances are taken."),
        dict(demo="37", play=["out"], point="autonomous",
             say="And the autonomous mode, with no input at all: the instrument playing what it learned and what it imagines."),
    ]),
    dict(title="grains, pulsar and bowed, rebuilt", sub="the same engines, deeper", segs=[
        dict(shot=Y, focus=None, point="in their own slots", marks=[],
             say="Three engines were rebuilt in their own slots, so your sessions still play them. Grains now follows Roads' "
                 "rules for density and grain length, chooses a grain envelope for each grain, and no longer allocates memory "
                 "on the audio thread. Pulsar has three formants and masks pulses only on rough sound, so it stays in tune from "
                 "twenty five hertz to three and a half kilohertz. The bowed string is a new physical model, closer in tune."),
        dict(shot=S, focus=(10, 36, 270, 350), point="the engine menu", marks=[(18, 60, 252, 60, "click a layer's name", "e")],
             say="Click a layer's engine to choose: thirty four engines, grouped by family. Your patch notes reach the new "
                 "ones too: chaos leans toward Lorenz and Chwah, a spiral toward Rossler, crackle toward wavesets, birds toward "
                 "glissons. That is Neurosonde one point three."),
    ]),
]
