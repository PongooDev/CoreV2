#include "pch.h"
#include "FortAthenaMutator_Knockback.h"
#include "GameFramework/Actor.h"
#include "Logging/LogMacros.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogKnockbackMutator, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogKnockbackMutator)

void AFortAthenaMutator_Knockback::SaveKnockbackData(AActor* Pawn, float KnockbackMultiplier)
{
#if WITH_SERVER_CODE
    if (!bStorePlayerKnockbackData)
    {
        return;
    }
    FKnockbackMutatorDataArray& AllData = AllPlayersKnockbackData;
    TStructArray<FKnockbackMutatorData>& Entries = AllData.Entries;
    bool bRemoved = false;
    for (int32_t Index = Entries.Num() - 1; Index >= 0; --Index)
    {
        if (!static_cast<AActor*>(Entries[Index].Pawn))
        {
            // Its pawn is gone.
            Entries.RemoveAt(Index);
            bRemoved = true;
        }
    }
    if (bRemoved)
    {
        AllData.MarkArrayDirty();
    }
    int32_t Index = 0;
    while (Index < Entries.Num() && static_cast<AActor*>(Entries[Index].Pawn) != Pawn)
    {
        ++Index;
    }
    FKnockbackMutatorData& Data = Index < Entries.Num() ? Entries[Index] : Entries.AddDefaulted();
    Data.Pawn = Pawn;
    Data.KnockbackMultiplier = KnockbackMultiplier;
    AllData.MarkItemDirty(Data);
    ForceNetUpdate();
    UE_LOG(LogKnockbackMutator, Log, TEXT("Knockback: %s flies %.2f times as far"), *Pawn->GetName(), KnockbackMultiplier);
#endif
}
