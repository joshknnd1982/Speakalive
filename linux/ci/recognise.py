"""A speech recognizer writes down what is in the files of sound.py: recognise.py FOLDER (needs faster-whisper)"""
import difflib
import json
import os
import re
import sys
import wave

import numpy as np
from faster_whisper import WhisperModel

folder, bad = sys.argv[1], 0
model = WhisperModel("small.en", device="cpu", compute_type="int8")


def plain(text):
    text = re.sub(r"\b(10|[1-9])\b", lambda n: "one two three four five six seven eight nine ten".split()[int(n[0]) - 1], text)
    return re.sub(r"[^a-z ]", "", text.lower())


for name, said in json.load(open(os.path.join(folder, "said.json"))).items():
    with wave.open(os.path.join(folder, name)) as f:
        rate, x = f.getframerate(), np.frombuffer(f.readframes(f.getnframes()), np.int16).astype(np.float32) / 32768
    x = np.pad(x, int(rate * 0.4))
    x = np.interp(np.arange(0, len(x), rate / 16000), np.arange(len(x)), x).astype(np.float32)
    parts = list(model.transcribe(x, language="en", beam_size=5, word_timestamps=name.endswith("-words.wav"))[0])
    heard = " ".join(s.text.strip() for s in parts)
    share = 100 * difflib.SequenceMatcher(None, plain(said), plain(heard), autojunk=False).ratio()
    bad += share < 75
    print("%s %-28s %3.0f percent: %s" % ("ok     " if share >= 75 else "PROBLEM", name, share, heard), flush=True)
    if name.endswith("-words.wav"):                        # beside the times of the marks in the log of sound.py; the sound begins after 0.6 s
        print("        ", [(w.word.strip(), round(w.start - 0.6, 2), round(w.end - 0.6, 2)) for s in parts for w in s.words or []], "of %.2f s" % (len(x) / 16000 - 1.2))
print(f"{bad} problems" if bad else "all passed")
sys.exit(1 if bad else 0)
