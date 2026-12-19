#include "pch.h"
#include "Player/FortControllerComponent_Interaction.h"
#include "Athena/FortAthenaSupplyDrop.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "Hooks.h"
#include "Natives.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortInteraction, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortInteraction)

static UClass* InteractInterfaceClass = nullptr;

// The actor's IFortInteractInterface::ServerNotifyStartLongUse or ServerNotifyEndLongUse (Index), for the component's player.
static void NotifyLongUse(UFortControllerComponent_Interaction* Component, AActor* Actor, int32_t Index, const TCHAR* Name)
{
    const AFortPlayerController* const Controller = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Component->GetOwner()));
    AFortPlayerPawn* const Pawn = Controller ? Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(static_cast<AFortPawn*>(Controller->MyFortPawn))) : nullptr;
    void* const Interface = Actor && Pawn && Index >= 0 ? Natives::UObject_GetInterfaceAddress(reinterpret_cast<UObject*>(Actor), InteractInterfaceClass) : nullptr;
    if (!Interface)
    {
        return;
    }
    reinterpret_cast<void (*)(void*, AFortPlayerPawn*)>((*reinterpret_cast<void***>(Interface))[Index])(Interface, Pawn);

    static bool bLogged = false;
    if (!bLogged)
    {
        bLogged = true;
        UE_LOG(LogFortInteraction, Log, TEXT("Long use: %s's %s reaches %s (logged once)"), *Pawn->GetName(), Name, *Actor->GetName());
    }
}

// Best guess at the stripped body (no build has it): the RPC carries only the actor, and the interface's functions of the
// same names take the player's pawn (21.40: ServerNotifyStartLongUse(AFortPlayerPawn*)). The supply drop's are whole
// (12.50 0x18F3A70 / 0x18F3A40): with authority and bReplicateLongUseNotifies they count NumPlayersInteracting, whose
// OnRep (0x18F0E10) starts and stops the searching sound for every other player.
void UFortControllerComponent_Interaction::ServerNotifyStartLongUse_Implementation(AActor* Actor)
{
#if WITH_SERVER_CODE
    NotifyLongUse(this, Actor, Natives::IFortInteractInterface_ServerNotifyStartLongUseIndex, TEXT("ServerNotifyStartLongUse"));
#endif
}

void UFortControllerComponent_Interaction::ServerNotifyEndLongUse_Implementation(AActor* Actor)
{
#if WITH_SERVER_CODE
    NotifyLongUse(this, Actor, Natives::IFortInteractInterface_ServerNotifyEndLongUseIndex, TEXT("ServerNotifyEndLongUse"));
#endif
}

void UFortControllerComponent_Interaction::ServerNotifyStartLongUse_ImplementationHK(UFortControllerComponent_Interaction* This, AActor* Actor)
{
    This->ServerNotifyStartLongUse_Implementation(Actor);
}

void UFortControllerComponent_Interaction::ServerNotifyEndLongUse_ImplementationHK(UFortControllerComponent_Interaction* This, AActor* Actor)
{
    This->ServerNotifyEndLongUse_Implementation(Actor);
}

void UFortControllerComponent_Interaction::HookVTables()
{
#if WITH_SERVER_CODE
    // The RPCs are 12.40's. 12.50 (CL-13137020): execServerNotifyStartLongUse 0x28601B0 calls slot 0x86 (the validate,
    // returns true) then 0x87; execServerNotifyEndLongUse 0x28600F0 calls 0x88 then 0x89; 0x87 and 0x89 hold the shared
    // empty function 0x6879A0.
    UClass* const InteractionClass = StaticClass();
    UFunction* const StartFunction = InteractionClass ? FindStaticFunction_ServerNotifyStartLongUse() : nullptr;
    UFunction* const EndFunction = StartFunction ? FindStaticFunction_ServerNotifyEndLongUse() : nullptr;
    UObject* const Default = EndFunction ? InteractionClass->GetDefaultObject(false) : nullptr;
    if (!Default)
    {
        return;
    }
    const int32_t StartIndex = Finder::ImplementationIndex(StartFunction);
    const int32_t EndIndex = Finder::ImplementationIndex(EndFunction);
    void** const DefaultVTable = *reinterpret_cast<void***>(Default);
    void* const StrippedStart = StartIndex >= 0 ? DefaultVTable[StartIndex] : nullptr;
    void* const StrippedEnd = EndIndex >= 0 ? DefaultVTable[EndIndex] : nullptr;
    if (StartIndex == EndIndex || !StrippedStart || !StrippedEnd || !Finder::IsStubFunction(reinterpret_cast<uintptr_t>(StrippedStart))
        || !Finder::IsStubFunction(reinterpret_cast<uintptr_t>(StrippedEnd)))
    {
        UE_LOG(LogFortInteraction, Log, TEXT("Finder: UFortControllerComponent_Interaction's long-use notifies (slots 0x%X, 0x%X) have the build's own bodies"), StartIndex, EndIndex);
        return;
    }
    // What the bodies call: the interface's two slots, told apart in the supply drop's overrides.
    UClass* const SupplyDropClass = AFortAthenaSupplyDrop::StaticClass();
    UObject* const SupplyDropDefault = SupplyDropClass && AFortAthenaSupplyDrop::HasNumPlayersInteracting() ? SupplyDropClass->GetDefaultObject(false) : nullptr;
    InteractInterfaceClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortInteractInterface");
    if (!SupplyDropDefault || !InteractInterfaceClass
        || !Finder::ResolveServerNotifyLongUseLive(SupplyDropDefault, AActor::RoleOffset(), AFortAthenaSupplyDrop::NumPlayersInteractingOffset())
        || !Natives::UObject_GetInterfaceAddress)
    {
        UE_LOG(LogFortInteraction, Log, TEXT("Finder: UFortControllerComponent_Interaction's long-use notifies are stripped, but no actor's IFortInteractInterface takes them in this build: left alone"));
        return;
    }
    int32_t Restored = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* const Class = *It;
        UObject* const ClassDefault = Class->IsChildOf(InteractionClass) ? Class->GetDefaultObject(false) : nullptr;
        void** const VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[StartIndex] == StrippedStart && VTable[EndIndex] == StrippedEnd)
        {
            const bool bStart = Hooks::SwapVTable(L"UFortControllerComponent_Interaction::ServerNotifyStartLongUse_Implementation", VTable, StartIndex,
                reinterpret_cast<void*>(&ServerNotifyStartLongUse_ImplementationHK));
            const bool bEnd = Hooks::SwapVTable(L"UFortControllerComponent_Interaction::ServerNotifyEndLongUse_Implementation", VTable, EndIndex,
                reinterpret_cast<void*>(&ServerNotifyEndLongUse_ImplementationHK));
            Restored += bStart && bEnd ? 1 : 0;
        }
    }
    UE_LOG(LogFortInteraction, Log, TEXT("Finder: UFortControllerComponent_Interaction::ServerNotifyStartLongUse_Implementation (slot 0x%X) and ServerNotifyEndLongUse_Implementation (slot 0x%X) are stripped, restored in %d classes"),
        StartIndex, EndIndex, Restored);
#endif
}
