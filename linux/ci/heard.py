"""What does a screen reader say in the installed program, do the keys still reach it, and do the two voices leave each other alone?

    heard.py orca|linda PROGRAM READER...

Every line shows what was pressed and what the screen reader said because of it."""
import re
import sys
import time

import desk
from window import Window

which, command, reader_command = sys.argv[1], sys.argv[2], sys.argv[3:]
r = desk.Report()
check = r.check
folder = desk.fresh_folder("heard-" + which)
desk.accessible()
sound = desk.Sound(folder)
ear = desk.Ear(sound)
reader = desk.Reader(which, reader_command, folder)
check(f"{which} starts", reader.ready(), desk.read(reader.printed)[-1500:])
VOICES = [("Paul", "en-US", "none"), ("Betty", "en-US", "none"), ("Karl", "de", "none")]
p = desk.Program(command, folder, sound)
p.engines([p.tone("klattara", VOICES), p.tone("something", [("Only", "en", "none")], "own"), p.tone("slow", [("Slow", "en", "none"), ("Slower", "en", "none")], "pace 60")], "klattara")
before = len(desk.read(reader.log))
p.start()
check("the window comes up", p.wait_for_window(), p.printed())
time.sleep(3)
w = Window()


def shown(keys, said):
    print(f"        {keys}: {said}", flush=True)
    return " | ".join(said)


def press(*keys, seconds=1.3):
    return shown(" ".join(keys), reader.after(lambda: desk.key(*keys), seconds))


def write(text, seconds=1.5):
    return shown(f"typed {text!r}", reader.after(lambda: desk.write(text), seconds))


def plain(text):
    return re.sub(r"[^a-z0-9]+", " ", text.lower()).strip()


def hears(what, said, *words):
    missing = [x for x in words if plain(x) not in plain(said)]
    return check(what, not missing, f"missing {missing} in {said!r}" if missing else "")


def not_a_word(what, said):
    """Orca names the keys that are pressed, as it is set at its start. Nothing else may come."""
    said = [x for x in said if x not in ("F5", "F6", "F7")]
    return check(what, not said, said)


start = shown("at the start", reader.new())
hears("the title and the text box", start, "Speakalive", "Text to speak")
if not check("and nothing else", "combo box" not in start and "English" not in start, start) and which == "orca":
    print("\n".join(reader.events_told(before)[:300]), flush=True)
r.part("control by control")
for name, *more in (("Rate", "0"), ("Pitch", "0"), ("Volume", "100"), ("Reset Sliders", "button"), ("Speak F5", "button"), ("Play Pause F6", "button"), ("Stop F7", "button")):
    hears(name, press("Tab"), name, *more)
said = press("Tab")
hears("the tabs", said, "Klattara", "tab")
hears("the languages", press("Tab"), "Language", "English, United States")
hears("the voices", press("Tab"), "Voice", "Betty")
hears("another voice", press("Down"), "Paul")
hears("and back", press("Up"), "Betty")
hears("the text box again", press("Tab"), "Text to speak")
r.part("the letters with Alt, and the sliders")
hears("Alt+R", press("alt+r"), "Rate")
hears("an arrow key", press("Right"), "1")
hears("Alt+P", press("alt+p"), "Pitch")
press("Left")
hears("Alt+U", press("alt+u"), "Volume")
hears("Page Up", press("Prior"), "80")
hears("Alt+E", press("alt+e", seconds=2), "Sliders reset to default")
hears("Alt+L", press("alt+l"), "Language")
hears("another language", press("Down"), "German")
press("Up")
hears("Alt+V", press("alt+v"), "Voice")
hears("Alt+S", press("alt+s"), "Text to speak")
r.part("messages")
hears("nothing to speak", press("F5", seconds=2), "Nothing to speak - type some text first")
said = press("ctrl+Tab", seconds=2)
hears("another engine", said, "Engine: something")
if which == "linda":                      # Orca also names each tab that is chosen, wherever the focus is
    check("the screen reader stays in the text", "tab control" not in said, said)
hears("and back", press("ctrl+shift+Tab", seconds=2), "Engine: Klattara")
press("alt+v")                             # lists that are filled anew keep quiet, and what the user chooses in them is told
hears("a choice in a list", press("Down"), "Paul")
press("alt+s")
said = press("ctrl+shift+Tab", seconds=2)
hears("the engine before the first is the last", said, "Engine: slow")
check("the lists say nothing by themselves", "combo box" not in said, said)
press("alt+v")
hears("a choice in the same row as the one before", press("Down"), "Slower")
press("alt+s")
said = press("ctrl+Tab", seconds=2)
hears("the first engine after the last", said, "Engine: Klattara")
check("its lists say nothing either", "combo box" not in said and "Paul" not in said, said)
hears("its voice is still there", press("alt+v"), "Paul")
hears("and the first one again", press("Up"), "Betty")
press("alt+s")
r.part("the menus")
press("F10")
hears("back in the text after a menu", press("Escape"), "Text to speak")
hears("typing is heard after a change of the engine", write("ab"), "a", "b")
press("BackSpace"), press("BackSpace")
press("alt+f")
for _ in range(6):
    press("Down")
press("Right")
speech = [press("Down") for _ in range(19)]
hears("the entries of Speech", " ".join(speech), "Pause", "Stop", "Speak Date", "Speak Time", "Next Engine", "Previous Engine", "Rename Voice", "Back Up Voice Names", "Restore Voice Names",
      "Speak as XML", "Speak Copied Text", "Available Tags", "Audio Output Device", "Highlight Spoken Word", "Reset Sliders")
hears("a menu entry tells its key", " ".join(speech), "F6", "F7", "ctrl r")
hears("and whether it is on", " ".join(speech), "checked")
press("Right")
hears("View", press("Down") + press("Down"), "Follow OS Dark Mode")
press("Right")
press("Escape"), press("Escape")
w.back()
for keys, name in ((("F10", "Right", "Down", "h"), "Spoken word highlighting on"), (("F10", "s", "h"), "Spoken word highlighting off"), (("F10", "s", "c"), "Now speaking text you copy"),
                   (("F10", "s", "c"), "No longer speaking copied text"), (("alt+f", "t"), "Audio will be saved in stereo"), (("alt+f", "t"), "Audio will be saved in mono"),
                   (("F10", "v", "d"), "Dark mode on"), (("F10", "v", "f"), "Following OS dark mode"),
                   (("F10", "s", "x", "x", "Return"), "XML SSML markup disabled"), (("F10", "s", "x", "x", "Return"), "XML SSML markup enabled")):
    hears(name, press(*keys, seconds=2.2), name)
r.part("windows")
said = press("ctrl+r", seconds=2.2)
hears("Rename Voice", said, "Rename voice: Betty", "Friendly name", "Leave blank to use the voice's original name")
write("Molly")
hears("renamed", press("Return", seconds=2), "Voice renamed")
hears("the new name", press("alt+v"), "Molly")
press("alt+s")
said = press("ctrl+w", seconds=2.2)
hears("Open Web Page", said, "Open Web Page", "Web page address")
press("Escape")
said = press("F10", "s", "a", seconds=2.5)
hears("Available Tags", said, "Klattara markup tags", "speed 400")
check("the first tag is said once", said.count("[:speed 400]") == 1, said.count("[:speed 400]"))
hears("a tag and what it does", press("Down") + press("Up"), "Set the")
press("Escape")
write("<b>hello")
said = press("F5", seconds=2.5)
hears("a mistake in the markup", said, "markup error", "The tag <b> was opened but never closed - add a matching </b>.")
hears("back in the text", press("Return", seconds=2), "Text to speak")
said = press("alt+h", "a", seconds=2.5)
hears("About", said, "About Speakalive", "version 2002.3.1", "By Seediffusion")
press("Return")
r.part("files")
said = press("ctrl+s", seconds=2.5)
hears("Save Text", said, "Save text", "Name")
write(p.home + "/Documents/a.txt", 2)
hears("saved", press("Return", seconds=2), "Text saved")
desk.key("ctrl+a", "BackSpace")
write("alpha bravo charlie")
said = press("ctrl+shift+s", seconds=2.5)
hears("Save to Audio File", said, "Save spoken audio")
hears("the list of kinds", press("alt+t", seconds=2), "Save as type", "Wave audio")
press("Escape")
press("Escape")
w.back()
press("ctrl+shift+s", seconds=2)
write(p.home + "/Documents/a.wav", 2)
hears("the end of a save", press("Return", seconds=3), "Audio saved: a.wav")
press("ctrl+shift+Tab", seconds=2)
desk.key("alt+s", "ctrl+a", "BackSpace")
write(" ".join(["word"] * 60))
press("ctrl+shift+s", seconds=2)
write(p.home + "/Documents/b.wav", 2)
said = press("Return", seconds=2.5)
hears("the window of a longer save", said, "Saving Audio", "Cancel")
hears("cancelled", press("Return", seconds=0.3) + press("Escape", seconds=2.5), "Save cancelled")
r.part("both voices at once")
press("ctrl+Tab", seconds=2)
words = "alpha bravo charlie delta echo foxtrot golf hotel india juliet kilo lima mike november oscar papa quebec romeo sierra tango"
desk.key("alt+s", "ctrl+a", "BackSpace")
write(words, 2)
reader.new()
mark = ear.now()
said = reader.after(lambda: desk.key("F5"), 1)
not_a_word("F5 makes the screen reader say nothing into the speech", said)
for keys in (("Tab",), ("Tab",), ("alt+v",), ("alt+s",)):
    check(f"it still reads after {keys[0]}", press(*keys, seconds=0.5))
check("the program speaks on to its end", w.says("Ready", 15), w.status())
heard = ear.tones(mark)
check("and not one word of it is lost", heard == list(range(20)), heard)
not_a_word("nor does F6 make it talk", reader.after(lambda: desk.key("F6"), 1))
press("F6", seconds=0.6)
not_a_word("nor F7", reader.after(lambda: desk.key("F7"), 1))
hears("leaving with a text", press("alt+F4", seconds=2.5), "You have unsaved text", "Save it before exiting")
desk.key("alt+n")
check("it leaves", p.ended(), p.printed())
r.part("four more starts")
for _ in range(4):
    reader.new()
    before = len(desk.read(reader.log))
    p.start()
    p.wait_for_window()
    time.sleep(3)
    start = shown("at the start", reader.new())
    hears("the title and the text box", start, "Speakalive", "Text to speak")
    check("and nothing else", "combo box" not in start and "English" not in start, start)
    desk.key("alt+F4")
    check("it leaves", p.ended(), p.printed())
r.end()
