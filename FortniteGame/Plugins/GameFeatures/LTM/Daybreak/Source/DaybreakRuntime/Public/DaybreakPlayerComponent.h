#pragma once

#include "Engine/EngineTypes.h"
#include "GameplayEffect.h"
#include "Internationalization/Text.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class AController;
class AFortAthenaMutator_Daybreak;
class AFortPlayerControllerAthena;
struct FRotator;
struct FVector;

// Impossible Escape's part of a player's controller (16.40, DaybreakPlayerComponentBP_C). The client's halves are intact;
// whatever made it and wrote it isn't in the build.
class UDaybreakPlayerComponent : public UFortControllerComponent
{
    DefineUnrealClass(UDaybreakPlayerComponent, DaybreakRuntime)
    DefineUFunction(ClientArrivedAtStartingLocation)
    DefineUFunction(ClientHideHud)
    DefineUFunction(ClientPlayIntroMontage)
    DefineUFunction(ClientSpawnIntroCamera)
    DefineUFunction(ServerOnIntroFinished)

public:
    DefineUProperty(FText, TeleportHUDReasonText)
    DefineUProperty(AFortAthenaMutator_Daybreak*, CachedDaybreakMutator)
    // Replicated: while it is set the client streams its start in (16.40 0x3CA7CC8).
    DefineUProperty(bool, bTeleportingToSpawnLocation)
    // Replicated: when the player escaped, 0 before.
    DefineUProperty(float, PlayerExitReachedTime)
    DefineUProperty(FTimerHandle, IntroEndFailSafeTimerHandle)
    DefineUStructProperty(FScalableFloat, MaxTimeAlottedForIntro)

    static bool IsAvailable()
    {
        return StaticClass() && Member_TeleportHUDReasonText.IsAvailable() && Member_bTeleportingToSpawnLocation.IsAvailable() && Member_PlayerExitReachedTime.IsAvailable()
            && FindStaticFunction_ClientArrivedAtStartingLocation();
    }
    // Core's: the controller's component, null where it has none.
    static UDaybreakPlayerComponent* FindFor(AController* Controller);

    // Core's names, both.
    void TeleportToSpawnLocation(const FVector& Location, const FRotator& Rotation);
    void OnArrivedAtSpawnLocation(const FVector& Location, const FRotator& Rotation);
    void SetPlayerExitReachedTime(float CurrentMatchTime);

    void ClientHideHud(bool bInHideHud);
    void ClientPlayIntroMontage(bool bInPlayMontage);
    void ServerOnIntroFinished_Implementation();
    void OnMaxTimeForIntroExpired();
    static void HookNatives();

private:
    DECLARE_FUNCTION(execServerOnIntroFinished);
    static bool HasIntro();
    // Core's.
    void StartIntro();
};
