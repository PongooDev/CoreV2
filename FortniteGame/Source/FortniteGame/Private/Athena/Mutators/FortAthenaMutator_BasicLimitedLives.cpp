#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_BasicLimitedLives.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/Mutators/FortAthenaMutator_PerkSystemMutator.h"
#include "Engine/World.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Templates/Casts.h"

AFortAthenaMutator_BasicLimitedLives* AFortAthenaMutator_BasicLimitedLives::GetCurrent(UWorld* World)
{
    AFortGameStateAthena* const GameState = World && StaticClass() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const TArray<UObject*>* const Mutators = GameState ? GameState->GetGameplayMutatorList() : nullptr;
    for (int32_t Index = 0; Mutators && Index < Mutators->Num(); ++Index)
    {
        if (AFortAthenaMutator_BasicLimitedLives* const Mutator = Cast<AFortAthenaMutator_BasicLimitedLives>((*Mutators)[Index]))
        {
            return Mutator;
        }
    }
    return nullptr;
}

void AFortAthenaMutator_BasicLimitedLives::HandleInitNewPlayer(AController* NewPlayer)
{
#if WITH_SERVER_CODE
    // Every mutator has it in the same slot, and the perk mutator's is the one found. Up to 14.00 nothing but the pawn step
    // calls what adds an entry, so this one adds none there.
    const int32_t Index = NewPlayer ? AFortAthenaMutator_PerkSystemMutator::HandleInitNewPlayerIndex() : -1;
    if (Index >= 0)
    {
        CallVirtual<void>(this, Index, NewPlayer);
    }
#endif
}

void AFortAthenaMutator_BasicLimitedLives::FortGameStateAthena_OnClientPawnLoaded(AController* Controller)
{
#if WITH_SERVER_CODE
    // Every mutator has it in the same slot, and Wick's Bounty's is the one found (AFortAthenaMutator_Wax::HookNatives):
    // 0x12B on 10.40, 0x158 on 12.61, 0x159 on 13.00, 0x161 on 13.30.
    if (Controller && Natives::AFortAthenaMutator_Wax_OnClientPawnLoadedIndex >= 0)
    {
        CallVirtual<uint8_t>(this, Natives::AFortAthenaMutator_Wax_OnClientPawnLoadedIndex, Controller);
    }
#endif
}
