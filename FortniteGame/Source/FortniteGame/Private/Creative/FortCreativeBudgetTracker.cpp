#include "pch.h"
#include "Creative/FortVolume.h"
#include "Natives.h"

bool FFortCreativeBudgetTracker::CanAddActor(AActor* NewActor) const
{
    TArray<AActor*> NewActors;
    NewActors.Add(NewActor);
    return CanAddActors(NewActors);
}

bool FFortCreativeBudgetTracker::CanAddActors(const TArray<AActor*>& NewActors) const
{
    // The build's own body reads Creative.Budget.Enabled first.
    using FCanAddActors = bool (*)(const FFortCreativeBudgetTracker*, const TArray<AActor*>*);
    return Natives::FFortCreativeBudgetTracker_CanAddActors && reinterpret_cast<FCanAddActors>(Natives::FFortCreativeBudgetTracker_CanAddActors)(this, &NewActors);
}
