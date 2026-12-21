#pragma once

#include "UObject/Object.h"

class AFortPlayerControllerZone;

// The params of the "PlayerReconnected" mission event, which AFortGameModeZone::AddKnownPlayer sends instead of
// NewPlayerHasBegunPlay for a player the zone already knows (21.40 0x149E0AEA0). StaticClass() is null where the build
// doesn't have the class.
class UFortPlayerReconnectedParams : public UObject
{
    DefineUnrealClass(UFortPlayerReconnectedParams, FortniteGame)
    DefineUFunction(SetParams)

public:
    UFortPlayerReconnectedParams* SetParams(AFortPlayerControllerZone* ReconnectedPlayerPC);

    static void SendPlayerReconnected(AFortPlayerControllerZone* ReconnectedPlayerPC);
};
