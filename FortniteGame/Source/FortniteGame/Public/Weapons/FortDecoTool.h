#pragma once

#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "Templates/SubclassOf.h"
#include "Weapons/FortWeapon.h"

#include <cstdint>

class ABuildingSMActor;
class AFortPlayerController;
class UFortItemDefinition;

// The tool a trap is placed with.
class AFortDecoTool : public AFortWeapon
{
    DefineUnrealClass(AFortDecoTool, FortniteGame)
    DefineUFunction(ServerCreateBuildingAndSpawnDeco)
    DefineUFunction(ServerSpawnDeco)

public:
    static void HookServerCreateBuildingAndSpawnDeco();

private:
    static void ServerCreateBuildingAndSpawnDeco_ImplementationHK(AFortDecoTool* This, const FVector& BuildingLocation, const FRotator& BuildingRotation, const FVector& Location, const FRotator& Rotation, int32_t InBuildingAttachmentType);
    static void ContextTrapServerCreateBuildingAndSpawnDeco_ImplementationHK(AFortDecoTool* This, const FVector& BuildingLocation, const FRotator& BuildingRotation, const FVector& Location, const FRotator& Rotation, int32_t InBuildingAttachmentType);
    void CreateBuildingAndSpawnDeco(void* Original, const FVector& BuildingLocation, const FRotator& BuildingRotation, const FVector& Location, const FRotator& Rotation, int32_t InBuildingAttachmentType);
};

// A trap whose piece depends on where it goes (the Chiller, the Damage Trap): its item holds a floor and a wall trap.
class AFortDecoTool_ContextTrap : public AFortDecoTool
{
    DefineUnrealClass(AFortDecoTool_ContextTrap, FortniteGame)

public:
    DefineOptionalUProperty(UFortItemDefinition*, ContextTrapItemDefinition)
    static bool HasContextTrapItemDefinition() { return Member_ContextTrapItemDefinition.IsAvailable(); }
};
