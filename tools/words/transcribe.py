#!/usr/bin/env python3
"""Local speech to text for neurosonde's "speech" source (1.3): prints the words of a WAV file, nothing else.

Neurosonde has no speech recogniser of its own and sends nothing to the cloud. Its speech source records the last
seconds of the input (16 kHz mono WAV), runs a command you set, and reads what the command prints. This script is one
such command; it uses whichever local Whisper you already have, in this order:

  * mlx-audio (Apple silicon):   pip install mlx-audio          model: mlx-community/whisper-large-v3-turbo
  * faster-whisper:              pip install faster-whisper     model: small
  * openai-whisper:              pip install openai-whisper     model: small

Set it in neurosonde (notes page -> sources -> speech -> set...) as, for example:

    /path/to/python3 /path/to/neurosonde/tools/words/transcribe.py {wav}

or skip Python and use whisper.cpp directly:

    whisper-cli -m /path/to/ggml-base.en.bin -nt -np -f {wav}

Options: --model NAME (the backend's model), --language CODE (default: detect).
"""
import argparse
import os
import sys


def transcribe_mlx(path, model, language):
    from mlx_audio.stt.utils import load_model
    m = load_model(model or "mlx-community/whisper-large-v3-turbo")
    kw = {"language": language} if language else {}
    return m.generate(path, **kw).text


def transcribe_faster(path, model, language):
    from faster_whisper import WhisperModel
    m = WhisperModel(model or "small", device="auto")
    segments, _ = m.transcribe(path, language=language)
    return " ".join(s.text.strip() for s in segments)


def transcribe_openai(path, model, language):
    import whisper
    m = whisper.load_model(model or "small")
    return m.transcribe(path, language=language)["text"]


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("wav")
    ap.add_argument("--model", default=None)
    ap.add_argument("--language", default=None)
    a = ap.parse_args()
    if not os.path.isfile(a.wav):
        print("no such file: " + a.wav, file=sys.stderr)
        return 2
    errors = []
    for fn in (transcribe_mlx, transcribe_faster, transcribe_openai):
        try:
            text = fn(a.wav, a.model, a.language)
            print(" ".join((text or "").split()))
            return 0
        except ImportError as e:
            errors.append(str(e))
        except Exception as e:  # a backend that is there but failed: say why, try the next
            errors.append(fn.__name__ + ": " + str(e))
    print("no local speech-to-text found (install mlx-audio, faster-whisper or openai-whisper, or use whisper.cpp): "
          + "; ".join(errors), file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())
