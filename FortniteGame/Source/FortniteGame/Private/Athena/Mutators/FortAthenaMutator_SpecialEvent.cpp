#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_SpecialEvent.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Engine/World.h"
#include "Templates/Casts.h"

void AFortAthenaMutator_SpecialEvent::FortGameStateAthena_ModifyNamedWeights(TMap<FName, float>& NamedWeights) const
{
    // SetNamedWeightForContainerLootRoll and SetWeightForContainerLootRoll (8.51 0x196D7A0, 0x196D8A0) only store them.
    if (!HasContainerLootRollWeight())
    {
        return;
    }
    const FName Name = NamedWeightForContainerLootRoll;
    if (!Name.IsNone())
    {
        NamedWeights.FindOrAdd(Name) = WeightForContainerLootRoll;
    }
}

AFortAthenaMutator_SpecialEvent* AFortAthenaMutator_SpecialEvent::GetCurrent(UWorld* World)
{
    UClass* const SpecialEventClass = World ? StaticClass() : nullptr;
    if (!SpecialEventClass)
    {
        return nullptr;
    }
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    AFortGameModeAthena* const GameMode = Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode()));
    for (const TArray<UObject*>* List : { GameState ? GameState->GetGameplayMutatorList() : nullptr, GameMode ? GameMode->GetGameplayMutatorList() : nullptr })
    {
        for (int32_t Index = 0; List && Index < List->Num(); ++Index)
        {
            UObject* const Mutator = (*List)[Index];
            if (Mutator && Mutator->IsA(SpecialEventClass))
            {
                return static_cast<AFortAthenaMutator_SpecialEvent*>(Mutator);
            }
        }
    }
    return nullptr;
}
