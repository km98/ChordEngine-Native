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
- A chord no longer keeps sounding when your DAW switches ChordEngine off and
  on, or resets it, while you play.
- The keys on the ChordEngine keyboard no longer leave a chord hanging when you
  click them many times while the DAW's audio is off.
- Closing the ChordEngine window, or a project with several ChordEngines, no
  longer freezes the DAW when the internet connection does not answer.
- Audio Unit: notes no longer get lost in a DAW that sends MIDI and audio from
  different threads.
- Windows: a key held with the mouse on the ChordEngine keyboard is released
  when another window takes over.
- Windows: safer when a DAW unloads ChordEngine and loads it again.
- Windows: ChordEngine now also works on a PC that does not have Microsoft's
  Visual C++ runtime installed. Before, your DAW could not load it there.
- Mac: the installer moves older copies of ChordEngine out of the plug-in
  folders. Logic Pro hides an instrument that is there twice. Nothing is
  deleted: the copies are in Library/Application Support/Music-Prod/Old
  plug-ins.
- The window opens smaller on a small screen, so all of it is visible.

## Notes for the build

- Opening size: `Source/UI/EditorGeometry.h`. 800 x 800 where it fits, 640 on
  1366 x 768 with the taskbar, less only where 640 does not fit either (1080p
  at 150 %), never under 480. The plug-in saves no window size itself; a size
  the DAW saved wins. The user can still make the window any size from the
  opening size (or 640) to 1280.
- macOS package: `Tools/Mac/installer-scripts/postinstall`, tested by
  `ChordEngineInstallerScript` and again, from the finished package, by
  `PackageMacDMG.sh`.

- Two or more instances share `auth.json`. An instance writes the account only
  when it signed in or out, or got a server answer about the same account;
  otherwise it writes the trial time only. `auth.json.lock` beside it keeps two
  DAWs from writing at the same moment. The file is checked once a second.
- The recorder holds 16,384 events per take (4,096 before): about 1 MB per
  instance, allocated when the instance is created.
- "Project changed" is `IComponentHandler2::setDirty` in the VST3 and a
  `ClassInfo` property change in the Audio Units. How each DAW shows it has to
  be checked once in each DAW.
- AU `Reset` keeps what ends a chord (note-offs, pedal up, all notes off) and
  drops the rest of the waiting MIDI. A chord whose key is still held goes on,
  because hosts may reset at the start of playback.
- When the host stops or restarts processing (AU Initialize / Uninitialize,
  VST3 `setActive(false)` / `setupProcessing`), the note-offs of the sounding
  chords go out with the first block afterwards. VST3 `setProcessing(false)`
  alone changes nothing: the key release still arrives after it.
- `WorkerQueue` stops its running HTTP request when it is destroyed. Only a
  sign-out and a licence activation still get up to 3 seconds to reach the
  server. Should a job not end, the Windows DLL stays loaded for it.
- Windows: requests (`HttpWin.cpp`) use WinHTTP in asynchronous mode, so only
  the thread that made a request closes its handle. After a request was stopped
  the DLL stays loaded until the DAW quits. `ChordEngineHttpWinTests` runs this
  code on macOS against a stand-in; `ChordEngineWorkerQueueTests` runs it on
  Windows with the real WinHTTP.
- The Windows dispatcher window has a class name of its own per loaded DLL, and
  `ExitDll` removes window and class.
- The Windows build links the C++ runtime statically (`/MT`, every target);
  `ChordEngineNoJuce` fails if the DLL imports `VCRUNTIME`, `MSVCP` or the UCRT.
