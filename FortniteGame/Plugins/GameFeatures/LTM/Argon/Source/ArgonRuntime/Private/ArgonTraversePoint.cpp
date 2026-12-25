#include "pch.h"
#include "ArgonTraversePoint.h"

void AArgonTraversePoint::Activate()
{
#if WITH_SERVER_CODE
    SetReplicates(true);
    SetActorHiddenInGame(false);
    CurrentState = EAthenaTraversePointState::Active;
    ProcessEvent(FindStaticFunction_OnNewState_Active_Server(), nullptr);
    ForceNetUpdate();
#endif
}
