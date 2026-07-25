#include "mechanism/CatalogIndex.h"

#include <algorithm>

namespace rock_interactive_objects::mechanism
{
    namespace
    {
        [[nodiscard]] constexpr char canonicalCharacter(
            const char character) noexcept
        {
            if (character == '/') {
                return '\\';
            }
            return character >= 'A' && character <= 'Z' ?
                static_cast<char>(character - 'A' + 'a') :
                character;
        }

        [[nodiscard]] bool beginsWithMeshesPrefix(
            const std::string_view path) noexcept
        {
            constexpr std::string_view prefix = "meshes\\";
            if (path.size() < prefix.size()) {
                return false;
            }
            for (std::size_t index = 0;
                 index < prefix.size();
                 ++index) {
                if (canonicalCharacter(path[index]) !=
                    prefix[index]) {
                    return false;
                }
            }
            return true;
        }

        [[nodiscard]] std::string_view
        withoutOptionalMeshesPrefix(
            const std::string_view path) noexcept
        {
            constexpr std::size_t prefixLength = 7;
            return beginsWithMeshesPrefix(path) ?
                path.substr(prefixLength) :
                path;
        }

        [[nodiscard]] bool policiesOverlap(
            const MechanismInstancePolicy& left,
            const MechanismInstancePolicy& right) noexcept
        {
            if (!left.requireExactBaseForm ||
                !right.requireExactBaseForm) {
                return true;
            }
            for (std::size_t leftIndex = 0;
                 leftIndex < left.allowedBaseFormCount;
                 ++leftIndex) {
                for (std::size_t rightIndex = 0;
                     rightIndex <
                        right.allowedBaseFormCount;
                     ++rightIndex) {
                    if (left.allowedBaseFormIds[leftIndex] ==
                        right.allowedBaseFormIds[rightIndex]) {
                        return true;
                    }
                }
            }
            return false;
        }
    }

    bool catalogTextEquals(
        const std::string_view leftValue,
        const std::string_view rightValue,
        const bool stripMeshesPrefix) noexcept
    {
        const std::string_view left =
            stripMeshesPrefix ?
                withoutOptionalMeshesPrefix(leftValue) :
                leftValue;
        const std::string_view right =
            stripMeshesPrefix ?
                withoutOptionalMeshesPrefix(rightValue) :
                rightValue;
        if (left.size() != right.size()) {
            return false;
        }
        for (std::size_t index = 0;
             index < left.size();
             ++index) {
            if (canonicalCharacter(left[index]) !=
                canonicalCharacter(right[index])) {
                return false;
            }
        }
        return true;
    }

    std::uint64_t normalizedModelPathHash(
        const std::string_view path) noexcept
    {
        const auto normalized =
            withoutOptionalMeshesPrefix(path);
        std::uint64_t hash = 1469598103934665603ull;
        for (const char character : normalized) {
            hash ^= static_cast<std::uint8_t>(
                canonicalCharacter(character));
            hash *= 1099511628211ull;
        }
        return hash == 0 ? 1 : hash;
    }

    CatalogIndexStatus CatalogIndex::build(
        const std::span<const MechanismDefinition>
            definitions) noexcept
    {
        clear();
        if (definitions.empty()) {
            return CatalogIndexStatus::Empty;
        }
        if (definitions.size() > entries_.size()) {
            return CatalogIndexStatus::TooManyDefinitions;
        }

        for (std::size_t index = 0;
             index < definitions.size();
             ++index) {
            const auto& definition = definitions[index];
            if (validateDefinition(definition) !=
                DefinitionStatus::Valid) {
                clear();
                return CatalogIndexStatus::InvalidDefinition;
            }
            for (std::size_t previous = 0;
                 previous < index;
                 ++previous) {
                const auto& other = definitions[previous];
                if (definition.identifier ==
                    other.identifier) {
                    clear();
                    return CatalogIndexStatus::
                        DuplicateIdentifier;
                }
                if (catalogTextEquals(
                        definition.modelPath,
                        other.modelPath,
                        true) &&
                    catalogTextEquals(
                        definition.movingNode,
                        other.movingNode,
                        false) &&
                    policiesOverlap(
                        definition.instancePolicy,
                        other.instancePolicy)) {
                    clear();
                    return CatalogIndexStatus::
                        AmbiguousDefinition;
                }
            }

            entries_[count_++] = {
                .pathHash = normalizedModelPathHash(
                    definition.modelPath),
                .definitionIndex =
                    static_cast<std::uint16_t>(index)
            };
        }

        std::sort(
            entries_.begin(),
            entries_.begin() +
                static_cast<std::ptrdiff_t>(count_),
            [](const Entry& left, const Entry& right) {
                if (left.pathHash != right.pathHash) {
                    return left.pathHash < right.pathHash;
                }
                return left.definitionIndex <
                       right.definitionIndex;
            });
        ready_ = true;
        return CatalogIndexStatus::Valid;
    }

    CatalogCandidates CatalogIndex::candidates(
        const std::string_view modelPath,
        const std::span<const MechanismDefinition>
            definitions) const noexcept
    {
        CatalogCandidates result{};
        if (!ready_ || definitions.size() != count_) {
            return result;
        }
        const auto hash = normalizedModelPathHash(modelPath);
        for (std::size_t index = 0;
             index < count_;
             ++index) {
            const auto& entry = entries_[index];
            if (entry.pathHash < hash) {
                continue;
            }
            if (entry.pathHash > hash) {
                break;
            }
            if (entry.definitionIndex >= definitions.size() ||
                !catalogTextEquals(
                    modelPath,
                    definitions[entry.definitionIndex].
                        modelPath,
                    true)) {
                continue;
            }
            if (result.count >=
                result.definitionIndexes.size()) {
                result.overflow = true;
                continue;
            }
            result.definitionIndexes[result.count++] =
                entry.definitionIndex;
        }
        return result;
    }

    bool CatalogIndex::ready() const noexcept
    {
        return ready_;
    }

    void CatalogIndex::clear() noexcept
    {
        entries_ = {};
        count_ = 0;
        ready_ = false;
    }

    const char* toString(
        const CatalogIndexStatus status) noexcept
    {
        switch (status) {
        case CatalogIndexStatus::Valid:
            return "valid";
        case CatalogIndexStatus::Empty:
            return "empty";
        case CatalogIndexStatus::TooManyDefinitions:
            return "too many definitions";
        case CatalogIndexStatus::InvalidDefinition:
            return "invalid definition";
        case CatalogIndexStatus::DuplicateIdentifier:
            return "duplicate identifier";
        case CatalogIndexStatus::AmbiguousDefinition:
            return "ambiguous definition";
        }
        return "unknown";
    }
}
