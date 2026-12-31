# Speakalive for Linux, as a Nix package:
#
#   pkgs.callPackage ./package.nix { }
#
# A program in C with GTK 3 (linux/src). It speaks with the engines that the
# system's Speech Dispatcher has, and brings none itself. The Windows program is
# built by build.bat and is not changed by this file.
{
  lib,
  stdenv,
  pkg-config,
  wrapGAppsHook3,
  gtk3,
  libpulseaudio,
  curl,
  lame,
  makeDesktopItem,
  copyDesktopItems,
  desktop-file-utils,
}:

stdenv.mkDerivation {
  pname = "speakalive";

  # the version is the one that build.bat writes into the Windows program
  version = lib.head (
    lib.concatMap (line: lib.optionals (lib.hasPrefix "set \"VERSION=" line) (builtins.match ''set "VERSION=([0-9.]+)".*'' line)) (
      lib.splitString "\n" (builtins.readFile ./build.bat)
    )
  );

  src = lib.fileset.toSource {
    root = ./.;
    fileset = lib.fileset.unions [
      ./linux/Makefile
      ./linux/README.md
      ./linux/speakalive.svg
      ./linux/src
      ./linux/tests/test_parts.c
      ./src/shared
      ./build.bat
      ./LICENSE
      ./README.md
    ];
  };

  nativeBuildInputs = [
    pkg-config
    wrapGAppsHook3
    copyDesktopItems
    desktop-file-utils
  ];
  buildInputs = [
    gtk3
    libpulseaudio
    curl
    lame
  ];

  makeFlags = [ "PREFIX=${placeholder "out"}" ];
  preBuild = "cd linux";
  enableParallelBuilding = true;

  desktopItems = [
    (makeDesktopItem {
      name = "speakalive";
      desktopName = "Speakalive";
      genericName = "Text to speech";
      comment = "Type or paste text and hear it, or save it as a sound file";
      exec = "speakalive";
      icon = "speakalive";
      categories = [
        "AudioVideo"
        "Audio"
        "Accessibility"
      ];
      keywords = [
        "speech"
        "speak"
        "voice"
        "read aloud"
        "tts"
        "mp3"
        "wav"
      ];
      startupWMClass = "speakalive";
    })
  ];

  doCheck = true;
  checkTarget = "check";

  doInstallCheck = true;
  installCheckPhase = ''
    runHook preInstallCheck
    desktop-file-validate "$out/share/applications/speakalive.desktop"
    "$out/bin/speakalive" --version | grep -Fx "Speakalive $version"
    runHook postInstallCheck
  '';

  meta = {
    description = "Type or paste text and hear it with any voice of the system, or save it as WAV or MP3";
    longDescription = ''
      Speakalive is a revival of Speakonia, the text-to-speech program of
      about 2002. Every engine of Speech Dispatcher is a tab with its own
      voices. It speaks, pauses and stops at once, highlights the spoken word,
      reads web pages and copied text, understands SSML and the engines' own
      codes, and saves speech as WAV or MP3. Everything works from the keyboard
      and with the screen readers Linda and Orca.
    '';
    homepage = "https://github.com/joshknnd1982/Speakalive";
    license = lib.licenses.mit;
    mainProgram = "speakalive";
    platforms = lib.platforms.linux;
  };
}
