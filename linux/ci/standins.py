"""Two services of a desktop, for the tests: the one that shows notifications, and the setting "dark" that desktops share (the portal).

    python standins.py FOLDER       writes each notification into FOLDER/notifications.txt; the number in FOLDER/scheme is the setting: 0 none, 1 dark, 2 light"""
import os
import sys

from gi.repository import Gio, GLib

folder = sys.argv[1]
XML = """<node>
<interface name="org.freedesktop.Notifications">
 <method name="Notify"><arg type="s" direction="in"/><arg type="u" direction="in"/><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="s" direction="in"/>
  <arg type="as" direction="in"/><arg type="a{sv}" direction="in"/><arg type="i" direction="in"/><arg type="u" direction="out"/></method>
</interface>
<interface name="org.freedesktop.portal.Settings">
 <method name="Read"><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="out"/></method>
 <signal name="SettingChanged"><arg type="s"/><arg type="s"/><arg type="v"/></signal>
</interface></node>"""


def scheme() -> int:
    try:
        return int(open(os.path.join(folder, "scheme")).read())
    except (OSError, ValueError):
        return 0


def called(_bus, _sender, _path, _interface, method, values, answer):
    if method == "Notify":
        name, _old, icon, title, text = values.unpack()[:5]
        with open(os.path.join(folder, "notifications.txt"), "a") as out:
            out.write(f"{name}|{icon}|{title}|{text}\n")
        answer.return_value(GLib.Variant("(u)", (1,)))
    elif values.unpack() == ("org.freedesktop.appearance", "color-scheme"):
        answer.return_value(GLib.Variant("(v)", (GLib.Variant("v", GLib.Variant("u", scheme())),)))
    else:
        answer.return_dbus_error("org.freedesktop.portal.Error.NotFound", "Requested setting not found")


last = scheme()


def look(bus):
    global last
    if scheme() != last:
        last = scheme()
        bus.emit_signal(None, "/org/freedesktop/portal/desktop", "org.freedesktop.portal.Settings", "SettingChanged",
                        GLib.Variant("(ssv)", ("org.freedesktop.appearance", "color-scheme", GLib.Variant("u", last))))
    return True


def have_bus(bus, _name):
    for interface in Gio.DBusNodeInfo.new_for_xml(XML).interfaces:
        path = "/org/freedesktop/Notifications" if interface.name.endswith("Notifications") else "/org/freedesktop/portal/desktop"
        bus.register_object(path, interface, called, None, None)
    GLib.timeout_add(100, look, bus)
    Gio.bus_own_name_on_connection(bus, "org.freedesktop.portal.Desktop", Gio.BusNameOwnerFlags.NONE, None, None)


Gio.bus_own_name(Gio.BusType.SESSION, "org.freedesktop.Notifications", Gio.BusNameOwnerFlags.NONE, have_bus, lambda *_: open(os.path.join(folder, "ready"), "w").close(), None)
GLib.MainLoop().run()
