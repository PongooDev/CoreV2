#include "pch.h"
#include "Weapons/FortDecoTool.h"
#include "Building/BuildingSMActor.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameplayTagContainer.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"
#include "UObject/UObjectIterator.h"

// 16.00 (CL-15685441): with the piece's call stripped, the optimiser also took out everything after it, so there is no call left
// to redirect. ServerCreateBuildingAndSpawnDeco_Implementation (slot 0x162: 0x4BE0E34, the context traps' 0x4BE0F60) ends once
// it has picked the piece's class: its last steps are that call (0x4BE0EF5, 0x4BE1053) and the world's fetch for the sync key.
// The slots run the game's function and then the rest of it, as 15.21 (CL-15083856 0x2F78BDA, 0x2F790DF) has it.
static void* ServerCreateBuildingAndSpawnDeco_ImplementationOriginal = nullptr;
static void* ContextTrapServerCreateBuildingAndSpawnDeco_ImplementationOriginal = nullptr;
static int32_t ServerSpawnDecoIndex = INDEX_NONE;

// What the class' call was asked with and gave; game thread only.
struct FPickedTrapPiece
{
    AFortPlayerController* Controller = nullptr;
    UClass* BuildingClass = nullptr;
    bool bIgnoreCost = false;
};
static FPickedTrapPiece* PickedTrapPiece = nullptr;

using FPickBuildingClass = UClass** (*)(AFortPlayerController* Controller, UClass** OutBuildingClass, int32_t BuildingType, const TArray<UClass*>* Shapes, bool bIgnoreCost, uint8_t Level);
static FPickBuildingClass PickBuildingClassOriginal = nullptr;

static UClass** PickBuildingClassCall(AFortPlayerController* Controller, UClass** OutBuildingClass, int32_t BuildingType, const TArray<UClass*>* Shapes, bool bIgnoreCost, uint8_t Level)
{
    UClass** const Result = PickBuildingClassOriginal(Controller, OutBuildingClass, BuildingType, Shapes, bIgnoreCost, Level);
    if (PickedTrapPiece)
    {
        PickedTrapPiece->Controller = Controller;
        PickedTrapPiece->BuildingClass = Result ? *Result : nullptr;
        PickedTrapPiece->bIgnoreCost = bIgnoreCost;
    }
    return Result;
}

void AFortDecoTool::HookServerCreateBuildingAndSpawnDeco()
{
    uintptr_t ToolCall = 0, ContextTrapCall = 0, PickBuildingClass = 0;
    int32_t Index = INDEX_NONE;
    UClass* const ContextTrapClass = AFortDecoTool_ContextTrap::StaticClass();
    if (!ContextTrapClass || !Finder::FindCreateBuildingAndSpawnDecoRemnants(Index, ServerSpawnDecoIndex, ToolCall, ContextTrapCall, PickBuildingClass))
    {
        return;
    }
    PickBuildingClassOriginal = reinterpret_cast<FPickBuildingClass>(PickBuildingClass);
    Natives::AFortDecoTool_ServerCreateBuildingAndSpawnDeco_bCreateBuildingIgnoreFlags = true;
    Hooks::RedirectCall(L"AFortDecoTool::ServerCreateBuildingAndSpawnDeco_Implementation's building class", reinterpret_cast<uint8_t*>(ToolCall), reinterpret_cast<void*>(&PickBuildingClassCall));
    Hooks::RedirectCall(L"AFortDecoTool_ContextTrap::ServerCreateBuildingAndSpawnDeco_Implementation's building class", reinterpret_cast<uint8_t*>(ContextTrapCall), reinterpret_cast<void*>(&PickBuildingClassCall));
    void** const ToolVTable = *reinterpret_cast<void***>(StaticClass()->GetDefaultObject(true));
    void** const ContextTrapVTable = *reinterpret_cast<void***>(ContextTrapClass->GetDefaultObject(true));
    ServerCreateBuildingAndSpawnDeco_ImplementationOriginal = ToolVTable[Index];
    ContextTrapServerCreateBuildingAndSpawnDeco_ImplementationOriginal = ContextTrapVTable[Index];
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* const Class = *It;
        UObject* const ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** const VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == ServerCreateBuildingAndSpawnDeco_ImplementationOriginal)
        {
            Hooks::SwapVTable(L"AFortDecoTool::ServerCreateBuildingAndSpawnDeco_Implementation", VTable, Index, reinterpret_cast<void*>(&ServerCreateBuildingAndSpawnDeco_ImplementationHK));
        }
        else if (VTable && VTable[Index] == ContextTrapServerCreateBuildingAndSpawnDeco_ImplementationOriginal)
        {
            Hooks::SwapVTable(L"AFortDecoTool_ContextTrap::ServerCreateBuildingAndSpawnDeco_Implementation", VTable, Index, reinterpret_cast<void*>(&ContextTrapServerCreateBuildingAndSpawnDeco_ImplementationHK));
        }
    }
}

void AFortDecoTool::ServerCreateBuildingAndSpawnDeco_ImplementationHK(AFortDecoTool* This, const FVector& BuildingLocation, const FRotator& BuildingRotation, const FVector& Location, const FRotator& Rotation, int32_t InBuildingAttachmentType)
{
    This->CreateBuildingAndSpawnDeco(ServerCreateBuildingAndSpawnDeco_ImplementationOriginal, BuildingLocation, BuildingRotation, Location, Rotation, InBuildingAttachmentType);
}

void AFortDecoTool::ContextTrapServerCreateBuildingAndSpawnDeco_ImplementationHK(AFortDecoTool* This, const FVector& BuildingLocation, const FRotator& BuildingRotation, const FVector& Location, const FRotator& Rotation, int32_t InBuildingAttachmentType)
{
    This->CreateBuildingAndSpawnDeco(ContextTrapServerCreateBuildingAndSpawnDeco_ImplementationOriginal, BuildingLocation, BuildingRotation, Location, Rotation, InBuildingAttachmentType);
}

void AFortDecoTool::CreateBuildingAndSpawnDeco(void* Original, const FVector& BuildingLocation, const FRotator& BuildingRotation, const FVector& Location, const FRotator& Rotation, int32_t InBuildingAttachmentType)
{
    using FImplementation = void (*)(AFortDecoTool*, const FVector&, const FRotator&, const FVector&, const FRotator&, int32_t);
    FPickedTrapPiece Picked;
    FPickedTrapPiece* const Outer = PickedTrapPiece;
    PickedTrapPiece = &Picked;
    reinterpret_cast<FImplementation>(Original)(this, BuildingLocation, BuildingRotation, Location, Rotation, InBuildingAttachmentType);
    PickedTrapPiece = Outer;
    UWorld* const World = GetWorld();
    if (!Picked.Controller || !Picked.BuildingClass || !Picked.BuildingClass->IsChildOf(ABuildingSMActor::StaticClass()) || !World)
    {
        return;
    }

    // A context trap's item also lifts the placing and the validity checks (15.21 0x2F78F5C, 0x2F790FA).
    bool bIgnoreInteractBuildCheck = false;
    bool bIgnoreBuildingValidity = false;
    const AFortDecoTool_ContextTrap* const ContextTrap = AFortDecoTool_ContextTrap::HasContextTrapItemDefinition() ? Cast<AFortDecoTool_ContextTrap>(this) : nullptr;
    if (const UFortItemDefinition* const TrapDefinition = ContextTrap ? static_cast<UFortItemDefinition*>(ContextTrap->ContextTrapItemDefinition) : nullptr)
    {
        const FGameplayTagContainer& Tags = TrapDefinition->GameplayTags;
        bIgnoreInteractBuildCheck = Tags.HasTag(FGameplayTag{ FName(L"Trap.IgnoreInteractBuildCheck") });
        bIgnoreBuildingValidity = Tags.HasTag(FGameplayTag{ FName(L"Trap.Building.Validity.Ignore") });
    }

    // The game's constants (16.00 0x4BE10A0, which still has this step): a building level's height.
    constexpr float LevelHeight = 384.0f;
    FBuildingClassData BuildingClassData;
    BuildingClassData.BuildingClass = Picked.BuildingClass;
    const FVector PieceLocation(BuildingLocation.X, BuildingLocation.Y, FMath::FloorToFloat(BuildingLocation.Z / LevelHeight + 0.5f) * LevelHeight);
    ABuildingSMActor* const Building = AFortPlayerController::ServerCreateBuildingAndSpawnDecoCreateBuildingCall(Picked.Controller, BuildingClassData, PieceLocation, BuildingRotation, false, World->GetTimeSeconds(),
        bIgnoreInteractBuildCheck, Picked.bIgnoreCost, bIgnoreBuildingValidity);
    if (Building)
    {
        using FServerSpawnDeco = void (*)(AFortDecoTool*, const FVector&, const FRotator&, ABuildingSMActor*, int32_t);
        reinterpret_cast<FServerSpawnDeco>((*reinterpret_cast<void***>(this))[ServerSpawnDecoIndex])(this, Location, Rotation, Building, InBuildingAttachmentType);
    }
}
