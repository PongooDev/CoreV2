#pragma once

#include "Containers/UnrealString.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"

class UFortPortalComponent;

// The player controller's half of the Creative portal devices (12.x): a player's code for a device's island link
// (Creative_SetPortal_UI), and matchmaking to the linked island.
class UFortControllerComponent_Portal : public UFortControllerComponent
{
    DefineUnrealClass(UFortControllerComponent_Portal, FortniteGame)
    DefineUFunction(ServerSetPortalLinkCode)

public:
    // Server RPC (its _Validate is intact and returns true); 12.10 and 12.21 compile the _Implementation out.
    void ServerSetPortalLinkCode_Implementation(UFortPortalComponent* PortalComponent, const FString& LinkCode);

    static void HookVTables();

private:
    static void ServerSetPortalLinkCode_ImplementationHK(UFortControllerComponent_Portal* This, UFortPortalComponent* PortalComponent, const FString& LinkCode);
};
