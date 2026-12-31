#include "pch.h"
#include "Abilities/FortGameplayAbility_ShowFutureStormCircle.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Athena/FortSafeZoneIndicatorFuture.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "GameFramework/PlayerController.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortShowFutureStormCircle, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortShowFutureStormCircle)

// What the build's class has no members for: the server's half of a running ability.
struct FShowFutureStormCircleState
{
    TWeakObjectPtr<UFortGameplayAbility_ShowFutureStormCircle> Ability;
    TWeakObjectPtr<APlayerController> PlayerController;
    bool bCircleShown = false;
    int32_t NumCirclesShown = 0;
};
static TArray<FShowFutureStormCircleState> RunningAbilities;

static int32_t FindRunningAbility(const UFortGameplayAbility_ShowFutureStormCircle* Ability)
{
    for (int32_t Index = 0; Index < RunningAbilities.Num(); ++Index)
    {
        if (RunningAbilities[Index].Ability.Get() == Ability)
        {
            return Index;
        }
    }
    return INDEX_NONE;
}

static float GetValue(const FScalableFloat& Value)
{
    return Value.GetValueAtLevel(0.0f);
}

static bool HasStormCircle(const AFortGameModeAthena* GameMode)
{
    return GameMode && static_cast<AFortSafeZoneIndicator*>(GameMode->SafeZoneIndicator) != nullptr;
}

// Epic's bodies are in no build Core has. Best guess from the names: what SetExtendedSafeZoneInfo does for the Storm Scout Sniper
// Rifle, until enough new circles have come (the game mode's OnSafeZoneUpdated, once for each).
void UFortGameplayAbility_ShowFutureStormCircle::ActivateAbility()
{
#if WITH_SERVER_CODE
    const AFortPawn* const Pawn = GetActivatingPawn();
    APlayerController* const PlayerController = Pawn ? Cast<APlayerController>(static_cast<AController*>(Pawn->Controller)) : nullptr;
    AFortGameModeAthena* const GameMode = PlayerController ? AFortGameModeAthena::GetCurrent(PlayerController) : nullptr;
    if (!GameMode)
    {
        K2_EndAbility();
        return;
    }
    for (int32_t Index = RunningAbilities.Num() - 1; Index >= 0; --Index)
    {
        if (!RunningAbilities[Index].Ability.Get())
        {
            RunningAbilities.RemoveAt(Index);
        }
    }
    FShowFutureStormCircleState State;
    State.Ability = this;
    State.PlayerController = PlayerController;
    RunningAbilities.Add(State);
    UFortKismetLibrary::SetExtendedSafeZoneInfo(PlayerController, true);

    FTimerManager& TimerManager = PlayerController->GetWorld()->GetTimerManager();
    const float Delay = GetValue(TrackShownCirclesDelay);
    if (Delay > 0.0f)
    {
        FTimerHandle TrackTimer;
        TimerManager.SetTimer(TrackTimer, FTimerDelegate::CreateUObject(this, &UFortGameplayAbility_ShowFutureStormCircle::StartTrackingShownCircles), Delay, false);
    }
    else
    {
        StartTrackingShownCircles();
    }
    const float Duration = GetValue(MaximumDuration);
    if (Duration > 0.0f)
    {
        FTimerHandle DurationTimer;
        TimerManager.SetTimer(DurationTimer, FTimerDelegate::CreateUObject(this, &UFortGameplayAbility_ShowFutureStormCircle::OnMaximumDurationReached), Duration, false);
    }
#endif
}

void UFortGameplayAbility_ShowFutureStormCircle::StartTrackingShownCircles()
{
#if WITH_SERVER_CODE
    const int32_t Index = FindRunningAbility(this);
    AFortGameModeAthena* const GameMode = Index != INDEX_NONE ? AFortGameModeAthena::GetCurrent(RunningAbilities[Index].PlayerController.Get()) : nullptr;
    if (GameMode)
    {
        RunningAbilities[Index].bCircleShown = HasStormCircle(GameMode);
        FMulticastScriptDelegate& OnSafeZoneUpdated = GameMode->OnSafeZoneUpdated;
        OnSafeZoneUpdated.AddUniqueDynamic(this, FindStaticFunction_HandleSafeZoneUpdated()->GetFName());
    }
#endif
}

void UFortGameplayAbility_ShowFutureStormCircle::HandleSafeZoneUpdated()
{
#if WITH_SERVER_CODE
    const int32_t Index = FindRunningAbility(this);
    if (Index == INDEX_NONE)
    {
        return;
    }
    FShowFutureStormCircleState& State = RunningAbilities[Index];
    // Bought before the first circle, there was nothing to show yet.
    State.NumCirclesShown += State.bCircleShown ? 1 : 0;
    State.bCircleShown = true;
    if (State.NumCirclesShown >= FMath::Max(static_cast<int32_t>(GetValue(NumCirclesToShowBeforeEnding)), 1))
    {
        K2_EndAbility();
    }
#endif
}

void UFortGameplayAbility_ShowFutureStormCircle::OnMaximumDurationReached()
{
#if WITH_SERVER_CODE
    if (FindRunningAbility(this) != INDEX_NONE)
    {
        K2_EndAbility();
    }
#endif
}

void UFortGameplayAbility_ShowFutureStormCircle::EndAbility()
{
#if WITH_SERVER_CODE
    const int32_t Index = FindRunningAbility(this);
    if (Index == INDEX_NONE)
    {
        return;
    }
    APlayerController* const PlayerController = RunningAbilities[Index].PlayerController.Get();
    RunningAbilities.RemoveAt(Index);
    if (!PlayerController)
    {
        return;
    }
    UFortKismetLibrary::SetExtendedSafeZoneInfo(PlayerController, false);
    if (AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(PlayerController))
    {
        FMulticastScriptDelegate& OnSafeZoneUpdated = GameMode->OnSafeZoneUpdated;
        OnSafeZoneUpdated.RemoveDynamic(this, FindStaticFunction_HandleSafeZoneUpdated()->GetFName());
    }
#endif
}

DEFINE_FUNCTION(UFortGameplayAbility_ShowFutureStormCircle::execHandleSafeZoneUpdated)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortGameplayAbility_ShowFutureStormCircle*>(Context)->HandleSafeZoneUpdated();
    P_NATIVE_END;
}

static void (*EndAbilityNative)(UFortGameplayAbility_ShowFutureStormCircle* This, uint32_t Handle, const void* ActorInfo, const void* ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) = nullptr;

void UFortGameplayAbility_ShowFutureStormCircle::ActivateAbilityHK(UFortGameplayAbility_ShowFutureStormCircle* This, uint32_t, const void*, const void*, const void*)
{
    This->ActivateAbility();
}

void UFortGameplayAbility_ShowFutureStormCircle::EndAbilityHK(UFortGameplayAbility_ShowFutureStormCircle* This, uint32_t Handle, const void* ActorInfo, const void* ActivationInfo, bool bReplicateEndAbility,
    bool bWasCancelled)
{
    // First: the parent's end takes the ability away.
    This->EndAbility();
    EndAbilityNative(This, Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UFortGameplayAbility_ShowFutureStormCircle::HookVTables()
{
#if WITH_SERVER_CODE
    // Asked again with each new world.
    if (bRestored)
    {
        return;
    }
    UObject* const Default = StaticClass() ? StaticClass()->GetDefaultObject() : nullptr;
    UObject* const ParentDefault = Default && UFortGameplayAbility::StaticClass() ? UFortGameplayAbility::StaticClass()->GetDefaultObject() : nullptr;
    if (!ParentDefault || !FindStaticFunction_HandleSafeZoneUpdated() || !AFortGameModeAthena::HasSafeZoneUpdated() || !Member_NumCirclesToShowBeforeEnding.IsAvailable()
        || !Member_TrackShownCirclesDelay.IsAvailable() || !Member_MaximumDuration.IsAvailable())
    {
        return;
    }
    // The class overrides two of its parent's: the first is empty, and the one after it only calls the parent's (16.00 0x7E, 0x82).
    void** const VTable = *reinterpret_cast<void***>(Default);
    void** const ParentVTable = *reinterpret_cast<void***>(ParentDefault);
    int32_t ActivateAbilityIndex = -1;
    int32_t EndAbilityIndex = -1;
    for (int32_t Slot = 0; Slot < 0x90 && EndAbilityIndex < 0; ++Slot)
    {
        const uintptr_t Function = reinterpret_cast<uintptr_t>(VTable[Slot]);
        const uintptr_t Parent = reinterpret_cast<uintptr_t>(ParentVTable[Slot]);
        if (Function == Parent)
        {
            continue;
        }
        if (ActivateAbilityIndex < 0)
        {
            ActivateAbilityIndex = Finder::IsStubFunction(Function) && !Finder::IsStubFunction(Parent) ? Slot : -1;
            continue;
        }
        const auto Calls = Finder::DecodedDirectCalls(Function);
        EndAbilityIndex = Calls.size() == 1 && Calls.front().second == Parent ? Slot : -1;
    }
    if (EndAbilityIndex < 0)
    {
        UE_LOG(LogFortShowFutureStormCircle, Warning, TEXT("Finder: UFortGameplayAbility_ShowFutureStormCircle isn't stripped as expected (ActivateAbility %d), left alone"), ActivateAbilityIndex);
        return;
    }
    // SetExtendedSafeZoneInfo's restoration looks for it too, where that function is found stripped.
    if (!Natives::AFortSafeZoneIndicatorFuture_WhitelistedPlayers
        && (!AFortSafeZoneIndicator::HasFutureReplicator() || !AFortSafeZoneIndicatorFuture::HasNextNextCircle() || !Finder::ResolveSafeZoneWhitelistedPlayersLive(AFortSafeZoneIndicator::FutureReplicatorOffset())))
    {
        return;
    }
    bRestored = true;
    FindStaticFunction_HandleSafeZoneUpdated()->SetNativeFunc(&execHandleSafeZoneUpdated);
    Hooks::SwapVTable(L"UFortGameplayAbility_ShowFutureStormCircle::EndAbility", VTable, EndAbilityIndex, reinterpret_cast<void*>(&EndAbilityHK), reinterpret_cast<void**>(&EndAbilityNative));
    Hooks::SwapVTable(L"UFortGameplayAbility_ShowFutureStormCircle::ActivateAbility", VTable, ActivateAbilityIndex, reinterpret_cast<void*>(&ActivateAbilityHK));
#endif
}
