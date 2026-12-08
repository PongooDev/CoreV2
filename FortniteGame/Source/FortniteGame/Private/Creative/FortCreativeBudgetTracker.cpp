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
    if (!Natives::FFortCreativeBudgetTracker_CanAddActors)
    {
        return false;
    }
    if (Natives::bFortCreativeBudgetCanAddActorsTakesKey)
    {
        // 12.00: AFortVolume's check passes a 12-byte value and a pointer around the actors; the budget check reads
        // neither, so they go zeroed.
        struct FUnusedKey
        {
            int32_t Values[3] = {};
        };
        using FCanAddActorsKeyed = bool (*)(const FFortCreativeBudgetTracker*, const FUnusedKey*, const TArray<AActor*>*, void*);
        const FUnusedKey Key;
        return reinterpret_cast<FCanAddActorsKeyed>(Natives::FFortCreativeBudgetTracker_CanAddActors)(this, &Key, &NewActors, nullptr);
    }
    using FCanAddActors = bool (*)(const FFortCreativeBudgetTracker*, const TArray<AActor*>*);
    return reinterpret_cast<FCanAddActors>(Natives::FFortCreativeBudgetTracker_CanAddActors)(this, &NewActors);
}
