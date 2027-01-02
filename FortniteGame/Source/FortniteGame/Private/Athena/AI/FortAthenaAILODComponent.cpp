#include "pch.h"
#include "Athena/AI/FortAthenaAILODComponent.h"
#include "AI/FortAIDirector.h"
#include "Finder.h"
#include "Hooks.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

AFortAIDirector* UFortAthenaAILODComponent::GetCurrentAIDirector(const UObject* WorldContextObject)
{
    AFortAIDirector* const AIDirector = AFortAIDirector::GetCurrent(WorldContextObject);
    if (AIDirector)
    {
        // Before the first pawn is on the list, so UpdateAILOD never runs without them.
        AIDirector->InitPlayerLODViewConeSettings();
    }
    return AIDirector;
}

void UFortAthenaAILODComponent::BeginPlayHK(UFortAthenaAILODComponent* This)
{
    BeginPlayOG(This);
    // 15.50 0x222D290 ends with this on the server.
    AFortPawn* const Pawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(This->GetOwner()));
    AFortAIDirector* const AIDirector = Pawn ? GetCurrentAIDirector(This->GetOwner()) : nullptr;
    if (AIDirector)
    {
        AIDirector->RegisterLODAIPawn(Pawn);
    }
}

void UFortAthenaAILODComponent::EndPlayHK(UFortAthenaAILODComponent* This, EEndPlayReason::Type EndPlayReason)
{
    // 15.50 0x22312F0 takes the pawn off before Super::EndPlay.
    if (AFortAIDirector* const AIDirector = AFortAIDirector::GetCurrent(This->GetOwner()))
    {
        AIDirector->UnregisterLODAIPawn(Cast<AFortPawn>(reinterpret_cast<UObject*>(This->GetOwner())));
    }
    EndPlayOG(This, EndPlayReason);
}

void UFortAthenaAILODComponent::HookCallSites()
{
#if WITH_SERVER_CODE
    // Without the director no pawn is on its list, so a level that drops never rises again. An ability with a
    // MinimumRequiredAILODLevel drops it: OnChangedPawnMinimumAILODLevel (13.00 0x1C902D0) takes the pawn down to that
    // minimum and leaves the rest to the next UpdateAILOD. GA_NPC_Parent_Tethered's is Lowest, which puts the pawn to sleep
    // (OnAILODLevelLowest, 13.00 0x2712930: DORM_DormantAll, SetIsSleeping): a Loot Shark hooked with a fishing rod froze
    // for good and let its rider go.
    uint8_t* BeginPlayCall = nullptr;
    uint8_t* EndPlayCall = nullptr;
    if (!Finder::AILODComponentGetCurrentCalls(BeginPlayCall, EndPlayCall) || !AFortAIDirector::CanInitPlayerLODViewConeSettings())
    {
        // 16.00 (BeginPlay 0x1ACFF80, EndPlay 0x1CC7CE8): GetCurrent was inlined to null and `if (AIDirector)` went with it.
        const int32_t BeginPlay = Finder::HasColdPieces() && !BeginPlayCall && StaticClass() ? Natives::UActorComponent_BeginPlayIndex : -1;
        if (BeginPlay >= 0 && AFortAIDirector::CanInitPlayerLODViewConeSettings() && Finder::ResolveLODAIPawnRegistration())
        {
            void** const VTable = *reinterpret_cast<void***>(StaticClass()->GetDefaultObject());
            // EndPlay first, as below.
            if (Hooks::SwapVTable(L"UFortAthenaAILODComponent::EndPlay", VTable, BeginPlay + 1, reinterpret_cast<void*>(&EndPlayHK), reinterpret_cast<void**>(&EndPlayOG)))
            {
                Hooks::SwapVTable(L"UFortAthenaAILODComponent::BeginPlay", VTable, BeginPlay, reinterpret_cast<void*>(&BeginPlayHK), reinterpret_cast<void**>(&BeginPlayOG));
            }
        }
        return;
    }
    // 15.21 (0x202C040): UFortPawnComponent_Convert::InternalConvertPawn (0x250613D) takes a hired or recruited pawn off the list.
    uint8_t* const UnregisterCall = Finder::AILODComponentUnregisterCall(EndPlayCall);
    // EndPlay first: a pawn that is put on the list has to come off it, the director keeps a raw pointer.
    if (Hooks::RedirectCall(L"UFortAthenaAILODComponent::EndPlay AFortAIDirector::GetCurrent", EndPlayCall, reinterpret_cast<void*>(&AFortAIDirector::GetCurrent)))
    {
        Hooks::RedirectCall(L"UFortAthenaAILODComponent::BeginPlay AFortAIDirector::GetCurrent", BeginPlayCall, reinterpret_cast<void*>(&GetCurrentAIDirector));
        if (UnregisterCall)
        {
            Hooks::RedirectCall(L"UFortAthenaAILODComponent unregister AFortAIDirector::GetCurrent", UnregisterCall, reinterpret_cast<void*>(&AFortAIDirector::GetCurrent));
        }
    }
#endif
}
