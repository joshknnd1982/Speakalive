"""Uses the installed program by the keyboard alone, with every menu entry and every key, and looks and listens whether it did what it should.

    keys.py PROGRAM [PART...]"""
import datetime
import http.server
import os
import re
import signal
import subprocess
import sys
import threading
import time
import wave

import numpy as np

import atspi
import desk
from atspi import S
from desk import key, wait
from window import Window

command, only = sys.argv[1], sys.argv[2:]
r = desk.Report()
check = r.check
base = desk.fresh_folder("keys")
sound = desk.Sound(base)
ear = desk.Ear(sound)
helper = desk.start([sys.executable, os.path.join(desk.HERE, "standins.py"), base])
wait(lambda: os.path.exists(base + "/ready"), 10)
desk.accessible()

VOICES = [("Paul", "en-US", "none"), ("Betty", "en-US", "none"), ("Harry", "en-US", "none"), ("Karl", "de", "none"), ("Eva", "de", "none")]
WORDS = "alpha bravo charlie delta echo foxtrot golf hotel india juliet kilo lima mike november oscar papa quebec romeo sierra tango".split()


def new_program(name, engines=None, default="klattara", **environment):
    folder = desk.fresh_folder("keys-" + name)
    p = desk.Program(command, folder, sound, **environment)
    p.engines(engines(p) if engines else [p.tone("klattara", VOICES), p.tone("something", [("Only", "en", "none")], "own"),
                                         p.tone("broken", [("None", "en", "none")], "broken"), p.tone("slow", [("Slow", "en", "none")], "pace 60")], default)
    return p


def open_program(p):
    p.start()
    if not check("the window comes up", p.wait_for_window(), p.printed()):
        r.end()
    w = Window()
    wait(lambda: w.choice("Voice"), 10)
    time.sleep(0.3)
    return w


def last(p, engine="klattara"):
    told = p.told(engine)
    return told[-1] if told else {"said": "", "settings": {}, "text": "", "options": []}


def new_text(p, act, engine="klattara", seconds=5):
    """What the engine is told to say because of this."""
    before = len(p.told(engine))
    act()
    wait(lambda: len(p.told(engine)) > before, seconds)
    return p.told(engine)[before:]


def once(words):
    """Without a word that a pause cut in two."""
    return [n for i, n in enumerate(words) if not i or words[i - 1] != n]


def close(w, *keys):
    key(*(keys or ("Return",)))
    return w.back()


def quit_program(p, w, answer="n"):
    key("alt+F4")
    if wait(lambda: p.ended(0) or w.message(0), 5) and not p.ended(0):
        key("alt+" + answer)
    return p.ended()


def speaking():
    r.part("the window at its start")
    p = new_program("speaking")
    w = open_program(p)
    check("the text box has the focus", w.in_text())
    check("the tabs are the engines", w.tabs() == ["Klattara", "something", "broken", "slow"], w.tabs())
    check("the preferred engine is chosen", w.tab() == "Klattara" and w.says("Engine: Klattara"), w.status())
    check("the voice of the system's language", w.choice("Language") == "English, United States" and w.choice("Voice") == "Betty", (w.choice("Language"), w.choice("Voice")))
    names = [(atspi.role(c), atspi.name(c)) for c in atspi.controls(w.top())]
    r.note("the controls", names)
    check("every control has a name", names and all(n for _, n in names))
    check("the sliders at their start", (w.value("Rate"), w.value("Pitch"), w.value("Volume")) == (0, 0, 100))
    key("Tab")
    order = []
    for _ in range(14):
        c = wait(lambda: atspi.focused(w.top()), 2)
        order.append(atspi.name(c) if c else "NOTHING")
        key("Tab")
    r.note("the order of the Tab key", order)
    check("Tab goes through all, and around", "NOTHING" not in order and {"Rate:", "Pitch:", "Volume:", "Reset Sliders", "Speak (F5)", "Play/Pause (F6)", "Stop (F7)", "Voice:", "Language:"} <= set(order))

    r.part("speaking")
    w.set_text("")
    key("F5")
    check("nothing to speak", w.says("Nothing to speak - type some text first"), w.status())
    w.set_text(" ".join(WORDS[:5]))
    mark = ear.now()
    told = new_text(p, lambda: key("F5"))
    check("F5 says the text", told and told[0]["said"] == " ".join(WORDS[:5]), told)
    check("with the chosen voice", told[0]["settings"].get("synthesis_voice") == "Betty" and told[0]["settings"].get("language") == "en-US", told[0]["settings"])
    check("the status says so", w.says("Speaking"), w.status())
    check("and Ready at the end", w.says("Ready"), w.status())
    check("every word is heard", ear.tones(mark) == list(range(5)), ear.tones(mark))
    w.set_text(" ".join(WORDS * 2))
    mark = ear.now()
    key("F5")
    ear.first(mark)
    time.sleep(1)
    key("F7")
    check("F7 stops", w.says("Stopped") and ear.quiet_for(0.5, 1.5), w.status())
    time.sleep(1)
    check("and nothing follows", 3 <= len(ear.tones(mark)) <= 9, ear.tones(mark))
    mark = ear.now()
    key("F6")
    check("F6 speaks when nothing is spoken", ear.first(mark) and w.says("Speaking"), w.status())
    for _ in range(3):
        time.sleep(1.1)
        key("F6")
        check("F6 pauses", w.says("Paused") and ear.quiet_for(0.4, 1), w.status())
        key("F6")
        check("F6 goes on", w.says("Speaking"), w.status())
    check("to the end", w.says("Ready", 15), w.status())
    heard = once(ear.tones(mark))
    check("no word is lost and none comes twice", heard == list(range(40)), heard)
    key("F5")
    time.sleep(0.5)
    mark = ear.now()
    told = new_text(p, lambda: key("F5"))
    check("F5 again begins again", told and ear.quiet_for(0.5, 15) and once(ear.tones(mark + 15))[:1] in ([0], [1], [2]), ear.tones(mark))

    r.part("the letters with Alt")
    for letters, name in (("alt+v", "Voice:"), ("alt+l", "Language:"), ("alt+r", "Rate:"), ("alt+p", "Pitch:"), ("alt+u", "Volume:"), ("alt+s", "Text to speak:")):
        key(letters)
        check(f"{letters} goes to {name}", wait(lambda: (c := atspi.focused(w.top())) and atspi.name(c) == name, 3), atspi.name(atspi.focused(w.top())))
    key("alt+r", "Right", "Right", "Right")
    key("alt+p", "Left", "Left")
    key("alt+u", "Next")
    time.sleep(0.2)
    r.note("the volume after Page Down", w.value("Volume"))
    key("Home")
    time.sleep(0.2)
    r.note("after Home", w.value("Volume"))
    key("Prior")
    time.sleep(0.2)
    r.note("after Page Up", w.value("Volume"))
    key("Next")
    time.sleep(0.2)
    r.note("after Page Down", w.value("Volume"))
    key("End", "Prior")
    time.sleep(0.2)
    values = (w.value("Rate"), w.value("Pitch"), w.value("Volume"))
    check("the arrow keys and Page Up move them", values[:2] == (3, -2) and values[2] == 80, values)
    w.set_text("one two")
    told = new_text(p, lambda: key("alt+k"))
    check("Alt+K speaks, with these settings", told and [told[0]["settings"].get(n) for n in ("rate", "pitch", "volume")] == ["30", "-20", "60"], told)
    w.says("Ready")
    key("alt+y")
    check("Alt+Y is Play/Pause", w.says("Speaking"))
    key("alt+t")
    check("Alt+T stops", w.says("Stopped"))
    key("alt+e")
    check("Alt+E sets the sliders back", w.says("Sliders reset to default") and (w.value("Rate"), w.value("Pitch"), w.value("Volume")) == (0, 0, 100))

    r.part("voices, languages and engines")
    key("alt+v", "Down")
    check("the next voice", w.choice("Voice") == "Harry", w.choice("Voice"))
    key("p")
    check("a letter finds a voice", w.choice("Voice") == "Paul", w.choice("Voice"))
    key("alt+l", "Down")
    check("another language has its own voices", w.choice("Language") == "German" and w.choice("Voice") == "Eva", (w.choice("Language"), w.choice("Voice")))
    key("alt+s")
    told = new_text(p, lambda: key("F5"))
    check("it speaks with it", told and told[0]["settings"].get("synthesis_voice") == "Eva" and told[0]["settings"].get("language") == "de", told)
    key("alt+l", "Up")
    check("the voice of the first language is still the chosen one", w.choice("Voice") == "Paul", w.choice("Voice"))
    key("alt+s", "ctrl+Tab")
    check("Ctrl+Tab goes to the next engine", w.says("Engine: something") and w.tab() == "something", (w.status(), w.tab()))
    check("the focus stays in the text", w.in_text(), (c := atspi.focused(w.top())) and (atspi.role(c), atspi.name(c)))
    check("an engine with one language has no list of them", not w.one("combo box", "Language") and w.choice("Voice") == "Only", w.choice("Voice"))
    key("ctrl+Tab")
    words = w.message_words()
    check("an engine that does not start is told", "That speech engine could not be started." in words, words)
    key("Return")
    time.sleep(0.5)
    check("it stays without voices", w.says("Engine failed to initialise") and w.tab() == "broken" and not w.choice("Voice"), (w.status(), w.tab(), w.choice("Voice")))
    key("ctrl+Tab", "ctrl+Tab")
    check("around to the first engine, with its voice", w.says("Engine: Klattara") and wait(lambda: w.choice("Voice") == "Paul", 3), (w.status(), w.choice("Voice")))
    key("ctrl+shift+Tab")
    check("Ctrl+Shift+Tab goes back", w.says("Engine: slow"), w.status())
    w.menu("Speech", "x", "Return")
    check("the menu entry Next Engine", w.says("Engine: Klattara"), w.status())
    w.menu("Speech", "v")
    check("the menu entry Previous Engine", w.says("Engine: slow"), w.status())
    key("ctrl+Tab")
    tabs = w.one("page tab list")
    check("the row of tabs can have the focus", tabs and atspi._safe(tabs.grab_focus))
    key("Right")
    check("and the arrow keys change the engine there", w.says("Engine: something"), w.status())

    r.part("an engine that plays its sound itself")
    w.set_text("one two three four five. six seven eight nine ten.")
    before = len(p.told("something"))
    key("F5")
    wait(lambda: len(p.told("something")) == before + 2, 5)
    told = p.told("something")[before:]
    check("it gets one sentence after the other", [t["said"] for t in told] == ["one two three four five.", "six seven eight nine ten."], told)
    check("it was asked for its sound first", [a["server"] for a in p.told("something", "audio")][:2] == [True, False], p.told("something", "audio"))
    key("F6")
    check("a pause stops it", w.says("Paused") and wait(lambda: p.told("something", "stop"), 3))
    key("F6")
    check("then it says that sentence again", wait(lambda: len(p.told("something")) == before + 3, 3) and p.told("something")[-1]["said"] == "six seven eight nine ten.", p.told("something")[-1])
    check("and ends", w.says("Ready"), w.status())
    check("it leaves", quit_program(p, w), p.printed())


def words_and_menus():
    r.part("the entries of the menu Speech")
    p = new_program("menus")
    w = open_program(p)
    w.set_text(" ".join(WORDS))
    for letter, status in (("s", "Speaking"), ("p", "Paused"), ("p", "Speaking"), ("t", "Stopped")):
        w.menu("Speech", letter)
        check(f"the letter {letter}", w.says(status), w.status())
    today = datetime.date.today()
    suffix = "th" if today.day in (11, 12, 13) else {1: "st", 2: "nd", 3: "rd"}.get(today.day % 10, "th")
    told = new_text(p, lambda: w.menu("Speech", "d"))
    check("Speak Date", told and told[0]["said"] == f"{today:%A}, {today:%B} {today.day}{suffix}, {today.year}", told)
    now = datetime.datetime.now()
    told = new_text(p, lambda: w.menu("Speech", "m"))
    check("Speak Time", told and told[0]["said"] in [f"{t.hour % 12 or 12}:{t.minute:02d} {'AM' if t.hour < 12 else 'PM'}" for t in (now, now + datetime.timedelta(minutes=1))], told)
    check("the text is still there", w.text() == " ".join(WORDS))
    w.says("Ready")

    r.part("word by word")
    w.menu("Speech", "h")
    check("switched on", w.says("Spoken word highlighting on"), w.status())
    text = "Alpha, \"bravo\" charlie - delta: echo's foxtrot golf hotel."
    w.set_text(text)
    mark, seen = ear.now(), []
    key("F5")
    until = time.monotonic() + 3.2
    while time.monotonic() < until:
        one = w.selected()
        if one[1] and (not seen or seen[-1][1] != one):
            seen.append((time.monotonic(), one))
        time.sleep(0.01)
    marked = [text[a:b] for _, (a, b) in seen]
    check("each word is selected in its turn", marked == ["Alpha", "bravo", "charlie", "delta", "echo's", "foxtrot", "golf", "hotel"], marked)
    starts = [ear.times[n] for n in ear.loud(mark) if not ear.loud(n - 3) or ear.loud(n - 3)[0] >= n]
    starts = [t for i, t in enumerate(starts) if not i or t - starts[i - 1] > 0.1]
    late = [round((s - t) * 1000) for (s, _), t in zip(seen, [starts[i] for i in (0, 1, 2, 4, 5, 6, 7, 8)] if len(starts) == 9 else starts)]
    check("while it is heard", len(starts) == 9 and max(map(abs, late)) < 150, f"{len(starts)} tones; milliseconds after the sound: {late}")
    w.says("Ready")
    w.menu("Speech", "h")
    check("switched off", w.says("Spoken word highlighting off"), w.status())

    r.part("markup")
    w.set_text("<b>hello")
    key("F5")
    words = w.words("Speakalive - markup error")
    check("a mistake is named", "The tag <b> was opened but never closed - add a matching </b>." in words, words)
    check("the focus comes back", close(w) and w.in_text() and w.says("Markup error"), w.status())
    w.set_text("[:rate 400] one <break time=\"1s\"/> two")
    told = new_text(p, lambda: key("F5"))
    check("tags and the engine's own codes go to it", told and told[0]["text"] == "<speak>[:rate 400] one <break time=\"1s\"/> two</speak>" and told[0]["options"] == ["EmbeddedCommands yes"], told)
    w.says("Ready")
    w.menu("Speech", "x", "x", "Return")
    check("Speak as XML / SSML switched off", w.says("XML / SSML markup disabled"), w.status())
    told = new_text(p, lambda: key("F5"))
    check("then all is said as it stands", told and told[0]["text"] == "<speak>[:rate 400] one &lt;break time=\"1s\"/&gt; two</speak>" and told[0]["options"] == ["EmbeddedCommands no"], told)
    w.says("Ready")
    w.menu("Speech", "x", "x", "Return")
    check("and on again", w.says("XML / SSML markup enabled"), w.status())
    w.menu("Speech", "a")
    title = "Klattara markup tags"
    check("Available Tags", w.dialog(title), desk.active_title())
    table = w.one("table", below=w.top(title)) or w.one("tree table", below=w.top(title))
    heads, cells, count = atspi.rows(table) if table else ([], [], 0)
    check("the list has a name and its rows", table and atspi.name(table) == "Tags" and heads == ["Tag", "What it does"] and count > 5, (heads, cells[:3], count))
    key("Down", "ctrl+c")
    time.sleep(0.4)
    copied = desk.run("xclip", "-selection", "clipboard", "-o", check=False)
    check("Ctrl+C copies the chosen tag", cells and copied == cells[1][0], (copied, cells[1:2]))
    check("Escape closes it", close(w, "Escape") and w.in_text())
    w.menu("Speech", "a")
    w.dialog(title)
    check("Enter too", close(w, "Return"))

    r.part("copied text")
    desk.paste("not said")
    w.menu("Speech", "c")
    check("switched on", w.says("Now speaking text you copy"), w.status())
    told = new_text(p, lambda: desk.paste("copied <b> text"))
    check("copied text is said as it stands", told and told[-1]["text"] == "<speak>copied &lt;b&gt; text</speak>", told)
    w.says("Ready")
    w.menu("Speech", "c")
    check("switched off", w.says("No longer speaking copied text"), w.status())
    before = len(p.told("klattara"))
    desk.paste("nor this")
    time.sleep(1)
    check("then not", len(p.told("klattara")) == before)

    r.part("the output device")
    second = desk.Ear(sound, "second")
    w.menu("Speech", "o")
    time.sleep(0.3)
    names = [(atspi._safe(c.get_name), atspi.role(c), atspi.has(c, S.CHECKED)) for c in atspi.walk(w.app) if atspi.role(c) == "radio menu item"]
    check("the devices are there", [n[0] for n in names] == ["Default (system's choice)", "Loudspeaker", "Headphones"] and [n[2] for n in names] == [True, False, False], names)
    key("End", "Return")
    check("one is chosen", w.says("Audio output: Headphones"), w.status())
    w.set_text("one two")
    a, b = ear.now(), second.now()
    key("F5")
    check("it is heard there, and only there", second.first(b, 5) and w.says("Ready") and not ear.loud(a), (len(second.loud(b)), len(ear.loud(a))))
    check("it is remembered at once", p.settings().get("AudioDevice") == "Headphones", p.settings())
    w.menu("Speech", "o", "Home", "Return")
    check("back to the system's choice", w.says("Audio output: default device"), w.status())
    a = ear.now()
    key("F5")
    check("it is heard there again", ear.first(a, 5))
    w.says("Ready")

    r.part("names of voices")
    w.menu("Speech", "b")
    words = w.message_words()
    check("nothing to back up yet", "There are no custom voice names to back up yet." in words, words)
    key("Return")
    time.sleep(0.4)
    check("the voice before", w.choice("Voice") == "Betty", w.choice("Voice"))
    key("ctrl+r")
    check("Ctrl+R", w.dialog("Rename voice: Betty"), desk.active_title())
    entry = atspi.focused(w.top("Rename voice: Betty"))
    check("its field has a name", entry and atspi.name(entry) == "Friendly name:", entry and atspi.name(entry))
    desk.write("Zoë the loud")
    check("Enter", close(w) and w.says("Voice renamed") and w.choice("Voice") == "Zoë the loud", (w.status(), w.choice("Voice")))
    key("alt+v", "Home")
    first = w.choice("Voice")
    key("End")
    check("the list is sorted by the new name", first == "Harry" and w.choice("Voice") == "Zoë the loud", (first, w.choice("Voice")))
    w.set_text("hello")
    told = new_text(p, lambda: key("F5"))
    check("it is still the same voice", told and told[0]["settings"].get("synthesis_voice") == "Betty", told)
    path = os.path.join(p.home, "names")
    w.menu("Speech", "b")
    check("the window for the file", w.dialog("Back up voice names"), desk.active_title())
    key("ctrl+a")
    desk.write(path)
    key("Return")
    words = w.message_words()
    check("Backed up", "Backed up 1 voice name." in words, words)
    key("Return")
    data = open(path + ".savn", "rb").read() if os.path.exists(path + ".savn") else b""
    check("the file is the one Windows writes", data == "Speakalive Voice Names 1\r\nBetty\tZoë the loud\r\n".encode("cp1252"), data)
    key("ctrl+r")
    w.dialog("Rename voice: Betty")
    key("ctrl+a", "BackSpace")
    check("an empty name brings the old one back", close(w) and w.says("Voice name reset to original") and w.choice("Voice") == "Betty", (w.status(), w.choice("Voice")))
    for content, words in ((b"", "That file is empty or too large to be a voice-names backup."), (b"Something\r\n", "That file is not a Speakalive voice-names backup."),
                           (b"Speakalive Voice Names 1\r\n", "That backup did not contain any voice names."),
                           (data + b"Nobody\tSomebody\r\n", "Restored 2 voice names. Names for voices that are not installed here are kept for when they are.")):
        with open(path + "-x.savn", "wb") as out:
            out.write(content)
        w.menu("Speech", "r")
        w.dialog("Restore voice names")
        key("ctrl+l")
        desk.write(path + "-x.savn")
        key("Return")
        said = w.message_words()
        check(words[:40], words in said, (said, desk.active_title()))
        key("Return")
        time.sleep(0.4)
    check("the name is back", w.choice("Voice") == "Zoë the loud", w.choice("Voice"))
    check("it leaves", quit_program(p, w), p.printed())


class Pages(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        pages = {"/page.html": b"<html><head><style>x</style></head><body><h1>A caf\xe9</h1><p>One &amp; two</p></body></html>", "/empty.html": b"<html><body></body></html>", "/none": b""}
        if self.path == "/moved":
            self.send_response(302)
            self.send_header("Location", "/page.html")
            self.end_headers()
            return
        if self.path == "/slow":
            time.sleep(20)
            return
        if self.path == "/drip":                    # never a pause of 15 seconds, and never an end
            self.send_response(200)
            self.send_header("Content-Type", "text/html")
            self.end_headers()
            try:
                for _ in range(20):
                    self.wfile.write(b"word ")
                    self.wfile.flush()
                    time.sleep(2)
            except OSError:
                pass
            return
        self.send_response(200 if self.path in pages else 404)
        self.send_header("Content-Type", "text/html")
        self.end_headers()
        self.wfile.write(pages.get(self.path, b"<p>Not found, says the server.</p>"))

    def log_message(self, *_):
        pass


def message(w, seconds=8):
    return w.message_words(seconds)


def files():
    r.part("web pages")
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    port = server.server_address[1]
    p = new_program("files")
    w = open_program(p)

    def page(address, open_it=lambda: key("ctrl+w")):
        open_it()
        w.dialog("Open Web Page")
        desk.write(address)
        key("Return")

    w.menu("File", "w")
    check("the menu entry", w.dialog("Open Web Page"), desk.active_title())
    entry = atspi.focused(w.top("Open Web Page"))
    check("its field has a name", entry and atspi.name(entry) == "Web page address (URL):", entry and atspi.name(entry))
    check("Escape", close(w, "Escape"))
    page(f" 127.0.0.1:{port}/moved ")
    check("a page is loaded", w.says("Web page loaded - press F5 to speak") and w.text() == "A café\nOne & two", (w.status(), w.text()))
    check("the focus is in the text", w.in_text())
    told = new_text(p, lambda: key("F5"))
    check("and it is read", told and told[0]["said"] == "A café One & two", told)
    page(f"http://127.0.0.1:{port}/other")
    check("an error page is a page", w.says("Web page loaded") and wait(lambda: "says the server" in w.text(), 3), w.text())
    page(f"http://127.0.0.1:{port}/empty.html")
    words = message(w)
    check("a page without text", "but no readable text was found in it." in words and "26 bytes" in words, words)
    key("Return")
    page("http://127.0.0.1:9/")
    words = message(w)
    check("nobody answers", "Could not load that web page (network error 7" in words, words)
    key("Return")
    began = time.monotonic()
    page(f"http://127.0.0.1:{port}/slow")
    words = message(w, 40)
    check("a page that does not come is given up after 15 seconds", "Could not load that web page (network error 28" in words and 14 < time.monotonic() - began < 19, (words, time.monotonic() - began))
    key("Return")
    began = time.monotonic()
    page(f"http://127.0.0.1:{port}/drip")
    words = message(w, 40)
    check("one that does not end after 25", "The web page took too long to respond and was given up." in words and 24 < time.monotonic() - began < 29, (words, time.monotonic() - began))
    key("Return")
    w.back()

    r.part("saving the text")
    w.set_text("Some text to keep.")
    path = os.path.join(p.home, "Documents", "note")
    key("ctrl+s")
    check("Ctrl+S", w.dialog("Save text"), desk.active_title())
    desk.write(path)
    key("Return")
    check("saved, with its ending", w.says("Text saved") and desk.read(path + ".txt") == "Some text to keep.", (w.status(), os.listdir(p.home + "/Documents")))
    w.set_text("Another text.")
    w.menu("File", "s")
    w.dialog("Save text")
    desk.write(path + ".txt")
    key("Return")
    box = w.words("Confirm Save As")
    check("it asks before it replaces a file", "note.txt already exists." in box, box)
    key("alt+n")
    check("No goes back to the window", w.dialog("Save text"), w.front())
    key("Return")
    w.dialog("Confirm Save As")
    key("alt+y")
    check("Yes replaces it", wait(lambda: desk.read(path + ".txt") == "Another text.", 5) and w.back(), desk.read(path + ".txt"))

    r.part("saving the sound")
    w.set_text(" ".join(WORDS))
    folder = os.path.join(p.home, "Documents")

    def save(name, open_it=lambda: key("ctrl+shift+s")):
        open_it()
        w.dialog("Save spoken audio")
        desk.write(os.path.join(folder, name))
        key("Return")

    def notified():
        return desk.read(base + "/notifications.txt")

    save("mono", lambda: w.menu("File", "a"))
    check("saved", w.says("Audio saved") and wait(lambda: "Speakalive|speakalive|Speakalive|Audio saved: mono.wav" in notified(), 3), (w.status(), notified()))
    check("the focus is in the text", w.back() and w.in_text())

    def look(name, channels):
        try:
            with wave.open(os.path.join(folder, name)) as f:
                pcm = np.frombuffer(f.readframes(f.getnframes()), np.int16)
                return f.getnchannels() == channels and f.getframerate() == 16000 and f.getsampwidth() == 2 and len(pcm) == channels * 20 * 3200 and \
                    abs(pcm.astype(int)).max() > 8000 and (channels == 1 or (pcm[::2] == pcm[1::2]).all())
        except (OSError, wave.Error, EOFError) as problem:
            print(problem)
            return False

    check("a WAV file with every word", look("mono.wav", 1))
    w.menu("File", "t")
    check("Save Audio in Stereo", w.says("Audio will be saved in stereo"), w.status())
    save("both.wav")
    check("in stereo", wait(lambda: look("both.wav", 2), 5) and w.says("Audio saved"))
    key("ctrl+shift+s")
    w.dialog("Save spoken audio")
    desk.write("short")
    key("Return")
    check("only a name is enough: the last folder, and the type of the list", wait(lambda: os.path.exists(folder + "/short.wav"), 5), os.listdir(folder))
    w.back()
    save("small.mp3")
    check("MP3 by its name", wait(lambda: "small.mp3" in notified(), 8), notified())
    decoded = subprocess.run(["lame", "--quiet", "--decode", folder + "/small.mp3", folder + "/decoded.wav"], capture_output=True, text=True)
    length = channels = 0
    if not decoded.returncode:
        with wave.open(folder + "/decoded.wav") as f:
            length, channels = f.getnframes() / f.getframerate(), f.getnchannels()
    check("it is a real one", not decoded.returncode and abs(length - 4) < 0.2 and channels == 2, (length, channels, decoded.stderr))
    key("ctrl+shift+s")
    w.dialog("Save spoken audio")
    desk.write(folder + "/chosen")
    kinds = w.one("combo box", "Save as type", w.top("Save spoken audio"))
    check("the list of kinds has a name", kinds)
    key("alt+t")
    time.sleep(0.2)
    before = w.front()
    key("Down")
    time.sleep(0.2)
    chosen = atspi._safe(kinds.get_name)
    key("alt+s")
    check("MP3 by the list", wait(lambda: os.path.exists(folder + "/chosen.mp3"), 8), (before, chosen, w.front()))
    w.home()
    w.back()
    w.menu("File", "t")
    check("back to mono", w.says("Audio will be saved in mono"), w.status())

    r.part("a save that takes a while")
    key("ctrl+shift+Tab")
    w.says("Engine: slow")
    desk.paste(" ".join(WORDS * 25))
    key("alt+s", "ctrl+a", "ctrl+v")
    check("a long text is pasted", wait(lambda: len(w.text().split()) == 500, 3), len(w.text().split()))
    save("long.wav")
    box = w.dialog("Saving Audio")
    box or r.note("in front", w.front())
    words = [atspi._safe(c.get_name, default="") for c in atspi.walk(box) if atspi.role(c) in ("label", "progress bar")] if box else []
    check("its window", words[:2] == ["Saving audio to long.wav", "Progress"], words)
    focus = wait(lambda: atspi.focused(w.top("Saving Audio")), 3)
    check("the focus is on Cancel", focus and atspi.name(focus) == "Cancel", focus and atspi.name(focus))
    bar = w.one("progress bar", below=box)
    first = atspi.Atspi.Value.get_current_value(bar)
    time.sleep(0.8)
    bar.clear_cache()
    check("the bar moves", atspi.Atspi.Value.get_current_value(bar) > first)
    desk.run("xdotool", "search", "--onlyvisible", "--name", "^Speakalive$", "windowactivate", "--sync")
    key("ctrl+Tab")
    time.sleep(0.3)
    check("the engine cannot be changed now", w.tab() == "slow", w.tab())
    key("alt+F4")
    check("nor the program be left", w.says("Please wait - finish saving audio before exiting") and not p.ended(0.5), w.status())
    w.one("page tab list").grab_focus()
    key("Left")
    check("nor by its tab", w.says("Please wait - saving audio") and w.tab() == "slow", (w.status(), w.tab()))
    desk.run("xdotool", "search", "--onlyvisible", "--name", "^Saving Audio$", "windowactivate", "--sync")
    key("Escape")
    check("Escape cancels", w.says("Save cancelled") and w.back() and w.in_text(), w.status())
    time.sleep(0.5)
    check("no file is left", not [f for f in os.listdir(folder) if f.startswith("long")], os.listdir(folder))
    key("ctrl+Tab", "ctrl+Tab")                # past the one that does not start
    w.says("Engine: something")
    save("own.wav")
    words = message(w)
    check("an engine that keeps its sound", "Saving to a file is not supported for this engine." in words, words)
    key("Return")
    check("no file is left of it", w.says("Save failed") and "own.wav" not in os.listdir(folder), (w.status(), os.listdir(folder)))
    w.set_text("")
    key("ctrl+shift+s")
    words = message(w)
    check("without a text", "Type some text to save first." in words, words)
    key("Return")
    check("it leaves", quit_program(p, w), p.printed())


def colour(w):
    """The colour of the text box, in the middle."""
    box = atspi.Atspi.Component.get_extents(w.text_box(), atspi.Atspi.CoordType.SCREEN)
    out = desk.run("import", "-window", "root", "-crop", f"1x1+{box.x + box.width // 2}+{box.y + box.height // 2}", "-depth", "8", "txt:-")
    return re.search(r"#([0-9A-F]{6})", out)[1].lower() if re.search(r"#([0-9A-F]{6})", out) else out


def look_and_end():
    r.part("dark and light")
    p = new_program("look")
    w = open_program(p)
    light = colour(w)
    check("light at first", light == "ffffff", light)

    def scheme(number):
        with open(base + "/scheme", "w") as out:
            out.write(str(number))

    scheme(1)
    check("it follows the desktop into the dark", wait(lambda: colour(w) == "2d2d2d", 5), colour(w))
    scheme(0)
    check("and back", wait(lambda: colour(w) == "ffffff", 5), colour(w))
    w.menu("View", "d")
    check("Dark Mode by hand", w.says("Dark mode on") and wait(lambda: colour(w) == "2d2d2d", 5), (w.status(), colour(w)))
    w.menu("View")
    checked = {atspi._safe(c.get_name): atspi.has(c, S.CHECKED) for c in atspi.walk(w.app) if atspi.role(c) == "check menu item" and "Dark" in atspi._safe(c.get_name, default="")}
    check("it no longer follows", checked == {"Dark Mode": True, "Follow OS Dark Mode": False}, checked)
    key("Escape", "Escape")
    w.menu("View", "f")
    check("Follow OS Dark Mode", w.says("Following OS dark mode") and wait(lambda: colour(w) == "ffffff", 5), (w.status(), colour(w)))
    w.menu("View", "f")
    check("and not", w.says("No longer following OS dark mode"), w.status())
    scheme(1)
    time.sleep(1)
    check("then the desktop changes nothing", colour(w) == "ffffff", colour(w))
    scheme(0)
    w.menu("View", "f")
    w.menu("Help", "a")
    words = w.words("About Speakalive")
    check("About", "Speakalive version 2002.3.1\nBy Seediffusion.\nAt the speed of light" in words, words)
    close(w)

    r.part("only one of it")
    w.set_text("kept text")
    second = subprocess.run([command], env=p.env, timeout=20)
    time.sleep(0.5)
    check("a second start ends at once, and the window is in front", not second.returncode and len(atspi.windows(w.app)) == 1 and desk.active_title() == desk.TITLE and w.text() == "kept text")

    r.part("leaving")
    key("alt+r", "Right", "Right", "alt+p", "Left", "alt+u", "Left", "alt+v", "Down")
    key("alt+F4")
    words = message(w)
    check("it asks about the text", "You have unsaved text." in words and "Save it before exiting?" in words, words)
    key("Escape")
    check("Escape stays", w.back() and not p.ended(0.3))
    w.menu("File", "x")
    message(w)
    key("alt+y")
    check("Yes opens the window for the file", w.dialog("Save text"), desk.active_title())
    key("Escape")
    check("Escape there stays too", w.back() and not p.ended(0.3))
    key("alt+F4")
    message(w)
    key("alt+y")
    w.dialog("Save text")
    desk.write(p.home + "/end.txt")
    key("Return")
    check("saved, and left", p.ended() and p.process.returncode == 0 and desk.read(p.home + "/end.txt") == "kept text", p.printed())
    keep = p.settings()
    check("the settings are kept", (keep.get("Rate"), keep.get("Pitch"), keep.get("Volume"), keep.get("Engine"), keep.get("Voice")) == ("12", "9", "99", "klattara", "Harry"), keep)
    check("no text to recover", not os.path.exists(p.recovery()))
    w = open_program(p)
    check("they are there again", (w.value("Rate"), w.value("Pitch"), w.value("Volume"), w.choice("Voice"), w.text()) == (2, -1, 99, "Harry", ""), (w.value("Rate"), w.choice("Voice")))
    key("ctrl+shift+Tab")
    w.says("Engine: slow")
    check("a window without text just closes", quit_program(p, w))
    w = open_program(p)
    check("the engine is kept too", w.tab() == "slow", w.tab())
    quit_program(p, w)
    p.engines([p.tone("klattara", VOICES)], "klattara")
    w = open_program(p)
    check("another engine speaks while that one is missing", w.choice("Voice") in [v[0] for v in VOICES], w.choice("Voice"))
    quit_program(p, w)
    check("and the choice stays", (p.settings().get("Engine"), p.settings().get("Voice")) == ("slow", "Slow"), p.settings())
    p.engines([p.tone("klattara", VOICES), p.tone("slow", [("Slow", "en", "none")], "pace 60")], "klattara")
    w = open_program(p)
    check("it is back when the engine is", w.tab() == "slow", w.tab())

    r.part("a text after an accident")
    w.set_text("precious text")
    check("it is kept within ten seconds", wait(lambda: desk.read(p.recovery()) == "precious text", 12))
    os.killpg(p.process.pid, signal.SIGKILL)
    p.ended()
    p.start()
    p.wait_for_window()
    w = Window()
    words = message(w)
    check("it asks", "Speakalive did not close properly last time." in words and "Recover the text you were working on?" in words, words)
    key("Return")
    check("the text is back", w.says("Recovered text from the last session") and w.text() == "precious text", (w.status(), w.text()))
    os.kill(p.process.pid, signal.SIGTERM)
    check("the end of the session", p.ended() and desk.read(p.recovery()) == "precious text", desk.read(p.recovery()))
    p.start()
    p.wait_for_window()
    w = Window()
    check("it says what No does", "No deletes it." in message(w))
    key("Escape")
    check("Escape loses nothing", w.says("Recovered text from the last session") and w.text() == "precious text", (w.status(), w.text()))
    os.kill(p.process.pid, signal.SIGTERM)
    p.ended()
    p.start()
    p.wait_for_window()
    w = Window()
    message(w)
    key("alt+n")
    time.sleep(0.5)
    check("No throws it away", w.back() and w.text() == "" and not os.path.exists(p.recovery()))
    check("it leaves", quit_program(p, w), p.printed())


def other_systems():
    r.part("no engine at all")
    p = new_program("none", lambda p: [("gone", "/nowhere/sd_gone", "")], "")
    p.start()
    p.wait_for_window()
    w = Window()
    words = message(w)
    check("it says so", "Speakalive could not find any speech engines on this computer, so it cannot speak." in words, words)
    key("Return")
    check("the text box works", w.back() and w.in_text() and w.says("No speech engines found on this system"), w.status())
    buttons = [atspi.has(w.one("push button", n) or w.one("button", n), S.SENSITIVE) for n in ("Speak (F5)", "Play/Pause (F6)", "Stop (F7)")]
    check("the buttons that would speak are off", buttons == [False] * 3, buttons)
    check("it leaves", quit_program(p, w), p.printed())

    r.part("a Speech Dispatcher whose settings name no engine")
    p = new_program("found", lambda p: [], "")
    own = os.path.join(p.home, ".local", "libexec", "speech-dispatcher-modules")
    os.makedirs(own)
    settings = os.path.join(p.home, ".config", "speech-dispatcher", "modules")
    for name, more in (("mine", ()), ("bad", ("broken",))):
        engine = p.tone(name, [("Me", "en", "none")], *more)
        os.symlink(engine[1], f"{own}/sd_{name}")
        with open(f"{settings}/{name}.conf", "w") as out:
            out.write(engine[2])
    w = open_program(p)
    check("those that start are there", wait(lambda: "mine" in w.tabs() and "eSpeak NG" in w.tabs(), 15) and "bad" not in w.tabs() and "dummy" not in w.tabs(), w.tabs())
    check("it leaves", quit_program(p, w), p.printed())


PARTS = {f.__name__: f for f in (speaking, words_and_menus, files, look_and_end, other_systems)}
for name, part in PARTS.items():
    if not only or name in only:
        try:
            part()
        except Exception as problem:                 # the other parts are still worth a look
            import traceback
            traceback.print_exc(file=sys.stdout)
            check(f"{name} came to its end", False, repr(problem))
            desk.Program.stop_all()
            time.sleep(1)
r.end()
