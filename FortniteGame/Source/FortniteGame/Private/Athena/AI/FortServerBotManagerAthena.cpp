#include "pch.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "AIController.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/FortGameModeAthena.h"
#include "Building/BuildingFoundation.h"
#include "GameFramework/Actor.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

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

bool UFortServerBotManagerAthena::CanActivateBotsBrain() const
{
    const ptrdiff_t Offset = Natives::UFortServerBotManagerAthena_CanActivateBotsBrainOffset;
    return Offset > 0 && *(reinterpret_cast<const uint8_t*>(this) + Offset) != 0;
}

void UFortServerBotManagerAthena::CheckForBotBrainActivation()
{
#if WITH_SERVER_CODE
    // 21.40 arms it on CheckBotReadyTimerHandle; 11.00 has no trace of its trigger, so Core runs it where Phoebe's warmup
    // goes on (OnAllBotsSpawned, UnpauseWarmupFailSafe) and, at the latest, as the bots board the aircraft.
    static UClass* const BotControllerClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotController");
    const ptrdiff_t Offset = Natives::UFortServerBotManagerAthena_CanActivateBotsBrainOffset;
    if (!BotControllerClass || !Natives::AFortAthenaAIBotController_StartBehaviorTree || Offset <= 0 || CanActivateBotsBrain() || !FCoreAthenaBotManager::HasNativePlayerBots())
    {
        return;
    }
    *(reinterpret_cast<uint8_t*>(this) + Offset) = 1;
    UProperty* const BrainProperty = AAIController::StaticClass() ? AAIController::StaticClass()->FindPropertyByName(FName(L"BrainComponent", FNAME_Find)) : nullptr;
    int32_t Bots = 0;
    int32_t Running = 0;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(this), BotControllerClass))
    {
        AController* const Controller = Cast<AController>(reinterpret_cast<UObject*>(Actor));
        if (!Controller || !Controller->Pawn)
        {
            continue;
        }
        ++Bots;
        Natives::AFortAthenaAIBotController_StartBehaviorTree(Actor, nullptr);
        UObject* const Brain = BrainProperty ? *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(Actor) + BrainProperty->GetOffset_ForInternal()) : nullptr;
        UFunction* const IsRunning = Brain ? Brain->FindFunction(FName(L"IsRunning")) : nullptr;
        Reflection::FParams Params(IsRunning, true);
        Running += IsRunning && Params.Call(Brain) && Params.Take<bool>(L"ReturnValue") ? 1 : 0;
    }
    Log::Info(L"Battle Royale bots: {} activates its bots' brains: {} of {} behavior trees running", GetName().ToStdString(), Running, Bots);
    AFortGameModeAthena* const GameMode = CachedGameMode;
    UWorld* const World = GameMode ? GameMode->GetWorld() : nullptr;
    Log::Info(L"Battle Royale navigation: {}", UAthenaNavSystem::DescribeNavigationData(World));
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
