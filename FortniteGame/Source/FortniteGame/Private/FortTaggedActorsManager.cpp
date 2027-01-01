#include "pch.h"
#include "FortTaggedActorsManager.h"
#include "AI/FortAIDirector.h"
#include "AI/FortQueryGenerators.h"
#include "Athena/FortGameModeAthena.h"
#include "Building/BuildingActor.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortGameModeZone.h"
#include "FortWorldManager.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Missions/FortMissionManager.h"
#include "Pawns/FortAIPawn.h"
#include "Templates/Casts.h"
#include "UObject/UObjectIterator.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortTaggedActors, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortTaggedActors)

static UFortTaggedActorsManager* GetCurrentCall(UWorld* World)
{
    return UFortTaggedActorsManager::GetCurrent(World);
}

static void FindPlacementActorsCall(const UFortTaggedActorsManager* This, const FFortPlacementActorFinderEntry* Entry, TArray<AFortPlacementActor*>* OutPlacementActors, bool bRemoveOccupied)
{
    This->FindPlacementActors(*Entry, *OutPlacementActors, bRemoveOccupied);
}

UFortTaggedActorsManager* UFortTaggedActorsManager::GetCurrent(UWorld* World)
{
    // Save the World's zones only, the ones with missions: Battle Royale and Creative have no reader for the influence map,
    // and building it there would only cost their match start time.
    AFortGameModeZone* GameMode = World ? Cast<AFortGameModeZone>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
    if (!GameMode || Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(GameMode)) || !AFortMissionManager::GetCurrent(World))
    {
        return nullptr;
    }
    return AFortGameModeZone::HasTaggedActorsManager() ? static_cast<UFortTaggedActorsManager*>(GameMode->TaggedActorsManager) : nullptr;
}

void UFortTaggedActorsManager::FindPlacementActors(const FFortPlacementActorFinderEntry& Entry, TArray<AFortPlacementActor*>& OutPlacementActors, bool bRemoveOccupied) const
{
#if WITH_SERVER_CODE
    // Epic's body read the manager's own index, which the buildings filled from InitializeBuildingActor (stripped too), so
    // the actors come from the world instead.
    FFortPlacementActorFinderEntry& FinderEntry = const_cast<FFortPlacementActorFinderEntry&>(Entry);
    const TArray<UClass*>& ClassesToFind = FinderEntry.BuildingClassesToFind;
    const FGameplayTagContainer& RequiredTags = FinderEntry.RequiredTags;
    const FGameplayTagContainer& PreferredTags = FinderEntry.PreferredTags;
    const FGameplayTagContainer& ExclusionTags = FinderEntry.ExlusionTags;
    UWorld* const World = GetWorld();
    for (TObjectIterator<AFortPlacementActor> It; It; ++It)
    {
        AFortPlacementActor* PlacementActor = *It;
        if (PlacementActor->GetWorld() != World || PlacementActor->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
        {
            continue;
        }

        const FGameplayTagContainer& StaticTags = PlacementActor->StaticGameplayTags;
        const auto HasTag = [&](const FGameplayTag& Tag) { return StaticTags.HasTag(Tag) || PlacementActor->HasDefaultTag(Tag); };
        const auto LacksTag = [&](const FGameplayTag& Tag) { return !HasTag(Tag); };
        if ((ClassesToFind.Num() > 0 && !ClassesToFind.ContainsByPredicate([&](UClass* Class) { return Class && PlacementActor->IsA(Class); }))
            || RequiredTags.GameplayTags.ContainsByPredicate(LacksTag)
            || ExclusionTags.GameplayTags.ContainsByPredicate(HasTag)
            || (PreferredTags.Num() > 0 && !PreferredTags.GameplayTags.ContainsByPredicate(HasTag)))
        {
            continue;
        }
        OutPlacementActors.Add(PlacementActor);
    }

    const int32_t NumMatching = OutPlacementActors.Num();
    if (FindPlacementActorsOG)
    {
        FindPlacementActorsOG(this, &Entry, &OutPlacementActors, bRemoveOccupied);
    }
    else if (bRemoveOccupied && AFortPlacementActor::HasOccupyingActor())
    {
        OutPlacementActors.RemoveAll([](const AFortPlacementActor* PlacementActor) { return static_cast<const FWeakObjectPtr&>(PlacementActor->OccupyingActor).IsValid(); });
    }
    UE_LOG(LogFortTaggedActors, Log, TEXT("UFortTaggedActorsManager::FindPlacementActors: %d placement actors match (%d required, %d preferred tags), %d of them free"), NumMatching, RequiredTags.Num(), PreferredTags.Num(),
        OutPlacementActors.Num());
#endif
}

// AFortAIDirector::BuildInfluenceMap runs at the match start (AFortWorldSettings::NotifyMatchStarted, then the director's
// IFortInitializationInterface::MatchStarted; 13.30 0x252B260, 0x1B09B00, 0x1AF51F0) while UFortGlobals::bEnableInfluenceMap
// is set, which is the constructor's default. It does nothing without the tagged actors manager, so the map stayed empty,
// and with it Save the World's ambient enemies: Mission_AmbientThreat takes its camps from GetAmbientThreatEncounterSpawnLocations
// and their spawn points from EQS_EncounterAmbientSpawns, both of which read the map.
void UFortTaggedActorsManager::Hook()
{
    if (!AFortGameModeZone::HasTaggedActorsManager() || !FFortPlacementActorFinderEntry::StaticStruct() || !AFortPlacementActor::StaticClass())
    {
        return;
    }

    // The map's camps hold about 270 enemies, which are only cheap asleep: awake, with every player as a goal, they cost far
    // more. What lets them sleep is there and on by default from 4.1 at the latest (UFortQueryGenerator_Enemies' constructor
    // 4.1 0x8F2730, 5.41 0xA7AC80, 6.00 0xAA24F0; AFortAIPawn's 0xEE96A0, 0x1142EC0, 0x1191C30); no image of 1.10 to 3.6 was read.
    if (!UFortQueryGenerator_Enemies::HasSleepCapableAIUsePerceivedEnemiesOnly() || !AFortAIPawn::HasCanSleep())
    {
        UE_LOG(LogFortTaggedActors, Log, TEXT("UFortTaggedActorsManager: this build's enemies have no sleep settings, the influence map stays empty"));
        return;
    }

    // 16.00 has nothing left of BuildInfluenceMap but its call.
    if (Finder::HasColdPieces())
    {
        AFortAIDirector::HookBuildInfluenceMap();
        return;
    }

    Finder::FInfluenceMapPlacementSites Sites;
    if (!Finder::ResolveInfluenceMapPlacementLive(Sites))
    {
        return;
    }
    FindPlacementActorsOG = reinterpret_cast<decltype(FindPlacementActorsOG)>(Sites.FindPlacementActors);
    for (uint8_t* Call : Sites.FindPlacementActorsCalls)
    {
        Hooks::RedirectCall(L"AFortAIDirector::BuildInfluenceMap UFortTaggedActorsManager::FindPlacementActors", Call, reinterpret_cast<void*>(&FindPlacementActorsCall));
    }
    Hooks::RedirectCall(L"AFortAIDirector::BuildInfluenceMap UFortTaggedActorsManager::GetCurrent", Sites.GetCurrentCall, reinterpret_cast<void*>(&GetCurrentCall));
}
