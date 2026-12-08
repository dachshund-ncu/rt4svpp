#ifndef RT4SVPP_EXPORT_TABLE_H
#define RT4SVPP_EXPORT_TABLE_H

#include <filesystem>
#include <fstream>
#include <iomanip>
#include <stdexcept>
#include <string>
#include <initializer_list>
#include <locale>
#include <ostream>
#include <string_view>

// A successful export includes the stream's final flush and close.
class ExportFile : public std::ofstream
{
public:
    explicit ExportFile(const std::string& path) : path_(path)
    {
        const auto nativePath = std::filesystem::u8path(path);
        if (std::filesystem::is_symlink(std::filesystem::symlink_status(nativePath)))
            throw std::runtime_error("Cannot write export through a symbolic link: " + path);
        open(nativePath, std::ios::binary);
        if (!*this)
            throw std::runtime_error("Cannot open export: " + path);
    }

    void finish()
    {
        close();
        if (!*this)
            throw std::runtime_error("Cannot write export: " + path_);
    }

private:
    std::string path_;
};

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

    // Preserve historical headings for undeclared intensities. Known units
    // annotate the existing fields without disturbing column order or data.
    void fluxColumns(const std::string& unit = {})
    {
        for (const auto* name : {"I", "I_error", "V", "V_error", "LHC", "LHC_error", "RHC", "RHC_error"})
            text(unit.empty() ? name : std::string(name) + " (" + unit + ")");
    }

    void intensityComment(const std::string& unit)
    {
        if (!isCsv() && !unit.empty())
            output << "# Intensity unit: " << unit << '\n';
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
