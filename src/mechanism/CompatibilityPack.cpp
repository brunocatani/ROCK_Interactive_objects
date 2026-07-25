#include "mechanism/CompatibilityPack.h"

#include <array>
#include <charconv>

namespace rock_interactive_objects::mechanism
{
    namespace
    {
        [[nodiscard]] constexpr bool asciiWhitespace(
            const char value) noexcept
        {
            return value == ' ' || value == '\t' ||
                   value == '\r';
        }

        [[nodiscard]] constexpr char asciiLower(
            const char value) noexcept
        {
            return value >= 'A' && value <= 'Z' ?
                static_cast<char>(value - 'A' + 'a') :
                value;
        }

        [[nodiscard]] std::string_view trim(
            std::string_view value) noexcept
        {
            while (!value.empty() &&
                   asciiWhitespace(value.front())) {
                value.remove_prefix(1);
            }
            while (!value.empty() &&
                   asciiWhitespace(value.back())) {
                value.remove_suffix(1);
            }
            return value;
        }

        [[nodiscard]] bool textEquals(
            const std::string_view left,
            const std::string_view right) noexcept
        {
            if (left.size() != right.size()) {
                return false;
            }
            for (std::size_t index = 0;
                 index < left.size();
                 ++index) {
                if (asciiLower(left[index]) !=
                    asciiLower(right[index])) {
                    return false;
                }
            }
            return true;
        }

        [[nodiscard]] bool validIdentifier(
            const std::string_view value) noexcept
        {
            if (value.empty()) {
                return false;
            }
            for (const char character : value) {
                const bool alphaNumeric =
                    (character >= 'a' &&
                        character <= 'z') ||
                    (character >= 'A' &&
                        character <= 'Z') ||
                    (character >= '0' &&
                        character <= '9');
                if (!alphaNumeric &&
                    character != '-' &&
                    character != '_' &&
                    character != '.') {
                    return false;
                }
            }
            return true;
        }

        [[nodiscard]] bool validPluginName(
            const std::string_view value) noexcept
        {
            if (value.size() < 5) {
                return false;
            }
            for (const char character : value) {
                const auto byte =
                    static_cast<unsigned char>(character);
                if (byte < 0x20 || byte >= 0x7F ||
                    character == '/' ||
                    character == '\\' ||
                    character == ':' ||
                    character == ',') {
                    return false;
                }
            }
            const auto extension =
                value.substr(value.size() - 4);
            return textEquals(extension, ".esm") ||
                   textEquals(extension, ".esp") ||
                   textEquals(extension, ".esl");
        }

        template <std::size_t N>
        [[nodiscard]] bool copyToken(
            const std::string_view value,
            std::array<char, N>& out) noexcept
        {
            if (value.empty() || value.size() >= N) {
                return false;
            }
            out = {};
            for (std::size_t index = 0;
                 index < value.size();
                 ++index) {
                out[index] = value[index];
            }
            return true;
        }

        [[nodiscard]] bool parseLocalFormId(
            std::string_view value,
            std::uint32_t& out) noexcept
        {
            value = trim(value);
            if (value.starts_with("0x") ||
                value.starts_with("0X")) {
                value.remove_prefix(2);
            }
            if (value.empty() || value.size() > 6) {
                return false;
            }
            std::uint32_t parsed = 0;
            const auto result = std::from_chars(
                value.data(),
                value.data() + value.size(),
                parsed,
                16);
            if (result.ec != std::errc{} ||
                result.ptr !=
                    value.data() + value.size() ||
                parsed == 0 ||
                parsed > 0x00FF'FFFFu) {
                return false;
            }
            out = parsed;
            return true;
        }

        [[nodiscard]] bool supportedSchemaVersion(
            const std::string_view value) noexcept
        {
            std::uint32_t parsed = 0;
            const auto result = std::from_chars(
                value.data(),
                value.data() + value.size(),
                parsed,
                10);
            return result.ec == std::errc{} &&
                   result.ptr ==
                       value.data() + value.size() &&
                   parsed ==
                       kCompatibilityPackSchemaVersion;
        }

        struct Fields
        {
            std::array<std::string_view, 4> values{};
            std::size_t count{};
            bool overflow{};
        };

        [[nodiscard]] Fields splitFields(
            const std::string_view line) noexcept
        {
            Fields fields{};
            std::size_t start = 0;
            for (std::size_t index = 0;
                 index <= line.size();
                 ++index) {
                if (index != line.size() &&
                    line[index] != ',') {
                    continue;
                }
                if (fields.count >=
                    fields.values.size()) {
                    fields.overflow = true;
                    return fields;
                }
                fields.values[fields.count++] =
                    trim(line.substr(
                        start,
                        index - start));
                start = index + 1;
            }
            return fields;
        }

        [[nodiscard]] CompatibilityPackParseResult
        error(
            const CompatibilityPackStatus status,
            const std::uint32_t line) noexcept
        {
            return { status, line };
        }
    }

    CompatibilityPackParseResult parseCompatibilityPack(
        std::string_view content,
        CompatibilityPack& out) noexcept
    {
        out = {};
        if (content.empty()) {
            return error(
                CompatibilityPackStatus::Empty,
                0);
        }
        if (content.size() >
            kMaximumCompatibilityPackBytes) {
            return error(
                CompatibilityPackStatus::FileTooLarge,
                0);
        }
        if (content.find('\0') !=
            std::string_view::npos) {
            return error(
                CompatibilityPackStatus::InvalidEncoding,
                0);
        }
        if (content.size() >= 3 &&
            static_cast<unsigned char>(content[0]) ==
                0xEF &&
            static_cast<unsigned char>(content[1]) ==
                0xBB &&
            static_cast<unsigned char>(content[2]) ==
                0xBF) {
            content.remove_prefix(3);
        }

        bool schemaSeen = false;
        bool packSeen = false;
        std::uint32_t lineNumber = 0;
        std::size_t cursor = 0;
        while (cursor < content.size()) {
            if (lineNumber >=
                kMaximumCompatibilityPackLines) {
                return error(
                    CompatibilityPackStatus::
                        TooManyLines,
                    lineNumber + 1);
            }
            ++lineNumber;
            const auto newline =
                content.find('\n', cursor);
            const auto end =
                newline == std::string_view::npos ?
                content.size() :
                newline;
            auto line = content.substr(
                cursor,
                end - cursor);
            cursor =
                newline == std::string_view::npos ?
                content.size() :
                newline + 1;
            if (line.size() >
                kMaximumCompatibilityPackLineBytes) {
                return error(
                    CompatibilityPackStatus::
                        LineTooLong,
                    lineNumber);
            }
            line = trim(line);
            if (line.empty() ||
                line.starts_with('#')) {
                continue;
            }

            const auto fields = splitFields(line);
            if (fields.overflow ||
                fields.count < 2) {
                return error(
                    CompatibilityPackStatus::
                        InvalidFieldCount,
                    lineNumber);
            }
            if (textEquals(fields.values[0], "schema")) {
                if (fields.count != 2) {
                    return error(
                        CompatibilityPackStatus::
                            InvalidFieldCount,
                        lineNumber);
                }
                if (schemaSeen) {
                    return error(
                        CompatibilityPackStatus::
                            DuplicateSchema,
                        lineNumber);
                }
                schemaSeen = true;
                if (!supportedSchemaVersion(
                        fields.values[1])) {
                    return error(
                        CompatibilityPackStatus::
                            UnsupportedSchema,
                        lineNumber);
                }
                continue;
            }
            if (textEquals(fields.values[0], "pack")) {
                if (fields.count != 2) {
                    return error(
                        CompatibilityPackStatus::
                            InvalidFieldCount,
                        lineNumber);
                }
                if (!schemaSeen) {
                    return error(
                        CompatibilityPackStatus::
                            MissingSchema,
                        lineNumber);
                }
                if (packSeen) {
                    return error(
                        CompatibilityPackStatus::
                            DuplicatePackIdentifier,
                        lineNumber);
                }
                packSeen = true;
                if (!validIdentifier(fields.values[1]) ||
                    !copyToken(
                        fields.values[1],
                        out.identifier)) {
                    return error(
                        CompatibilityPackStatus::
                            InvalidPackIdentifier,
                        lineNumber);
                }
                continue;
            }

            if (!schemaSeen || !packSeen) {
                return error(
                    CompatibilityPackStatus::
                        DirectiveBeforeHeader,
                    lineNumber);
            }
            if (fields.count != 4) {
                return error(
                    CompatibilityPackStatus::
                        InvalidFieldCount,
                    lineNumber);
            }
            if (out.selectorCount >=
                out.selectors.size()) {
                return error(
                    CompatibilityPackStatus::
                        TooManyDirectives,
                    lineNumber);
            }

            CompatibilityDirectiveKind kind{};
            if (textEquals(
                    fields.values[0],
                    "include_base")) {
                kind =
                    CompatibilityDirectiveKind::
                        IncludeBase;
            } else if (textEquals(
                           fields.values[0],
                           "exclude_base")) {
                kind =
                    CompatibilityDirectiveKind::
                        ExcludeBase;
            } else if (textEquals(
                           fields.values[0],
                           "exclude_reference")) {
                kind =
                    CompatibilityDirectiveKind::
                        ExcludeReference;
            } else {
                return error(
                    CompatibilityPackStatus::
                        InvalidDirective,
                    lineNumber);
            }

            if (!validIdentifier(fields.values[1])) {
                return error(
                    CompatibilityPackStatus::
                        InvalidDefinitionIdentifier,
                    lineNumber);
            }
            if (!validPluginName(fields.values[2])) {
                return error(
                    CompatibilityPackStatus::
                        InvalidPluginName,
                    lineNumber);
            }
            auto& selector =
                out.selectors[out.selectorCount];
            if (!copyToken(
                    fields.values[1],
                    selector.definitionIdentifier)) {
                return error(
                    CompatibilityPackStatus::
                        InvalidDefinitionIdentifier,
                    lineNumber);
            }
            if (!copyToken(
                    fields.values[2],
                    selector.pluginName)) {
                return error(
                    CompatibilityPackStatus::
                        InvalidPluginName,
                    lineNumber);
            }
            if (!parseLocalFormId(
                    fields.values[3],
                    selector.localFormId)) {
                return error(
                    CompatibilityPackStatus::
                        InvalidFormId,
                    lineNumber);
            }
            selector.kind = kind;
            selector.sourceLine = lineNumber;
            ++out.selectorCount;
        }

        if (!schemaSeen) {
            return error(
                CompatibilityPackStatus::MissingSchema,
                lineNumber);
        }
        if (!packSeen) {
            return error(
                CompatibilityPackStatus::
                    MissingPackIdentifier,
                lineNumber);
        }
        return {};
    }

    const char* toString(
        const CompatibilityPackStatus status) noexcept
    {
        switch (status) {
        case CompatibilityPackStatus::Valid:
            return "valid";
        case CompatibilityPackStatus::Empty:
            return "empty";
        case CompatibilityPackStatus::FileTooLarge:
            return "file too large";
        case CompatibilityPackStatus::TooManyLines:
            return "too many lines";
        case CompatibilityPackStatus::LineTooLong:
            return "line too long";
        case CompatibilityPackStatus::InvalidEncoding:
            return "invalid encoding";
        case CompatibilityPackStatus::MissingSchema:
            return "missing schema";
        case CompatibilityPackStatus::DuplicateSchema:
            return "duplicate schema";
        case CompatibilityPackStatus::UnsupportedSchema:
            return "unsupported schema";
        case CompatibilityPackStatus::
            MissingPackIdentifier:
            return "missing pack identifier";
        case CompatibilityPackStatus::
            DuplicatePackIdentifier:
            return "duplicate pack identifier";
        case CompatibilityPackStatus::
            InvalidPackIdentifier:
            return "invalid pack identifier";
        case CompatibilityPackStatus::
            DirectiveBeforeHeader:
            return "directive before header";
        case CompatibilityPackStatus::
            InvalidFieldCount:
            return "invalid field count";
        case CompatibilityPackStatus::InvalidDirective:
            return "invalid directive";
        case CompatibilityPackStatus::
            InvalidDefinitionIdentifier:
            return "invalid definition identifier";
        case CompatibilityPackStatus::InvalidPluginName:
            return "invalid plugin name";
        case CompatibilityPackStatus::InvalidFormId:
            return "invalid form ID";
        case CompatibilityPackStatus::TooManyDirectives:
            return "too many directives";
        }
        return "unknown";
    }
}
