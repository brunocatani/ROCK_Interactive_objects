#include "runtime/CompatibilityLoader.h"

#include "mechanism/CompatibilityPack.h"
#include "support/Logger.h"

#include "RE/Fallout.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace rock_interactive_objects
{
    namespace
    {
        constexpr std::size_t kMaximumCompatibilityPacks = 32;
        constexpr std::string_view kPackFilePrefix =
            "ROCK_Interactive_objects_";
        constexpr std::string_view kPackFileExtension =
            ".csv";

        [[nodiscard]] constexpr char asciiLower(
            const char value) noexcept
        {
            return value >= 'A' && value <= 'Z' ?
                static_cast<char>(value - 'A' + 'a') :
                value;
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

        [[nodiscard]] bool textStartsWith(
            const std::string_view value,
            const std::string_view prefix) noexcept
        {
            return value.size() >= prefix.size() &&
                   textEquals(
                       value.substr(0, prefix.size()),
                       prefix);
        }

        [[nodiscard]] bool compatibilityPackPath(
            const std::filesystem::path& path)
        {
            const auto name = path.filename().string();
            return textStartsWith(name, kPackFilePrefix) &&
                   textEquals(
                       path.extension().string(),
                       kPackFileExtension);
        }

        [[nodiscard]] std::filesystem::path
        compatibilityDirectory()
        {
            return std::filesystem::path("Data") /
                   "F4SE" /
                   "Plugins" /
                   "ROCK_Interactive_objects" /
                   "Compatibility";
        }

        void installBuiltInFallback(
            const std::span<const
                mechanism::MechanismDefinition>
                definitions,
            mechanism::CompatibilityPolicy&
                policy) noexcept
        {
            policy.clear();
            const auto status = policy.seal(definitions);
            if (status !=
                mechanism::CompatibilityPolicyStatus::
                    Valid) {
                logger::critical(
                    "Built-in mechanism policy fallback "
                    "failed: {}.",
                    mechanism::toString(status));
            }
        }

        [[nodiscard]] const mechanism::MechanismDefinition*
        findDefinition(
            const std::span<const
                mechanism::MechanismDefinition>
                definitions,
            const std::string_view identifier,
            std::size_t& outIndex) noexcept
        {
            for (std::size_t index = 0;
                 index < definitions.size();
                 ++index) {
                if (definitions[index].identifier ==
                    identifier) {
                    outIndex = index;
                    return std::addressof(
                        definitions[index]);
                }
            }
            outIndex = 0;
            return nullptr;
        }

        [[nodiscard]] bool readBoundedFile(
            const std::filesystem::path& path,
            std::string& out) noexcept
        {
            try {
                std::error_code error{};
                const auto size =
                    std::filesystem::file_size(
                        path,
                        error);
                if (error ||
                    size == 0 ||
                    size >
                        mechanism::
                            kMaximumCompatibilityPackBytes) {
                    return false;
                }

                out.assign(
                    static_cast<std::size_t>(size),
                    '\0');
                std::ifstream stream(
                    path,
                    std::ios::binary);
                if (!stream ||
                    !stream.read(
                        out.data(),
                        static_cast<std::streamsize>(
                            out.size()))) {
                    out.clear();
                    return false;
                }
                const auto sizeAfter =
                    std::filesystem::file_size(
                        path,
                        error);
                if (error || sizeAfter != size) {
                    out.clear();
                    return false;
                }
                return true;
            } catch (...) {
                out.clear();
                return false;
            }
        }
    }

    CompatibilityLoadSummary loadCompatibilityPolicy(
        const std::span<const
            mechanism::MechanismDefinition>
            definitions,
        mechanism::CompatibilityPolicy&
            outPolicy) noexcept
    {
        CompatibilityLoadSummary summary{};
        mechanism::CompatibilityPolicy staged{};
        try {
            const auto directory =
                compatibilityDirectory();
            std::error_code error{};
            if (!std::filesystem::exists(
                    directory,
                    error)) {
                if (error) {
                    logger::error(
                        "Compatibility directory probe "
                        "failed for '{}': {}.",
                        directory.string(),
                        error.message());
                    summary.overlayAccepted = false;
                }
                installBuiltInFallback(
                    definitions,
                    outPolicy);
                return summary;
            }
            if (!std::filesystem::is_directory(
                    directory,
                    error) ||
                error) {
                logger::error(
                    "Compatibility path '{}' is not a "
                    "readable directory.",
                    directory.string());
                summary.overlayAccepted = false;
                installBuiltInFallback(
                    definitions,
                    outPolicy);
                return summary;
            }

            std::array<
                std::filesystem::path,
                kMaximumCompatibilityPacks>
                paths{};
            std::size_t pathCount = 0;
            for (std::filesystem::directory_iterator
                     iterator(directory, error),
                 end;
                 !error && iterator != end;
                 iterator.increment(error)) {
                if (!iterator->is_regular_file(error)) {
                    if (error) {
                        break;
                    }
                    continue;
                }
                if (!compatibilityPackPath(
                        iterator->path())) {
                    continue;
                }
                if (pathCount >= paths.size()) {
                    logger::error(
                        "Compatibility pack count exceeds "
                        "the {}-pack safety limit.",
                        paths.size());
                    summary.overlayAccepted = false;
                    installBuiltInFallback(
                        definitions,
                        outPolicy);
                    return summary;
                }
                paths[pathCount++] = iterator->path();
            }
            if (error) {
                logger::error(
                    "Enumerating compatibility packs in "
                    "'{}' failed: {}.",
                    directory.string(),
                    error.message());
                summary.overlayAccepted = false;
                installBuiltInFallback(
                    definitions,
                    outPolicy);
                return summary;
            }
            std::sort(
                paths.begin(),
                paths.begin() +
                    static_cast<std::ptrdiff_t>(
                        pathCount));

            std::array<
                std::array<
                    char,
                    mechanism::
                        kMaximumCompatibilityPackIdBytes>,
                kMaximumCompatibilityPacks>
                packIdentifiers{};
            auto* dataHandler =
                RE::TESDataHandler::GetSingleton();
            if (pathCount != 0 && !dataHandler) {
                logger::error(
                    "Compatibility packs cannot resolve "
                    "forms without TESDataHandler.");
                summary.overlayAccepted = false;
                installBuiltInFallback(
                    definitions,
                    outPolicy);
                return summary;
            }

            for (std::size_t pathIndex = 0;
                 pathIndex < pathCount;
                 ++pathIndex) {
                const auto& path = paths[pathIndex];
                std::string content{};
                if (!readBoundedFile(path, content)) {
                    logger::error(
                        "Compatibility pack '{}' could not "
                        "be read as a stable, bounded file.",
                        path.string());
                    summary.overlayAccepted = false;
                    installBuiltInFallback(
                        definitions,
                        outPolicy);
                    return summary;
                }

                mechanism::CompatibilityPack pack{};
                const auto parsed =
                    mechanism::parseCompatibilityPack(
                        content,
                        pack);
                if (!parsed.valid()) {
                    logger::error(
                        "Compatibility pack '{}' rejected "
                        "at line {}: {}.",
                        path.string(),
                        parsed.line,
                        mechanism::toString(
                            parsed.status));
                    summary.overlayAccepted = false;
                    installBuiltInFallback(
                        definitions,
                        outPolicy);
                    return summary;
                }
                const std::string_view packIdentifier{
                    pack.identifier.data()
                };
                for (std::size_t previous = 0;
                     previous < summary.packCount;
                     ++previous) {
                    if (textEquals(
                            packIdentifier,
                            packIdentifiers[previous].
                                data())) {
                        logger::error(
                            "Compatibility pack '{}' uses "
                            "duplicate pack identity '{}'.",
                            path.string(),
                            packIdentifier);
                        summary.overlayAccepted = false;
                        installBuiltInFallback(
                            definitions,
                            outPolicy);
                        return summary;
                    }
                }
                packIdentifiers[summary.packCount] =
                    pack.identifier;
                ++summary.packCount;

                for (std::size_t selectorIndex = 0;
                     selectorIndex < pack.selectorCount;
                     ++selectorIndex) {
                    const auto& selector =
                        pack.selectors[selectorIndex];
                    const std::string_view
                        definitionIdentifier{
                            selector.
                                definitionIdentifier.data()
                        };
                    std::size_t definitionIndex = 0;
                    if (!findDefinition(
                            definitions,
                            definitionIdentifier,
                            definitionIndex)) {
                        logger::error(
                            "Compatibility pack '{}' line "
                            "{} names unknown definition "
                            "'{}'.",
                            path.string(),
                            selector.sourceLine,
                            definitionIdentifier);
                        summary.overlayAccepted = false;
                        installBuiltInFallback(
                            definitions,
                            outPolicy);
                        return summary;
                    }

                    const std::string_view pluginName{
                        selector.pluginName.data()
                    };
                    auto* form = dataHandler->LookupForm(
                        selector.localFormId,
                        pluginName);
                    const bool referenceSelector =
                        selector.kind ==
                        mechanism::
                            CompatibilityDirectiveKind::
                                ExcludeReference;
                    const bool typeMatches =
                        form &&
                        (
                            referenceSelector ?
                                form->As<
                                    RE::TESObjectREFR>() !=
                                    nullptr :
                                form->As<
                                    RE::TESBoundObject>() !=
                                    nullptr);
                    if (!typeMatches) {
                        logger::error(
                            "Compatibility pack '{}' line "
                            "{} could not resolve {} "
                            "{}|0x{:06X}.",
                            path.string(),
                            selector.sourceLine,
                            referenceSelector ?
                                "placed reference" :
                                "base form",
                            pluginName,
                            selector.localFormId);
                        summary.overlayAccepted = false;
                        installBuiltInFallback(
                            definitions,
                            outPolicy);
                        return summary;
                    }

                    const auto appendStatus =
                        staged.append({
                            .definitionIndex =
                                static_cast<std::uint16_t>(
                                    definitionIndex),
                            .kind = selector.kind,
                            .formId = form->GetFormID()
                        });
                    if (appendStatus !=
                        mechanism::
                            CompatibilityPolicyStatus::
                                Valid) {
                        logger::error(
                            "Compatibility pack '{}' line "
                            "{} rejected: {}.",
                            path.string(),
                            selector.sourceLine,
                            mechanism::toString(
                                appendStatus));
                        summary.overlayAccepted = false;
                        installBuiltInFallback(
                            definitions,
                            outPolicy);
                        return summary;
                    }
                    ++summary.directiveCount;
                }
            }

            const auto status = staged.seal(definitions);
            if (status !=
                mechanism::CompatibilityPolicyStatus::
                    Valid) {
                logger::error(
                    "Compatibility overlay rejected during "
                    "global validation: {}.",
                    mechanism::toString(status));
                summary.overlayAccepted = false;
                installBuiltInFallback(
                    definitions,
                    outPolicy);
                return summary;
            }
            outPolicy = staged;
            return summary;
        } catch (const std::exception& exception) {
            logger::error(
                "Compatibility overlay loading failed: {}.",
                exception.what());
        } catch (...) {
            logger::error(
                "Compatibility overlay loading failed.");
        }

        summary.overlayAccepted = false;
        installBuiltInFallback(
            definitions,
            outPolicy);
        return summary;
    }
}
