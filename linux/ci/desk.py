"""A small desktop for the tests: the installed program in a home folder of its own, real key presses, sound that is recorded and never heard, and
a screen reader that writes down what it says.

It runs inside an X server with a window manager and a D-Bus session (desktop.sh)."""
import ast
import atexit
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import threading
import time

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
TITLE = "Speakalive"
LINDA_CONFIG = """schemaVersion = 25
[general]
	language = en
	playStartAndExitSounds = False
	showWelcomeDialogAtStartup = False
[speech]
	synth = silence
[braille]
	display = noBraille
[keyboard]
	keyboardLayout = desktop
	NVDAModifierKeys = 6
[addonStore]
	automaticUpdates = disabled
	baseServerURL = http://127.0.0.1:1
"""


def run(*command, check=True, **more) -> str:
    return subprocess.run([str(c) for c in command], check=check, capture_output=True, text=True, timeout=30, **more).stdout.strip()


def read(path: str) -> str:
    try:
        with open(path, encoding="utf-8", errors="replace") as handle:
            return handle.read()
    except OSError:
        return ""


def wait(what, seconds: float = 10, step: float = 0.05):
    """The first true answer of what(), or its last one when the time is over."""
    until = time.monotonic() + seconds
    while True:
        answer = what()
        if answer or time.monotonic() > until:
            return answer
        time.sleep(step)


def stop(process) -> None:
    """End a program this test started, with everything it started, if it still runs."""
    if process is not None and process.poll() is None:
        for how in (signal.SIGTERM, signal.SIGKILL):
            try:
                os.killpg(process.pid, how)
                process.wait(8)
                return
            except (ProcessLookupError, subprocess.TimeoutExpired):
                pass


def start(command, **more):
    process = subprocess.Popen([str(c) for c in command], start_new_session=True, **more)
    atexit.register(stop, process)
    return process


def fresh_folder(name: str) -> str:
    folder = os.path.join(os.environ.get("RUNNER_TEMP", "/tmp"), "speakalive-" + name)
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(folder)
    return folder


def key(*names: str) -> None:
    """Real key presses through the X server, as from a keyboard: the grabs of a screen reader get them first."""
    run("xdotool", "key", "--delay", "40", *names)


def write(text: str) -> None:
    run("xdotool", "type", "--delay", "15", text)


def active_title() -> str:
    return run("xdotool", "getactivewindow", "getwindowname", check=False)


def paste(text: str) -> None:
    """Puts text on the clipboard, as another program does when something is copied there."""
    subprocess.run(["xclip", "-selection", "clipboard", "-i"], input=text.encode(), check=True, timeout=10, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


class Sound:
    """A sound server that plays into nothing but takes as long as a real one, and an ear at it."""

    def __init__(self, folder: str, server: str = "pulseaudio"):
        self.server, self.folder, self.runtime = server, folder, os.path.join(folder, "run")
        os.makedirs(self.runtime, mode=0o700, exist_ok=True)
        self.env = {n: v for n, v in os.environ.items() if not n.startswith("PULSE")}
        self.env.update(XDG_RUNTIME_DIR=self.runtime, HOME=folder)
        self.printed = open(os.path.join(folder, server + ".txt"), "w")
        quiet = dict(env=self.env, stdout=self.printed, stderr=subprocess.STDOUT)
        if server == "pulseaudio":
            start(["pulseaudio", "-n", "-v", "--daemonize=no", "--use-pid-file=no", "--exit-idle-time=-1", "--disable-shm",
                   "-L", "module-null-sink sink_name=first sink_properties=device.description=Loudspeaker",
                   "-L", "module-null-sink sink_name=second sink_properties=device.description=Headphones",
                   "-L", "module-native-protocol-unix"], **quiet)
        else:
            start(["pipewire"], **quiet)
            time.sleep(1)
            start(["wireplumber"], **quiet)
            start(["pipewire-pulse"], **quiet)
        assert wait(lambda: not self.pactl("info", code=True), 20, 0.2), self.log()
        if server != "pulseaudio":
            for name, words in (("first", "Loudspeaker"), ("second", "Headphones")):
                self.pactl("load-module", "module-null-sink", "sink_name=" + name, "sink_properties=device.description=" + words)
        assert wait(lambda: "second" in self.pactl("list", "short", "sinks"), 10, 0.2), self.log()
        self.pactl("set-default-sink", "first")

    def pactl(self, *words, code=False):
        done = subprocess.run(["pactl", *words], env=self.env, capture_output=True, text=True, timeout=20)
        return done.returncode if code else done.stdout

    def log(self) -> str:
        return read(self.printed.name)[-3000:]


class Ear:
    """Records what one output plays, with the time at which each hundredth of a second of it came."""
    RATE, PART = 48000, 480

    def __init__(self, sound: Sound, sink: str = "first"):
        self.process = start(["parec", "-d", sink + ".monitor", "--format=s16le", f"--rate={self.RATE}", "--channels=1", "--latency-msec=10",
                              "--client-name=ear"], env=sound.env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        self.parts, self.times = [], []
        threading.Thread(target=self._listen, daemon=True).start()
        assert wait(lambda: len(self.parts) > 20, 10), "nothing can be recorded"

    def _listen(self):
        while len(data := self.process.stdout.read(self.PART * 2)) == self.PART * 2:
            self.times.append(time.monotonic())
            self.parts.append(np.frombuffer(data, np.int16))

    def now(self) -> int:
        return len(self.parts)

    def since(self, mark: int):
        return np.concatenate(self.parts[mark:] or [np.zeros(0, np.int16)])

    def loud(self, mark: int, limit: int = 150) -> list:
        """The numbers of the parts that can be heard."""
        return [n for n in range(mark, len(self.parts)) if np.abs(self.parts[n].astype(int)).max() > limit]

    def first(self, mark: int, seconds: float = 10):
        """When something was heard first."""
        found = wait(lambda: self.loud(mark), seconds, 0.01)
        return self.times[found[0]] if found else None

    def quiet_for(self, seconds: float, most: float = 60) -> bool:
        """Waits until nothing was heard for so long."""
        need = int(seconds * 100)
        return bool(wait(lambda: len(self.parts) > need and not self.loud(len(self.parts) - need), most, 0.05))

    def tones(self, mark: int) -> list:
        """The numbers of the words of sd_tone.py that were heard, in order."""
        sound, out, size = self.since(mark).astype(float), [], self.RATE // 25       # 40 ms
        for at in range(0, len(sound) - size, size // 2):
            piece = sound[at:at + size] * np.hanning(size)
            if np.abs(piece).max() < 1500:
                out.append(None)
                continue
            power = np.abs(np.fft.rfft(piece, self.RATE))                            # one hertz for each value
            hertz = int(power[200:3000].argmax()) + 200
            out.append(round((hertz - 300) / 20))
        words = []
        for n, one in enumerate(out):                                                # a word is at least two pieces that agree
            if one is not None and n + 1 < len(out) and out[n + 1] == one and (n == 0 or out[n - 1] != one):
                words.append(one)
        return words


class Program:
    """The installed program in a home folder of its own, with the engines a test wants."""

    def __init__(self, command: str, folder: str, sound: Sound | None = None, **environment):
        self.command, self.folder, self.home = command, folder, os.path.join(folder, "home")
        os.makedirs(os.path.join(self.home, "Documents"), exist_ok=True)
        self.env = {n: v for n, v in os.environ.items() if not n.startswith(("XDG_CONFIG", "XDG_DATA_HOME", "XDG_STATE", "XDG_CACHE", "PULSE"))}
        runtime = sound.runtime if sound else os.path.join(folder, "run")
        os.makedirs(runtime, mode=0o700, exist_ok=True)
        self.env.update(HOME=self.home, XDG_RUNTIME_DIR=runtime, **environment)
        self.out, self.process = os.path.join(folder, "printed.txt"), None
        Program.all.append(self)

    all: list = []

    @staticmethod
    def stop_all() -> None:
        """After a part that broke off: ends what it left running, by its process."""
        for one in Program.all:
            stop(one.process)

    def engines(self, lines: list, default: str = "") -> None:
        """lines: (name, program, settings file as text or path)"""
        config = os.path.join(self.home, ".config", "speech-dispatcher")
        os.makedirs(os.path.join(config, "modules"), exist_ok=True)
        with open(os.path.join(config, "speechd.conf"), "w") as handle:
            for name, program, settings in lines:
                if settings and not settings.startswith("/"):
                    with open(os.path.join(config, "modules", name + ".conf"), "w") as own:
                        own.write(settings)
                    settings = name + ".conf"
                handle.write(f'AddModule "{name}" "{program}" "{settings}"\n')
            if default:
                handle.write(f"DefaultModule {default}\n")

    def tone(self, name: str, voices: list, *more: str) -> tuple:
        """An engine of tones for engines(); its log is read with told()."""
        return name, os.path.join(HERE, "sd_tone.py"), "\n".join([f"log {self.folder}/{name}.jsonl", *("voice " + "\t".join(v) for v in voices), *more]) + "\n"

    def told(self, name: str, event: str = "speak") -> list:
        lines = [json.loads(line) for line in read(f"{self.folder}/{name}.jsonl").splitlines() if line.endswith("}")]
        return [line for line in lines if line["event"] == event]

    def start(self, *arguments):
        self.process = start([self.command, *arguments], env=self.env, stdout=open(self.out, "a"), stderr=subprocess.STDOUT, cwd=self.home)
        return self

    def wait_for_window(self, title: str = TITLE, seconds: float = 30) -> bool:
        return bool(wait(lambda: active_title() == title or self.process.poll() is not None, seconds)) and self.process.poll() is None

    def ended(self, seconds: float = 10) -> bool:
        return wait(lambda: self.process.poll() is not None, seconds)

    def settings(self) -> dict:
        return dict(line.split("=", 1) for line in read(os.path.join(self.home, ".config", "speakalive", "settings.ini")).splitlines() if "=" in line)

    def recovery(self) -> str:
        return os.path.join(self.home, ".local", "state", "speakalive", "recover.txt")

    def printed(self) -> str:
        return read(self.out)[-3000:]


class Reader:
    """Linda or Orca. Linda writes what she says in her own log; Orca speaks through a Speech Dispatcher whose only voice writes it down."""

    def __init__(self, which: str, command: list, folder: str):
        self.which, self.log, self.seen = which, os.path.join(folder, which + ".log"), 0
        home = os.path.join(folder, "reader-home")
        runtime = os.path.join(folder, "reader-run")
        os.makedirs(home)
        os.makedirs(runtime, mode=0o700)
        self.printed = os.path.join(folder, "reader.txt")
        env = dict(os.environ, HOME=home, XDG_RUNTIME_DIR=runtime)
        if which == "linda":
            config = os.path.join(folder, "linda")
            os.makedirs(config)
            with open(os.path.join(config, "nvda.ini"), "w") as handle:
                handle.write(LINDA_CONFIG)
            command = [*command, "-c", config, "-f", self.log, "-l", "12", "--disable-addons"]
        else:
            self.record = os.path.join(folder, "said.jsonl")
            self.speech_dispatcher(folder, runtime)
            command = [*command, "--debug-file", self.log]
        self.process = start(command, env=env, stdout=open(self.printed, "w"), stderr=subprocess.STDOUT)

    def speech_dispatcher(self, folder, runtime):
        config = os.path.join(folder, "sdconf")
        os.makedirs(os.path.join(config, "modules"))
        os.makedirs(os.path.join(runtime, "speech-dispatcher"))
        open(self.record, "a").close()
        with open(os.path.join(config, "modules", "writer.conf"), "w") as handle:
            handle.write(f"name writer\nlog {self.record}\nms_per_char 5\nvoice male1 en-US none\n")
        with open(os.path.join(config, "speechd.conf"), "w") as handle:
            handle.write(f'LogLevel 3\nAudioOutputMethod "pulse"\nDefaultLanguage "en"\nDefaultRate 50\nAddModule "writer" "{HERE}/sd_record.py" "writer.conf"\nDefaultModule writer\n')
        socket = os.path.join(runtime, "speech-dispatcher", "speechd.sock")
        start(["speech-dispatcher", "-s", "-t", "0", "-C", config, "-L", folder, "-P", os.path.join(folder, "sd.pid"), "-c", "unix_socket", "-S", socket],
              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        assert wait(lambda: os.path.exists(socket), 20), "speech-dispatcher did not start"

    def ready(self) -> bool:
        started = (lambda: re.search(r"(NVDA|Linda) initialized", read(self.log))) if self.which == "linda" else (lambda: len(read(self.log)) > 2000)
        ok = bool(wait(started, 90, 0.2)) and self.process.poll() is None
        time.sleep(3)
        self.new()
        return ok

    def events(self) -> list:
        """Orca only: what its voice was told, with the times."""
        return [json.loads(line) for line in read(self.record).splitlines() if line.endswith("}")]

    def all(self) -> list[str]:
        if self.which == "orca":
            return [plain(line["text"]) for line in self.events() if line["event"] == "say"]
        out = []
        for found in re.findall(r"^Speaking (\[.*\])$", read(self.log), re.M):
            words = [ast.literal_eval(s) for s in re.findall(r"""'(?:[^'\\]|\\.)*'|"(?:[^"\\]|\\.)*\"""", re.sub(r"\w+Command \([^)]*\)", "", found))]
            out.append(plain(" ".join(words)))
        return [s for s in out if s]

    def new(self) -> list[str]:
        """What it said since the last question."""
        said = self.all()
        fresh, self.seen = said[self.seen:], len(said)
        return fresh

    def events_told(self, since: int = 0) -> list:
        """Orca only: the lines of its log about what programs told it and what it made of it."""
        return [line[:230] for line in read(self.log)[since:].splitlines() if re.search(r"object:|window:|focus|SPEECH|EVENT", line)]

    def after(self, act, seconds: float = 1.5) -> list[str]:
        """What it says because of this."""
        self.new()
        act()
        time.sleep(seconds)
        return self.new()


class Report:
    def __init__(self):
        self.bad = 0

    def check(self, what: str, ok, detail="") -> bool:
        print("%s %s%s" % ("ok     " if ok else "PROBLEM", what, "  (%s)" % (detail,) if detail != "" else ""), flush=True)
        self.bad += not ok
        return bool(ok)

    @staticmethod
    def note(what: str, detail="") -> None:
        print("note    %s%s" % (what, ": %s" % (detail,) if detail != "" else ""), flush=True)

    @staticmethod
    def part(what: str) -> None:
        print("--- " + what, flush=True)

    def end(self) -> None:
        print("%d problems" % self.bad if self.bad else "all passed", flush=True)
        sys.exit(1 if self.bad else 0)


def plain(text: str) -> str:
    return re.sub(r"\s+", " ", text).strip()


def accessible() -> None:
    """What a screen reader user's desktop has switched on."""
    run("gsettings", "set", "org.gnome.desktop.interface", "toolkit-accessibility", "true", check=False)
