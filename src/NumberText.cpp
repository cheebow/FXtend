#include "NumberText.h"

#include <cheebow/audio/StrictNumberText.h>

#include <algorithm>
#include <cmath>
#include <locale>
#include <sstream>

namespace fxtend
{

// The parsing is a thin layer over the CheebowAudioKit SDK's strict number
// parsing (cheebow::audio::strict, SDK 0.8.0, the default Policy: exponents of
// five digits or more are refused). The rules are FXtend 0.1.4's: the Kit's
// strict parsing was made from this code and FMLUME's and POLYBRISK's, and gives
// the same bits for the same text (CheebowAudioKit K-8, its D-058; development/KIT.md).
namespace strict = cheebow::audio::strict;

std::optional<double> parseDecimal (std::string_view text)                         { return strict::parseDecimal (text); }
std::optional<float> parseDecimalFloat (std::string_view text)                     { return strict::parseDecimalFloat (text); }
std::optional<int> parseInteger (std::string_view text)                            { return strict::parseInteger (text); }
std::optional<float> parseValueText (std::string_view text, std::string_view unit) { return strict::parseValueTextFloat (text, unit); }

std::string floatToText (float value, int significantDigits)
{
    if (! std::isfinite (value))
        return "0";

    std::ostringstream stream;
    stream.imbue (std::locale::classic());
    stream.precision (std::clamp (significantDigits, 1, 17));
    stream << (double) value;
    return stream.str();
}

} // namespace fxtend
