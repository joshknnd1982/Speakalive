"""Speakalive's window as a screen reader sees it, and as a person without a mouse uses it."""
import time

import atspi
import desk
from atspi import S


class Window:
    def __init__(self):
        self.app = atspi.program("speakalive")

    def top(self, title=desk.TITLE):
        """The window with this title. Messages may have the title of the main window: see message()."""
        for w in atspi.windows(self.app):
            if atspi._safe(w.get_name) == title and (title != desk.TITLE or atspi.role(w) == "frame"):
                return w
        return None

    def message(self, seconds: float = 8):
        """The message that is in front, once one is."""
        return desk.wait(lambda: next((x for x in atspi.windows(self.app) if atspi.role(x) == "alert"), None), seconds)

    def message_words(self, seconds: float = 8) -> str:
        box = self.message(seconds)
        return " ".join(atspi._safe(c.get_name, default="") for c in atspi.walk(box) if atspi.role(c) == "label") if box else ""

    def one(self, role, name=None, below=None):
        for c in atspi.walk(below or self.top()):
            if atspi.role(c) == role and (name is None or atspi.name(c).rstrip(":") == name):
                return c
        return None

    def text_box(self):
        for c in atspi.walk(self.top()):
            if atspi.role(c) == "text" and atspi.has(c, S.MULTI_LINE):
                return c
        return None

    def text(self) -> str:
        return atspi.text(self.text_box())

    def status(self) -> str:
        bar = self.one("status bar")
        if bar:
            bar.clear_cache()
        return atspi._safe(bar.get_name, default="") if bar else ""

    def says(self, words: str, seconds: float = 8) -> bool:
        """The status bar shows this, now or soon."""
        return bool(desk.wait(lambda: words in self.status(), seconds))

    def value(self, name: str):
        """What a slider is set to."""
        slider = self.one("slider", name)
        slider.clear_cache()
        return round(atspi.Atspi.Value.get_current_value(slider))

    def choice(self, name: str) -> str:
        """What is chosen in a list that opens."""
        box = self.one("combo box", name)
        if not box:
            return ""
        box.clear_cache()
        return atspi._safe(box.get_name, default="")

    def tabs(self) -> list:
        return [atspi._safe(c.get_name, default="") for c in atspi.walk(self.top()) if atspi.role(c) == "page tab"]

    def tab(self) -> str:
        for c in atspi.walk(self.top()):
            if atspi.role(c) == "page tab" and atspi.has(c, S.SELECTED):
                return atspi._safe(c.get_name, default="")
        return ""

    def selected(self) -> tuple:
        """The part of the text that is selected."""
        box = self.text_box()
        found = atspi._safe(atspi.Atspi.Text.get_selection, box, 0) if atspi._safe(atspi.Atspi.Text.get_n_selections, box, default=0) else None
        return (found.start_offset, found.end_offset) if found else (0, 0)

    def dialog(self, title: str, seconds: float = 8):
        """The window with this title, once it is in front."""
        return desk.wait(lambda: desk.active_title() == title and self.top(title), seconds)

    def words(self, title: str, seconds: float = 8) -> str:
        """The text of a message with this title, or nothing if none comes."""
        box = self.dialog(title, seconds)
        return "\n".join(atspi._safe(c.get_name, default="") for c in atspi.walk(box) if atspi.role(c) == "label") if box else ""

    def back(self, seconds: float = 5) -> bool:
        """The main window is in front again, and a control in it has the focus."""
        ok = desk.wait(lambda: desk.active_title() == desk.TITLE and len(atspi.windows(self.app)) == 1, seconds)
        return bool(ok and desk.wait(lambda: atspi.focused(self.top()), 3))

    def front(self) -> tuple:
        """For a report: what is in front, what has the focus, and what stands there."""
        out = []
        for x in atspi.windows(self.app):
            c = atspi.focused(x)
            out.append((atspi.role(x), atspi._safe(x.get_name), "focus: %s %s" % (atspi.role(c), atspi.name(c)) if c else "no focus",
                        [(atspi.name(y), atspi.text(y) if atspi.role(y) == "text" else atspi._safe(y.get_name)) for y in atspi.walk(x) if atspi.role(y) in ("text", "combo box", "label")][:8]
                        if atspi._safe(x.get_name) != desk.TITLE or atspi.role(x) != "frame" else self.status()))
        return desk.active_title(), out

    def home(self) -> None:
        """Closes what is still open after something went wrong."""
        for _ in range(4):
            if len(atspi.windows(self.app)) > 1:
                desk.key("Escape")
                time.sleep(0.4)

    def in_text(self) -> bool:
        return bool(desk.wait(lambda: atspi.has(self.text_box(), S.FOCUSED), 3))

    def menu(self, menu: str, *keys: str) -> None:
        """Opens a menu by F10 and its letter, and presses these keys in it."""
        desk.key("F10")
        time.sleep(0.15)
        desk.key(menu[0].lower())
        time.sleep(0.25)
        for one in keys:
            desk.key(one)
        time.sleep(0.2)

    def set_text(self, text: str) -> None:
        """Types a text into the empty box."""
        self.text_box().grab_focus() if not atspi.has(self.text_box(), S.FOCUSED) else None
        desk.key("ctrl+a", "BackSpace")
        desk.write(text)
        desk.wait(lambda: self.text() == text, 5)
