#pragma once

#include "PresetSerializer.h"
#include "../SafeFile.h"
#include "../sample/SampleManager.h"

namespace fxtend
{

/** A preset together with the sample files it uses, in one file that can be
    moved to another computer. It is a zip holding preset.json and samples/. */
namespace PresetPackage
{
    inline constexpr const char* fileExtension = ".fxtendpack";

    /** Fails if one of the preset's samples is missing on this computer.
        Like a WAV export, the package only ever becomes a new file unless the
        user has agreed to replace the one that is there (see exportWav). */
    juce::Result exportPackage (const PresetData& preset, const SampleManager& samples, const juce::File& target,
                                const OverwriteConfirmation& confirmation = {});

    /** Reads the preset and puts its samples into the managed sample folder.
        Sample files are only accepted if their contents match the hash the
        preset refers to; one that is already in the folder is checked the
        same way and used as it is. Nothing in the folder is ever replaced. */
    juce::Result importPackage (const juce::File& package, const SampleManager& samples, PresetData& preset);
}

} // namespace fxtend
