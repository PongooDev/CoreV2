#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_SkinChangeOnWin.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Customization/CustomCharacterPart.h"
#include "Engine/World.h"
#include "Heroes/FortHero.h"
#include "Heroes/FortHeroType.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Player/FortCheatManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"

DEFINE_LOG_CATEGORY_STATIC(LogSkinChangeOnWin, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogSkinChangeOnWin)

void AFortAthenaMutator_SkinChangeOnWin::FortGameModeAthena_ServerEndGamePhaseHasStarted()
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const FFortAthenaLoadout& Loadout = CosmeticLoadoutToApplyOnWin;
    UAthenaCharacterItemDefinition* const Character = Loadout.Character;
    UFortHeroType* const HeroType = Character ? static_cast<UFortHeroType*>(Character->HeroDefinition) : nullptr;
    if (!GameState || !HeroType || !AFortPlayerState::CanSetHeroType())
    {
        UE_LOG(LogSkinChangeOnWin, Warning, TEXT("%s dresses no winner (outfit %s, hero %s)"), *GetName(), *GetNameSafe(Character), *GetNameSafe(HeroType));
        return;
    }
    // Whoever still stands has won: the player states' pawns, so that bots are among them (they aren't in AlivePlayers).
    int32_t Winners = 0;
    for (APlayerState* const PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        AFortPlayerPawnAthena* const Pawn = State ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(State->GetCurrentPawn())) : nullptr;
        UFortHero* const Hero = Pawn && !Pawn->IsDead() ? UFortCheatManager::CreateLookHero(HeroType) : nullptr;
        if (!Hero)
        {
            continue;
        }
        if (Pawn->HasCustomizationLoadout())
        {
            Pawn->GetCosmeticLoadout()->Character = Character;
            if (AFortPlayerPawnAthena::HasBaseCosmeticLoadout())
            {
                Pawn->CallCosmeticLoadoutOnRep();
            }
        }
        // The hero's parts replace all of the player's; the back bling stays theirs, as the mutator's loadout has none.
        const EFortCustomPartType BackpackType = EFortCustomPartType::GetBackpack();
        UCustomCharacterPart* const Backpack = BackpackType != Reflection::InvalidEnumValue ? State->GetCharacterPart(BackpackType) : nullptr;
        State->SetHeroType(Hero);
        if (Backpack)
        {
            State->GetCharacterPart(BackpackType) = Backpack;
            State->OnRep_CharacterParts();
        }
        State->ForceNetUpdate();
        Pawn->ForceNetUpdate();

        const FGameplayTag CueTag = GameplayCueTagToApplyOnWin;
        UFunction* const Multicast = CueTag.TagName.IsNone() ? nullptr : reinterpret_cast<UObject*>(Pawn)->FindFunction(FName(L"NetMulticast_InvokeGameplayCueExecuted", FNAME_Find));
        if (Multicast)
        {
            Reflection::FParams Params(Multicast, true);
            Params.Set(L"GameplayCueTag", CueTag);
            Params.Call(reinterpret_cast<UObject*>(Pawn));
        }
        ++Winners;
    }
    UE_LOG(LogSkinChangeOnWin, Log, TEXT("%s: %d winners wear %s"), *GetName(), Winners, *Character->GetName());
#endif
}

void AFortAthenaMutator_SkinChangeOnWin::ServerEndGamePhaseHasStarted(AFortGameModeAthena* GameMode)
{
#if WITH_SERVER_CODE
    const TArray<UObject*>* const Mutators = IsAvailable() ? GameMode->GetGameplayMutatorList() : nullptr;
    for (int32_t Index = 0; Mutators && Index < Mutators->Num(); ++Index)
    {
        AFortAthenaMutator_SkinChangeOnWin* const Mutator = Cast<AFortAthenaMutator_SkinChangeOnWin>((*Mutators)[Index]);
        if (Mutator && (!HasMutatorActive() || Mutator->bMutatorActive))
        {
            Mutator->FortGameModeAthena_ServerEndGamePhaseHasStarted();
        }
    }
#endif
}
