#include "mechanism/CuratedCatalog.h"

#include <array>
#include <cctype>

namespace rock_interactive_objects::mechanism
{
    namespace
    {
        constexpr double kRefrigeratorOpenAngleRadians = 1.658062696;
        constexpr double kFileCabinetTravel = 11.382073;

        [[nodiscard]] MechanismDefinition makeRefrigeratorDoor() noexcept
        {
            constexpr Vec3 pivot{ 31.897461, -25.118622, 95.499191 };
            constexpr Vec3 axis{ 0.0, 0.0, 1.0 };

            MechanismDefinition definition{};
            definition.identifier = "player-house-refrigerator-exterior-door";
            definition.modelPath =
                "SetDressing\\PlayerHouse\\PlayerHouse_KitchenRefrigeratorDoor02.nif";
            definition.movingNode =
                "PlayerHouse_Ruin_KitchenRefrigeratorDoorMesh002";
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

        [[nodiscard]] MechanismDefinition makeOfficeFileCabinetDrawer() noexcept
        {
            constexpr Vec3 closedOrigin{ 0.0, -35.753410, 65.298012 };
            constexpr Vec3 axis{ 0.0, -1.0, 0.0 };

            MechanismDefinition definition{};
            definition.identifier = "office-file-cabinet-drawer";
            definition.modelPath =
                "SetDressing\\Office\\OfficeFileCabinet01.nif";
            definition.movingNode = "B_DRAWER";
            definition.kind = MechanismKind::Prismatic;
            definition.geometry = {
                closedOrigin,
                axis,
                0.0,
                kFileCabinetTravel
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
                    closedOrigin + axis * kFileCabinetTravel,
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
        static const std::array<MechanismDefinition, 2> definitions{
            makeRefrigeratorDoor(),
            makeOfficeFileCabinetDrawer()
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
