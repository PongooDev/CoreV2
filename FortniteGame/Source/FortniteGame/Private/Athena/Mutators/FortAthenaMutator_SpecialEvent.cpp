#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_SpecialEvent.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortRuntimeOptions.h"
#include "GameFramework/PlayerState.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "ObjectLayout.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogSpecialEvent, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogSpecialEvent)

void AFortAthenaMutator_SpecialEvent::FortGameStateAthena_ModifyNamedWeights(TMap<FName, float>& NamedWeights) const
{
    // SetNamedWeightForContainerLootRoll and SetWeightForContainerLootRoll (8.51 0x196D7A0, 0x196D8A0) only store them.
    if (!HasContainerLootRollWeight())
    {
        return;
    }
    const FName Name = NamedWeightForContainerLootRoll;
    if (!Name.IsNone())
    {
        NamedWeights.FindOrAdd(Name) = WeightForContainerLootRoll;
    }
}

AFortAthenaMutator_SpecialEvent* AFortAthenaMutator_SpecialEvent::GetCurrent(UWorld* World)
{
    UClass* const SpecialEventClass = World ? StaticClass() : nullptr;
    if (!SpecialEventClass)
    {
        return nullptr;
    }
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    AFortGameModeAthena* const GameMode = Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode()));
    for (const TArray<UObject*>* List : { GameState ? GameState->GetGameplayMutatorList() : nullptr, GameMode ? GameMode->GetGameplayMutatorList() : nullptr })
    {
        for (int32_t Index = 0; List && Index < List->Num(); ++Index)
        {
            UObject* const Mutator = (*List)[Index];
            if (Mutator && Mutator->IsA(SpecialEventClass))
            {
                return static_cast<AFortAthenaMutator_SpecialEvent*>(Mutator);
            }
        }
    }
    return nullptr;
}

#if WITH_SERVER_CODE
// FortGameStateAthena_OnLoggedIn's slot: the one override that loads GameplayEffectsToApplyOnLogin's data (14.60
// 0x223CF60: mov rdi, [rsi+520h]). The destructor (slot 0) frees the array.
static int32_t OnLoggedInIndex(UClass* Class, UClass* ParentClass, ptrdiff_t EffectsOffset)
{
    UObject* const Default = Class->GetDefaultObject(false);
    UObject* const ParentDefault = ParentClass ? ParentClass->GetDefaultObject(false) : nullptr;
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    void** const ParentVTable = ParentDefault ? *reinterpret_cast<void***>(ParentDefault) : nullptr;
    int32_t Found = -1;
    for (int32_t Slot = 1; VTable && ParentVTable && Slot < 0x200; ++Slot)
    {
        const uintptr_t Entry = reinterpret_cast<uintptr_t>(VTable[Slot]);
        if (Entry < Finder::TextBegin() || Entry >= Finder::TextEnd())
        {
            break;
        }
        const uintptr_t End = VTable[Slot] != ParentVTable[Slot] ? Finder::FunctionEnd(Entry) : 0;
        if (!End)
        {
            continue;
        }
        std::vector<std::pair<uintptr_t, uintptr_t>> Pieces = Finder::FunctionChunks(Entry);
        Pieces.emplace_back(Entry, End);
        for (const auto& [Begin, PieceEnd] : Pieces)
        {
            for (uintptr_t Site = Begin; Site + 7 <= PieceEnd; ++Site)
            {
                const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Site);
                if ((Code[0] & 0xF8) == 0x48 && Code[1] == 0x8B && (Code[2] & 0xC0) == 0x80 && *reinterpret_cast<const int32_t*>(Code + 3) == EffectsOffset && Found != Slot)
                {
                    if (Found >= 0)
                    {
                        UE_LOG(LogSpecialEvent, Warning, TEXT("Finder: AFortAthenaMutator_SpecialEvent::FortGameStateAthena_OnLoggedIn could be slot 0x%X or 0x%X, not called"), Found, Slot);
                        return -1;
                    }
                    Found = Slot;
                }
            }
        }
    }
    if (Found >= 0)
    {
        UE_LOG(LogSpecialEvent, Log, TEXT("Finder: AFortAthenaMutator_SpecialEvent::FortGameStateAthena_OnLoggedIn is slot 0x%X"), Found);
    }
    else
    {
        UE_LOG(LogSpecialEvent, Warning, TEXT("Finder: AFortAthenaMutator_SpecialEvent::FortGameStateAthena_OnLoggedIn not found, an event's lobby leaves its players their pickaxe"));
    }
    return Found;
}
#endif

void AFortAthenaMutator_SpecialEvent::FortGameStateAthena_OnLoggedIn(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    if (!PlayerController || !Member_GameplayEffectsToApplyOnLogin.IsAvailable())
    {
        return;
    }
    static const int32_t Index = OnLoggedInIndex(StaticClass(), AFortAthenaMutator::StaticClass(), Member_GameplayEffectsToApplyOnLogin.GetOffsetChecked());
    if (Index >= 0)
    {
        CallVirtual<uint8_t>(this, Index, PlayerController);
    }
#endif
}

void AFortAthenaMutator_SpecialEvent::SendToNightNight()
{
#if WITH_SERVER_CODE
    // No build has the body (21.40's is empty too); inferred from what the client still answers. As 10.40's
    // ANightNightBase::ReturnToNight: ClientReportPhaseFound, a client RPC nothing in the exe sends. Its _Implementation
    // (14.60 0x20D2D10, 21.40 0x1490E2D70) takes the phase "TeddyItIsBedTime" and only while its own
    // bShouldAllowNightNightMode is on, puts the game instance to sleep (+0x1A5, in memory alone) and leaves the match;
    // the menu then shows FrontEnd_RockyRidgeV2_Final_New ("To be Continued...") in place of the lobby. While the backend
    // leaves that option off the RPC would do nothing, so the players go back to the lobby.
    UWorld* const World = Role == ROLE_Authority ? GetWorld() : nullptr;
    AGameStateBase* const GameState = World ? World->GetGameState() : nullptr;
    if (!GameState)
    {
        return;
    }
    const wchar_t* const NightNightPhase = L"TeddyItIsBedTime";
    const UFortRuntimeOptions* const Options = UFortRuntimeOptions::Get();
    const bool bToTheNight = Options && Options->ShouldAllowNightNightMode() && AFortPlayerControllerAthena::FindStaticFunction_ClientReportPhaseFound()
        && !Finder::StringRefs(NightNightPhase).empty();
    UFunction* const ReturnToMainMenu = AFortPlayerController::FindStaticFunction_ReturnToMainMenu();
    // Leaving changes the player array.
    TArray<AFortPlayerController*> Controllers;
    for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        if (AFortPlayerController* const Controller = PlayerState ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(PlayerState->GetOwner())) : nullptr)
        {
            Controllers.Add(Controller);
        }
    }
    UE_LOG(LogSpecialEvent, Log, TEXT("[AFortAthenaMutator_SpecialEvent::SendToNightNight()] %d players go %s"), Controllers.Num(),
        bToTheNight ? L"to sleep (ClientReportPhaseFound)" : L"back to the lobby (bShouldAllowNightNightMode is off)");
    for (AFortPlayerController* const Controller : Controllers)
    {
        AFortPlayerControllerAthena* const Athena = bToTheNight ? Cast<AFortPlayerControllerAthena>(Controller) : nullptr;
        if (Athena)
        {
            Athena->ClientReportPhaseFound(FString(NightNightPhase));
        }
        else if (ReturnToMainMenu)
        {
            Controller->ProcessEvent(ReturnToMainMenu, nullptr);
        }
    }

    // Core's: a client whose hotfix predates the option ignores the RPC and would stay in the ended event. Whoever is
    // still here then goes back to the lobby; one that only leaves slowly is asleep by then and gets the screen anyway.
    if (bToTheNight && ReturnToMainMenu)
    {
        TArray<FWeakObjectPtr> WeakControllers;
        for (AFortPlayerController* const Controller : Controllers)
        {
            WeakControllers.Add(FWeakObjectPtr(Controller));
        }
        constexpr float StayedBehindDelay = 5.0f;
        FTimerHandle Handle;
        World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakControllers, ReturnToMainMenu]()
        {
            int32_t Remaining = 0;
            for (const FWeakObjectPtr& WeakController : WeakControllers)
            {
                if (AFortPlayerController* const Controller = static_cast<AFortPlayerController*>(WeakController.Get()))
                {
                    ++Remaining;
                    Controller->ProcessEvent(ReturnToMainMenu, nullptr);
                }
            }
            UE_LOG(LogSpecialEvent, Log, TEXT("[AFortAthenaMutator_SpecialEvent::SendToNightNight()] %d players stayed and go back to the lobby"), Remaining);
        }), StayedBehindDelay, false);
    }
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_SpecialEvent::execSendToNightNight)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_SpecialEvent*>(Context)->SendToNightNight();
    P_NATIVE_END;
}

void AFortAthenaMutator_SpecialEvent::HookNatives()
{
#if WITH_SERVER_CODE
    UFunction* const Function = StaticClass() ? FindStaticFunction_SendToNightNight() : nullptr;
    const uintptr_t Body = Function ? Finder::ParameterlessExecTarget(reinterpret_cast<uintptr_t>(Function->GetNativeFunc())) : 0;
    if (!Function || Function->GetNativeFunc() == &execSendToNightNight)
    {
        return;
    }
    const bool bStripped = Body && Finder::IsStubFunction(Body);
    if (bStripped)
    {
        Function->SetNativeFunc(&execSendToNightNight);
    }
    UE_LOG(LogSpecialEvent, Log, TEXT("Hook AFortAthenaMutator_SpecialEvent::SendToNightNight: %s"), bStripped ? L"native" : L"the build's");
#endif
}
