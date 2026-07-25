#include "mechanism/CompatibilityPolicy.h"

#include "mechanism/CatalogIndex.h"

#include <algorithm>

namespace rock_interactive_objects::mechanism
{
    namespace
    {
        [[nodiscard]] bool validDirectiveKind(
            const CompatibilityDirectiveKind kind) noexcept
        {
            return kind ==
                       CompatibilityDirectiveKind::
                           IncludeBase ||
                   kind ==
                       CompatibilityDirectiveKind::
                           ExcludeBase ||
                   kind ==
                       CompatibilityDirectiveKind::
                           ExcludeReference;
        }

        [[nodiscard]] bool sameDirective(
            const CompatibilityDirective& left,
            const CompatibilityDirective& right) noexcept
        {
            return left.definitionIndex ==
                       right.definitionIndex &&
                   left.kind == right.kind &&
                   left.formId == right.formId;
        }

        [[nodiscard]] bool conflictingDirective(
            const CompatibilityDirective& left,
            const CompatibilityDirective& right) noexcept
        {
            if (left.definitionIndex !=
                    right.definitionIndex ||
                left.formId != right.formId) {
                return false;
            }
            return (
                       left.kind ==
                           CompatibilityDirectiveKind::
                               IncludeBase &&
                       right.kind ==
                           CompatibilityDirectiveKind::
                               ExcludeBase) ||
                   (
                       left.kind ==
                           CompatibilityDirectiveKind::
                               ExcludeBase &&
                       right.kind ==
                           CompatibilityDirectiveKind::
                               IncludeBase);
        }

        [[nodiscard]] bool lessDirective(
            const CompatibilityDirective& left,
            const CompatibilityDirective& right) noexcept
        {
            if (left.definitionIndex !=
                right.definitionIndex) {
                return left.definitionIndex <
                       right.definitionIndex;
            }
            if (left.kind != right.kind) {
                return left.kind < right.kind;
            }
            return left.formId < right.formId;
        }
    }

    CompatibilityPolicyStatus CompatibilityPolicy::append(
        const CompatibilityDirective& directive) noexcept
    {
        ready_ = false;
        if (directive.formId == 0 ||
            !validDirectiveKind(directive.kind)) {
            return CompatibilityPolicyStatus::
                InvalidDirective;
        }
        if (size_ >= directives_.size()) {
            return CompatibilityPolicyStatus::
                TooManyDirectives;
        }
        directives_[size_++] = directive;
        return CompatibilityPolicyStatus::Valid;
    }

    CompatibilityPolicyStatus CompatibilityPolicy::seal(
        const std::span<const MechanismDefinition>
            definitions) noexcept
    {
        ready_ = false;
        for (std::size_t index = 0;
             index < size_;
             ++index) {
            const auto& directive = directives_[index];
            if (directive.formId == 0 ||
                !validDirectiveKind(directive.kind) ||
                directive.definitionIndex >=
                    definitions.size()) {
                return CompatibilityPolicyStatus::
                    InvalidDirective;
            }
            for (std::size_t previous = 0;
                 previous < index;
                 ++previous) {
                if (sameDirective(
                        directive,
                        directives_[previous])) {
                    return CompatibilityPolicyStatus::
                        DuplicateDirective;
                }
                if (conflictingDirective(
                        directive,
                        directives_[previous])) {
                    return CompatibilityPolicyStatus::
                        ConflictingDirective;
                }
            }
        }

        /*
         * An overlay may extend an exact base-form allow-list, but it may not
         * make two definitions for the same model/node resolve the same
         * instance. Reference-specific includes are intentionally unsupported,
         * so a shared effective base ID would always be ambiguous.
         */
        for (std::size_t index = 0;
             index < size_;
             ++index) {
            const auto& directive = directives_[index];
            if (directive.kind !=
                CompatibilityDirectiveKind::IncludeBase) {
                continue;
            }
            const auto& definition =
                definitions[directive.definitionIndex];
            for (std::size_t otherIndex = 0;
                 otherIndex < definitions.size();
                 ++otherIndex) {
                if (otherIndex ==
                        directive.definitionIndex ||
                    !catalogTextEquals(
                        definition.modelPath,
                        definitions[otherIndex].modelPath,
                        true) ||
                    !catalogTextEquals(
                        definition.movingNode,
                        definitions[otherIndex].movingNode,
                        false)) {
                    continue;
                }
                if (baseAllowedByOverlay(
                        definitions[otherIndex],
                        otherIndex,
                        directive.formId)) {
                    return CompatibilityPolicyStatus::
                        AmbiguousDefinition;
                }
            }
        }

        std::sort(
            directives_.begin(),
            directives_.begin() +
                static_cast<std::ptrdiff_t>(size_),
            lessDirective);
        ready_ = true;
        return CompatibilityPolicyStatus::Valid;
    }

    bool CompatibilityPolicy::allows(
        const MechanismDefinition& definition,
        const std::size_t definitionIndex,
        const std::uint32_t baseFormId,
        const std::uint32_t referenceFormId) const noexcept
    {
        /*
         * A loader failure leaves the overlay unsealed. Built-in catalogue
         * policy remains authoritative, while every compatibility inclusion
         * fails closed.
         */
        if (!ready_) {
            return definitionAllowsReference(
                definition,
                baseFormId,
                referenceFormId);
        }

        for (std::size_t index = 0;
             index < size_;
             ++index) {
            const auto& directive = directives_[index];
            if (directive.definitionIndex !=
                definitionIndex) {
                continue;
            }
            if (directive.kind ==
                    CompatibilityDirectiveKind::
                        ExcludeReference &&
                directive.formId == referenceFormId) {
                return false;
            }
            if (directive.kind ==
                    CompatibilityDirectiveKind::
                        ExcludeBase &&
                directive.formId == baseFormId) {
                return false;
            }
        }
        return baseAllowedByOverlay(
            definition,
            definitionIndex,
            baseFormId);
    }

    std::span<const CompatibilityDirective>
    CompatibilityPolicy::directives() const noexcept
    {
        return { directives_.data(), size_ };
    }

    bool CompatibilityPolicy::ready() const noexcept
    {
        return ready_;
    }

    void CompatibilityPolicy::clear() noexcept
    {
        directives_ = {};
        size_ = 0;
        ready_ = false;
    }

    bool CompatibilityPolicy::baseAllowedByOverlay(
        const MechanismDefinition& definition,
        const std::size_t definitionIndex,
        const std::uint32_t baseFormId) const noexcept
    {
        bool allowed = definitionAllowsReference(
            definition,
            baseFormId,
            0);
        for (std::size_t index = 0;
             index < size_;
             ++index) {
            const auto& directive = directives_[index];
            if (directive.definitionIndex !=
                    definitionIndex ||
                directive.formId != baseFormId) {
                continue;
            }
            if (directive.kind ==
                CompatibilityDirectiveKind::ExcludeBase) {
                return false;
            }
            if (directive.kind ==
                CompatibilityDirectiveKind::IncludeBase) {
                allowed = true;
            }
        }
        return allowed;
    }

    const char* toString(
        const CompatibilityDirectiveKind kind) noexcept
    {
        switch (kind) {
        case CompatibilityDirectiveKind::IncludeBase:
            return "include-base";
        case CompatibilityDirectiveKind::ExcludeBase:
            return "exclude-base";
        case CompatibilityDirectiveKind::ExcludeReference:
            return "exclude-reference";
        }
        return "unknown";
    }

    const char* toString(
        const CompatibilityPolicyStatus status) noexcept
    {
        switch (status) {
        case CompatibilityPolicyStatus::Valid:
            return "valid";
        case CompatibilityPolicyStatus::TooManyDirectives:
            return "too many directives";
        case CompatibilityPolicyStatus::InvalidDirective:
            return "invalid directive";
        case CompatibilityPolicyStatus::DuplicateDirective:
            return "duplicate directive";
        case CompatibilityPolicyStatus::ConflictingDirective:
            return "conflicting directive";
        case CompatibilityPolicyStatus::AmbiguousDefinition:
            return "ambiguous definition";
        }
        return "unknown";
    }
}
