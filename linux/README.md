# Speakalive on Linux

Speakalive reads text aloud, or saves it as a sound file. You type or paste the text, choose a voice, and press F5.

This is a Linux program of its own, written in C with GTK 3. It is not the Windows program inside Wine. The menus, the keys and the messages are the ones of the Windows program. It was made for Sona Linux, and it works with the screen readers Linda and Orca.

Speakalive was written by Seedy (Seediffusion). This is a fork: the original project is https://github.com/seedy60/Speakalive . The license is the MIT license, for both versions.

## Install it

In Sona Linux, open Sona Manager, go to the programs, and look for Speakalive. It is there as soon as the people of Sona have taken it into their list.

On any computer with Nix you can try it without installing it. Download the source, open a terminal in its folder, and type this line:

    nix-build -E 'with import <nixpkgs> { }; callPackage ./package.nix { }' && result/bin/speakalive

Then it is in the menu of programs as Speakalive. In a terminal its name is `speakalive`.

## Remove it

Remove it where you installed it. In Sona Linux that is Sona Manager.

Your settings stay in the folder `.config/speakalive` in your home folder. The text of a session that did not end well is in `.local/state/speakalive`. Delete these two folders if you do not want them any more.

## The voices

Speakalive brings no voices. It uses the ones your system has: every engine that Speech Dispatcher knows is a tab at the top of the window. On Sona Linux these are OpenEVV, RHVoice and eSpeak NG, and every voice you add, such as Klattara, Reloq or OpenOrpheus.

- Control + Tab goes to the next engine, Control + Shift + Tab to the one before.
- An engine with more than one language has a list of languages. Alt + L goes there. Then the list of voices holds the voices of that language. Alt + V goes there.
- Each engine keeps the voice you chose for it.
- The tab BestSpeech is there if you have installed Keynote GOLD for Speech Dispatcher. Without it the tab is absent, as on Windows without the BestSpeech library. Keynote GOLD is not free software, so it is not a part of this program.

Speakalive starts the engines itself and plays their sound itself. So it does not cut off your screen reader, and your screen reader does not cut off Speakalive.

## Speak

1. Type or paste your text in the box "Text to speak". The Tab key leaves the box.
2. F5 speaks. F6 pauses, and F6 again goes on where it stopped. F7 stops.
3. The sliders are Rate, Pitch and Volume. Alt + E, Reset Sliders, sets them back.

More in the menu Speech:

- Speak Date and Speak Time.
- Speak Copied Text: whatever you copy, in any program, is read at once.
- Highlight Spoken Word: each word is selected when you hear it.
- Rename Voice, Control + R, gives a voice a name of your own. Back Up Voice Names writes these names into a file, and Restore Voice Names reads them again. The files of the Windows program can be read here, and the other way round.
- Audio Output Device: where you want to hear it.
- Speak as XML / SSML: tags in your text are obeyed. If a tag is wrong, Speakalive tells you which one and why.
- Available Tags: the tags that the engine of this tab understands. Some engines have codes of their own, and these are in the list too. Control + C copies the selected one.

The menu File opens a web page, Control + W, and saves the text, Control + S.

## Save the sound

Control + Shift + S saves your speech as a WAV or an MP3 file. Type a name that ends with .wav or .mp3, or choose the type in the list, Alt + T. "Save Audio in Stereo" in the menu File makes files for two loudspeakers. MP3 needs nothing else here: LAME comes with the program.

Some engines play their sound themselves and do not hand it over to other programs. RHVoice is one, and so is every engine that Speech Dispatcher runs through its "generic" module. They can be heard, but not saved, and Speakalive tells you so. OpenEVV, eSpeak NG and BestSpeech can be saved.

## What is different from Windows

- The engines are those of Speech Dispatcher, not SAPI 4, SAPI 5 and OneCore. Volume works with all engines that have a volume.
- To open the menu Speech, press F10 and then S. For the menu View, press F10 and then V. Alt + S goes to the text box, and Alt + V to the voices.
- An engine that does not hand over its sound, such as RHVoice, cannot stop in the middle of a sentence and go on there. After a pause, it begins that sentence again.
- If your text holds codes of the engine's own, the words are not highlighted.
- A code of an engine's own lasts to the end of its sentence with most engines. A tag, such as prosody, lasts to its end tag.
- An engine you have set up so that it never obeys codes stays so.
- "Follow OS Dark Mode" follows the setting for dark mode that desktops share, and also the colours of your theme. If your theme is dark already, Speakalive uses the colours of the theme.
- Large texts are given to the engine in pieces, always at the end of a sentence.
- In the Wayland session of KDE Plasma, copied text is found through its clipboard program, Klipper. Other Wayland desktops do not tell a program about copies while its window is in the background, so Speak Copied Text does not work there. Sona Linux's usual desktop, MATE, does not have this limit.

## What was tested, and what was not

Each change is tested by a computer, without a person. There the installed program is used by the keyboard alone, on a screen and with a sound output that exist only in the computer. Every menu entry and every key is used. What Linda and Orca say is written down and compared. The sound of the engines is recorded and measured, and a speech recognizer writes down what it hears.

These engines were tested: OpenEVV, RHVoice, eSpeak NG, Keynote GOLD, Klattara, Reloq and OpenOrpheus. PulseAudio and PipeWire were tested as sound servers.

These things were not tested:

- a real sound card, headphones or Bluetooth
- the whole Sona Linux with its MATE desktop on a real computer
- a Wayland session, and with it copied text under Wayland
- a braille display

No person has listened to it yet, only the computer.
