#pragma once

#include "Internationalization/Text.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"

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

public:
    DefineUProperty(FText, TeleportHUDReasonText)
    DefineUProperty(AFortAthenaMutator_Daybreak*, CachedDaybreakMutator)
    // Replicated: while it is set the client streams its start in (16.40 0x3CA7CC8).
    DefineUProperty(bool, bTeleportingToSpawnLocation)
    // Replicated: when the player escaped, 0 before.
    DefineUProperty(float, PlayerExitReachedTime)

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
};
