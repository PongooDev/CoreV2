#include "pch.h"
#include "Athena/Mutators/FortAthenaMutatorUtilities.h"
#include "Athena/Mutators/FortAthenaMutator.h"
#include "Finder.h"
#include "GameplayTagContainer.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerState.h"
#include "Quests/FortQuestManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortMutatorUtilities, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortMutatorUtilities)

static void (*MutatorUtilitiesAdjustRespawnLocationForGroundHeight)(FVector& Location, float HeightAboveGround, const AFortAthenaMutator* Mutator) = nullptr;

bool UFortAthenaMutatorUtilities::ResolveAdjustRespawnLocationForGroundHeight()
{
    uintptr_t Found = 0;
    for (const uintptr_t Reference : MutatorUtilitiesAdjustRespawnLocationForGroundHeight ? decltype(Finder::StringRefs(L""))() : Finder::StringRefs(L"UFortAthenaMutatorUtilities::AdjustRespawnLocationForGroundHeight: Playlist %s has an invalid MaxRespawnHeight of %f. Using UFortGlobals::MaxRespawnInAirHeight (%f) instead."))
    {
        const uintptr_t Function = Finder::FunctionStart(Reference);
        if (!Function || (Found && Found != Function))
        {
            return false;
        }
        Found = Function;
    }
    if (Found)
    {
        MutatorUtilitiesAdjustRespawnLocationForGroundHeight = reinterpret_cast<decltype(MutatorUtilitiesAdjustRespawnLocationForGroundHeight)>(Found);
    }
    return MutatorUtilitiesAdjustRespawnLocationForGroundHeight != nullptr;
}

void UFortAthenaMutatorUtilities::AdjustRespawnLocationForGroundHeight(FVector& Location, float HeightAboveGround, const AFortAthenaMutator* Mutator)
{
    if (MutatorUtilitiesAdjustRespawnLocationForGroundHeight && Mutator)
    {
        MutatorUtilitiesAdjustRespawnLocationForGroundHeight(Location, HeightAboveGround, Mutator);
    }
}

static void (*MutatorUtilitiesApplyMutatorsToPlayer)(AFortPlayerState* PlayerState) = nullptr;

bool UFortAthenaMutatorUtilities::ResolveApplyMutatorsToPlayer()
{
    static bool bSearched = false;
    if (bSearched)
    {
        return MutatorUtilitiesApplyMutatorsToPlayer != nullptr;
    }
    bSearched = true;
    // The minigame's delayed team change (15.20 0x28EABA0; 11.21 to 14.30 have two) ends with it after SetTeamForPlayer: of
    // that function's calls the one that asks the game state for the pawn's gravity.
    uintptr_t Found = 0;
    for (const uintptr_t Reference : Finder::ResolveGravityDataForPawnLive() ? Finder::StringRefs(L"Attempted to set player to invalid team %d") : decltype(Finder::StringRefs(L""))())
    {
        const uintptr_t Function = Finder::FunctionStart(Reference);
        for (const auto& [Site, Target] : Function ? Finder::DecodedDirectBranches(Function) : decltype(Finder::DecodedDirectBranches(0))())
        {
            if (Target == Found || Finder::FunctionStart(Target) != Target)
            {
                continue;
            }
            for (const auto& [InnerSite, InnerTarget] : Finder::DecodedDirectCalls(Target))
            {
                if (InnerTarget != reinterpret_cast<uintptr_t>(Natives::AFortGameStateAthena_GetGravityDataForPawn))
                {
                    continue;
                }
                if (Found && Found != Target)
                {
                    UE_LOG(LogFortMutatorUtilities, Warning, TEXT("Finder: two functions apply a player's mutators (0x%llX, 0x%llX), neither is used"), Found - Finder::ImageBase(), Target - Finder::ImageBase());
                    return false;
                }
                Found = Target;
            }
        }
    }
    MutatorUtilitiesApplyMutatorsToPlayer = reinterpret_cast<decltype(MutatorUtilitiesApplyMutatorsToPlayer)>(Found);
    if (Found)
    {
        UE_LOG(LogFortMutatorUtilities, Log, TEXT("Finder: UFortAthenaMutatorUtilities::ApplyMutatorsToPlayer is 0x%llX"), Found - Finder::ImageBase());
    }
    return Found != 0;
}

bool UFortAthenaMutatorUtilities::ApplyMutatorsToPlayer(AFortPlayerState* PlayerState)
{
    if (!MutatorUtilitiesApplyMutatorsToPlayer || !PlayerState)
    {
        return false;
    }
    MutatorUtilitiesApplyMutatorsToPlayer(PlayerState);
    return true;
}

void UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(AFortAthenaMutator* GrantingMutator, const FGameplayTag& AccoladeTag, AFortPlayerController* PC)
{
#if WITH_SERVER_CODE
    UFortQuestManager* const QuestManager = GrantingMutator && PC && !AccoladeTag.TagName.IsNone() ? PC->GetQuestManager(ESubGame::GetInvalid()) : nullptr;
    if (!QuestManager)
    {
        return;
    }
    const FGameplayTagContainer NoSourceTags;
    FGameplayTagContainer TargetTags;
    TargetTags.AddTag(AccoladeTag);
    bool QuestActive = false;
    bool QuestCompleted = false;
    UE_LOG(LogFortMutatorUtilities, Log, TEXT("GrantAccoladeToPlayer: %s, %s"), *PC->GetName(), *AccoladeTag.TagName.ToString());
    QuestManager->SendComplexCustomStatEvent(reinterpret_cast<UObject*>(GrantingMutator), NoSourceTags, TargetTags, QuestActive, QuestCompleted, 1);
#endif
}
