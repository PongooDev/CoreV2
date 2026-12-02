#pragma once

#include "Components/ActorComponent.h"
#include "Math/Rotator.h"

class AFortAthenaAircraft;

// A component of the player controller's (from 11.00, which moved the controller's aircraft state and RPCs into them).
class UFortControllerComponent : public UActorComponent
{
    DefineUnrealClass(UFortControllerComponent, FortniteGame)
};

// The controller's aircraft state (11.00): whether the player is on the bus, and the jump off it.
class UFortControllerComponent_Aircraft : public UFortControllerComponent
{
    DefineUnrealClass(UFortControllerComponent_Aircraft, FortniteGame)
    DefineUFunction(ServerAttemptAircraftJump)
    DefineUFunction(IsInAircraft)

public:
    // The game's own UFunction (const): false where the build has none.
    bool IsInAircraft() const;
    // The game's own (11.00 CL-9562734 0x15B2010, not reflected): the controller boards InAircraft, which its AI or
    // player exit needs (bInAircraft +0xF0). Nothing where Finder::ResolveEnterAircraftLive found none.
    void EnterAircraft(AFortAthenaAircraft* InAircraft);
    // The client's jump off the bus (Server RPC). 11.00 (CL-9603448) strips it to the shared empty function.
    void ServerAttemptAircraftJump_Implementation(const FRotator& ClientRotation);

    static void HookVTables();

private:
    static void ServerAttemptAircraftJump_ImplementationHK(UFortControllerComponent_Aircraft* This, const FRotator& ClientRotation);
};
