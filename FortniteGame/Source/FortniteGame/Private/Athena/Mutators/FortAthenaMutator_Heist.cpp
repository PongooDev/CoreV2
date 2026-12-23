#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Heist.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Templates/Casts.h"

AFortAthenaMutator_Heist* AFortAthenaMutator_Heist::GetCurrent(const AFortGameModeAthena* GameMode)
{
    const TArray<UObject*>* const Mutators = GameMode && StaticClass() ? GameMode->GetGameplayMutatorList() : nullptr;
    for (int32_t Index = 0; Mutators && Index < Mutators->Num(); ++Index)
    {
        if (AFortAthenaMutator_Heist* const Heist = Cast<AFortAthenaMutator_Heist>((*Mutators)[Index]))
        {
            return Heist;
        }
    }
    return nullptr;
}

bool AFortAthenaMutator_Heist::HasEscaped(const AFortGameModeAthena* GameMode, const AFortPlayerStateAthena* PlayerState)
{
    if (!PlayerState || PlayerState->Place != 1 || !Member_NumDepartedExitCrafts.IsAvailable())
    {
        return false;
    }
    const AFortAthenaMutator_Heist* const Heist = GetCurrent(GameMode);
    return Heist && Heist->NumDepartedExitCrafts > 0;
}
