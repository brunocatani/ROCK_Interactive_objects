#include "mechanism/MechanismDefinition.h"

#include <algorithm>
#include <cmath>

namespace rock_interactive_objects::mechanism
{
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
        }
        return "unknown";
    }
}
