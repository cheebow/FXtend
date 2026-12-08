# Test fixtures

## v0.1.0

Plugin states exactly as FXtend 0.1.0 saved them, for
`tests/StateSafetyTests.cpp`: later versions must go on restoring them.

- `state-N.bin` is what `getStateInformation` returned in a build of the
  `v0.1.0` tag (`043c841`), with JUCE 9.0.5. The one change made afterwards:
  the `originalPath` of the sample references, which named a folder on the
  computer that made the fixtures, was replaced by a path that exists nowhere.
- `state-N.txt` is what that same 0.1.0 build restored from the file: every
  parameter (as the bits of its normalised value), every curve point (as the
  bits of the float) and the sample slots.
- `FixtureTests.cpp.txt` is the test that wrote them. It was added to a copy
  of the `v0.1.0` source and is not part of this version's build.

The states are: 0 a new instance, 1 to 3 factory presets, 4 a sound with
curves drawn by hand and the same 3 s / 440 Hz sine in sample slots 1 and 3.

## baseline-nan

A plugin state in which two parameters were saved as `value="nan"`, for the
test "A project in which an old version saved a parameter as \"nan\" still
opens". Versions up to 0.1.3 turn "nan" typed into a value box into a
parameter that is not a number, and save it like that.

- `state-nan.bin` was written by a build of commit `76cfdbf` (the 0.1.3
  source), after "nan" was typed into the Manual BPM and Macro 1 boxes with
  the preset "Whoosh 02 Wide Resonant" loaded. It refers to no samples.
- `what-the-old-build-did.txt` is that build's own account: which parameters
  were not finite, what was saved, and that it restored them as NaN.
- `NanFixtureTests.cpp.txt` is the test that made it (run in a copy of that
  commit; not part of this version's build).

## preset-scenario-0.1.5.txt

What a fixed sequence of preset operations (save, replace, import, rename,
delete, failures) came to in 0.1.5, for `tests/PresetScenarioTests.cpp`:
results, messages, what the managers list, and every file in the folder with
its size and hash. It was written by the 0.1.5 implementation of
`PresetManager` (commit `a7de25d`); two runs gave the same file. It guards
later changes to preset management (`PresetManager`, `SafeFile`). It is not
rewritten to make a change pass: a difference is a change of behaviour.
