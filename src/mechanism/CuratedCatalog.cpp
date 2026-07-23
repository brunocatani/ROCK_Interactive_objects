#include "mechanism/CuratedCatalog.h"

#include <array>
#include <cctype>

namespace rock_interactive_objects::mechanism
{
    namespace
    {
        constexpr double kRefrigeratorOpenAngleRadians = 1.658062696;

        [[nodiscard]] MechanismDefinition makeRefrigeratorDoor(
            const std::string_view identifier,
            const std::string_view modelPath,
            const std::string_view movingNode) noexcept
        {
            constexpr Vec3 pivot{ 31.897461, -25.118622, 95.499191 };
            constexpr Vec3 axis{ 0.0, 0.0, 1.0 };

            MechanismDefinition definition{};
            definition.identifier = identifier;
            definition.modelPath = modelPath;
            definition.movingNode = movingNode;
            definition.kind = MechanismKind::Revolute;
            definition.geometry = {
                pivot,
                axis,
                0.0,
                kRefrigeratorOpenAngleRadians
            };
            definition.releaseBehavior = ReleaseBehavior::HoldWhereReleased;
            definition.nativeRequestPolicy = NativeRequestPolicy::YieldImmediately;
            definition.collisionFollowsMovingNode = true;
            definition.fixedAndMovingBodiesSharePhysicsSystem = false;

            (void)definition.path.append({
                0.0,
                { pivot, {} }
            });
            (void)definition.path.append({
                1.0,
                {
                    pivot,
                    fromUnitAxisAngle(axis, kRefrigeratorOpenAngleRadians)
                }
            });
            return definition;
        }

        [[nodiscard]] MechanismDefinition makeOfficeFileCabinetDrawer(
            const std::string_view identifier,
            const std::string_view modelPath,
            const Vec3 closedOrigin,
            const double travel) noexcept
        {
            constexpr Vec3 axis{ 0.0, -1.0, 0.0 };

            MechanismDefinition definition{};
            definition.identifier = identifier;
            definition.modelPath = modelPath;
            definition.movingNode = "B_DRAWER";
            definition.kind = MechanismKind::Prismatic;
            definition.geometry = {
                closedOrigin,
                axis,
                0.0,
                travel
            };
            definition.releaseBehavior = ReleaseBehavior::HoldWhereReleased;
            definition.nativeRequestPolicy = NativeRequestPolicy::YieldImmediately;
            definition.collisionFollowsMovingNode = true;
            definition.fixedAndMovingBodiesSharePhysicsSystem = true;

            (void)definition.path.append({
                0.0,
                { closedOrigin, {} }
            });
            (void)definition.path.append({
                1.0,
                {
                    closedOrigin + axis * travel,
                    {}
                }
            });
            return definition;
        }

        [[nodiscard]] char canonicalPathCharacter(const char character) noexcept
        {
            if (character == '/') {
                return '\\';
            }
            return static_cast<char>(
                std::tolower(static_cast<unsigned char>(character)));
        }

        [[nodiscard]] bool beginsWithMeshesPrefix(
            const std::string_view path) noexcept
        {
            constexpr std::string_view prefix = "meshes\\";
            if (path.size() < prefix.size()) {
                return false;
            }
            for (std::size_t index = 0; index < prefix.size(); ++index) {
                if (canonicalPathCharacter(path[index]) != prefix[index]) {
                    return false;
                }
            }
            return true;
        }

        [[nodiscard]] std::string_view withoutOptionalMeshesPrefix(
            const std::string_view path) noexcept
        {
            constexpr std::size_t prefixLength = 7;
            return beginsWithMeshesPrefix(path) ? path.substr(prefixLength) : path;
        }

        [[nodiscard]] bool equalsCanonical(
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
            for (std::size_t index = 0; index < left.size(); ++index) {
                if (canonicalPathCharacter(left[index]) !=
                    canonicalPathCharacter(right[index])) {
                    return false;
                }
            }
            return true;
        }
    }

    std::span<const MechanismDefinition> curatedCatalog() noexcept
    {
        /*
         * These six variants were independently verified from the local
         * Fallout 4 VR ESM and NIFs. The refrigerator clips share an exact
         * pivot and 95-degree Z rotation. Cabinet 01/02/03 share the same
         * B_DRAWER collision architecture but have distinct closed origins
         * and authored travel distances.
         */
        static const std::array<MechanismDefinition, 6> definitions{
            makeRefrigeratorDoor(
                "player-house-refrigerator-exterior-door",
                "SetDressing\\PlayerHouse\\PlayerHouse_KitchenRefrigeratorDoor02.nif",
                "PlayerHouse_Ruin_KitchenRefrigeratorDoorMesh002"),
            makeRefrigeratorDoor(
                "player-house-ruin-refrigerator-exterior-door-01",
                "SetDressing\\PlayerHouse_Ruin\\PlayerHouse_Ruin_KitchenRefrigeratorDoor01.nif",
                "PlayerHouse_Ruin_KitchenRefrigeratorDoorMesh003"),
            makeRefrigeratorDoor(
                "player-house-ruin-refrigerator-exterior-door-03",
                "SetDressing\\PlayerHouse_Ruin\\PlayerHouse_Ruin_KitchenRefrigeratorDoor03.nif",
                "PlayerHouse_Ruin_KitchenRefrigeratorDoorMesh003"),
            makeOfficeFileCabinetDrawer(
                "office-file-cabinet-01-drawer",
                "SetDressing\\Office\\OfficeFileCabinet01.nif",
                { 0.0, -35.753410, 65.298012 },
                11.382073),
            makeOfficeFileCabinetDrawer(
                "office-file-cabinet-02-drawer",
                "SetDressing\\Office\\OfficeFileCabinet02.nif",
                { 0.080292, -15.505054, 55.984535 },
                7.847733),
            makeOfficeFileCabinetDrawer(
                "office-file-cabinet-03-drawer",
                "SetDressing\\Office\\OfficeFileCabinet03.nif",
                { -0.084137, -14.303509, 31.320702 },
                7.847732)
        };
        return definitions;
    }

    CatalogValidation validateCuratedCatalog() noexcept
    {
        const auto definitions = curatedCatalog();
        for (std::size_t index = 0; index < definitions.size(); ++index) {
            const auto status = validateDefinition(definitions[index]);
            if (status != DefinitionStatus::Valid) {
                return { status, index };
            }
        }
        return {};
    }

    const MechanismDefinition* findCuratedMechanism(
        const std::string_view modelPath,
        const std::string_view movingNode) noexcept
    {
        for (const auto& definition : curatedCatalog()) {
            if (equalsCanonical(modelPath, definition.modelPath, true) &&
                equalsCanonical(movingNode, definition.movingNode, false)) {
                return &definition;
            }
        }
        return nullptr;
    }
}
