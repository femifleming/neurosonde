# Neurosonde: the request log

Every feature request for Neurosonde and Neurogrande, in the order they were made.

Requests are quoted as typed, lightly trimmed of chit-chat ("continue", "how long will this take"). Text in square brackets is added context. The line after each request says what it became. Dates are local time.

## At a glance

- **The instrument:** a neural network that trains on live audio and files, online or offline, and resynthesises sound through 18 engines in four layers that can be stacked, morphed and merged.
- **Words:** typed patch notes, now read like a story from a dream-journal vocabulary, steer almost every parameter. A journal saves and recalls entries.
- **Inputs from outside:** a built-in shortwave radio (KiwiSDR receivers worldwide) and NOAA Weather Radio, with live space-weather and forecast data you can map to parameters. A shortwave engine retunes up to four radios to match the input's spectrum.
- **Performance:** presets with smooth morphing, snapshots, and a timeline that morphs or cuts between them. Snapshot songs can be saved and recalled.
- **Space:** Neurogrande (formerly Neurosonde Space) learns the stereo image and the input's room, then places the sound in Ambisonic, binaural or speaker space, in a room the network keeps reshaping.
- **Look and proof:** an extreme-minimal black-and-white look, a SOM main view and a LAB page that shows the training in scientific detail. It also has gain staging, a limiter, Mac/Windows/Linux builds, a Homebrew cask, manuals and a video manual.

---

## 2026-11-24

1. "Make me a vst and standalone desktop app for my Mac (don't push or publish) that inputs audio files and live audio processing to a neural network that is trained by the tonal and spectral qualities of the incoming signal, the vst then live processes the audio buffer into resyhthesized generative sound based off of the sound. The vst and app share the same memory and the more audio it processes the more the neural network is trained. This in partly inspired by empty set machine learning album - Google Search. I want there to be optioned of synthesis modes for resyhthesizing the neural network based on techniques I've used and apps you have build for me/ my inspirations and thoughts and poetry. I also want there to be a part of the unit where I can type patch notes that also inform the neural processing. I want to be able to feed it files to make processes and have it process live audio. I also am inspired by this app dB - M4L. Make it fully featured. Seperately make a neural processor for midi. Do a deep research on these ideas and topics and present me a robust instrument. I want the aesthetic to be inspired by Eve online current gameplay screens menues and UI. Less so the space vibe, but just the vibe of the current ui for things. Constellations stargates, probing ect. Do visual research and pull from those images. Have the vst reflect real neural network and machine learning theories." [followed by links to the Empty Set album search and the Coalescence Max for Live device]
   → Neurosonde became a VST3, AU and standalone app. It has a hand-written VAE with FiLM conditioning, a latent GRU, an echo state network, a SOM and Hopfield recall. The plug-in and app share one brain file. It started with 11 engines in four layers. Typed patch notes condition the network. There was also a separate Neurosonde MIDI plug-in, and an EVE-inspired interface.

2. "also allow me to combine synthesis engines and moroh between them or merge or stack them."
   → The four engine layers can be stacked, morphed, merged or imprinted.

3. "can you shoe me a quick render image of what it will look like on this computer. show me a file on this computer."
   → Preview renders saved as image files on the computer.

4. "[four EVE Online probe-scanner screenshots] take inspo from these, i want it to look even weirder and more scientific, and more minimal, take inspo also from ryoji ikedas website https://www.ryojiikeda.com/ give me a new rendering"
   → A new, more minimal and more scientific rendering.

5. "[an EVE Online screenshot] i like how the ui for eve online is small and overlayed over some background visual, do that will this"
   → Small panels overlaid on a full-window visual (the map view).

6. "choose a different cleaner font as well."
   → Cleaner UI fonts (today Inter and IBM Plex Mono).

7. "looks good! do deep deep research on eve onlive gameplay visuals and video rendiering and make the more visual elemeltns and background renders where nessacary similar to that. eveyrhing else looks cool, keep building the app/vst"
   → Background renders in the EVE style. These were removed later for the black-and-white look.

8. "give the app a logo in the same way ad the rest of the apps you built with a color anc charachter."
   → An app icon in the house style: one glyph, one colour on one colour.

9. "i want to be able to move the viual around in 3d space as well, if that makes sense for the app. also make an ectremy in depth spatial audio version of this app/vst in the same way that you did the rest, but make the spatialization weucnhiques also informed by the nerual processing network and stereo qualities and soundstage, width sanalizayion and qualities of the input signal."
   → This became Neurosonde Space (now Neurogrande). A spatial network learns the input's stereo image. Output is Ambisonics up to 7th order, binaural or speaker decodes, with reflections and a feedback-delay-network reverb.

10. "make these vsts/apps extremely in depth and high quality, and accurate and scientific to neural network training and machine learning."
    → Added held-out evaluation, active-unit counts, calibrated spatial uncertainty (β-NLL) and written research notes.

11. "do you have new renders for me? and to be clear, youre making the midi processor, neural processot and neural processor/spatializer apps and vsts right?"
    → Confirmed three plug-ins and apps at that point: Neurosonde, Neurosonde Space and Neurosonde MIDI.

## 2026-11-25

12. "its a live audio processing effect not a midi instrument, it wont let me drag it onyo an audio track, also do vigurus testing, also make it avaible to use offline as well as online."
    → Both plug-ins became audio effects. Learning got an online and an offline mode; offline trains over epochs with early stopping and keeps the best weights. Added a host-style test suite, strict auval, and ASan and TSan stress runs.

13. "i dont need midi implementation, its just for processing audio and synthesizing new audio based off of the neural network"
    → MIDI input, keys, attack and release were removed from the effects.

14. "remove" [the separate Neurosonde MIDI plug-in]
    → Neurosonde MIDI was removed: plug-ins, app, source and tests.

## 2026-11-26

15. "make the aesthetic of neurosonde extreme minimal black and white like ryoji ikeda, while keeping the binary visual i like that part, and the network visual, make it visual language but make it clean adn black and white."
    → An extreme-minimal black-and-white restyle with no colour or glow. The binary latent panel and the network diagram were kept.

16. "for neurosonde, for the main screen, lean more into astrology for the visual, keep is also like ryoji ikeda tho, do a mix of both"
    → A black-and-white horoscope on the main screen. It was rejected later the same night (request 22).

17. "make it more 3d oriented instewad of a flat plane, and amke everything on all pages mirror symetrrcial if you can."
    → An armillary sphere, later removed. Mirror symmetry on every page, which is still the layout rule.

18. "have more variation in size for the barcode, and the lines that are zooming around, have them happen in 3d space rather than on one plane."

19. "as im training i want to also be able to see verbose whats happening in the neural network training and how its actually learning and informingt the systhersis. i want the plugin to show me everything that is happening at an extreme depth level and be extremely detailed about it. it needs to function almost scientifically like that, but still have the cool aesthetic is has now. make sure its training a real neural network to process and resynthesize audio."
    → The LAB page. It shows the objective, optimiser, per-layer statistics, the weight matrices, a training log, latent-to-synthesis read-outs and a held-out frame.

20. "for neurosonde, i didnt mean the barcode should move in 3d space, i meant the lines in the schere should move in the sphere, and it seems in neruosonde that i cant click to change the pages."
    → The page tabs became clickable again.

21. "update the neurosonde manual too"
    → Manual updated.

22. "the main screen of neurosonce is a little too buzy, can you make it reflect realistically whats happening instead of the glitchy aesthetic, the binary on the left side is cool but the main scphere ans aestroly stuff doesnt work becuaser it has nothing to do with neural networks, make everything a little more ledgible."
    → The main view became an honest view of the SOM: the 16×16 map with its U-matrix shading and visit counts, patch-note words, input and output latents and their path, plus read-outs. The sphere and astrology were removed; the binary panel stayed.

23. "in neurosnde, change thw way the 4 knobs at the bottom of the main screen look, make them sliders instead."
    → The four knobs on the main screen became sliders.

24. "make sure every feature of neuronde works, update the manual, and make a video manual in the same aesthetic as neurosonde, then push neurosonde to my gthub under a new public repo"
    → Full verification pass. The README doubles as the manual. Added a 13-minute video manual in the Neurosonde look and published a public GitHub repo (AGPL-3.0).

## 2026-11-27

25. "update the video manual for neurosonde and make it also have and audio demo part of the video to show you how it works."
    → The video manual gained an audio demo chapter rendered through the real plug-in.

26. "before you do that, add even more and even more complex synthesis types, then redo the manual and and video manual."
    → Seven new engines: modal, membrane, 4-operator FM, bowed waveguide, scanned, pulsar and swarm. That makes 18.

27. "make sure everyhting works, make sute there is a gainstaging section so i can make sure its not clipping on the output"
    → A GAIN page with per-layer level matching, auto gain and a look-ahead limiter. Output peak and clip read-outs appear on every page.

28. "then test and make sure it works, then make the new manual and video manual, then push to github"
    → Released as Neurosonde 1.1, with a new PDF manual and video manual.

29. "make sure it works on mac windows and linux and hombrew-cask for the repo., test and make sure every feature works."
    → CI builds for macOS, Windows and Linux (Linux adds LV2), plus a Homebrew cask.

30. "when yourr done install altest version on this mac and recmove all old versions."
    → Installed through Homebrew; old copies removed.

31. "dont sacrifise sound quality for windows and linux, if the fft on mac works better, keep it for mac and use a different one for linux and windows."
    → The Mac keeps Apple's Accelerate FFT and matrix maths. Windows and Linux use portable versions, checked against the Mac ones.

32. "can you prove to me that neurosonde is a real neural network being trained?"
    → A proof run with two fresh brains. Error on frames the network never trained on fell from about 70 dB to about 2 dB within 48 seconds of listening, and the weights measurably changed.

33. "make sure all video manuals have the youtube timeline .txt chapeters."
    → The video builder now writes a YouTube chapters file next to the video.

## 2026-11-29

34. "can neurosonde have a built in sdr like this one with all its features as an optional audio input http://websdr.ewi.utwente.nl:8901/ in the style of neurosnde"
    → A built-in shortwave radio as an optional input. It is built on KiwiSDR receivers, because the WebSDR client's licence does not allow reuse.

35. "also the patch notes need to respond to way more words and control way more params based off the word choice. i want to write a story in there and have it change almost every parameter based off the words i day [...] read my dream journal for the word list: [links to the dream journal]"
    → A lexicon of 5,217 words in 529 meaning fields, built from the dream journal's vocabulary. The notes read like a story: the words steer almost every parameter as the text plays.

36. "i also need to be able to save delete, init and recall from the log journal."
    → Journal entries can be saved, deleted, initialised and recalled.

37. "in neurosonde i also want to be able to save and recall presets and morph between presets smoothly"
    → Presets can be saved and recalled, with a smooth A-to-B morph.

38. "and add snapshots and a timeline where i can place snapshots of the plugin on the timeline and euther morph between snaphots when it plays from the timeline or hard cut between timelines."
    → Snapshots and a timeline that either morphs between them or hard-cuts.

39. "also change the name of the spatial audio one to neurogrande and update both plugins, do vigerous testing, update the video manual, and commit anf push."
    → Neurosonde Space was renamed Neurogrande.

40. "make sure this plugin works on mac windows and linux. if there are packages specific to mac, dont change them for the mac version, just find alternatives for the windows and linux."
    → Mac/Windows/Linux builds; Mac-only libraries kept on the Mac, with alternatives on Windows and Linux.

41. "have it be able to connect to differenrt websdr antenna stations if it can http://websdr.org/"
    → A browser of about 820 public KiwiSDR receivers worldwide that play inside the plug-in (searched, sorted, favourites, automatic fallback when one is down), and the websdr.org directory, whose receivers open in the browser (their software's licence does not allow reuse), with the nearest KiwiSDR offered instead.

42. "i want to be able to save and recall presets, save and recall journal entries, save and recall snapshot songs."
    → Snapshot songs can be saved and recalled.

43. "[a screenshot] have the sdr radio part be extremely in depth and show info like this and have the spectagram from the site i linked before"
    → An in-depth radio page with a live spectrogram and the N0NBH solar and band-conditions panel.

44. "have a built in national weather service weather radio as well. as a mappable param, have a bunch of live weather forcast data be able to map to parameters. show the weather data in as extreme technical detail as you can."
    → NOAA Weather Radio as an input, with stations, transmitters and SAME alerts. Live National Weather Service forecast data can be mapped to parameters and is shown in technical detail.

45. "i also want the difference tone synthesis engine to be able to pitch track the input if it doesnt have that feature already. test everyhting and make sure everything works before updating manuals and video manuals etc. then update them after. make sure every single feature works seamlessly."
    → The ear-tones (difference-tone) engine can pitch-track the input.

46. "is there a way the shorteave radio can be a synthesis engine, where it compares the spectral graph of the inoming signal live, to the spectral graph of the shorteave radio and tunes the shorteave radio with little to no latenecy live to match the spectral content of the inccoming signal? if you can do this can you also have a visual of that mode that shows the live comparison of the two spectographs?"
    → A shortwave synthesis engine that retunes the radio live to match the input's spectrum. A view shows both spectrograms side by side.

47. "can it also have an option thats number of voices so there can be up to 4 shorwave radios searching live to resnyhesize the sound, for higher resoultion in the resynthesis, have the neural netwek also influence this synthesis and learning, same as the other engines."
    → Up to four shortwave voices search in parallel. The network influences them like the other engines.

48. "in neurogrande i want the neural network to influnce the position and room size, room reflections, room acoustigcs. i want it to analyze the incoming signal and recreate the room acoustics of the incoming signal by training the network and analyzing the stereo qualities of the incoming signal and position them and the engines in space and changing the size and acostic qualities of the room and spatialization dynamically based off of the incomign signal."
    → A room analyser measures the input's room from the signal: reverb times, clarity, direct-to-reverberant ratio, reflections, diffuseness and size. The network learns it and drives position, room size, reflections and acoustics.

49. "also log all of my requests for the plugins in a pdf and upload that to the github. you can summarize these requests but i like to know exactly ehat features ive asked you to add over this long project."
    → This document.

50. "test and make sure all the spatial audio features work as well. have snapshots for the spatial audio param that i can recall, but after i recall it continue to wanter based off of the neural network, it never stays truely still in space."
    → Spatial snapshots that keep wandering under the network after they are recalled.

51. "real live weather data should also be a mappable spatializationn tool in neurogrande"
    → Weather drives space in neurogrande: the wind turns and spins the scene, gusts stir the sources, cloud and fog push them away, pressure lifts or lowers it, rain makes the room wetter; and every weather source can be mapped onto any spatial control.

52. "when the mac one is done install it and updat the manual and video manuak, delete the old one, and then work on windoes and linux builds last."
    → The order of the release: the Mac build installed, the manual and the video manual remade, older versions removed, then Windows and Linux.

53. "add a convolution and multichannel convolution reverb to the neurosonde apps that live updates the convolution audio file based on the neural network being trained, dont hace it be a synthesis type have is on the master next to the reverb thats there now, nebula. the audio file it uses form the covolution is live generated by the neural network." / "it auto updates but you can also freeze the buffer"
    → The neural convolution reverb on the master next to the nebula: its impulse response is written live by the network as it trains (decoded spectrum, decay per band, pitch rings, early reflections from the latent), updates every few seconds with a crossfade, can be frozen, written on demand or saved as a wav; stereo in neurosonde, first-order ambisonic in neurogrande.

54. "then update, build and test and make sure this works, test and make sure every feature works, update manual and viseo manual, then install latest version on this mac, then remove all old version, then work on windows and linux build and push to github. dont ask me inbetweeen steps, just do the whole thing."
    → Done in that order, without stopping in between.


55. "i dont like the square that shows up over params that are being controlled, make it just a tiny small dot underneath the slider."
    → The mark that shows where a control really plays is now a tiny dot under it (sliders, choices, toggles).

56. "dont have notes effect nebula or the convolution reverb, those are effects that happen afet."
    → The words never move the nebula (or its decay) or the neural convolution.

57. "also test and make sure the weather readio can come thru."
    → A live test: the NOAA Weather Radio relay plays, its audio reaches the plug-in and (dry) the output.

58. "i also want to be able to hear the sdr dry if i want to."
    → *hear it dry*: the radio (shortwave or weather radio) straight to the output at any level, on the radio and weather pages.

59. "neurogrande logo needs to have a charachter from that font that the other apps use, it seems to be a different one than that find, find it and fix that icon as well"
    → The font has no capital N (it drew its missing-glyph box); neurogrande's icon is now the font's r (from grande), pink on navy.

60. "i also want to be able to fullscreen the apps" / "and rezie the vsts etc."
    → Every window resizes (app and plug-ins, in any host) and the layout scales to it; the apps go fullscreen (*full*, F11, ctrl-cmd-f, or the green button); the size is kept with the session.

61. "gain, notes, timeline, corpus and radio parameters on those pages are not effected by the notes modulation by default."
    → By default the words leave the gain, notes, timeline, corpus and radio pages alone; *reach every page* on the notes page lets them in.

62. "when youre done update everything and install the latest version on my compouter and delete the old versions" / "let me know when the mac build is done and i can test it, delete the old version from my mac" / "when youre done completely and evetyhtin is tsted including the radio audio etc, make the manual and video manual and push to github, prioritiy is getting the mac one on here first so i can play with it."
    → The Mac build installed first (old copies removed), then every test including the live radio and weather radio audio, then the manual, the video manual and the push.

63. "i dont think the audio from the radio is going into the synthesis layers and neural network correctly." / "can you test this" / "i was trying to test it woth grains but i coulnt seem to get any audio out of grains"
    → Tested live: with the radio as the input, the network hears it, learns from it and every engine (grains included) sounds from it. The catch was that *listen* only connected the receiver: the network kept hearing the app's input. Now *listen* makes the radio what the network hears, and "the network hears" sits at the top of the radio page.

64. "the match portion of neurosonde matching the radio works really well, but it is super ckicly, and crackly, that i think is not supposed to be there, can you check it?" / "add crossfade to avoid clicks if thats the issue"
    → Measured live (match mode, four receivers, 30 s): the radio itself was clean; the crackle was in the synthesis: each layer's level matching changed its gain in a step every 10 ms. The gain now glides sample by sample (24 clicks in 30 s before, none after), with a test that keeps it so.

65. "then update everything and push" / "and build the new one on my computer, then work on video manual and builds for other things etc" / "open it on this mac when you are done and remove old versions"
    → Rebuilt and installed on this Mac (old copies removed) and opened; every test run again; pushed; the video manual and the Windows / Linux / Mac builds after.

66. "i dont think merge and imprint work, can you check that those are working correctly?" / "make sure stack morph merge and imprint work with all new modes, and that there are no bugs or issues."
    → Found and fixed: both spectral modes were 6 dB too loud; merge at the ends of the morph was a single layer (it now blends every live layer, the morph moving the focus, at the layers' energy); imprint with two layers ignored the morph (it now turns round: 0 the first's envelope on the second, 1 the reverse); imprint blew up where the carrier was quiet (spikes, crackle) and fell silent with one layer. Every engine through all four modes is now a test (47 pairs, 470 renders).

67. "remake the video tutorial, when you zoom in on things its super pizerlated ... it needs to be high res." / "delete the old one when done."
    → The screenshots are drawn at three times the pixels and the video cuts its close-ups from them: every zoom is sharp.

68. "test all features while your at is, epoctacualy radio stuff, cutting out, connections, etc."
    → A live soak test (listening, station changes, a retune storm, match mode with four receivers, the weather radio). It found the radio cutting out when the internet stalled longer than its 0.3 s buffer: the buffer now grows after a dropout and fades out instead of cutting.

69. "should i see all level indicators on when merge is on and morph is in hand mode?" / "i still dont hear merge or inprint working correctly either, i dont hear the combination of the spcetra of all 4 layers"
    → Merge now builds one spectrum from every live layer (a power mean: shared content reinforced, each layer's own kept), the morph only tilting the balance; imprint puts the first layer's envelope on all the others. The layer rows' bars show every layer that takes part. A four-layer test checks all four spectra are in the merge.

70. "on the timeline, i dont see params changing when i create snapshots and add them to the grid, and the grid shoukd be in seconds nopt bars, and i want to be abel for some snapshots to fade and some to cut ... the snapchots shoudl snapchot evey param ... capture and loop a small portion of the audio inout ... when i save the preset or save the song it should save the audio in too ... notes should still mvoe the paramets on top of the morphing params happening from the timeline"
    → The timeline rebuilt: seconds, segments, glide or cut per segment, snapshots of every parameter (91), the knobs visibly following playback, a 4 s loop of the input in every snapshot that becomes the network's input during playback (saved in songs, presets and the session), the words on top as their own layer.

71. "the timeline captures shoudl work like they do on openprocess, take inperation from that."
    → Segments like openprocess's reels: drag to move, right end to stretch, left end to glide (double-click: glide / cut), alt-drag copies, drag away deletes; the host's time is the timeline's time; gaps play the knobs.

72. "remove all au effects, this can just live as vsts, and apps. remove from here and from github."
    → VST3 and the apps only: no Audio Unit is built, packaged, installed or in the cask.

73. "why didnt you catch these things when you tested every feature? test all features a new way so you catch these mistakes." / "read the original manual and all the updated manuals for how things are suppost to work and test them so you know they work correctly."
    → A black-box acceptance suite, written from these requests and every version of the manual, driving the editor and judging the sound, for both plug-ins.

74. "the wagterfall and spectogram in the reveiver window seem to not update or work as well when match mode is on. also ... i also want to ahve the option for it to use am, so that i can get content above 3khz" / "have the option to siwth between a mode thats am, and a mode thats lsb/msb" / "and add the combined mode also as an ootion."
    → The receiver view shows the whole searched band live in match mode, with the voices marked; "radios use": LSB / USB, AM, or both (AM on real carriers, up to 4.5 kHz).

75. "if a radio station takes too long to load or doesnt load, jsut go to the next working one in the list ... i need an indicator to tell me it wont load"
    → A receiver that does not answer, is full, or sends no audio in 8 s is left for the next working one; a banner says what is happening; failed stations are marked in the list.

76. "in all neurosonde apps and vsts, after a while of use the dream section is blank and the processing models dont work." / "and it jusr crashed for some random reason." / "also the gainstaging is weird sometimes, test everything once youve completed the steps." (with the long brief: "Phase 1: Critical stability and reliability ... The network must never silently enter a permanently dead state ... network health display")
    → Found and fixed: the reservoir's RLS overflowed after 20–30 minutes of learning and its NaN stayed in the audio side's states for good; the DC filter and auto gain latched a NaN; the crash was the convolution view drawing the NaN response. Every state is checked and recovered now, the model is never published or saved non-finite, a damaged brain file is set aside. Header health word + health panel. Gain: engine changes no longer jump (per-engine level memory, burst catch). HealthCheck (40 minutes) and GainCheck.

77. "Master Drift ... slowly changes the parameters throughout the system" / "The network currently seems to run too quickly. Add a prominent speed slider to the HUD ... extremely slow evolution through fast network activity ... Separate the controls"
    → master drift (amount, period 3 s to 4 h, random walk / brownian / correlated, direction, freeze, seed, right-click exclusion) and network speed / dream speed (×0.001 to ×4) in the hud; learning speed is plasticity.

78. "/Users/femishonugafleming/Documents/Roads_Curtis_Microsound.pdf read this for insperation for the granular features and models in neurosonde, and maybe make a new microsound model for processing as well as the others on the list i provied. test and make sure youre new implementations work when complete." (the list: Kelly-Lochbaum, reed, flute, improved bowed, resonator / comb bank, Lorenz, Chua, other chaotic, PSOLA, NMF, Reverse Quell)
    → 15 engines: fof, glissons, trainlets, grainlets and wavesets from the book; tract, reed, flute, resonators, a new bowed string; lorenz, chua, rossler; psola, dictionary (NMF); reverse quell (Quell's own detection, null-tested against Quell). Grouped engine menu; the words reach them; EngineCheck covers all 34.

## 2026-12-03

79. "Brain architectures: Add small, medium, and large brain configurations. Display expected CPU and memory requirements. Allow the user to understand the trade-offs between complexity, responsiveness, and learning capacity. Preserve existing brain compatibility."
    → Three sizes of the same brain (small / medium / large: the VAE's widths, the dreaming GRU, the reservoir, the spatial and room networks); medium is exactly the 1.3 network and file. The choice sits at the foot of the network page's learning column, next to a table measured by BrainBench (parameters, memory, training step, trainer CPU, inference per hop, held-out error after 30 s / 2 min / 10 min of the same material) and the live numbers for the size in use. Each size keeps its own brain file and memories; switching asks first, saves the current brain, loads or starts the other, and every instance and process on the brain folder follows; the audio never waits for it. ArchCheck covers it, including a brain file written by 1.3 loading, computing what 1.3 computed and writing back byte for byte.

80. (phase 3, item 3) "Decoded text into sound: allow external text to influence the sound generation process. Sources should include: SAME headers, NWS forecast discussions, RSS feeds, text files, journal entries, speech-to-text, decoded CW, FT8, RTTY. Investigate how these sources can condition the existing patch-note and latent systems. Do not invent radio decoding functionality if it does not exist. Integrate available decoded data through clearly defined interfaces."
    → The notes page's sources view: text files, RSS / Atom feeds, the NWS forecast discussion, SAME headers (from the weather radio's decoder), journal entries, speech (a local command you set, e.g. whisper.cpp; nothing built in, nothing in the cloud) and a decoded-text inbox: neurosonde has no CW / FT8 / RTTY decoder, so a folder that WSJT-X, fldigi or any decoder writes into is the interface. Every source feeds "the wire", read by the same word engine as the notes as a second layer under them (an influence and a rate per source, read along or whole); optionally it conditions the network too (the FiLM vector and the star names). Nothing runs on the audio thread.

81. (phase 3, item 7) "Personal lexicon: allow my journal entries to influence the system's understanding of language. Journal entries should be associated with recordings and sounds. Use these relationships to adapt the existing word vectors and lexicon axes toward my own vocabulary. Include: reset to default vocabulary; compare learned and original vocabulary; inspect word relationships; visualize how meanings change; export and import personalized lexicons."
    → Journal entries keep the sound they were written with (the measured axes, the engines heard, a 4 s recording of the input). Each word moves toward its sounds by a bounded rule (at most half way, 0.5 per axis, only on measured axes), kept apart from the built-in lexicon; the lexicon view has reset, export / import, learned vs built-in per word, nearest words before and after, and a map of how meanings moved.

82. (phase 3, item 8) "Describe mode: implement a reverse version of the existing notes system. Instead of describing a sound to the network, have the network describe its current sound state. Display: closest lexicon words; active semantic axes; latent dimensions; relevant SOM locations; confidence or similarity; changes in descriptions over time. Treat these descriptions as approximate interpretations, not objective explanations of sound."
    → The describe view: the 13 axes the sound can be measured on (the rest not guessed), the closest words with their cosine similarity, the latent dimensions that stand out, the map node with the words written there, a confidence, and three minutes of how the description changed, labelled an approximate interpretation.


83. "Match mode: Improve the Match mode interaction and make its behavior understandable. Inspect its current logic before modifying it." / "Receiver page waterfall: The receiver page waterfall needs to communicate information more clearly. Rework its visualization so that: frequency and time are understandable; signal strength is legible; color mapping communicates meaningful differences; zoom and scaling are intuitive; frequency selection is clear; the waterfall scrolls consistently; performance remains smooth; the visualization reflects actual received signal data. Do not change underlying receiver functionality unnecessarily."
    → The match view says what match mode is doing and why, each voice's score of staying against the best place and the rule that holds or moves it, the target against the stretch it plays, the best places, the score over the band per sideband, and a retune log; "jump threshold" is now "lowest score to move". Two matching fixes, each measured: "both" matches only as wide as the target has content (it found the input's own stretch on 5 of 16 test bands, now all), and a voice's place is scored where it is (voices no longer leave places they could not see). The waterfall: kHz scale with the passband, seconds-ago axis, a dB legend on an even lightness scale (auto levels, 10 dB steps), rows drawn as they arrive, dot grid where nothing was received, zoom and pan about the pointer, a readout of frequency, level and age, click-to-tune shown before you click.


84. Phase 3.6 "Slow dreamer: the existing GRU predicts short-term latent evolution. Add a slower recurrent system that models phrase-level and longer-term structure. It should: summarize latent activity over longer intervals; predict transitions over bars and phrases; synchronize with the host clock when available; operate independently of incoming audio; influence the existing dreamer."
    → The slow dreamer: a GRU over one summary a beat (mean latent, spread, map position, loudness), told where the next beat falls in the bar, the 4-bar phrase and the 4-phrase form; the host's beats while it plays, its own free tempo otherwise; trained on the trainer thread from what each instance hears (re-encoded as the encoder learns, every 10th window held out); its prediction is a slowly moving target for the fast dreamer (slow dreamer = how strongly it leads) and its predicted spread scales the dream's temperature. Saved as an optional trailer in brain.nsb. Measured against "repeat the last beat" in SlowCheck.

85. Phase 4.2 "Autonomous sonic ecology: add a mode in which Neurosonde can operate without incoming audio ... learned material; its current latent state; the GRU dreamer; the slower dreamer; SOM paths; Hopfield memories; user-created routes. Provide a balance between learned material, imagined material, and live input. Allow the instrument to continue evolving for extended periods."
    → autonomous + the balance bar (learned | imagined | live) in the dream panel: remembered moments by Hopfield recall (or the map's learned regions) reached by walking the map, or your route; the dreamers led by the slow dreamer; the input when there is one. New destinations by phrase, slow moods, stall and silence guards, strikes on the beats, a loudness floor, the corpus kept through silence. SlowCheck runs it an hour with no input.

86. "i liked the way the receirver and match page looked before, i liked the waterfall on both being bigger"
    → The receiver and match pages as they were in 1.2, with their larger waterfalls; the matching fixes underneath (the both-sideband band, the score of staying) stay, and the threshold reads "lowest score to move".

87. "in all neurosnde apps and vsts, after a while of use ... the processing mdoels dont work" (found in the final testing)
    → After an engine that burst, the level matcher's held peak capped the next engines on that layer up to 50 dB down for seconds (harmonic and partials near silent): each engine's peaks are now its own; GainCheck reproduces it.
