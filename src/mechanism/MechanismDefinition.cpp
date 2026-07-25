#include "mechanism/MechanismDefinition.h"

#include <algorithm>
#include <cmath>

namespace rock_interactive_objects::mechanism
{
    namespace
    {
        template <std::size_t N>
        [[nodiscard]] bool validUniqueFormIds(
            const std::array<std::uint32_t, N>& values,
            const std::size_t count) noexcept
        {
            if (count > values.size()) {
                return false;
            }
            for (std::size_t index = 0;
                 index < count;
                 ++index) {
                if (values[index] == 0) {
                    return false;
                }
                for (std::size_t previous = 0;
                     previous < index;
                     ++previous) {
                    if (values[previous] == values[index]) {
                        return false;
                    }
                }
            }
            return true;
        }
    }

    DefinitionStatus validateDefinition(
        const MechanismDefinition& definition) noexcept
    {
        if (definition.identifier.empty()) {
            return DefinitionStatus::MissingIdentifier;
        }
        if (definition.modelPath.empty()) {
            return DefinitionStatus::MissingModelPath;
        }
        if (definition.movingNode.empty()) {
            return DefinitionStatus::MissingMovingNode;
        }

        if (!isFinite(definition.geometry.closedOriginOrPivotInParent) ||
            !isFinite(definition.geometry.axisInParent) ||
            !std::isfinite(definition.geometry.minimumCoordinate) ||
            !std::isfinite(definition.geometry.maximumCoordinate) ||
            definition.geometry.maximumCoordinate <=
                definition.geometry.minimumCoordinate) {
            return DefinitionStatus::InvalidGeometry;
        }

        if (definition.kind != MechanismKind::AuthoredSpatialPath) {
            Vec3 normalizedAxis{};
            if (!tryNormalize(definition.geometry.axisInParent, normalizedAxis) ||
                length(normalizedAxis - definition.geometry.axisInParent) > 1.0e-6) {
                return DefinitionStatus::InvalidGeometry;
            }
        }

        if (definition.path.validateComplete() != MotionPathStatus::Valid) {
            return DefinitionStatus::InvalidPath;
        }
        if (!validUniqueFormIds(
                definition.instancePolicy.allowedBaseFormIds,
                definition.instancePolicy.allowedBaseFormCount) ||
            !validUniqueFormIds(
                definition.instancePolicy.excludedReferenceFormIds,
                definition.instancePolicy.excludedReferenceFormCount) ||
            (definition.instancePolicy.requireExactBaseForm &&
                definition.instancePolicy.allowedBaseFormCount == 0)) {
            return DefinitionStatus::InvalidInstancePolicy;
        }
        if (validateSemanticProfile(
                definition.semanticProfile) !=
            SemanticProfileStatus::Valid) {
            return DefinitionStatus::InvalidSemanticProfile;
        }
        if (validateMotionAudioProfile(
                definition.audioProfile) !=
            MotionAudioProfileStatus::Valid) {
            return DefinitionStatus::InvalidAudioProfile;
        }
        switch (definition.nativeSemanticPolicy) {
        case NativeSemanticPolicy::None:
            break;
        case NativeSemanticPolicy::
            OpenCloseAtSettledEndpoints:
        {
            bool hasClosedEndpoint = false;
            bool hasOpenEndpoint = false;
            for (std::size_t index = 0;
                 index <
                    definition.semanticProfile.detentCount;
                 ++index) {
                const auto& detent =
                    definition.semanticProfile.detents[
                        index];
                if (!detent.endpoint) {
                    continue;
                }
                hasClosedEndpoint |=
                    detent.q <=
                        kNativeClosedEndpointMaximumQ;
                hasOpenEndpoint |=
                    detent.q >=
                        kNativeOpenEndpointMinimumQ;
            }
            if (!hasClosedEndpoint || !hasOpenEndpoint) {
                return DefinitionStatus::
                    InvalidNativeSemanticPolicy;
            }
            break;
        }
        default:
            return DefinitionStatus::
                InvalidNativeSemanticPolicy;
        }
        return DefinitionStatus::Valid;
    }

    double coordinateAtNormalizedQ(
        const MechanismDefinition& definition,
        const double q) noexcept
    {
        if (!std::isfinite(q)) {
            return definition.geometry.minimumCoordinate;
        }
        const double clampedQ = std::clamp(q, 0.0, 1.0);
        return definition.geometry.minimumCoordinate +
               (definition.geometry.maximumCoordinate -
                   definition.geometry.minimumCoordinate) *
                   clampedQ;
    }

    bool definitionAllowsReference(
        const MechanismDefinition& definition,
        const std::uint32_t baseFormId,
        const std::uint32_t referenceFormId) noexcept
    {
        const auto& policy = definition.instancePolicy;
        for (std::size_t index = 0;
             index < policy.excludedReferenceFormCount;
             ++index) {
            if (policy.excludedReferenceFormIds[index] ==
                referenceFormId) {
                return false;
            }
        }

        if (!policy.requireExactBaseForm) {
            return true;
        }
        for (std::size_t index = 0;
             index < policy.allowedBaseFormCount;
             ++index) {
            if (policy.allowedBaseFormIds[index] ==
                baseFormId) {
                return true;
            }
        }
        return false;
    }

    std::uint64_t stableDefinitionKey(
        const MechanismDefinition& definition) noexcept
    {
        std::uint64_t hash = 1469598103934665603ull;
        for (const char character : definition.identifier) {
            hash ^= static_cast<std::uint8_t>(character);
            hash *= 1099511628211ull;
        }
        return hash == 0 ? 1 : hash;
    }

    const char* toString(const DefinitionStatus status) noexcept
    {
        switch (status) {
        case DefinitionStatus::Valid:
            return "valid";
        case DefinitionStatus::MissingIdentifier:
            return "missing identifier";
        case DefinitionStatus::MissingModelPath:
            return "missing model path";
        case DefinitionStatus::MissingMovingNode:
            return "missing moving node";
        case DefinitionStatus::InvalidGeometry:
            return "invalid geometry";
        case DefinitionStatus::InvalidPath:
            return "invalid spatial path";
        case DefinitionStatus::InvalidInstancePolicy:
            return "invalid instance policy";
        case DefinitionStatus::InvalidSemanticProfile:
            return "invalid semantic profile";
        case DefinitionStatus::InvalidAudioProfile:
            return "invalid audio profile";
        case DefinitionStatus::
            InvalidNativeSemanticPolicy:
            return "invalid native semantic policy";
        }
        return "unknown";
    }
}
