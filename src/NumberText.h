#pragma once

#include <cheebow/audio/JsonSafety.h>

#include <optional>
#include <string>
#include <string_view>

namespace fxtend
{

/** Numbers as text: what a user types into a value box, what a host asks to
    be turned into a value, and the numbers written into saved state.

    Text is a number only when all of it is one: "loud" is not 0 and "12abc34"
    is not 12. Whoever gets no value keeps the value they have. The decimal
    separator is always '.', whatever locale the host has set for the process.

    The parsing below is a thin layer over the CheebowAudioKit SDK's strict
    number parsing (cheebow/audio/StrictNumberText.h, SDK 0.8.0), with the same
    rules as before; floatToText is FXtend's own (development/KIT.md). The Kit's lenient
    NumberText / ValueText are not used: they accept spaces and underflow. */

/** The number, when the whole text is one decimal number - [+-] digits
    [. digits] [e [+-] digits] with at least one digit before the exponent -
    and it is in the range of a double. No spaces, no "inf" or "nan", no
    hexadecimal. A number too large for a double ("1e999", "1e4294967296") is
    no value rather than infinity or something wrapped round. */
std::optional<double> parseDecimal (std::string_view text);

/** parseDecimal for a value that has to fit a float: also refuses a
    magnitude beyond the largest float. */
std::optional<float> parseDecimalFloat (std::string_view text);

/** A whole number that fits an int ("3", "-1", "+2"; not "3.0", not "1e2"). */
std::optional<int> parseInteger (std::string_view text);

/** A typed value: a number, optionally followed by its unit ("-6", "-6 dB",
    "-6db", " 120 BPM "), with spaces around it and before the unit allowed.
    The unit is compared without regard to case. Anything else gives nothing. */
std::optional<float> parseValueText (std::string_view text, std::string_view unit);

/** JSON text: true when a number in it (outside the strings) is one JUCE's JSON
    parser cannot read without overflowing an integer - an exponent of more than
    four digits, a run of 19 digits or more before the '.' or exponent, or a '-'
    not followed by a digit. Such text is refused before it is parsed. This is the
    CheebowAudioKit SDK's check (cheebow/audio/JsonSafety.h), taken from FXtend's;
    the Kit added the '-' rule (its LEGACY-029; CheebowAudioKit's docs/DECISIONS.md). */
using cheebow::audio::jsonHasUnsafeNumber;

/** The value with this many significant digits, without trailing zeros and
    in exponent form where that is shorter: "0.25", "1", "1e-10". Nine digits
    always read back as the same float; often fewer do. The value must be finite. */
std::string floatToText (float value, int significantDigits);

} // namespace fxtend
