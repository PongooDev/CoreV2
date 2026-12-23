#include "pch.h"
#include "Athena/FortSquadStart.h"
#include "Kismet/GameplayStatics.h"
#include "Math/UnrealMathUtility.h"

TArray<AFortSquadStart*> FFortSquadStartSearchParamData::FindSquadStarts(const UObject* WorldContextObject) const
{
    TArray<AFortSquadStart*> SquadStarts;
    if (!AFortSquadStart::IsAvailable())
    {
        return SquadStarts;
    }
    const FGameplayTagContainer& Filter = FilterTags;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(WorldContextObject, AFortSquadStart::StaticClass()))
    {
        AFortSquadStart* const SquadStart = static_cast<AFortSquadStart*>(Actor);
        if (static_cast<const FGameplayTagContainer&>(SquadStart->GameplayTags).HasAll(Filter))
        {
            SquadStarts.Add(SquadStart);
        }
    }
    if (bShuffle.GetValueAtLevel(0.0f) > 0.0f)
    {
        for (int32_t Index = SquadStarts.Num() - 1; Index > 0; --Index)
        {
            const int32_t Other = FMath::RandHelper(Index + 1);
            AFortSquadStart* const Swapped = SquadStarts[Index];
            SquadStarts[Index] = SquadStarts[Other];
            SquadStarts[Other] = Swapped;
        }
    }
    return SquadStarts;
}

void AFortSquadStart::GetPlayerStart(int32_t PlayerIndex, FVector& OutLocation, FRotator& OutRotation) const
{
    const TArray<USceneComponent*>& Starts = PlayerStarts;
    const USceneComponent* const Start = Starts.Num() > 0 ? Starts[FMath::Max(PlayerIndex, 0) % Starts.Num()] : nullptr;
    OutLocation = Start ? Start->GetComponentLocation() : GetTransform().GetLocation();
    OutRotation = Start ? Start->GetComponentRotation() : GetActorRotation();
}
