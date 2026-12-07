# Third-party software

FXtend is free software under the GNU Affero General Public License v3.0
(see `LICENSE`). Its source code is available from the place you got this
copy from. It is built with the following software:

| Software | Used for | Licence | Source |
|---|---|---|---|
| JUCE 9 | Plugin framework (VST3, Audio Unit, standalone app, user interface) | GNU AGPL v3.0 | https://github.com/juce-framework/JUCE |
| Rubber Band Library 4 | Pitch-preserving time stretch of samples | GNU GPL v2 or later | https://github.com/breakfastquay/rubberband |
| CheebowAudioKit-Shared (the shared library of the CHEEBOW plug-in series, by CHEEBOW, the author of FXtend; formerly named CheebowAudioKit-SDK) | Saving files without damaging existing ones, folder locks, reading files safely, checking the numbers in JSON text before it is parsed, the rules for shared preset folders, common parts of the user interface | GNU AGPL v3.0 or later | https://github.com/cheebow/CheebowAudioKit-Shared (the commit is pinned in `CMakeLists.txt`) |
| Catch2 3 | Automated tests only; not part of the plugin | Boost Software License 1.0 | https://github.com/catchorg/Catch2 |

JUCE includes further third-party code (among it the VST3 SDK by Steinberg
Media Technologies GmbH and the Audio Unit SDK by Apple Inc.); their licence
texts are in the JUCE source tree.

VST is a registered trademark of Steinberg Media Technologies GmbH.
Audio Units is a trademark of Apple Inc.

The letters of the FXtend logo are outlines of the Outfit typeface
(Copyright 2021 The Outfit Project Authors, SIL Open Font License 1.1,
https://github.com/Outfitio/Outfit-Fonts). The font itself is not included.

No third-party audio samples are included.
