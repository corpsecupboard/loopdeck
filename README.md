# Loopdeck

## Build (Windows)
Install Visual Studio 2022 (Desktop development with C++), CMake and Git. In this folder:

    cmake -B build
    cmake --build build --config Release

The VST3 and the Standalone .exe land in build/Loopdeck_artefacts/Release/.
In the standalone, open Options > Audio/MIDI settings to pick devices and unmute the input. Use headphones.

## Playing it
- Tap a button to switch it on, tap again to switch it off. Hold it (over 0.4 s) to use it only while held.
- LOOP: record, then play, then overdub on/off.
- Multiply / Insert finish on a cycle boundary. Undo during either one cancels it.
- Click a track to select it.
- Default pedals: CC67 = LOOP, CC65 = Reverse. "Assign pedal" changes any of them.
