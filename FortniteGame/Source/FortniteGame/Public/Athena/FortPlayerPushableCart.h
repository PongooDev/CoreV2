#pragma once

#include "Building/BuildingActor.h"
#include "Reflection.h"
#include "UObject/WeakObjectPtr.h"

class AFortAthenaMutator_Uranium;

// Which team pushes a cart and which defends it.
struct FTeamRoles
{
    DefineUnrealStruct(FTeamRoles, FortniteGame)
    DefineUProperty(uint8_t, PusherTeam)
    DefineUProperty(uint8_t, DefenderTeam)
};

// 12.50's Operation: Payload cart (BP_Uranium_PushCart_C), an ABuildingGameplayActor in the game. Core declares no
// ABuildingGameplayActor, so this derives from its ABuildingActor. OnRep_TeamRoles (12.50 0x1A25980) broadcasts
// PlayerPushableCartOnTeamsRolesChanged with TeamRoles; the mutator's OnRep_PushCart binds its handlers to it.
class AFortPlayerPushableCart : public ABuildingActor
{
    DefineUnrealClass(AFortPlayerPushableCart, FortniteGame)
    DefineUFunction(OnRep_TeamRoles)

public:
    DefineUProperty(TWeakObjectPtr<AFortAthenaMutator_Uranium>, UraniumMutatorOwner)
    DefineUStructProperty(FTeamRoles, TeamRoles)

    static bool IsAvailable() { return StaticClass() && FTeamRoles::StaticStruct() && Member_UraniumMutatorOwner.IsAvailable() && Member_TeamRoles.IsAvailable(); }
};
