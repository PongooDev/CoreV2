#pragma once

#include "Player/FortControllerComponent_Aircraft.h"

class AActor;

// The controller's interactions (11.00 moved them into a component). 12.40 adds the long-use notifies: a client that
// starts or stops a held interaction on an actor whose interaction asks for it tells the server. 12.50 gives them
// their first taker, AFortAthenaSupplyDrop with bReplicateLongUseNotifies: AthenaSupplyDrop_Infiltration, Operation:
// Dropzone's intel drop, whose safe-crack loop (SearchingSoundCueLoop) the other players hear while it is opened.
class UFortControllerComponent_Interaction : public UFortControllerComponent
{
    DefineUnrealClass(UFortControllerComponent_Interaction, FortniteGame)
    DefineUFunction(ServerNotifyStartLongUse)
    DefineUFunction(ServerNotifyEndLongUse)

public:
    // Server RPCs (21.40's signatures). 12.50 (CL-13137020) strips both to the shared empty function (slots 0x87 and 0x89).
    void ServerNotifyStartLongUse_Implementation(AActor* Actor);
    void ServerNotifyEndLongUse_Implementation(AActor* Actor);

    static void HookVTables();

private:
    static void ServerNotifyStartLongUse_ImplementationHK(UFortControllerComponent_Interaction* This, AActor* Actor);
    static void ServerNotifyEndLongUse_ImplementationHK(UFortControllerComponent_Interaction* This, AActor* Actor);
};
