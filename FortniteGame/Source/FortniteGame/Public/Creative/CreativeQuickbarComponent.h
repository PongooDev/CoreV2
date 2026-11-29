#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "Reflection.h"

class AActor;

// The Creative prefab quickbar, moved off AFortCreativeMoveTool into this component of the player controller in 9.40
// (CL-7315705, AFortPlayerControllerGameplay::CreativeQuickbarComponent). Its server half is stripped as the phone's was.
class UCreativeQuickbarComponent : public UActorComponent
{
    DefineUnrealClass(UCreativeQuickbarComponent, FortniteGame)
    DefineUFunction(ServerAddToQuickBar)
    DefineUFunction(ClientAddToQuickBarComplete)

public:
    void ServerAddToQuickBar_Implementation(const TArray<AActor*>& Actors, int32_t DesiredSlotIndex);

    // 9.40+: swaps the stub for the restored body. Nothing happens on builds without the component.
    static void RestoreStrippedServerFunctions();

private:
    static void ServerAddToQuickBar_ImplementationHK(UCreativeQuickbarComponent* This, const TArray<AActor*>& Actors, int32_t DesiredSlotIndex);
};
