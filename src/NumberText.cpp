#include "NumberText.h"

#include <algorithm>
#include <cfloat>
#include <climits>
#include <cmath>
#include <locale>
#include <sstream>

namespace fxtend
{

namespace
{
    bool isDigit (char c) noexcept   { return c >= '0' && c <= '9'; }
    bool isSpace (char c) noexcept   { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
    char lowered (char c) noexcept   { return c >= 'A' && c <= 'Z' ? (char) (c - 'A' + 'a') : c; }

    std::string_view trimmed (std::string_view text) noexcept
    {
        while (! text.empty() && isSpace (text.front()))
            text.remove_prefix (1);

        while (! text.empty() && isSpace (text.back()))
            text.remove_suffix (1);

        return text;
    }

    /** Length of the decimal number the text starts with; 0 if it does not start with one. */
    size_t numberLength (std::string_view text) noexcept
    {
        size_t i = 0;

        if (i < text.size() && (text[i] == '+' || text[i] == '-'))
            ++i;

        size_t digits = 0;

        for (; i < text.size() && isDigit (text[i]); ++i)
            ++digits;

        if (i < text.size() && text[i] == '.')
            for (++i; i < text.size() && isDigit (text[i]); ++i)
                ++digits;

        if (digits == 0)
            return 0;

        if (i < text.size() && (text[i] == 'e' || text[i] == 'E'))
        {
            size_t j = i + 1;

            if (j < text.size() && (text[j] == '+' || text[j] == '-'))
                ++j;

            const size_t firstDigit = j;

            while (j < text.size() && isDigit (text[j]))
                ++j;

            if (j > firstDigit)
            {
                // No double has an exponent of more than three digits. Longer
                // ones are refused here, whatever they would come to: number
                // parsers that add the digits up in an int overflow on them.
                size_t significant = firstDigit;

                while (significant < j && text[significant] == '0')
                    ++significant;

                if (j - significant > 4)
                    return 0;

                i = j;
            }
            // otherwise the 'e' is not part of the number
        }

        return i;
    }

    bool sameIgnoringCase (std::string_view a, std::string_view b) noexcept
    {
        if (a.size() != b.size())
            return false;

        for (size_t i = 0; i < a.size(); ++i)
            if (lowered (a[i]) != lowered (b[i]))
                return false;

        return true;
    }
}

std::optional<double> parseDecimal (std::string_view text)
{
    if (text.empty() || numberLength (text) != text.size())
        return std::nullopt;

    // The text is known to be a plain decimal number, so the only thing a
    // locale could change is the separator: read it with the "C" locale.
    // The stream reports a value outside the range of a double as a failure.
    std::istringstream stream { std::string (text) };
    stream.imbue (std::locale::classic());

    double value = 0.0;
    stream >> value;

    if (stream.fail() || ! std::isfinite (value))
        return std::nullopt;

    return value;
}

std::optional<float> parseDecimalFloat (std::string_view text)
{
    const auto value = parseDecimal (text);

    if (! value.has_value() || std::abs (*value) > (double) FLT_MAX)
        return std::nullopt;

    return (float) *value;
}

std::optional<int> parseInteger (std::string_view text)
{
    size_t i = 0;

    if (i < text.size() && (text[i] == '+' || text[i] == '-'))
        ++i;

    if (i == text.size() || text.size() - i > 10)       // an int has at most 10 digits
        return std::nullopt;

    long long value = 0;

    for (size_t j = i; j < text.size(); ++j)
    {
        if (! isDigit (text[j]))
            return std::nullopt;

        value = value * 10 + (text[j] - '0');
    }

    if (text[0] == '-')
        value = -value;

    if (value < (long long) INT_MIN || value > (long long) INT_MAX)
        return std::nullopt;

    return (int) value;
}

std::optional<float> parseValueText (std::string_view text, std::string_view unit)
{
    text = trimmed (text);
    const size_t length = numberLength (text);

    if (length == 0)
        return std::nullopt;

    const auto rest = trimmed (text.substr (length));

    if (! rest.empty() && (unit.empty() || ! sameIgnoringCase (rest, trimmed (unit))))
        return std::nullopt;

    return parseDecimalFloat (text.substr (0, length));
}

bool jsonHasUnsafeNumber (std::string_view text) noexcept
{
    // JUCE's JSON parser reads '...' as a string as well as "...". A string
    // ends with the kind of quote that opened it; the other kind is just a
    // character in it. 0: outside a string.
    char quote = 0;

    for (size_t i = 0; i < text.size(); ++i)
    {
        const char c = text[i];

        if (quote != 0)
        {
            if (c == '\\')
                ++i;                    // the escaped character does not end the string
            else if (c == quote)
                quote = 0;

            continue;
        }

        if (c == '"' || c == '\'')
        {
            quote = c;
            continue;
        }

        if (! isDigit (c))
            continue;

        // A run of digits: the whole part of a number, its fraction or its exponent.
        size_t end = i;

        while (end < text.size() && isDigit (text[end]))
            ++end;

        size_t significant = i;

        while (significant < end && text[significant] == '0')
            ++significant;

        const size_t digits = end - significant;

        // What stands before the run says which part it is.
        size_t before = i;

        if (before > 0 && (text[before - 1] == '+' || text[before - 1] == '-'))
            --before;

        const bool isExponent = before > 0 && (text[before - 1] == 'e' || text[before - 1] == 'E');
        const bool isFraction = i > 0 && text[i - 1] == '.';

        if (isExponent ? digits > 4 : (! isFraction && digits > 18))
            return true;

        i = end - 1;
    }

    return false;
}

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
