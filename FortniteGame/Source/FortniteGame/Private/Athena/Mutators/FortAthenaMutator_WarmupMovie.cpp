#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_WarmupMovie.h"
#include "Athena/FortGameModeAthena.h"
#include "Templates/Casts.h"

AFortAthenaMutator_WarmupMovie* AFortAthenaMutator_WarmupMovie::GetCurrent(const AFortGameModeAthena* GameMode)
{
    const TArray<UObject*>* const Mutators = GameMode && StaticClass() ? GameMode->GetGameplayMutatorList() : nullptr;
    for (int32_t Index = 0; Mutators && Index < Mutators->Num(); ++Index)
    {
        if (AFortAthenaMutator_WarmupMovie* Movie = Cast<AFortAthenaMutator_WarmupMovie>((*Mutators)[Index]))
        {
            return Movie;
        }
    }
    return nullptr;
}
