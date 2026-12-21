#pragma once

#include "Containers/Array.h"
#include "Engine/EngineTypes.h"
#include "Math/Transform.h"
#include "UObject/Object.h"

class AActor;
class APlayerController;

class UGameplayStatics : public UObject
{
    DefineUnrealClass(UGameplayStatics, Engine)
    DefineUFunction(BeginDeferredActorSpawnFromClass)
    DefineUFunction(FinishSpawningActor)
    DefineUFunction(FlushLevelStreaming)
    DefineUFunction(GetAllActorsOfClass)
    DefineUFunction(GetPlayerController)
    DefineUFunction(SetGlobalTimeDilation)

public:
    static AActor* BeginDeferredActorSpawnFromClass(const UObject* WorldContextObject, UClass* ActorClass, const FTransform& SpawnTransform, ESpawnActorCollisionHandlingMethod CollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::Undefined, AActor* Owner = nullptr);
    static AActor* FinishSpawningActor(AActor* Actor, const FTransform& SpawnTransform);
    // Blocks until the world's pending level streaming (loads, shows, hides, unloads) is done; nothing when the build lacks it.
    static void FlushLevelStreaming(const UObject* WorldContextObject);
    // Every actor of the class (or a subclass) in the world; empty when the build has no GetAllActorsOfClass.
    static TArray<AActor*> GetAllActorsOfClass(const UObject* WorldContextObject, UClass* ActorClass);
    // The world's PlayerIndex-th player controller (its PlayerControllerList order); null when the build has no GetPlayerController.
    static APlayerController* GetPlayerController(const UObject* WorldContextObject, int32_t PlayerIndex);
    // The world's time dilation (AWorldSettings::TimeDilation, replicated to clients when the server sets it;
    // a client's own call slows only its own world, as the native victory timeline's does). False when the
    // build has no SetGlobalTimeDilation.
    static bool SetGlobalTimeDilation(const UObject* WorldContextObject, float TimeDilation);
};
