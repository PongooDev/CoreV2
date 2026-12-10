#include "pch.h"
#include "Building/BuildingWall.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"

#include <cstring>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortBuilding, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortBuilding)

// ETInteractionType::IT_Simple: a player's press of interact.
static constexpr uint8_t InteractSimple = 1;

// EDoorOpenStyle (11.20 on).
static constexpr uint8_t DoorOpenStyleOpen = 0;
static constexpr uint8_t DoorOpenStyleClose = 3;
namespace
{

    // FInteractionType's members, by their reflected offsets (2.5 to 3.1: InteractionType +0, RequestingPawn +4, an
    // unreflected pawn +0xC that the wall's CanInteract reads, InteractComponent +0x14, InteractPoint +0x1C; 0x28 bytes).
    struct FInteractionTypeLayout
    {
        int32_t Size = -1;
        int32_t InteractionType = -1;
        int32_t RequestingPawn = -1;
        int32_t InteractComponent = -1;
        int32_t InteractPoint = -1;
    };
}

static const FInteractionTypeLayout& InteractionTypeLayout()
{
    static const FInteractionTypeLayout Layout = []
    {
        FInteractionTypeLayout Result;
        UFunction* Function = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortInteractInterface:ServerOnAttemptInteract");
        UProperty* Param = Function ? Function->FindPropertyByName(FName(L"InteractType", FNAME_Find)) : nullptr;
        if (!Param || !Param->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty))
        {
            return Result;
        }
        UScriptStruct* Struct = static_cast<UStructProperty*>(Param)->Struct;
        const auto Offset = [Struct](const wchar_t* Name)
        {
            UProperty* Member = Struct ? Struct->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
            return Member ? Member->GetOffset_ForInternal() : -1;
        };
        Result.Size = Struct ? Struct->GetStructureSize() : -1;
        Result.InteractionType = Offset(L"InteractionType");
        Result.RequestingPawn = Offset(L"RequestingPawn");
        Result.InteractComponent = Offset(L"InteractComponent");
        Result.InteractPoint = Offset(L"InteractPoint");
        return Result;
    }();
    return Layout;
}

bool ABuildingWall::IsDoor() const
{
    return HasDoor() && DoorMesh != nullptr && DoorComponent != nullptr;
}

bool ABuildingWall::ServerOnAttemptInteract(AFortPawn* RequestingPawn)
{
#if WITH_SERVER_CODE
    const FInteractionTypeLayout& Layout = InteractionTypeLayout();
    if (!RequestingPawn || !IsDoor() || Layout.Size <= 0 || Layout.Size > 0x80 || Layout.InteractionType < 0 || Layout.RequestingPawn < 0 || Layout.InteractComponent < 0
        || !Finder::ResolveServerOnAttemptInteractLive())
    {
        return false;
    }
    static UClass* InteractInterface = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortInteractInterface");
    void* Interface = InteractInterface ? Natives::UObject_GetInterfaceAddress(reinterpret_cast<UObject*>(this), InteractInterface) : nullptr;
    if (!Interface)
    {
        return false;
    }

    alignas(8) uint8_t InteractType[0x80] = {};
    InteractType[Layout.InteractionType] = InteractSimple;
    const FWeakObjectPtr Pawn(reinterpret_cast<UObject*>(RequestingPawn));
    FMemory::Memcpy(InteractType + Layout.RequestingPawn, &Pawn, sizeof(Pawn));
    // The pawn again in the unreflected slot after it (21.40's RequestingPlayerController sits there; 3.1's wall
    // CanInteract casts it to AFortPlayerPawn), when the layout leaves room for it before InteractComponent.
    if (Layout.InteractComponent - Layout.RequestingPawn >= 2 * static_cast<int32_t>(sizeof(Pawn)))
    {
        FMemory::Memcpy(InteractType + Layout.RequestingPawn + sizeof(Pawn), &Pawn, sizeof(Pawn));
    }
    const FWeakObjectPtr Component(static_cast<UObject*>(DoorComponent));
    FMemory::Memcpy(InteractType + Layout.InteractComponent, &Component, sizeof(Component));
    if (Layout.InteractPoint >= 0)
    {
        const FVector Point = GetTransform().GetLocation();
        FMemory::Memcpy(InteractType + Layout.InteractPoint, &Point, sizeof(Point));
    }

    // The interface's own vtable (UHT's exec for it calls the same slot on the interface pointer).
    using FServerOnAttemptInteract = bool (*)(void* This, const void* InteractType);
    void** VTable = *static_cast<void***>(Interface);
    return reinterpret_cast<FServerOnAttemptInteract>(VTable[Natives::IFortInteractInterface_ServerOnAttemptInteractIndex])(Interface, InteractType);
#else
    return false;
#endif
}

bool ABuildingWall::SetDoorOpen(bool bOpen, AActor* DoorOpener)
{
#if WITH_SERVER_CODE
    if (!IsDoor() || !Finder::ResolveSetDoorOpenLive(reinterpret_cast<UObject*>(this), Member_DoorComponent.GetOffsetChecked()))
    {
        return false;
    }
    const uint8_t DoorState = Member_DoorOpenStyle.IsAvailable() ? (bOpen ? DoorOpenStyleOpen : DoorOpenStyleClose) : static_cast<uint8_t>(bOpen);
    Natives::ABuildingWall_SetDoorOpen(this, DoorState, DoorOpener);
    return true;
#else
    return false;
#endif
}

void ABuildingWall::Open_Implementation(AController* ControllerInstigator)
{
#if WITH_SERVER_CODE
    // Best guess at Epic's body (21.40 names the slot, its PDB has no body): the door's own open, as its interaction
    // does, away from the instigator's pawn. The Season 12 locks pass no instigator: the door's default side.
    if (Role != ROLE_Authority || !IsDoor() || bDoorOpen)
    {
        return;
    }
    SetDoorOpen(true, ControllerInstigator ? reinterpret_cast<AActor*>(ControllerInstigator->GetPawn()) : nullptr);
#endif
}

void ABuildingWall::Close_Implementation(AController* ControllerInstigator)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !IsDoor() || !bDoorOpen)
    {
        return;
    }
    SetDoorOpen(false, ControllerInstigator ? reinterpret_cast<AActor*>(ControllerInstigator->GetPawn()) : nullptr);
#endif
}

void ABuildingWall::Open_ImplementationHK(void* OpenableInterface, AController* ControllerInstigator)
{
    reinterpret_cast<ABuildingWall*>(static_cast<uint8_t*>(OpenableInterface) - OpenableInterfaceOffset)->Open_Implementation(ControllerInstigator);
}

void ABuildingWall::Close_ImplementationHK(void* OpenableInterface, AController* ControllerInstigator)
{
    reinterpret_cast<ABuildingWall*>(static_cast<uint8_t*>(OpenableInterface) - OpenableInterfaceOffset)->Close_Implementation(ControllerInstigator);
}

void ABuildingWall::HookVTables()
{
#if WITH_SERVER_CODE
    // IOpenableInterface's execOpen / execClose call the interface's own slot (12.00 CL-11556442: execOpen 0x24B7AD0,
    // shared with ICosmeticPreviewInterface::execCustomizePreviewInstance, "call [rax+10h]"), which the wall's interface
    // vtable (0x5A56080, at +0xAB8) fills with the shared empty function. Builds whose wall isn't openable skip this.
    UClass* const OpenableInterface = FindObject<UClass>(nullptr, L"/Script/FortniteGame.OpenableInterface");
    UFunction* const OpenFunction = OpenableInterface ? FindObject<UFunction>(nullptr, L"/Script/FortniteGame.OpenableInterface:Open") : nullptr;
    UFunction* const CloseFunction = OpenableInterface ? FindObject<UFunction>(nullptr, L"/Script/FortniteGame.OpenableInterface:Close") : nullptr;
    UClass* const Class = OpenFunction && CloseFunction && HasDoor() ? StaticClass() : nullptr;
    UObject* const Default = Class ? Class->GetDefaultObject(false) : nullptr;
    if (!Default)
    {
        return;
    }
    if (!Natives::UObject_GetInterfaceAddress)
    {
        Finder::ResolveSpottingLive(FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortSpottableActorInterface"));
    }
    void* const Openable = Natives::UObject_GetInterfaceAddress ? Natives::UObject_GetInterfaceAddress(Default, OpenableInterface) : nullptr;
    if (!Openable)
    {
        UE_LOG(LogFortBuilding, Log, TEXT("Finder: ABuildingWall isn't an IOpenableInterface in this build (GetInterfaceAddress %s)"), (Natives::UObject_GetInterfaceAddress != nullptr) ? TEXT("true") : TEXT("false"));
        return;
    }
    OpenableInterfaceOffset = static_cast<uint8_t*>(Openable) - reinterpret_cast<uint8_t*>(Default);
    void** const VTable = *static_cast<void***>(Openable);
    const auto Restore = [VTable](UFunction* Function, void* Hook, const wchar_t* Name)
    {
        const int32_t Index = Finder::InterfaceImplementationIndex(Function);
        if (Index < 0)
        {
            UE_LOG(LogFortBuilding, Error, TEXT("Finder: %s slot not found"), Name);
            return;
        }
        if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])))
        {
            UE_LOG(LogFortBuilding, Log, TEXT("Finder: %s (interface slot %d) is native in this build"), Name, Index);
            return;
        }
        Hooks::SwapVTable(Name, VTable, Index, Hook);
        UE_LOG(LogFortBuilding, Log, TEXT("Finder: %s (interface +0x%llX, slot %d) is stripped, restored"), Name, OpenableInterfaceOffset, Index);
    };
    Restore(OpenFunction, reinterpret_cast<void*>(&Open_ImplementationHK), L"ABuildingWall::Open_Implementation");
    Restore(CloseFunction, reinterpret_cast<void*>(&Close_ImplementationHK), L"ABuildingWall::Close_Implementation");
#endif
}
