#include "pch.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/FortGameModeAthena.h"
#include "Building/BuildingFoundation.h"
#include "GameFramework/Actor.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "UObject/Class.h"

void UFortServerBotManagerAthena::SetBotMutator(AFortAthenaMutator_Bots* InBotMutator)
{
#if WITH_SERVER_CODE
    CachedBotMutator = InBotMutator;
    if (InBotMutator && HasBusDropCaches() && FCoreAthenaBotManager::HasNativePlayerBots())
    {
        CacheBusDropFoundations();
    }
#endif
}

void UFortServerBotManagerAthena::CacheBusDropFoundations()
{
#if WITH_SERVER_CODE
    // 12.41's SetBotMutator (0x19E65F0) works out the bus drop POIs here: each BattleBusTagQueryPOIList entry's
    // ValidPOIVolumeList from CachedValidPOIVolumeLocations by its POIFilterQuery, weighted by distance to the first
    // flight path (0x19C9080 -> 0x19CB690). 11.00 has none of it (the call was CreateServerBotManager's, stripped), and
    // nothing in 11.00 fills either cache, so UFortAthenaAIBotEvaluator_JumpOffBus never got a destination
    // (0x13C35A0 returned false every tick) and no bot left the bus. Epic's own pick without POI places is a random
    // foundation (0x13C35A0's else branch), so the caches get the world's static foundations here, where Epic set up the
    // drop places. The POI volume caches stay empty: a CachedValidPOIVolumeLocations without the weighted lists would
    // send the pick down the POI branch with nothing to pick.
    TArray<ABuildingFoundation*>& Foundations = GetMember_CachedBuildingFoundations();
    AFortGameModeAthena* const GameMode = CachedGameMode;
    UClass* const FoundationClass = ABuildingFoundation::StaticClass();
    if (GetMember_CachedValidPOIVolumeLocations().Num() > 0 || Foundations.Num() > 0 || !GameMode || !FoundationClass)
    {
        return;
    }
    int32_t Skipped = 0;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(GameMode), FoundationClass))
    {
        ABuildingFoundation* const Foundation = reinterpret_cast<ABuildingFoundation*>(Actor);
        // Dynamic plots (event islands, plots that start disabled) aren't where the map's places are.
        if (!Foundation || Actor->bHidden || Foundation->DynamicFoundationType != static_cast<uint8_t>(EDynamicFoundationType::Static))
        {
            ++Skipped;
            continue;
        }
        Foundations.Add(Foundation);
    }
    Log::Info(L"Battle Royale bots: {} drops its bots at {} of the world's foundations ({} dynamic or hidden left out)", GetName().ToStdString(), Foundations.Num(), Skipped);
#endif
}
