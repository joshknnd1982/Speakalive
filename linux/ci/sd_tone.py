#!/usr/bin/env python3
"""A Speech Dispatcher module whose voice is a row of tones: each word has a tone of its own, 20 hertz higher than the one before.

    sd_tone.py CONFIG      CONFIG has the lines  log PATH,  voice NAME LANGUAGE VARIANT  (with tabs) and, if wanted:
                           own            it refuses to hand over its sound, and only takes the time that playing would take
                           pace NUMBER    it needs so many milliseconds for a word (otherwise it is as quick as it can be)
                           broken         it does not start
                           refuse WORD    it cannot say a text with this word

So a recording tells which words were heard, in which order, and whether one was lost or came twice. Everything it is told is written into the log
as lines of JSON, with the time, and with the settings file it was started with."""
import array
import html
import json
import math
import re
import select
import sys
import time

RATE, WORD_MS, FIRST_HZ, STEP_HZ = 16000, 200, 300, 20


def tone(number: int) -> bytes:
    """150 ms of a tone and 50 ms of silence."""
    hertz, loud = FIRST_HZ + STEP_HZ * (number % 100), RATE * 150 // 1000
    pcm = array.array("h", (int(9000 * math.sin(2 * math.pi * hertz * i / RATE) * min(1, i / 80, (loud - i) / 80)) for i in range(loud)))
    pcm.extend([0] * (RATE * WORD_MS // 1000 - loud))
    return pcm.tobytes()


class Module:
    def __init__(self, config: str):
        self.config, self.voices, self.log, self.own, self.pace, self.broken, self.refuse = config, [], None, False, 0, False, None
        for line in open(config, encoding="utf-8"):
            key, _, value = line.strip().partition(" ")
            if key == "voice":
                self.voices.append(value)
            elif key == "log":
                self.log = open(value, "a", encoding="utf-8", buffering=1)
            elif key == "own":
                self.own = True
            elif key == "pace":
                self.pace = float(value) / 1000
            elif key == "broken":
                self.broken = True
            elif key == "refuse":
                self.refuse = value
        self.pending, self.settings, self.tones = b"", {}, {}

    def write(self, event: str, **more) -> None:
        self.log.write(json.dumps({"t": time.monotonic(), "event": event, **more}) + "\n")

    @staticmethod
    def send(data) -> None:
        sys.stdout.buffer.write(data if isinstance(data, bytes) else data.encode())
        sys.stdout.buffer.flush()

    def line(self, wait=None):
        """The next line, or None when the time is over."""
        while b"\n" not in self.pending:
            if not select.select([sys.stdin.buffer.raw], [], [], wait)[0]:
                return None
            data = sys.stdin.buffer.raw.read(65536)
            if not data:
                self.write("closed")
                sys.exit(0)
            self.pending += data
        first, self.pending = self.pending.split(b"\n", 1)
        return first.decode("utf-8", "replace")

    def block(self) -> list:
        lines = []
        while (line := self.line()) != ".":
            lines.append(line[1:] if line.startswith("..") else line)
        return lines

    def wait(self, seconds: float) -> bool:
        """False: it was told to stop."""
        until = time.monotonic() + seconds
        while True:
            line = self.line(max(0, until - time.monotonic()))
            if line is None:
                return True
            if line in ("STOP", "PAUSE"):
                return False

    def sound(self, number: int) -> None:
        if number not in self.tones:
            data = tone(number)
            self.tones[number] = (f"705-bits=16\n705-num_channels=1\n705-sample_rate={RATE}\n705-num_samples={len(data) // 2}\n705-big_endian=0\n705-AUDIO".encode() +
                                  b"\0" + re.sub(rb"[\n\x7d]", lambda m: b"\x7d" + bytes([m[0][0] ^ 0x20]), data) + b"\n705 AUDIO\n")
        self.send(self.tones[number])

    def speak(self) -> None:
        self.send("202 OK RECEIVING MESSAGE\n")
        text = "\n".join(self.block())
        said = html.unescape(re.sub(r"<[^>]*>", " ", text))
        options = [line.strip() for line in open(self.config, encoding="utf-8") if line.startswith(("EmbeddedCommands", "VoiceTags", "EmbeddedTags"))]
        self.write("speak", text=text, said=" ".join(said.split()), settings=dict(self.settings), options=options)
        if not said.strip() or (self.refuse and self.refuse in said):
            self.send("301 ERROR CANT SPEAK\n")
            return
        self.send("200 OK SPEAKING\n701 BEGIN\n")
        number = 0
        for part in re.findall(r"<[^>]*>|[^<\s]+", text):
            if part.startswith("<"):
                if name := re.match(r'<mark name="([^"]*)"', part):
                    self.send(f"700-{name[1]}\n700 INDEX MARK\n")
                continue
            if not self.own:
                self.sound(number)
            number += 1
            if not self.wait(WORD_MS / 1000 if self.own else self.pace):
                self.write("stop", words=number)
                self.send("703 STOP\n")
                return
        self.write("end", words=number)
        self.send("702 END\n")

    def run(self) -> None:
        self.write("start", config=self.config)
        while True:
            line = self.line()
            if line == "INIT":
                self.send("399-broken\n399 ERR CANT INIT MODULE\n" if self.broken else "299-ready\n299 OK LOADED SUCCESSFULLY\n")
            elif line == "SPEAK":
                self.speak()
            elif line == "SET":
                self.send("203 OK RECEIVING SETTINGS\n")
                self.settings.update(item.partition("=")[::2] for item in self.block())
                self.send("203 OK SETTINGS RECEIVED\n")
            elif line == "AUDIO":
                self.send("207 OK RECEIVING AUDIO SETTINGS\n")
                asked = "audio_output_method=server" in self.block()
                self.write("audio", server=asked)
                self.send("300-refused\n300 UNKNOWN ERROR\n" if self.own and asked else "203 OK AUDIO INITIALIZED\n")
            elif line == "LOGLEVEL":
                self.send("207 OK RECEIVING LOGLEVEL SETTINGS\n")
                self.block()
                self.send("203 OK LOGLEVEL SET\n")
            elif line.startswith("LIST VOICES"):
                self.send("".join(f"200-{voice}\n" for voice in self.voices) + "200 OK VOICE LIST SENT\n")
            elif line in ("STOP", "PAUSE"):
                pass
            elif line == "QUIT":
                self.write("quit")
                self.send("210 OK QUIT\n")
                return
            else:
                self.send("300 ERR UNKNOWN COMMAND\n")


if __name__ == "__main__":
    Module(sys.argv[1]).run()
