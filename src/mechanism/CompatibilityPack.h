#pragma once

#include "mechanism/CompatibilityPolicy.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace rock_interactive_objects::mechanism
{
    /*
     * UTF-8/ASCII CSV without quoting:
     *   schema,1
     *   pack,<stable-pack-id>
     *   include_base,<definition-id>,<plugin>,<local-hex-form-id>
     *   exclude_base,<definition-id>,<plugin>,<local-hex-form-id>
     *   exclude_reference,<definition-id>,<plugin>,<local-hex-form-id>
     *
     * Full-line comments start with '#'. Selectors may only extend or narrow
     * an existing verified definition; they never supply node or physics
     * identity and therefore cannot bypass live catalogue validation.
     */
    inline constexpr std::uint32_t
        kCompatibilityPackSchemaVersion = 1;
    inline constexpr std::size_t
        kMaximumCompatibilityPackBytes = 64 * 1024;
    inline constexpr std::size_t
        kMaximumCompatibilityPackLines = 512;
    inline constexpr std::size_t
        kMaximumCompatibilityPackLineBytes = 1024;
    inline constexpr std::size_t
        kMaximumCompatibilityPackDirectives = 128;
    inline constexpr std::size_t
        kMaximumCompatibilityPackIdBytes = 64;
    inline constexpr std::size_t
        kMaximumCompatibilityDefinitionIdBytes = 96;
    inline constexpr std::size_t
        kMaximumCompatibilityPluginNameBytes = 260;

    struct CompatibilityFormSelector
    {
        CompatibilityDirectiveKind kind{
            CompatibilityDirectiveKind::IncludeBase
        };
        std::array<
            char,
            kMaximumCompatibilityDefinitionIdBytes>
            definitionIdentifier{};
        std::array<
            char,
            kMaximumCompatibilityPluginNameBytes>
            pluginName{};
        std::uint32_t localFormId{};
        std::uint32_t sourceLine{};
    };

    struct CompatibilityPack
    {
        std::array<
            char,
            kMaximumCompatibilityPackIdBytes>
            identifier{};
        std::array<
            CompatibilityFormSelector,
            kMaximumCompatibilityPackDirectives>
            selectors{};
        std::size_t selectorCount{};
    };

    enum class CompatibilityPackStatus
    {
        Valid,
        Empty,
        FileTooLarge,
        TooManyLines,
        LineTooLong,
        InvalidEncoding,
        MissingSchema,
        DuplicateSchema,
        UnsupportedSchema,
        MissingPackIdentifier,
        DuplicatePackIdentifier,
        InvalidPackIdentifier,
        DirectiveBeforeHeader,
        InvalidFieldCount,
        InvalidDirective,
        InvalidDefinitionIdentifier,
        InvalidPluginName,
        InvalidFormId,
        TooManyDirectives
    };

    struct CompatibilityPackParseResult
    {
        CompatibilityPackStatus status{
            CompatibilityPackStatus::Valid
        };
        std::uint32_t line{};

        [[nodiscard]] bool valid() const noexcept
        {
            return status ==
                   CompatibilityPackStatus::Valid;
        }
    };

    [[nodiscard]] CompatibilityPackParseResult
        parseCompatibilityPack(
            std::string_view content,
            CompatibilityPack& out) noexcept;
    [[nodiscard]] const char* toString(
        CompatibilityPackStatus status) noexcept;
}
