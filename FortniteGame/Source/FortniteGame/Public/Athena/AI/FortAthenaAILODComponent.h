#pragma once

#include "Components/ActorComponent.h"

class AFortAIDirector;

// From 13.00, each AI pawn's detail level (EFortAILODLevel). BeginPlay and EndPlay put the pawn on the AI director's list
// and take it off (AFortAIDirector::RegisterLODAIPawn / UnregisterLODAIPawn, both intact until 16.00), and the director's
// UpdateAILOD sets the level of every pawn on it each frame.
class UFortAthenaAILODComponent : public UActorComponent
{
    DefineUnrealClass(UFortAthenaAILODComponent, FortniteGame)

public:
    // Points BeginPlay's and EndPlay's stripped AFortAIDirector::GetCurrent calls at Core's; on 16.00, which has no calls left,
    // gives both their end back.
    static void HookCallSites();

private:
    static void BeginPlayHK(UFortAthenaAILODComponent* This);
    static void EndPlayHK(UFortAthenaAILODComponent* This, EEndPlayReason::Type EndPlayReason);
    static inline void (*BeginPlayOG)(UFortAthenaAILODComponent*) = nullptr;
    static inline void (*EndPlayOG)(UFortAthenaAILODComponent*, EEndPlayReason::Type) = nullptr;
    static AFortAIDirector* GetCurrentAIDirector(const UObject* WorldContextObject);
};
