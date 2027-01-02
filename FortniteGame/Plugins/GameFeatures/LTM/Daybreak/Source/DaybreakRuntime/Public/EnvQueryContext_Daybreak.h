#pragma once

#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/Object.h"

// Where Impossible Escape's spawn queries look from (16.40). The mode's actors of ActorType that match GameplayTagQuery, or
// with bUseSpecificIndexValue the one at the query's SpecificIndex.
class UEnvQueryContext_DaybreakGameplayActors : public UObject
{
    DefineUnrealClass(UEnvQueryContext_DaybreakGameplayActors, DaybreakRuntime)

public:
    DefineUProperty(uint8_t, ActorType)
    DefineUProperty(FGameplayTagQuery, GameplayTagQuery)
    DefineUProperty(bool, bUseSpecificIndexValue)

    static bool IsAvailable() { return StaticClass() && Member_ActorType.IsAvailable() && Member_GameplayTagQuery.IsAvailable() && Member_bUseSpecificIndexValue.IsAvailable(); }
    void ProvideContext(void* QueryInstance, void* ContextData) const;
    static bool HookVTables();
    static int32_t FindProvideContextSlot(void** VTable);

private:
    static void ProvideContextHK(UEnvQueryContext_DaybreakGameplayActors* This, void* QueryInstance, void* ContextData);
};

// The places the players start from, which the guards and hotspots keep away from. Its body is whole (16.40 0x3CA7514): it reads
// them from an unreflected array of the mutator's, which the server filled.
class UEnvQueryContext_DaybreakPlayerSpawnLocations : public UObject
{
    DefineUnrealClass(UEnvQueryContext_DaybreakPlayerSpawnLocations, DaybreakRuntime)

public:
    // Where ProvideContext reads the mutator's TArray<FTransform> (16.40 +0xC30), 0 where it wasn't found.
    static int32_t FindSpawnTransformsOffset();
};
