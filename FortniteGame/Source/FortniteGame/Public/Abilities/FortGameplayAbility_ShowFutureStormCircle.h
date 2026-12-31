#pragma once

#include "Abilities/FortGameplayAbility.h"
#include "GameplayEffect.h"
#include "UObject/Stack.h"

// What a character's storm service gives (from 16.00): the player sees the storm circle after the next until
// NumCirclesToShowBeforeEnding have been shown. The build keeps its tag (Ability.ShowFutureStormCircleOnMap, owned while it runs)
// and has no code left in it (16.00 CL-15685441: ActivateAbility and HandleSafeZoneUpdated empty, EndAbility only the parent's).
class UFortGameplayAbility_ShowFutureStormCircle : public UFortGameplayAbility
{
    DefineUnrealClass(UFortGameplayAbility_ShowFutureStormCircle, FortniteGame)
    DefineUFunction(HandleSafeZoneUpdated)

public:
    // 1, 0 and 0 (no limit) in 16.00.
    DefineUStructProperty(FScalableFloat, NumCirclesToShowBeforeEnding)
    DefineUStructProperty(FScalableFloat, TrackShownCirclesDelay)
    DefineUStructProperty(FScalableFloat, MaximumDuration)

    static void HookVTables();
    // Without it the service would take the bars for nothing.
    static bool IsRestored() { return bRestored; }

private:
    static inline bool bRestored = false;

    void ActivateAbility();
    void EndAbility();
    void HandleSafeZoneUpdated();
    void StartTrackingShownCircles();
    void OnMaximumDurationReached();

    // ActivationInfo is passed by address, as MSVC passes a struct of its size.
    static void ActivateAbilityHK(UFortGameplayAbility_ShowFutureStormCircle* This, uint32_t Handle, const void* ActorInfo, const void* ActivationInfo, const void* TriggerEventData);
    static void EndAbilityHK(UFortGameplayAbility_ShowFutureStormCircle* This, uint32_t Handle, const void* ActorInfo, const void* ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled);
    DECLARE_FUNCTION(execHandleSafeZoneUpdated);
};
