#pragma once

#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class AController;
class AFortAthenaMutator_Bodyguard;
class AFortPlayerStateAthena;

// 15.50's (BodyguardRuntime): None, Bodyguard, VIP.
enum class EBodyguardPlayerRole : uint8_t
{
    None,
    Bodyguard,
    VIP
};

// Bodyguard's part of a player's controller (15.50). The client's halves (the OnRep, the Client functions) are intact; what made
// it and wrote it isn't in the build.
class UBodyguardPlayerComponent : public UFortControllerComponent
{
    DefineUnrealClass(UBodyguardPlayerComponent, BodyguardRuntime)
    DefineUFunction(ClientOnLocalSquadVIPTookDamage)
    DefineUFunction(ClientOnNotifyVIPTeammateIsDowned)
    DefineUFunction(ClientOnTeamEliminated)
    DefineUFunction(ClientOnVIPHasBeenReassigned)
    DefineUFunction(ClientPlayerEliminatedVIP)
    DefineUFunction(OnPlacementSet)
    DefineUFunction(OnPlayerRevived)

public:
    DefineUProperty(AFortAthenaMutator_Bodyguard*, ManagingMutator)
    // Both replicated.
    DefineUProperty(uint8_t, BodyguardRole)
    DefineUProperty(bool, bIsReviving)

    static bool IsAvailable();

    // Core's: the controller's component, null where it has none.
    static UBodyguardPlayerComponent* FindFor(AController* Controller);

    void SetBodyguardRole(EBodyguardPlayerRole NewRole);

    // To the player's client; a bot has none.
    void ClientOnLocalSquadVIPTookDamage();
    void ClientOnNotifyVIPTeammateIsDowned();
    void ClientOnTeamEliminated();
    void ClientOnVIPHasBeenReassigned(AFortPlayerStateAthena* NewVIPlayerState);
    void ClientPlayerEliminatedVIP();

    void OnPlacementSet(AFortPlayerStateAthena* Sender, int32_t NewPlace);
    // The owner got up with EventInstigator's help.
    void OnPlayerRevived(AController* EventInstigator);

    static void HookNatives();

private:
    void CallClient(UFunction* Function);

    DECLARE_FUNCTION(execOnPlacementSet);
    DECLARE_FUNCTION(execOnPlayerRevived);
};
