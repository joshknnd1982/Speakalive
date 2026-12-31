"""The installed program with real engines: how quickly a text is heard after F5, how quickly it is silent after F7, that a pause loses nothing, and
files whose sound is right.

    sound.py PROGRAM OUTFOLDER [SERVER...]    with SPEECHD and those of OPENEVV, RHVOICE, KEYNOTE, KLATTARA, RELOQ and ORPHEUS that are wanted:
                                              the folders of the packages with their modules

OUTFOLDER gets the files, and what is said in them, for the speech recognizer (recognise.py). Times are taken from the press of the key until the sound
comes out of the sound server, so they hold everything: the key, the program, the engine and the server."""
import json
import os
import statistics
import subprocess
import sys
import time
import wave

import numpy as np

import atspi
import desk
from desk import key, wait
from window import Window

command, out, servers = sys.argv[1], os.path.abspath(sys.argv[2]), sys.argv[3:] or ["pulseaudio", "pipewire"]
os.makedirs(out, exist_ok=True)
r = desk.Report()
check = r.check
desk.accessible()
SENTENCE = "Good morning. Today the weather is beautiful, and we are walking to the market."
LONG = "The quick brown fox jumps over the lazy dog, and then it sits down in the sun for a while. " * 6
said = {}
ENGINES = [("klattara", "Klattara", os.environ.get("KLATTARA"), "sd_klattara"), ("reloq", "Reloq", os.environ.get("RELOQ"), "sd_reloq"),
           ("openorpheus", "OpenOrpheus", os.environ.get("ORPHEUS"), "sd_openorpheus"), ("openevv", "OpenEVV", os.environ.get("OPENEVV"), "sd_openevv"),
           ("rhvoice", "RHVoice", os.environ.get("RHVOICE"), "sd_rhvoice"),
           ("espeak-ng", "eSpeak NG", os.environ["SPEECHD"], "sd_espeak-ng"), ("keynote-gold", "BestSpeech", os.environ.get("KEYNOTE"), "sd_keynote-gold")]
ENGINES = [e for e in ENGINES if e[2]]


def ms(values) -> str:
    return "%.0f ms in the middle of %d, slowest %.0f ms" % (statistics.median(values) * 1000, len(values), max(values) * 1000)


def store(name: str, pcm, rate: int, text: str) -> None:
    with wave.open(os.path.join(out, name + ".wav"), "wb") as f:
        f.setnchannels(1)
        f.setsampwidth(2)
        f.setframerate(rate)
        f.writeframes(pcm.astype(np.int16).tobytes())
    said[name + ".wav"] = text


def sound_of(path: str):
    with wave.open(path) as f:
        pcm = np.frombuffer(f.readframes(f.getnframes()), np.int16).astype(int)
        return pcm.reshape(-1, f.getnchannels()), f.getframerate()


def found(piece, sound) -> tuple:
    """Where a piece of sound is in a longer one, in samples, and how much it is like it there (1: the same)."""
    piece, sound = piece[::4].astype(float), sound[::4].astype(float)
    if len(sound) <= len(piece):
        return 0, 0
    size = 1 << (len(sound) + len(piece)).bit_length()
    match = np.fft.irfft(np.fft.rfft(sound, size) * np.conj(np.fft.rfft(piece, size)), size)[:len(sound) - len(piece)]
    power = np.concatenate([[0], np.cumsum(sound ** 2)])
    like = match / np.sqrt((power[len(piece):-1] - power[:-len(piece) - 1])[:len(match)] * (piece ** 2).sum() + 1)
    return int(like.argmax()) * 4, float(like.max())


def pitch_of(pcm, rate) -> float:
    """The middle pitch of what is voiced, in hertz: the shortest time after which the sound repeats itself nearly as well as after any other."""
    size, found = rate // 20, []
    spectrum = np.fft.rfft(pcm.astype(float))
    spectrum[int(900 * len(pcm) / rate):] = 0              # without what makes the vowels different
    pcm = np.fft.irfft(spectrum, len(pcm))
    for at in range(0, len(pcm) - 2 * size, size):
        x = pcm[at:at + 2 * size]
        if np.sqrt((x ** 2).mean()) < 400:
            continue
        x = x - x.mean()
        low, high, n = rate // 600, rate // 25, len(x)
        power = np.concatenate([[0], np.cumsum(x ** 2)])
        like = np.array([(x[:n - k] * x[k:]).sum() / np.sqrt(power[n - k] * (power[n] - power[k]) + 1) for k in range(low, high)])
        tops = [k for k in range(1, len(like) - 1) if like[k - 1] < like[k] >= like[k + 1]]
        if tops and max(like[tops]) > 0.7:
            found.append(rate / (low + next(k for k in tops if like[k] > 0.92 * max(like[tops]))))
    return statistics.median(found) if found else 0


def with_server(server: str) -> None:
    r.part("the sound server " + server)
    folder = desk.fresh_folder("sound-" + server)
    sound = desk.Sound(folder, server)
    ear = desk.Ear(sound)
    p = desk.Program(command, folder, sound)
    p.engines([(name, f"{where}/libexec/speech-dispatcher-modules/{module}", wait(lambda: next((c for c in (f"{where}/etc/speech-dispatcher/modules/{name}.conf",)
                if os.path.exists(c)), ""), 0)) for name, _, where, module in ENGINES], ENGINES[0][0])
    p.start()
    check("the window comes up", p.wait_for_window(), p.printed())
    w = Window()
    check("the tabs", w.tabs() == [e[1] for e in ENGINES], w.tabs())
    wait(lambda: w.choice("Voice"), 10)
    for name, shown, _, _ in ENGINES:
        r.part(f"{shown} with {server}")
        if w.tab() != shown:
            began = time.monotonic()
            key("ctrl+Tab")
            check("its voices come", wait(lambda: w.tab() == shown and w.choice("Voice"), 15), w.choice("Voice"))
            r.note("time to its voices", "%.1f s" % (time.monotonic() - began))
        if name == "openevv":                              # a grown-up voice, found by its first letters
            key("alt+v", "Home")
            names = [w.choice("Voice")]
            for _ in range(60):
                key("Down")
                time.sleep(0.05)
                if w.choice("Voice") == names[-1]:
                    break
                names.append(w.choice("Voice"))
            r.note("its voices", names)
            wanted = next((n for n in names if "child" not in n and "elder" not in n), names[-1])
            key("Home")
            time.sleep(1.2)
            desk.write(wanted)
            check("the letters of a voice find it", wait(lambda: w.choice("Voice") == wanted, 1), (wanted, w.choice("Voice")))
            key("alt+s")
        r.note("language and voice", (w.choice("Language"), w.choice("Voice")))
        w.set_text(LONG[:-1])
        time.sleep(1)
        starts, stops, repeats = [], [], []
        for turn in range(11):
            mark, began = ear.now(), time.monotonic()
            key("F5")
            first = ear.first(mark)
            if not first:
                check("it is heard", False, sound.log())
                return
            starts.append(first - began)
            time.sleep(0.6)
            mark, began = ear.now(), time.monotonic()
            key("F7")
            ear.quiet_for(0.5, 5)
            loud = ear.loud(mark)
            stops.append(max(0, ear.times[loud[-1]] - began) if loud else 0)
        check("F5 is heard at once", statistics.median(starts[1:]) < 0.2, ms(starts[1:]) + ", the first time %.0f ms" % (starts[0] * 1000))
        check("F7 is silent at once", statistics.median(stops) < 0.15, ms(stops))
        for turn in range(5):                              # F5 while it speaks: when does the beginning come again?
            mark = ear.now()
            key("F5")
            ear.first(mark)
            time.sleep(0.8)
            again, began = ear.now(), time.monotonic()
            key("F5")
            time.sleep(1)
            key("F7")
            ear.quiet_for(0.3, 5)
            at, like = found(ear.since(ear.loud(mark)[0])[:ear.RATE // 5], ear.since(again))
            if like > 0.5:
                repeats.append(ear.times[again + at // ear.PART] - began)
        check("F5 while it speaks begins again at once", len(repeats) > 2 and statistics.median(repeats) < 0.2, ms(repeats) if repeats else "its beginning was not found")

        w.set_text(SENTENCE)
        time.sleep(0.3)
        mark = ear.now()
        key("F5")
        check("a sentence to its end", ear.first(mark) and w.says("Ready", 20), w.status())
        ear.quiet_for(0.4)
        loud = ear.loud(mark)
        whole = (loud[-1] - loud[0]) / 100
        reference = ear.since(loud[0])[:(loud[-1] + 1 - loud[0]) * ear.PART]
        store(f"{server}-{name}-heard", ear.since(max(0, loud[0] - 20))[:(loud[-1] - loud[0] + 40) * ear.PART], ear.RATE, SENTENCE)
        mark = ear.now()
        key("F5")
        ear.first(mark)
        time.sleep(1.2)
        began = time.monotonic()
        key("F6")
        ear.quiet_for(0.6, 5)
        loud = ear.loud(mark)
        held = ear.times[loud[-1]] - began
        cut = loud[-1]
        time.sleep(1)
        again, began = ear.now(), time.monotonic()
        key("F6")
        first = ear.first(again)
        w.says("Ready", 20)
        ear.quiet_for(0.4)
        rest = ear.loud(again)
        check("a pause is silent at once", held < 0.25, "%.0f ms" % (held * 1000))
        check("it goes on at once", first and first - began < 0.5, "%.0f ms" % ((first - began) * 1000 if first else -1))
        # where in the speech without a pause is the end of the first part, and where the beginning of the second?
        size = ear.RATE // 5
        before, like1 = found(ear.since(mark)[(cut + 1 - mark) * ear.PART - size:][:size], reference)
        after, like2 = found(ear.since(rest[0])[:size], reference) if rest else (0, 0)
        between = reference[before + size:after]
        lost = sum(abs(between[n:n + ear.PART].astype(int)).max() > 600 for n in range(0, len(between), ear.PART)) / 100
        twice = max(0, (before + size - after) / ear.RATE)
        own = name == "rhvoice"                            # it plays its sound itself, and can only begin its sentence again
        check("it begins that sentence again" if own else "where it stopped: nothing is lost and nothing comes twice",
              min(like1, like2) > 0.5 and lost < 0.05 and (twice < 0.05 or own and twice < 0.5),        # eSpeak is never twice exactly the same
              "it stopped at %.2f s and went on at %.2f s, as like as %.2f and %.2f; whole %.2f s, the second part %.2f s" %
              ((before + size) / ear.RATE, after / ear.RATE, like1, like2, whole, (rest[-1] - rest[0]) / 100 if rest else 0))
        joined = np.concatenate([ear.since(max(0, loud[0] - 20))[:(cut + 1 - loud[0] + 20) * ear.PART], ear.since(rest[0])[:(rest[-1] - rest[0] + 20) * ear.PART]]) if rest else np.zeros(1)
        store(f"{server}-{name}-paused", joined, ear.RATE, SENTENCE)
        if server == "pulseaudio":
            files(p, w, name)
    if server == "pulseaudio":
        word_by_word(p, w, ear)
        both(p, w, sound, ear, folder)
    key("alt+F4")
    time.sleep(0.5)
    key("alt+n")
    check("it leaves", p.ended(), p.printed())
    left = subprocess.run(["ps", "-o", "args=", "-s", str(p.process.pid)], capture_output=True, text=True).stdout
    check("no engine is left running", not left, left)


def files(p, w, name) -> None:
    """The same sentence in files, with the sliders at their ends."""
    folder = os.path.join(p.home, "Documents")

    def save(file):
        path = os.path.join(folder, file)
        key("ctrl+shift+s")
        w.dialog("Save spoken audio")
        desk.write(path)
        key("Return")
        done = wait(lambda: os.path.exists(path) and w.says("Audio saved", 0.1), 30)
        if not done:
            r.note("not saved; in front is", (desk.active_title(), w.status(), w.message_words(1), os.listdir(folder), p.printed()[-300:]))
            key("Escape")
            time.sleep(0.5)
            key("Escape")
        w.back()
        return path if done else None

    if name == "rhvoice":
        key("ctrl+shift+s")
        w.dialog("Save spoken audio")
        desk.write(os.path.join(folder, "rhvoice.wav"))
        key("Return")
        words = w.message_words()
        check("it says that this engine does not hand over its sound", "Saving to a file is not supported for this engine." in words and not os.path.exists(folder + "/rhvoice.wav"), words)
        key("Return")
        w.back()
        return
    path = save(f"{name}.wav")
    if not check("a WAV file", path, w.status()):
        return
    pcm, rate = sound_of(path)
    usual = pcm[:, 0]
    level, length = np.sqrt((usual ** 2).mean()), len(usual) / rate
    check("it is long and loud enough", 2.5 < length < 9 and level > 400 and pcm.shape[1] == 1, "%.2f s, %d Hz, level %.0f, highest %d" % (length, rate, level, abs(usual).max()))
    store(f"{name}-wav", usual, rate, SENTENCE)
    path = save(f"{name}.mp3")
    if check("an MP3 file", path, w.status()):
        subprocess.run(["lame", "--quiet", "--decode", path, path + ".wav"], check=True)
        mp3, mp3_rate = sound_of(path + ".wav")
        other = np.sqrt((mp3[:, 0] ** 2).mean())
        check("it holds the same", abs(len(mp3) / mp3_rate - length) < 0.25 and 0.8 < other / level < 1.25, "%.2f s, %d Hz, level %.0f, %d bytes" %
              (len(mp3) / mp3_rate, mp3_rate, other, os.path.getsize(path)))
        store(f"{name}-mp3", mp3[:, 0], mp3_rate, SENTENCE)
    result = {}
    for slider, keys in (("slow", ("alt+r", "Home")), ("fast", ("alt+r", "End")), ("low", ("alt+p", "Home")), ("high", ("alt+p", "End")), ("quiet", ("alt+u", "Home", *["Right"] * 20))):
        key("alt+e")
        key(*keys)
        key("alt+s")
        path = save(f"{name}-{slider}.wav")
        if path:
            x, rate = sound_of(path)
            x = x[:, 0]
            result[slider] = (len(x) / rate, pitch_of(x, rate), np.sqrt((x ** 2).mean()))
    key("alt+e", "alt+s")
    shown = {k: "%.1f s, %.0f Hz, level %.0f" % v for k, v in result.items()}
    if check("files with the sliders at their ends", len(result) == 5, shown):
        check("Rate", result["slow"][0] > 1.2 * length and result["fast"][0] < 0.8 * length, shown)
        check("Pitch", result["high"][1] > 1.1 * result["low"][1] > 0, shown)
        check("Volume", result["quiet"][2] < 0.7 * level, shown)
    text = {"keynote-gold": ("[r50] ", "Codes of BestSpeech change the rate"), "klattara": ("[:speed 80] ", "Codes of Klattara change the rate"),
            "reloq": ("`vs30 ", "Codes of Reloq change the rate"), "espeak-ng": ('<prosody rate="slow">' + "|" + "</prosody>", "tags of SSML change the rate")}.get(name)
    if text:
        before, _, after = text[0].partition("|")
        w.set_text(before + SENTENCE + after)
        path = save(f"{name}-codes.wav")
        x, rate = sound_of(path) if path else (np.zeros((1, 1)), 1)
        check(text[1], path and abs(len(x) / rate - length) > 0.15 * length, "%.2f s, without %.2f s" % (len(x) / rate, length))
        path and store(f"{name}-codes", x[:, 0], rate, SENTENCE)
        if name == "keynote-gold":
            w.set_text("~r50] " + SENTENCE)
            path = save(f"{name}-windows.wav")
            y, rate = sound_of(path) if path else (np.zeros((1, 1)), 1)
            check("codes written as on Windows do the same", len(x) == len(y), "%.2f s" % (len(y) / rate))
        w.set_text(SENTENCE)


def word_by_word(p, w, ear) -> None:
    r.part("word by word with the engines that tell the words")
    for _ in ENGINES:
        key("ctrl+Tab")
        time.sleep(0.5)
        name = w.tab()
        text = "One two three four five six seven eight nine ten."
        w.set_text(text)
        w.menu("Speech", "h")
        mark, seen = ear.now(), []
        key("F5")
        while not w.status().startswith("Ready") and len(ear.times) - mark < 1200:
            one = w.selected()
            if one[1] and (not seen or seen[-1][1] != one):
                seen.append((time.monotonic(), one))
            time.sleep(0.01)
        ear.quiet_for(0.3, 5)
        marked = [text[a:b] for _, (a, b) in seen]
        loud = ear.loud(mark)
        begin = ear.times[loud[0]] if loud else 0
        loud and store(f"{name}-words", ear.since(max(0, loud[0] - 20))[:(loud[-1] - loud[0] + 40) * ear.PART], ear.RATE, text)
        r.note(name, [(word, round(t - begin, 2)) for word, (t, _) in zip(marked, seen)] or "it tells no words")
        if name != "RHVoice":                               # which plays its sound itself, and is not measured here
            begin and check(f"{name}: every word in its turn", marked == text.rstrip(".").split(), marked)
            # Klattara does not know where its words are: its module divides the length of the sentence among them
            long = (loud[-1] - loud[0]) / 100 if loud else 0
            check("spread over the sentence", seen and abs(seen[0][0] - begin) < 0.2 and 0.6 < (seen[-1][0] - begin) / (long or 1) < (1.1 if name == "Klattara" else 1),
                  seen and "the first after %.2f s, the last after %.2f s of %.2f s" % (seen[0][0] - begin, seen[-1][0] - begin, long))
        w.menu("Speech", "h")


def both(p, w, sound, ear, folder) -> None:
    """A screen reader's voice through Speech Dispatcher, with the same engine, on the other output, while the program speaks."""
    r.part("beside a screen reader's voice")
    other = desk.Ear(sound, "second")
    config = os.path.join(folder, "sd")
    os.makedirs(config + "/modules")
    with open(config + "/speechd.conf", "w") as f:
        f.write(f'LogLevel 3\nAudioOutputMethod "libao"\nAddModule "espeak-ng" "{os.environ["SPEECHD"]}/libexec/speech-dispatcher-modules/sd_espeak-ng" ""\nDefaultModule espeak-ng\n')
    with open(os.path.join(folder, ".libao"), "w") as f:
        f.write("default_driver=pulse\n")
    os.makedirs(sound.runtime + "/speech-dispatcher", exist_ok=True)
    socket = sound.runtime + "/speech-dispatcher/speechd.sock"
    env = dict(sound.env, PULSE_SINK="second", SPEECHD_ADDRESS="unix_socket:" + socket)
    desk.start(["speech-dispatcher", "-s", "-t", "0", "-C", config, "-L", folder, "-P", folder + "/sd.pid", "-c", "unix_socket", "-S", socket], env=env,
               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    wait(lambda: os.path.exists(socket), 10)
    while w.tab() != "eSpeak NG":
        key("ctrl+Tab")
        time.sleep(0.5)
    w.set_text(LONG[:360].strip())
    lengths = []
    for together in (False, True):
        a, b = ear.now(), other.now()
        if not together:
            key("F5")
            w.says("Speaking") and w.says("Ready", 60)
            subprocess.run(["spd-say", "--wait", LONG[:270]], env=env, timeout=90)
        else:
            key("F5")
            time.sleep(1)
            subprocess.run(["spd-say", "--wait", LONG[:270]], env=env, timeout=90)
            w.says("Ready", 60)
        ear.quiet_for(0.5), other.quiet_for(0.5)
        one, two = ear.loud(a), other.loud(b)
        lengths.append(((one[-1] - one[0]) / 100 if one else 0, (two[-1] - two[0]) / 100 if two else 0))
    check("both are heard to their ends", all(min(pair) > 5 for pair in lengths) and all(abs(x - y) < 0.4 for x, y in zip(*lengths)),
          "alone %.1f and %.1f s, together %.1f and %.1f s" % (*lengths[0], *lengths[1]))


for one in servers:
    try:
        with_server(one)
    except Exception as problem:
        import traceback
        traceback.print_exc(file=sys.stdout)
        check(f"{one} came to its end", False, repr(problem))
        desk.Program.stop_all()
        time.sleep(1)
with open(os.path.join(out, "said.json"), "w") as f:
    json.dump(said, f)
r.end()
