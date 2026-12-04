#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "Reflection.h"

class AActor;
class UWorld;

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

    // A component of Class for Controller, replicated to its client and registered. Null where it couldn't be made.
    static UCreativeQuickbarComponent* CreateFor(AActor* Controller, UClass* Class);

private:
    // UActorComponent::RegisterComponentWithWorld (11.10 CL-9901083 0x31A7FA0): the world, and from 4.24 a register context
    // that may be null.
    static inline void (*RegisterComponentWithWorld)(UActorComponent* This, UWorld* World, void* Context) = nullptr;
    static void ServerAddToQuickBar_ImplementationHK(UCreativeQuickbarComponent* This, const TArray<AActor*>& Actors, int32_t DesiredSlotIndex);
};
