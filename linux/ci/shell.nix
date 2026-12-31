# What the tests on GitHub Actions need (.github/workflows/nix.yml): a small
# desktop without a screen, with an accessibility bus, Orca, two sound servers
# that play into nothing, and Python to press the keys and to listen.
{ pkgs ? import <nixpkgs> { } }:

let
  python = pkgs.python3.withPackages (ps: [
    ps.pygobject3 # reads the windows of the program from outside
    ps.numpy # looks at the sound
  ]);
  schemas = p: "${p}/share/gsettings-schemas/${p.name}";
in
pkgs.mkShellNoCC {
  packages = [
    python
    pkgs.speechd
    pkgs.pulseaudio
    pkgs.pipewire
    pkgs.wireplumber
    pkgs.lame
    pkgs.xvfb-run
    pkgs.xorg-server
    pkgs.xdotool
    pkgs.xprop
    pkgs.xclip
    pkgs.imagemagick
    pkgs.dbus
    pkgs.marco # the window manager of Sona's desktop
    pkgs.orca
    pkgs.at-spi2-core
    pkgs.glib
    pkgs.procps
  ];
  shellHook = ''
    export XDG_DATA_DIRS=${schemas pkgs.marco}:${schemas pkgs.gtk3}:${schemas pkgs.gsettings-desktop-schemas}:''${XDG_DATA_DIRS:-/usr/share}
    export GI_TYPELIB_PATH=${
      pkgs.lib.makeSearchPath "lib/girepository-1.0" [
        pkgs.at-spi2-core
        pkgs.glib.out
        pkgs.gobject-introspection-unwrapped
      ]
    }
    export DBUS_SESSION_CONF=${pkgs.dbus}/share/dbus-1/session.conf
    export SPEECHD=${pkgs.speechd}
  '';
}
