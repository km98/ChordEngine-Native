# ChordEngine 0.6.2: bug fixes (not released)

Saved projects, presets and settings open as before.

## Release notes

- ChordEngine Instrument (Logic Pro, GarageBand): a new instance now starts
  with its sound on, so you hear it right away. Projects you saved keep their
  own setting.
- Signing in works for every ChordEngine in the project. Before, another
  ChordEngine could erase the sign-in a few seconds later.
- After the trial you can open the INFO page and enter your licence key there.
  The button on the ACCESS EXPIRED screen no longer signs you out.
- Sustain pedal: playing the same key again now plays the chord again, and
  lifting the pedal no longer stops a chord while you still hold its key.
- VST3: switching bypass on while a chord sounds no longer leaves notes
  hanging. The built-in sound fades out.
- MIDI recorder: a very long take is no longer lost. Takes can be four times
  longer, and if you reach the limit, everything up to that point is kept.
- When you change a setting in the ChordEngine window, ChordEngine now tells
  your DAW that the project has changed.

## Notes for the build

- Two or more instances share `auth.json`. An instance writes the account only
  when it signed in or out, or got a server answer about the same account;
  otherwise it writes the trial time only. `auth.json.lock` beside it keeps two
  DAWs from writing at the same moment. The file is checked once a second.
- The recorder holds 16,384 events per take (4,096 before): about 1 MB per
  instance, allocated when the instance is created.
- "Project changed" is `IComponentHandler2::setDirty` in the VST3 and a
  `ClassInfo` property change in the Audio Units. How each DAW shows it has to
  be checked once in each DAW.
- The Windows build of these changes has to be compiled and tested on Windows.
