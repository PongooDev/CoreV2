#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Infiltration.h"
#include "GameFramework/Actor.h"
#include "Kismet/GameplayStatics.h"

AFortAthenaMutator_Infiltration* AFortAthenaMutator_Infiltration::GetCurrent(const UObject* WorldContextObject)
{
    const bool bAvailable = WorldContextObject && StaticClass() && Member_CurrentSpawnPoint.IsAvailable() && AInfiltrationCarryObjectSpawnPoint::IsAvailable();
    const TArray<AActor*> Mutators = bAvailable ? UGameplayStatics::GetAllActorsOfClass(WorldContextObject, StaticClass()) : TArray<AActor*>();
    return Mutators.Num() > 0 ? static_cast<AFortAthenaMutator_Infiltration*>(reinterpret_cast<UObject*>(Mutators[0])) : nullptr;
}
