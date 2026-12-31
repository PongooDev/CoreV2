#include "pch.h"
#include "FortGameFrameworkComponent_EventMode.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItemDefinition.h"
#include "Natives.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogEventMode, Log, All);

static void (*BeginPlayOG)(UFortGameFrameworkComponent_EventMode* This) = nullptr;

void UFortGameFrameworkComponent_EventMode::BeginPlay()
{
    BeginPlayOG(this);
#if WITH_SERVER_CODE
    // The switch 13.00's BeginPlay still reads (0x5FA4078, on by default); 12.50 has none.
    static const IConsoleVariable* const EnableEventMode = IConsoleManager::Get().FindConsoleVariable(L"EventMode.Enable");
    AFortPlayerControllerAthena* const Controller = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(GetOwner()));
    if (!Controller || Controller->Role != ROLE_Authority || (EnableEventMode && EnableEventMode->GetInt() == 0))
    {
        return;
    }
    Controller->OnPlayerPawnPossessed.AddUniqueDynamic(this, FindStaticFunction_OnPlayerPawnPossessed()->GetFName());
    // A feature that starts with the match already on finds the player's pawn there.
    if (APawn* const Pawn = Controller->GetPawn())
    {
        OnPlayerPawnPossessed(Pawn);
    }
#endif
}

void UFortGameFrameworkComponent_EventMode::OnPlayerPawnPossessed(APawn* PossessedPawn)
{
#if WITH_SERVER_CODE
    // Best guess of Epic's body, from the client's half: the client's OnExitVehicle (13.00 0x917700) turns Event Mode back
    // on when the pawn's weapon is the ActivatorAsset, so the server gives it and has it in hand.
    AFortPlayerControllerAthena* const Controller = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(GetOwner()));
    UFortWorldItemDefinition* const Activator = PossessedPawn && Controller && Controller->WorldInventory ? Cast<UFortWorldItemDefinition>(ActivatorAsset.LoadSynchronous()) : nullptr;
    // The client's primary bar has one harvesting slot: not beside a pickaxe.
    if (!Activator || Controller->FindPickaxeEntry(nullptr))
    {
        return;
    }
    UFortKismetLibrary::K2_GiveItemToPlayer(Controller, Activator, 1, false);
    const FFortItemEntry* const Entry = Controller->FindPickaxeEntry(Activator);
    UE_LOG(LogEventMode, Log, TEXT("OnPlayerPawnPossessed: %s %s %s"), *Controller->GetName(), Entry ? TEXT("gets") : TEXT("couldn't be given"), *Activator->GetName());
    // As GiveLoadoutPickaxe: the client keeps the guid until its quickbar has the item.
    if (Entry && AFortPlayerController::FindStaticFunction_ClientEquipItem())
    {
        Controller->ClientEquipItem(Entry->ItemGuid, true);
    }
#endif
}

DEFINE_FUNCTION(UFortGameFrameworkComponent_EventMode::execOnPlayerPawnPossessed)
{
    P_GET_OBJECT(APawn, Z_Param_PossessedPawn);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortGameFrameworkComponent_EventMode*>(Context)->OnPlayerPawnPossessed(Z_Param_PossessedPawn);
    P_NATIVE_END;
}

void UFortGameFrameworkComponent_EventMode::BeginPlayHK(UFortGameFrameworkComponent_EventMode* This)
{
    This->BeginPlay();
}

void UFortGameFrameworkComponent_EventMode::HookVTables()
{
#if WITH_SERVER_CODE
    // Each world's UWorld::OnBeforeBeginPlay runs it.
    UFunction* const Handler = !BeginPlayOG && StaticClass() ? FindStaticFunction_OnPlayerPawnPossessed() : nullptr;
    UObject* const Default = Handler ? StaticClass()->GetDefaultObject(false) : nullptr;
    UObject* const ComponentDefault = Default && UActorComponent::StaticClass() ? UActorComponent::StaticClass()->GetDefaultObject(false) : nullptr;
    const int32_t BeginPlayIndex = Natives::UActorComponent_BeginPlayIndex;
    if (!ComponentDefault)
    {
        return;
    }
    if (BeginPlayIndex < 0 || !Member_ActivatorAsset.IsAvailable() || !AFortPlayerController::HasOnPlayerPawnPossessed()
        || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        UE_LOG(LogEventMode, Error, TEXT("Finder: the components' BeginPlay slot (%d), ActivatorAsset, OnPlayerPawnPossessed or FFrame::Step isn't found, Event Mode's item isn't given"), BeginPlayIndex);
        return;
    }
    // Stripped: BeginPlay calls nothing but its Super (12.61 0x693030, 13.20 0x91A7D0 and 13.30 0x921F70 as 13.00), and the
    // handler's exec, which its twin of another class shares (13.00 0x919C90), ends in the empty function.
    void** const VTable = *reinterpret_cast<void***>(Default);
    const uintptr_t Own = reinterpret_cast<uintptr_t>(VTable[BeginPlayIndex]);
    const uintptr_t Super = reinterpret_cast<uintptr_t>((*reinterpret_cast<void***>(ComponentDefault))[BeginPlayIndex]);
    // Without the switch it is only a jump there, which has no unwind entry to decode by.
    bool bOnlySuper = Own == Super || (*reinterpret_cast<const uint8_t*>(Own) == 0xE9 && Finder::RelativeTarget(Own, 1, 5) == Super);
    if (!bOnlySuper)
    {
        const auto Branches = Finder::DecodedDirectBranches(Own);
        bOnlySuper = !Branches.empty();
        for (const auto& [Site, Target] : Branches)
        {
            bOnlySuper &= Target == Super;
        }
    }
    bool bEmptyHandler = Finder::ExecHasNoBody(Handler);
    for (const auto& [Site, Target] : Finder::DecodedDirectBranches(reinterpret_cast<uintptr_t>(Handler->GetNativeFunc())))
    {
        bEmptyHandler |= Finder::IsStubFunction(Target);
    }
    if (!bOnlySuper || !bEmptyHandler)
    {
        UE_LOG(LogEventMode, Log, TEXT("Finder: UFortGameFrameworkComponent_EventMode's BeginPlay (0x%llX, stripped: %d) or OnPlayerPawnPossessed (stripped: %d) has a body in this build, left alone"),
            Own - Finder::ImageBase(), bOnlySuper, bEmptyHandler);
        return;
    }
    BeginPlayOG = reinterpret_cast<decltype(BeginPlayOG)>(Own);
    Hooks::SwapVTable(L"UFortGameFrameworkComponent_EventMode::BeginPlay", VTable, BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK));
    Handler->SetNativeFunc(&execOnPlayerPawnPossessed);
#endif
}
