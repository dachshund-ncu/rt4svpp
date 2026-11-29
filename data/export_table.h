#ifndef RT4SVPP_EXPORT_TABLE_H
#define RT4SVPP_EXPORT_TABLE_H

#include <iomanip>
#include <initializer_list>
#include <locale>
#include <ostream>
#include <string_view>

// Writes the same fields to a CSV table or to the existing fixed-width layout.
class ExportTable
{
public:
    ExportTable(std::ostream& output, char separator)
        : output(output), separator(separator)
    {
        if (isCsv())
            output.imbue(std::locale::classic());
    }

    bool isCsv() const { return separator != '\0'; }

    void columns(std::initializer_list<std::string_view> names)
    {
        for (const auto name : names)
            text(name);
    }

    void fluxColumns()
    {
        columns({"I", "I_error", "V", "V_error", "LHC", "LHC_error", "RHC", "RHC_error"});
    }

    void text(std::string_view value, int width = 0)
    {
        if (!isCsv()) {
            output << std::setw(width) << value << ' ';
            return;
        }

        separateField();
        if (value.find(separator) == std::string_view::npos &&
            value.find_first_of("\"\r\n") == std::string_view::npos) {
            output << value;
            return;
        }

        output << '"';
        for (const char character : value) {
            if (character == '"')
                output << '"';
            output << character;
        }
        output << '"';
    }

    template <typename Number>
    void number(Number value, int width, bool textPadding = true)
    {
        if (isCsv()) {
            separateField();
            output << value;
        } else {
            output << std::setw(width) << value;
            if (textPadding)
                output << ' ';
        }
    }

    void endRow()
    {
        output << '\n';
        firstField = true;
    }

private:
    void separateField()
    {
        if (!firstField)
            output << separator;
        firstField = false;
    }

    std::ostream& output;
    char separator;
    bool firstField = true;
};

#endif
