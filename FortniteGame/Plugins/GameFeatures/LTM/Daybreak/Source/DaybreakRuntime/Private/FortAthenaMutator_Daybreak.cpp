#include "pch.h"
#include "FortAthenaMutator_Daybreak.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/FortAthenaVehicle.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/Mutators/FortAthenaMutatorUtilities.h"
#include "Creative/CreativeQuickbarComponent.h"
#include "DaybreakLevelExit.h"
#include "DaybreakPlayerComponent.h"
#include "DaybreakVehiclePartReplacementComponent.h"
#include "Engine/World.h"
#include "EnvironmentQuery/EnvQueryInstanceBlueprintWrapper.h"
#include "EnvQueryContext_Daybreak.h"
#include "EnvQueryTest_DaybreakWatchTowerOverlap.h"
#include "Finder.h"
#include "Athena/Mutators/FortAthenaMutator_AdHocSquads.h"
#include "Athena/Mutators/FortAthenaMutator_EQSActorSpawner.h"
#include "FortAffiliationFunctionLibrary.h"
#include "FortAthenaMutator_ArsenicCore.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Natives.h"
#include "Quests/FortQuestManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogDaybreak, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogDaybreak)

static void (*DaybreakOnGamePhaseChanged)(AFortAthenaMutator_Daybreak* This, uint8_t NewPhase) = nullptr;
static uint8_t (*DaybreakIsRespawningAllowed)(AFortAthenaMutator_Daybreak* This, bool& bOutAllowed, AFortPlayerStateAthena* PlayerState) = nullptr;
static uint8_t (*DaybreakOnFinishRestartPlayer)(AFortAthenaMutator_Daybreak* This, AController* RestartedPlayer) = nullptr;
static uint8_t (*DaybreakCheckWinCondition)(AFortAthenaMutator_Daybreak* This, void* Player, void* KillerPlayerState, void* FinisherPawn, void* FinishingWeapon, void* Param5, uintptr_t DeathCause, uintptr_t Param7) = nullptr;

// What the build's layout has no reflected member for.
struct FDaybreakMatch
{
    TWeakObjectPtr<AFortAthenaMutator_Daybreak> Mutator;
    bool bLevelsVisible = false;
    // The entry of EQSActorSpawnerDataInOrder that runs, -1 outside the set-up.
    int32_t PhaseIndex = -1;
    int32_t NextSpawnLocation = 0;
    uint8_t NextVehicleId = 0;
    TArray<FWeakObjectPtr> LevelExitVehicleGuardNPCList;
    TArray<FWeakObjectPtr> LevelExitVehiclePartGuardNPCList;
    // The guards get their type's tag (their spawner data's LooseTagsToApplyToPawn) only after they are told of.
    TArray<FWeakObjectPtr> UntaggedActors;
    TArray<FWeakObjectPtr> EscapedVehicles;
    TArray<FWeakObjectPtr> PlayersAtStart;
    // The player states that have had their pawn (IsRespawningAllowed).
    TArray<FWeakObjectPtr> PlayersWithPawn;
    // Apart from the players, whose start opens CheckMatchEnd.
    TArray<FWeakObjectPtr> BotsAtStart;
};
static FDaybreakMatch Match;
// The mutator's TArray<FTransform> the spawn queries' context reads (UEnvQueryContext_DaybreakPlayerSpawnLocations).
static int32_t SpawnTransformsOffset = 0;

static FDaybreakMatch& MatchOf(AFortAthenaMutator_Daybreak* Mutator)
{
    if (Match.Mutator.Get() != Mutator)
    {
        Match = FDaybreakMatch();
        Match.Mutator = Mutator;
    }
    return Match;
}

static FMulticastScriptDelegate* FindDelegate(UObject* Object, const wchar_t* Name)
{
    UProperty* const Property = Object ? Object->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    return Property && Property->ElementSize == static_cast<int32_t>(sizeof(FMulticastScriptDelegate)) ? Property->ContainerPtrToValuePtr<FMulticastScriptDelegate>(Object) : nullptr;
}

static FString LocationText(const AActor* Actor)
{
    const FVector Location = Actor->GetTransform().Translation;
    return FString::Printf(TEXT("%.0f %.0f %.0f"), Location.X, Location.Y, Location.Z);
}

static UClass* SpawnerMutatorClass()
{
    static UClass* const Class = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_EQSActorSpawner");
    return Class;
}

// The helicopter's UDaybreakAutoPilotComponent::TimeAllottedForWinnerOutro.
static float WinnerOutroTime(const AActor* Vehicle)
{
    static UClass* const Class = FindObject<UClass>(nullptr, L"/Script/DaybreakRuntime.DaybreakAutoPilotComponent");
    UProperty* const Property = Class ? Class->FindPropertyByName(FName(L"TimeAllottedForWinnerOutro", FNAME_Find)) : nullptr;
    const TArray<UActorComponent*> Components = Property ? Vehicle->GetComponentsByClass(Class) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? *Property->ContainerPtrToValuePtr<float>(Components[0]) : 0.0f;
}

bool AFortAthenaMutator_Daybreak::IsAvailable()
{
    return StaticClass() && Member_DaybreakPlayerComponentClass.IsAvailable() && Member_DaybreakPhase.IsAvailable() && Member_SpawnLocationsSearchParam.IsAvailable()
        && Member_PrimaryEQSActorSpawnerMutatorTag.IsAvailable() && Member_FinalStartupEQSGameplayActorSpawnPhaseNameId.IsAvailable() && Member_GameplayActorTypeIdentifyingTagMap.IsAvailable()
        && Member_EQSActorSpawnerDataInOrder.IsAvailable() && Member_EQSActorSpawnerMutator.IsAvailable() && Member_POIMarkerWatchTowersList.IsAvailable() && Member_LevelExitVehiclePartsList.IsAvailable()
        && Member_NPCTrophyBotHotspotList.IsAvailable() && Member_NPCTrophyBotList.IsAvailable() && Member_NPCQuestGiverList.IsAvailable() && Member_NPCPeriodicBotsHotspotList.IsAvailable()
        && Member_NPCPeriodicBotList.IsAvailable() && Member_LevelExitVehicleDataList.IsAvailable() && Member_LevelExits.IsAvailable() && FDaybreakEQSActorSpawnerData::IsAvailable()
        && FDaybreakLevelExitVehicleData::IsAvailable() && FDaybreakLevelExitVehicleDataArray::IsAvailable() && FFortSquadStartSearchParamData::IsAvailable() && AFortSquadStart::IsAvailable()
        && FindStaticFunction_OnRep_DaybreakPhase() && FindStaticFunction_HandleEQSActorSpawned() && FindStaticFunction_HandleEQSActorSpawningPhaseEnded()
        && FindStaticFunction_HandleStartUpEQSActorSpawningFinished() && FindStaticFunction_InitializePOIMarkerWatchTowers() && FindStaticFunction_RegisterLevelExitVehicle()
        && FindStaticFunction_HandleLevelExitVehicleDestroyed() && FindStaticFunction_HandleLevelExitVehiclePartAdded() && FindStaticFunction_HandlePawnEnteredLevelExitVehicle()
        && FindStaticFunction_HandlePawnExitedLevelExitVehicle() && FindStaticFunction_ActivateDistantLevelExit() && UDaybreakPlayerComponent::IsAvailable() && ADaybreakLevelExit::IsAvailable()
        && UDaybreakVehiclePartReplacementComponent::IsAvailable() && SpawnerMutatorClass() && UEnvQueryInstanceBlueprintWrapper::FindStaticFunction_SetNamedParam();
}

AFortAthenaMutator_Daybreak* AFortAthenaMutator_Daybreak::GetCurrent()
{
    return Match.Mutator.Get();
}

bool AFortAthenaMutator_Daybreak::IsLevelExitVehiclePart(const UFortItemDefinition* Definition)
{
    const AFortAthenaMutator_Daybreak* const Mutator = Definition ? GetCurrent() : nullptr;
    UClass* const PartClass = Mutator && Member_LevelExitVehiclePartsItemDefinitionClass.IsAvailable() ? static_cast<UClass*>(Mutator->LevelExitVehiclePartsItemDefinitionClass) : nullptr;
    return PartClass && reinterpret_cast<const UObject*>(Definition)->IsA(PartClass);
}

void AFortAthenaMutator_Daybreak::HandleInitNewPlayer(AController* NewPlayer)
{
#if WITH_SERVER_CODE
    UClass* const ComponentClass = DaybreakPlayerComponentClass;
    if (!NewPlayer || !ComponentClass || !ComponentClass->IsChildOf(UDaybreakPlayerComponent::StaticClass()) || UDaybreakPlayerComponent::FindFor(NewPlayer))
    {
        return;
    }
    UDaybreakPlayerComponent* const Component = static_cast<UDaybreakPlayerComponent*>(UCreativeQuickbarComponent::CreateFor(reinterpret_cast<AActor*>(NewPlayer), ComponentClass));
    if (!Component)
    {
        UE_LOG(LogDaybreak, Warning, TEXT("Impossible Escape: %s got no DaybreakPlayerComponent"), *NewPlayer->GetName());
        return;
    }
    Component->CachedDaybreakMutator = this;
#endif
}

void AFortAthenaMutator_Daybreak::HandleInitNewPlayerForAll(APlayerController* NewPlayer)
{
#if WITH_SERVER_CODE
    if (!NewPlayer || !IsAvailable())
    {
        return;
    }
    for (AActor* const Mutator : UGameplayStatics::GetAllActorsOfClass(NewPlayer, StaticClass()))
    {
        static_cast<AFortAthenaMutator_Daybreak*>(reinterpret_cast<UObject*>(Mutator))->HandleInitNewPlayer(reinterpret_cast<AController*>(NewPlayer));
    }
#endif
}

void AFortAthenaMutator_Daybreak::SetDaybreakPhase(EDaybreakPhase NewPhase)
{
#if WITH_SERVER_CODE
    const uint8_t OldPhase = DaybreakPhase;
    if (OldPhase == static_cast<uint8_t>(NewPhase))
    {
        return;
    }
    DaybreakPhase = static_cast<uint8_t>(NewPhase);
    ForceNetUpdate();
    Reflection::FParams Params(StaticFunction_OnRep_DaybreakPhase());
    Params.Set(L"OldPhase", OldPhase);
    Params.Call(this);
    UE_LOG(LogDaybreak, Log, TEXT("Impossible Escape: phase %d"), static_cast<int32_t>(NewPhase));
#endif
}

void AFortAthenaMutator_Daybreak::OnPlaylistLevelsVisible()
{
#if WITH_SERVER_CODE
    if (Role == ROLE_Authority && IsAvailable())
    {
        MatchOf(this).bLevelsVisible = true;
        BeginMatchSetup();
    }
#endif
}

void AFortAthenaMutator_Daybreak::OnGamePhaseChanged(uint8_t NewPhase)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return;
    }
    if (NewPhase == static_cast<uint8_t>(EAthenaGamePhase::GetEndGame()))
    {
        SetDaybreakPhase(EDaybreakPhase::MatchEnd);
        return;
    }
    BeginMatchSetup();
#endif
}

// Needs the watch towers' level and the match's own start: the spawner asks for AIs of the server's bot manager.
void AFortAthenaMutator_Daybreak::BeginMatchSetup()
{
#if WITH_SERVER_CODE
    FDaybreakMatch& State = MatchOf(this);
    AFortGameStateAthena* const GameState = GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
    const uint8_t GamePhase = GameState ? static_cast<uint8_t>(GameState->GamePhase) : 0;
    if (!State.bLevelsVisible || static_cast<uint8_t>(DaybreakPhase) != static_cast<uint8_t>(EDaybreakPhase::Warmup) || GamePhase < static_cast<uint8_t>(EAthenaGamePhase::GetWarmup()))
    {
        return;
    }
    const FGameplayTag PrimaryTag = PrimaryEQSActorSpawnerMutatorTag;
    AActor* Spawner = nullptr;
    for (AActor* const Mutator : UGameplayStatics::GetAllActorsOfClass(this, SpawnerMutatorClass()))
    {
        UProperty* const TagsProperty = reinterpret_cast<UObject*>(Mutator)->GetClass()->FindPropertyByName(FName(L"GameplayTagContainer", FNAME_Find));
        const FGameplayTagContainer* const Tags = TagsProperty && TagsProperty->ElementSize == static_cast<int32_t>(sizeof(FGameplayTagContainer)) ? TagsProperty->ContainerPtrToValuePtr<FGameplayTagContainer>(Mutator) : nullptr;
        Spawner = !Spawner && Tags && Tags->HasTag(PrimaryTag) ? Mutator : Spawner;
    }
    UObject* const SpawnerObject = reinterpret_cast<UObject*>(Spawner);
    FMulticastScriptDelegate* const OnPhaseEnded = FindDelegate(SpawnerObject, L"OnEQSActorSpawningPhaseEnded");
    FMulticastScriptDelegate* const OnActorSpawned = FindDelegate(SpawnerObject, L"OnActorSpawnedDelegate");
    FMulticastScriptDelegate* const OnPrepareEQS = FindDelegate(SpawnerObject, L"OnPrepareEQS");
    if (!OnPhaseEnded || !OnActorSpawned || !OnPrepareEQS || !HandlePrepareEQSFunction)
    {
        UE_LOG(LogDaybreak, Warning, TEXT("Impossible Escape: no primary EQS actor spawner yet (%s), the match isn't set up"), Spawner ? *SpawnerObject->GetName() : TEXT("none with the tag"));
        return;
    }
    EQSActorSpawnerMutator = Spawner;
    OnPhaseEnded->AddUniqueDynamic(this, StaticFunction_HandleEQSActorSpawningPhaseEnded()->GetFName());
    // For an AI too (16.40 0x467BA10 calls 0x467BC70), before OnAISpawnedDelegate, which comes after the phase is over.
    OnActorSpawned->AddUniqueDynamic(this, StaticFunction_HandleEQSActorSpawned()->GetFName());
    OnPrepareEQS->AddUniqueDynamic(this, HandlePrepareEQSFunction->GetFName());
    if (Member_bAllowDBNORevivalByAnyPlayer.IsAvailable() && Member_bAllowDBNORevivalByAnyPlayerRuntime.IsAvailable())
    {
        bAllowDBNORevivalByAnyPlayerRuntime = bAllowDBNORevivalByAnyPlayer.GetValueAtLevel(0.0f) > 0.0f;
    }
    InitializePOIMarkerWatchTowers();
    // The exits' RegisterWithMutatorComponent may add them too: the list takes each once.
    TArray<ADaybreakLevelExit*>& Exits = LevelExits;
    for (AActor* const Exit : UGameplayStatics::GetAllActorsOfClass(this, ADaybreakLevelExit::StaticClass()))
    {
        Exits.AddUnique(reinterpret_cast<ADaybreakLevelExit*>(Exit));
    }
    AssignSpawnLocations();
    SetDaybreakPhase(EDaybreakPhase::MatchSetup);
    TStructArray<FDaybreakEQSActorSpawnerData>& Phases = EQSActorSpawnerDataInOrder;
    const TArray<AActor*>& Towers = POIMarkerWatchTowersList;
    UE_LOG(LogDaybreak, Log, TEXT("Impossible Escape: the match is set up in %d phases (%d watch towers, %d exits) by %s"), Phases.Num(), Towers.Num(), Exits.Num(), *SpawnerObject->GetName());
    StartNextSpawningPhase();
#endif
}

void AFortAthenaMutator_Daybreak::InitializePOIMarkerWatchTowers()
{
#if WITH_SERVER_CODE
    static UClass* const TowerClass = FindObject<UClass>(nullptr, L"/Script/DaybreakRuntime.DaybreakPOIMarkerWatchTower");
    TArray<AActor*>& Towers = POIMarkerWatchTowersList;
    for (AActor* const Tower : TowerClass ? UGameplayStatics::GetAllActorsOfClass(this, TowerClass) : TArray<AActor*>())
    {
        Towers.AddUnique(Tower);
    }
#endif
}

// The squad starts of the mode's own level, one for each player.
void AFortAthenaMutator_Daybreak::AssignSpawnLocations()
{
#if WITH_SERVER_CODE
    TArray<FTransform>& SpawnTransforms = *reinterpret_cast<TArray<FTransform>*>(reinterpret_cast<uint8_t*>(this) + SpawnTransformsOffset);
    if (SpawnTransforms.Num() > 0)
    {
        return;
    }
    FFortSquadStartSearchParamData& SearchParam = SpawnLocationsSearchParam;
    for (const AFortSquadStart* const SquadStart : SearchParam.FindSquadStarts(this))
    {
        FVector Location;
        FRotator Rotation;
        SquadStart->GetPlayerStart(0, Location, Rotation);
        FTransform Transform;
        Transform.Rotation = Rotation.Quaternion();
        Transform.Translation = Location;
        SpawnTransforms.Add(Transform);
    }
#endif
}

// Starts the phase after PhaseIndex. The spawner's StopSpawning (16.40 0x46837B0) broadcasts a phase's end as the last thing it
// does, so the next one can start in the handler, and a phase with nothing to spawn ends at once.
void AFortAthenaMutator_Daybreak::StartNextSpawningPhase()
{
#if WITH_SERVER_CODE
    FDaybreakMatch& State = MatchOf(this);
    TStructArray<FDaybreakEQSActorSpawnerData>& Phases = EQSActorSpawnerDataInOrder;
    AActor* const Spawner = EQSActorSpawnerMutator;
    UFunction* const StartFunction = Spawner ? reinterpret_cast<UObject*>(Spawner)->FindFunction(FName(L"StartSpawningManually", FNAME_Find)) : nullptr;
    while (++State.PhaseIndex < Phases.Num())
    {
        const int32_t Index = State.PhaseIndex;
        const FName PhaseName = Phases[Index].PhaseNameId;
        Reflection::FParams Params(StartFunction);
        Params.Set(L"NameId", PhaseName);
        Params.Set(L"OptionalActivationId", Index);
        Params.Call(reinterpret_cast<UObject*>(Spawner));
        if (Params.Take<bool>(L"ReturnValue") || State.PhaseIndex != Index)
        {
            return;
        }
        UE_LOG(LogDaybreak, Warning, TEXT("Impossible Escape: the spawner has no %s, phase %d is skipped"), *PhaseName.ToString(), Index);
    }
    State.PhaseIndex = -1;
    HandleStartUpEQSActorSpawningFinished();
#endif
}

void AFortAthenaMutator_Daybreak::HandleEQSActorSpawningPhaseEnded(UObject* EQSActorSpawner)
{
#if WITH_SERVER_CODE
    FDaybreakMatch& State = MatchOf(this);
    TStructArray<FDaybreakEQSActorSpawnerData>& Phases = EQSActorSpawnerDataInOrder;
    if (State.PhaseIndex < 0 || State.PhaseIndex >= Phases.Num())
    {
        return;
    }
    const FName PhaseName = Phases[State.PhaseIndex].PhaseNameId;
    UE_LOG(LogDaybreak, Log, TEXT("Impossible Escape: phase %d (%s) is over"), State.PhaseIndex, *PhaseName.ToString());
    if (PhaseName == static_cast<FName>(FinalStartupEQSGameplayActorSpawnPhaseNameId))
    {
        State.PhaseIndex = -1;
        HandleStartUpEQSActorSpawningFinished();
        return;
    }
    StartNextSpawningPhase();
#endif
}

int32_t AFortAthenaMutator_Daybreak::GetSpecificIndex()
{
    const int32_t PhaseIndex = MatchOf(this).PhaseIndex;
    TStructArray<FDaybreakEQSActorSpawnerData>& Phases = EQSActorSpawnerDataInOrder;
    if (PhaseIndex >= 0 && PhaseIndex < Phases.Num())
    {
        TStructArray<FEnvNamedValue>& PhaseParams = Phases[PhaseIndex].Params;
        for (int32_t Index = 0; Index < PhaseParams.Num(); ++Index)
        {
            if (static_cast<FName>(PhaseParams[Index].ParamName) == FName(L"SpecificIndex"))
            {
                return static_cast<int32_t>(PhaseParams[Index].Value);
            }
        }
    }
    return -1;
}

// The type whose tag the actor goes by, -1 without one.
static int32_t FindGameplayActorType(AFortAthenaMutator_Daybreak* Mutator, UObject* Object)
{
    FGameplayTagContainer Tags;
    UFortQuestManager::AppendOwnedGameplayTags(Object, Tags);
    for (const auto& [ActorType, Tag] : reinterpret_cast<const TMap<uint8_t, FGameplayTag>&>(Mutator->GameplayActorTypeIdentifyingTagMap))
    {
        if (Tags.HasTag(Tag))
        {
            return ActorType;
        }
    }
    return -1;
}

// What kind of the mode's actors it is: by the tag its type goes by, or for a part, which lies there as a pickup, by its item.
void AFortAthenaMutator_Daybreak::HandleEQSActorSpawned(AActor* SpawnedActor, UObject* EQSActorSpawner)
{
#if WITH_SERVER_CODE
    if (!SpawnedActor)
    {
        return;
    }
    FDaybreakMatch& State = MatchOf(this);
    UObject* const Object = reinterpret_cast<UObject*>(SpawnedActor);
    if (AFortPickup* const Pickup = Cast<AFortPickup>(Object))
    {
        UFortItemDefinition* const Definition = Pickup->PrimaryPickupItemEntry.ItemDefinition;
        UClass* const PartClass = Member_LevelExitVehiclePartsItemDefinitionClass.IsAvailable() ? static_cast<UClass*>(LevelExitVehiclePartsItemDefinitionClass) : nullptr;
        if (Definition && PartClass && reinterpret_cast<UObject*>(Definition)->IsA(PartClass))
        {
            TArray<AActor*>& Parts = LevelExitVehiclePartsList;
            Parts.AddUnique(SpawnedActor);
            UE_LOG(LogDaybreak, Log, TEXT("Impossible Escape: part %s at %s"), *reinterpret_cast<UObject*>(Definition)->GetName(), *LocationText(SpawnedActor));
        }
        return;
    }
    const int32_t Type = FindGameplayActorType(this, Object);
    TArray<AActor*>* List = nullptr;
    switch (static_cast<EDaybreakGameplayActorType>(Type))
    {
    case EDaybreakGameplayActorType::LevelExitVehicle:
        // Its Blueprint does too, once it finds the mutator.
        RegisterLevelExitVehicle(SpawnedActor);
        break;
    case EDaybreakGameplayActorType::LevelExitVehicleGuardNPC:
        State.LevelExitVehicleGuardNPCList.Add(FWeakObjectPtr(Object));
        break;
    case EDaybreakGameplayActorType::LevelExitVehiclePartGuardNPC:
        State.LevelExitVehiclePartGuardNPCList.Add(FWeakObjectPtr(Object));
        break;
    case EDaybreakGameplayActorType::NPCTrophyBotHotspot:
        List = &static_cast<TArray<AActor*>&>(NPCTrophyBotHotspotList);
        break;
    case EDaybreakGameplayActorType::NPCTrophyBot:
        List = &static_cast<TArray<AActor*>&>(NPCTrophyBotList);
        break;
    case EDaybreakGameplayActorType::NPCQuestGiver:
        List = &static_cast<TArray<AActor*>&>(NPCQuestGiverList);
        break;
    case EDaybreakGameplayActorType::NPCPeriodicBotHotspot:
        List = &static_cast<TArray<AActor*>&>(NPCPeriodicBotsHotspotList);
        break;
    case EDaybreakGameplayActorType::NPCPeriodicBot:
        List = &static_cast<TArray<AActor*>&>(NPCPeriodicBotList);
        break;
    default:
        State.UntaggedActors.Add(FWeakObjectPtr(Object));
        break;
    }
    if (List)
    {
        List->AddUnique(SpawnedActor);
    }
    UE_LOG(LogDaybreak, Log, TEXT("Impossible Escape: phase %d spawned %s, type %d, at %s"), State.PhaseIndex, *Object->GetName(), Type, *LocationText(SpawnedActor));
#endif
}

TArray<AActor*> AFortAthenaMutator_Daybreak::GetGameplayActors(EDaybreakGameplayActorType ActorType)
{
    TArray<AActor*> Actors;
    const auto AddWeak = [&Actors](const TArray<FWeakObjectPtr>& List)
    {
        for (const FWeakObjectPtr& Actor : List)
        {
            if (Actor.Get())
            {
                Actors.Add(reinterpret_cast<AActor*>(Actor.Get()));
            }
        }
    };
    const auto AddUntagged = [this, &Actors, ActorType]()
    {
        for (const FWeakObjectPtr& Actor : MatchOf(this).UntaggedActors)
        {
            if (Actor.Get() && FindGameplayActorType(this, Actor.Get()) == static_cast<int32_t>(ActorType))
            {
                Actors.AddUnique(reinterpret_cast<AActor*>(Actor.Get()));
            }
        }
    };
    switch (ActorType)
    {
    case EDaybreakGameplayActorType::POIMarkerWatchTower:
        return POIMarkerWatchTowersList;
    case EDaybreakGameplayActorType::LevelExitVehicle:
    {
        TStructArray<FDaybreakLevelExitVehicleData>& Vehicles = LevelExitVehicleDataList.Entries;
        for (int32_t Index = 0; Index < Vehicles.Num(); ++Index)
        {
            if (AActor* const Vehicle = Vehicles[Index].LevelExitVehicle)
            {
                Actors.Add(Vehicle);
            }
        }
        break;
    }
    case EDaybreakGameplayActorType::LevelExitVehiclePart:
        return LevelExitVehiclePartsList;
    case EDaybreakGameplayActorType::LevelExitVehiclePartGuardNPC:
        AddWeak(MatchOf(this).LevelExitVehiclePartGuardNPCList);
        AddUntagged();
        break;
    case EDaybreakGameplayActorType::LevelExitVehicleGuardNPC:
        AddWeak(MatchOf(this).LevelExitVehicleGuardNPCList);
        AddUntagged();
        break;
    case EDaybreakGameplayActorType::NPCTrophyBotHotspot:
        return NPCTrophyBotHotspotList;
    case EDaybreakGameplayActorType::NPCTrophyBot:
        return NPCTrophyBotList;
    case EDaybreakGameplayActorType::NPCQuestGiver:
        return NPCQuestGiverList;
    case EDaybreakGameplayActorType::NPCPeriodicBotHotspot:
        return NPCPeriodicBotsHotspotList;
    case EDaybreakGameplayActorType::NPCPeriodicBot:
        return NPCPeriodicBotList;
    }
    return Actors;
}

TArray<AFortPlayerStateAthena*> AFortAthenaMutator_Daybreak::GetParticipants() const
{
    TArray<AFortPlayerStateAthena*> Participants;
    AFortGameStateAthena* const GameState = GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
    for (APlayerState* const PlayerState : GameState ? static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray) : TArray<APlayerState*>())
    {
        AFortPlayerStateAthena* const AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (AthenaState && Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(AthenaState->GetOwner())))
        {
            Participants.Add(AthenaState);
        }
    }
    return Participants;
}

void AFortAthenaMutator_Daybreak::HandleStartUpEQSActorSpawningFinished()
{
#if WITH_SERVER_CODE
    if (static_cast<uint8_t>(DaybreakPhase) != static_cast<uint8_t>(EDaybreakPhase::MatchSetup))
    {
        return;
    }
    TStructArray<FDaybreakLevelExitVehicleData>& Vehicles = LevelExitVehicleDataList.Entries;
    const TArray<AActor*>& Parts = LevelExitVehiclePartsList;
    UE_LOG(LogDaybreak, Log, TEXT("Impossible Escape: set up with %d helicopters and %d parts, the players go to their starts"), Vehicles.Num(), Parts.Num());
    SetDaybreakPhase(EDaybreakPhase::MatchInProgress);
    for (AFortPlayerStateAthena* const PlayerState : GetParticipants())
    {
        TeleportPlayerToSpawnLocation(Cast<AController>(reinterpret_cast<UObject*>(PlayerState->GetOwner())));
    }
    // Core's: each comes to HandlePlayerBotSpawned as it is there.
    if (FCoreAthenaBotManager* const BotManager = FCoreAthenaBotManager::Get())
    {
        BotManager->PlaceNativeBotsAtStart();
    }
#endif
}

void AFortAthenaMutator_Daybreak::HandlePlayerBotSpawned(AFortAthenaAIBotController* Bot)
{
#if WITH_SERVER_CODE
    if (!Bot)
    {
        return;
    }
    // The bot is told of in the middle of its spawn.
    const TWeakObjectPtr<AFortAthenaMutator_Daybreak> WeakThis(this);
    const TWeakObjectPtr<AFortAthenaAIBotController> WeakBot(Bot);
    GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis, WeakBot]()
    {
        AFortAthenaMutator_Daybreak* const Mutator = WeakThis.Get();
        AFortAthenaAIBotController* const SpawnedBot = WeakBot.Get();
        if (!Mutator || !SpawnedBot || !SpawnedBot->IsAnAthenaGameParticipant())
        {
            return;
        }
        for (AActor* const Actor : AFortAthenaMutator_AdHocSquads::IsAvailable() ? UGameplayStatics::GetAllActorsOfClass(Mutator, AFortAthenaMutator_AdHocSquads::StaticClass()) : TArray<AActor*>())
        {
            static_cast<AFortAthenaMutator_AdHocSquads*>(reinterpret_cast<UObject*>(Actor))->HandlePlayerBotSpawned(SpawnedBot);
        }
        Mutator->StartPlayerBot(SpawnedBot);
    }));
#endif
}

// A player's start without the client's part (the synchronized teleport and the intro), once the match is set up.
void AFortAthenaMutator_Daybreak::StartPlayerBot(AFortAthenaAIBotController* Bot)
{
#if WITH_SERVER_CODE
    FDaybreakMatch& State = MatchOf(this);
    const TArray<FTransform>& SpawnTransforms = *reinterpret_cast<const TArray<FTransform>*>(reinterpret_cast<const uint8_t*>(this) + SpawnTransformsOffset);
    AFortPlayerPawnAthena* const Pawn = Bot && Bot->IsAnAthenaGameParticipant() ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(reinterpret_cast<AController*>(Bot)->Pawn))) : nullptr;
    const UObject* const BotObject = reinterpret_cast<const UObject*>(Bot);
    if (!Pawn || Pawn->IsDead() || SpawnTransforms.Num() == 0 || static_cast<uint8_t>(DaybreakPhase) != static_cast<uint8_t>(EDaybreakPhase::MatchInProgress)
        || State.BotsAtStart.ContainsByPredicate([BotObject](const FWeakObjectPtr& Started) { return Started.Get() == BotObject; }))
    {
        return;
    }
    State.BotsAtStart.Add(FWeakObjectPtr(BotObject));
    const FTransform& Transform = SpawnTransforms[State.NextSpawnLocation++ % SpawnTransforms.Num()];
    const bool bTeleported = reinterpret_cast<AActor*>(Pawn)->TeleportTo(Transform.Translation, Transform.Rotation.Rotator());
    // RunToEscape.
    Bot->StartUsingPowers();
    if (PreventsParticipantDamage())
    {
        KeepPeaceWith(Pawn);
    }
    UE_LOG(LogDaybreak, Log, TEXT("Impossible Escape: the bot %s %s %.0f %.0f %.0f"), *BotObject->GetName(), bTeleported ? TEXT("starts at") : TEXT("has no room at"), Transform.Translation.X, Transform.Translation.Y,
        Transform.Translation.Z);
#endif
}

// Other teams are a bot's enemies by their number alone, and it would spend the match shooting at pawns it can't hurt.
void AFortAthenaMutator_Daybreak::KeepPeaceWith(AFortPlayerPawnAthena* BotPawn)
{
#if WITH_SERVER_CODE
    const AFortGameStateAthena* const GameState = GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
    for (APlayerState* const PlayerState : GameState ? static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray) : TArray<APlayerState*>())
    {
        const AController* const Controller = PlayerState ? PlayerState->GetOwningController() : nullptr;
        AFortPlayerPawnAthena* const Other = Controller ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
        if (Other && Other != BotPawn)
        {
            UFortAffiliationFunctionLibrary::ChangeAttitudeBetweenActors(this, reinterpret_cast<AActor*>(BotPawn), reinterpret_cast<AActor*>(Other), EFortFactionAttitude::GetNeutral());
            UFortAffiliationFunctionLibrary::ChangeAttitudeBetweenActors(this, reinterpret_cast<AActor*>(Other), reinterpret_cast<AActor*>(BotPawn), EFortFactionAttitude::GetNeutral());
        }
    }
#endif
}

bool AFortAthenaMutator_Daybreak::PreventsParticipantDamage() const
{
    return Member_bPreventAllParticipantOnParticipantDamage.IsAvailable() && bPreventAllParticipantOnParticipantDamage;
}

// Once a match: a player who comes while it is set up, or later (the backfill), goes as its pawn is there.
void AFortAthenaMutator_Daybreak::TeleportPlayerToSpawnLocation(AController* Controller)
{
#if WITH_SERVER_CODE
    FDaybreakMatch& State = MatchOf(this);
    const TArray<FTransform>& SpawnTransforms = *reinterpret_cast<const TArray<FTransform>*>(reinterpret_cast<const uint8_t*>(this) + SpawnTransformsOffset);
    const AFortPlayerPawnAthena* const Pawn = Controller ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
    UDaybreakPlayerComponent* const Component = UDaybreakPlayerComponent::FindFor(Controller);
    const UObject* const ControllerObject = reinterpret_cast<const UObject*>(Controller);
    if (!Pawn || Pawn->IsDead() || !Component || SpawnTransforms.Num() == 0 || static_cast<uint8_t>(DaybreakPhase) != static_cast<uint8_t>(EDaybreakPhase::MatchInProgress)
        || State.PlayersAtStart.ContainsByPredicate([ControllerObject](const FWeakObjectPtr& Player) { return Player.Get() == ControllerObject; }))
    {
        return;
    }
    State.PlayersAtStart.Add(FWeakObjectPtr(ControllerObject));
    const FTransform& Transform = SpawnTransforms[State.NextSpawnLocation++ % SpawnTransforms.Num()];
    Component->TeleportToSpawnLocation(Transform.Translation, Transform.Rotation.Rotator());
#endif
}

FDaybreakLevelExitVehicleData* AFortAthenaMutator_Daybreak::FindLevelExitVehicle(const AActor* Vehicle)
{
    TStructArray<FDaybreakLevelExitVehicleData>& Vehicles = LevelExitVehicleDataList.Entries;
    for (int32_t Index = 0; Index < Vehicles.Num(); ++Index)
    {
        if (Vehicle && static_cast<AActor*>(Vehicles[Index].LevelExitVehicle) == Vehicle)
        {
            return &Vehicles[Index];
        }
    }
    return nullptr;
}

void AFortAthenaMutator_Daybreak::RegisterLevelExitVehicle(AActor* Vehicle)
{
#if WITH_SERVER_CODE
    if (!Vehicle || Role != ROLE_Authority || FindLevelExitVehicle(Vehicle))
    {
        return;
    }
    FDaybreakLevelExitVehicleDataArray& List = LevelExitVehicleDataList;
    FDaybreakLevelExitVehicleData& Data = static_cast<TStructArray<FDaybreakLevelExitVehicleData>&>(List.Entries).AddDefaulted();
    Data.LevelExitVehicle = Vehicle;
    Data.VehicleId = MatchOf(this).NextVehicleId++;
    List.MarkItemDirty(Data);
    ForceNetUpdate();
    UObject* const VehicleObject = reinterpret_cast<UObject*>(Vehicle);
    // The seats' events have the handlers' parameters (the vehicle's interface, the pawn, the seat).
    if (FMulticastScriptDelegate* const OnEntered = FindDelegate(VehicleObject, L"OnPawnEnteredVehicleSeat"))
    {
        OnEntered->AddUniqueDynamic(this, StaticFunction_HandlePawnEnteredLevelExitVehicle()->GetFName());
    }
    for (const wchar_t* const Event : { L"OnPawnExitedVehicleSeat", L"OnPawnExitedVehicleFromSeat" })
    {
        if (FMulticastScriptDelegate* const OnExited = FindDelegate(VehicleObject, Event))
        {
            OnExited->AddUniqueDynamic(this, StaticFunction_HandlePawnExitedLevelExitVehicle()->GetFName());
        }
    }
    if (AActor::HasOnDestroyed())
    {
        Vehicle->OnDestroyed.AddUniqueDynamic(this, StaticFunction_HandleLevelExitVehicleDestroyed()->GetFName());
    }
    UDaybreakVehiclePartReplacementComponent* const Component = UDaybreakVehiclePartReplacementComponent::FindFor(Vehicle);
    if (Component)
    {
        FMulticastScriptDelegate& OnPartAdded = Component->OnVehiclePartAdded;
        OnPartAdded.AddUniqueDynamic(this, StaticFunction_HandleLevelExitVehiclePartAdded()->GetFName());
    }
    UE_LOG(LogDaybreak, Log, TEXT("Impossible Escape: helicopter %d is %s at %s, %d parts to find"), static_cast<int32_t>(static_cast<uint8_t>(Data.VehicleId)), *VehicleObject->GetName(),
        *LocationText(Vehicle), Component ? Component->GetTotalPartsNeeded() : -1);
#endif
}

void AFortAthenaMutator_Daybreak::HandleLevelExitVehicleDestroyed(AActor* InVehicle)
{
#if WITH_SERVER_CODE
    FDaybreakLevelExitVehicleDataArray& List = LevelExitVehicleDataList;
    TStructArray<FDaybreakLevelExitVehicleData>& Vehicles = List.Entries;
    for (int32_t Index = Vehicles.Num() - 1; Index >= 0; --Index)
    {
        if (static_cast<AActor*>(Vehicles[Index].LevelExitVehicle) != InVehicle)
        {
            continue;
        }
        const uint8_t VehicleId = Vehicles[Index].VehicleId;
        Vehicles.RemoveAt(Index);
        List.MarkArrayDirty();
        ForceNetUpdate();
        const UObject* const VehicleObject = reinterpret_cast<const UObject*>(InVehicle);
        const bool bEscaped = MatchOf(this).EscapedVehicles.ContainsByPredicate([VehicleObject](const FWeakObjectPtr& Vehicle) { return Vehicle.Get() == VehicleObject; });
        if (UFunction* const Function = bEscaped ? nullptr : FindStaticFunction_MultiCastOnLevelExitVehicleDestroyed())
        {
            Reflection::FParams Params(Function);
            Params.Set(L"LevelExitVehicleId", VehicleId);
            Params.Call(this);
        }
    }
    CheckMatchEnd();
#endif
}

void AFortAthenaMutator_Daybreak::HandleLevelExitVehiclePartAdded(UObject* PartReplacementComponent, AActor* PlayerStateThatAddedPart, UObject* ItemDefinitionPartAdded, UClass* ActorClassPartAdded, int32_t NumberOfPartsStillNeeded)
{
#if WITH_SERVER_CODE
    UActorComponent* const Component = Cast<UActorComponent>(PartReplacementComponent);
    const FDaybreakLevelExitVehicleData* const Data = Component ? FindLevelExitVehicle(Component->GetOwner()) : nullptr;
    if (!Data)
    {
        return;
    }
    if (UFunction* const Function = FindStaticFunction_MulticastHandleLevelExitVehiclePartAdded())
    {
        Reflection::FParams Params(Function);
        Params.Set(L"LevelExitVehicleId", static_cast<uint8_t>(Data->VehicleId));
        Params.Set(L"PartAdded_WorldItemDefinition", ItemDefinitionPartAdded);
        Params.Set(L"PartAdded_ActorClass", ActorClassPartAdded);
        Params.Set(L"NumberOfPartsRemaining", NumberOfPartsStillNeeded);
        Params.Set(L"PlayerStateThatAddedPart", PlayerStateThatAddedPart);
        Params.Call(this);
    }
    AFortPlayerController* const Controller = PlayerStateThatAddedPart ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(PlayerStateThatAddedPart->GetOwner())) : nullptr;
    if (Controller && Member_AccoladeTagLevelExitVehiclePartInstalled.IsAvailable())
    {
        UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(this, AccoladeTagLevelExitVehiclePartInstalled, Controller);
    }
#endif
}

void AFortAthenaMutator_Daybreak::HandlePawnInLevelExitVehicleChanged(AActor* Vehicle, AFortPlayerPawn* PlayerPawn, bool bEntered)
{
#if WITH_SERVER_CODE
    FDaybreakLevelExitVehicleData* const Data = FindLevelExitVehicle(Vehicle);
    AActor* const PlayerState = PlayerPawn ? reinterpret_cast<AActor*>(static_cast<APlayerState*>(PlayerPawn->PlayerState)) : nullptr;
    if (!Data || !PlayerState)
    {
        return;
    }
    TArray<AActor*>& PlayerStates = Data->PlayerStatesInVehicle;
    // A change of seats leaves one and enters the other, in either order.
    const bool bInVehicle = bEntered || PlayerPawn->GetVehicleActor() == Vehicle;
    if (PlayerStates.Contains(PlayerState) == bInVehicle)
    {
        return;
    }
    if (bInVehicle)
    {
        PlayerStates.Add(PlayerState);
    }
    else
    {
        PlayerStates.RemoveSingle(PlayerState);
    }
    LevelExitVehicleDataList.MarkItemDirty(*Data);
    ForceNetUpdate();
#endif
}

bool AFortAthenaMutator_Daybreak::ShouldPlayIntro() const
{
    return Member_bShouldPlayIntro.IsAvailable() && bShouldPlayIntro.GetValueAtLevel(0.0f) > 0.0f;
}

// 16.40's UFunction of this name is empty and nothing calls it: the mutator of the squads does, directly.
void AFortAthenaMutator_Daybreak::HandlePlayerJoinedAdHocSquad(AFortPlayerStateAthena* PlayerState, uint8_t PreviousSquadId, uint8_t NewSquadId)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const Controller = PlayerState ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(PlayerState->GetOwner())) : nullptr;
    if (Controller && Member_AccoladeTagPlayerJoinedAnAdHocSquad.IsAvailable())
    {
        UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(this, AccoladeTagPlayerJoinedAnAdHocSquad, Controller);
    }
#endif
}

// Best guess at "distant": of the exits still closed, the farthest from the repaired helicopter.
ADaybreakLevelExit* AFortAthenaMutator_Daybreak::ActivateDistantLevelExit(const FVector& Location)
{
#if WITH_SERVER_CODE
    ADaybreakLevelExit* Distant = nullptr;
    float DistantSquared = -1.0f;
    const TArray<ADaybreakLevelExit*>& Exits = LevelExits;
    for (ADaybreakLevelExit* const Exit : Exits)
    {
        const float Squared = Exit ? FVector::DistSquared(Exit->GetTransform().Translation, Location) : -1.0f;
        if (Exit && !Exit->bIsActive && Squared > DistantSquared)
        {
            Distant = Exit;
            DistantSquared = Squared;
        }
    }
    if (Distant)
    {
        Distant->SetActive(true);
    }
    return Distant;
#else
    return nullptr;
#endif
}

void AFortAthenaMutator_Daybreak::HandleLevelExitVehicleEscaped(AActor* Vehicle, ADaybreakLevelExit* LevelExit)
{
#if WITH_SERVER_CODE
    FDaybreakMatch& State = MatchOf(this);
    const FDaybreakLevelExitVehicleData* const Data = FindLevelExitVehicle(Vehicle);
    const UDaybreakVehiclePartReplacementComponent* const Component = UDaybreakVehiclePartReplacementComponent::FindFor(Vehicle);
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    const UObject* const VehicleObject = reinterpret_cast<const UObject*>(Vehicle);
    const TArray<AActor*> PlayerStates = Data ? static_cast<const TArray<AActor*>&>(Data->PlayerStatesInVehicle) : TArray<AActor*>();
    if (!GameMode || GameMode->IsInEndGamePhase() || PlayerStates.Num() == 0 || (Component && Component->GetTotalPartsNeeded() > 0)
        || State.EscapedVehicles.ContainsByPredicate([VehicleObject](const FWeakObjectPtr& Escaped) { return Escaped.Get() == VehicleObject; }))
    {
        return;
    }
    State.EscapedVehicles.Add(FWeakObjectPtr(VehicleObject));
    LevelExit->SetActive(false);
    UE_LOG(LogDaybreak, Log, TEXT("Impossible Escape: %s escapes with %d players"), *VehicleObject->GetName(), PlayerStates.Num());
    if (UFunction* const Function = FindStaticFunction_MultiCastOnLevelExitVehicleEscaped())
    {
        Reflection::FParams Params(Function);
        Params.Set(L"LevelExitVehicleId", static_cast<uint8_t>(Data->VehicleId));
        Params.Call(this);
    }
    // Who is aboard has won, whatever its team: the others go on.
    for (AActor* const Actor : PlayerStates)
    {
        AFortPlayerStateAthena* const PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Actor));
        AFortPlayerControllerAthena* const Controller = PlayerState ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(PlayerState->GetOwner())) : nullptr;
        if (!Controller)
        {
            if (AFortAthenaAIBotController* const Bot = PlayerState ? Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(PlayerState->GetOwner())) : nullptr)
            {
                Bot->HandleEscaped();
                PlayerState->Place = 1;
                PlayerState->ForceNetUpdate();
            }
            continue;
        }
        if (UDaybreakPlayerComponent* const PlayerComponent = UDaybreakPlayerComponent::FindFor(reinterpret_cast<AController*>(Controller)))
        {
            PlayerComponent->SetPlayerExitReachedTime(GetWorld()->GetTimeSeconds());
        }
        if (Member_AccoladeTagWonGameByExitingLevel.IsAvailable())
        {
            UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(this, AccoladeTagWonGameByExitingLevel, Controller);
        }
        // Before the removal, which may report the player's match.
        PlayerState->Place = 1;
        if (Natives::AFortGameModeAthena_RemoveFromAlivePlayers)
        {
            Natives::AFortGameModeAthena_RemoveFromAlivePlayers(GameMode, Controller, nullptr, nullptr, nullptr, EDeathCause::GetWonMatch(), true);
        }
        PlayerState->Place = 1;
        PlayerState->ForceNetUpdate();
        if (AFortPlayerControllerAthena::HasClientNotifyTeamWonFinisher())
        {
            Controller->ClientNotifyTeamWon(nullptr, nullptr, EDeathCause::GetWonMatch());
        }
    }
    FTimerHandle Handle;
    GetWorld()->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Daybreak::RemoveEscapedVehicle, TWeakObjectPtr<AActor>(Vehicle)), FMath::Max(WinnerOutroTime(Vehicle), 1.0f), false);
    CheckMatchEnd();
#endif
}

// The outro is over: who escaped isn't on the island any more.
void AFortAthenaMutator_Daybreak::RemoveEscapedVehicle(TWeakObjectPtr<AActor> Vehicle)
{
#if WITH_SERVER_CODE
    AActor* const Escaped = Vehicle.Get();
    const FDaybreakLevelExitVehicleData* const Data = FindLevelExitVehicle(Escaped);
    const TArray<AActor*> PlayerStates = Data ? static_cast<const TArray<AActor*>&>(Data->PlayerStatesInVehicle) : TArray<AActor*>();
    for (AActor* const PlayerState : PlayerStates)
    {
        AController* const Controller = PlayerState ? Cast<AController>(reinterpret_cast<UObject*>(PlayerState->GetOwner())) : nullptr;
        if (APawn* const Pawn = Controller ? static_cast<APawn*>(Controller->Pawn) : nullptr)
        {
            reinterpret_cast<AActor*>(Pawn)->Destroy();
        }
    }
    if (Escaped)
    {
        Escaped->Destroy();
    }
#endif
}

// The match is won one helicopter at a time, and over once nobody is left (EDaybreakMatchEndReason::LastPlayerExited and
// LastPlayerDied) or no helicopter is (StrandedLastLevelExitVehicleExited and StrandedLastLevelExitVehicleDestroyed).
void AFortAthenaMutator_Daybreak::CheckMatchEnd()
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    if (!GameMode || static_cast<uint8_t>(DaybreakPhase) != static_cast<uint8_t>(EDaybreakPhase::MatchInProgress) || !AFortGameModeAthena::HasAlivePlayers() || GameMode->IsInEndGamePhase())
    {
        return;
    }
    const TArray<AFortPlayerControllerAthena*>& Alive = GameMode->AlivePlayers;
    const FDaybreakMatch& State = MatchOf(this);
    TStructArray<FDaybreakLevelExitVehicleData>& Vehicles = LevelExitVehicleDataList.Entries;
    int32_t VehiclesLeft = 0;
    for (int32_t Index = 0; Index < Vehicles.Num(); ++Index)
    {
        const UObject* const VehicleObject = reinterpret_cast<const UObject*>(static_cast<AActor*>(Vehicles[Index].LevelExitVehicle));
        VehiclesLeft += VehicleObject && !State.EscapedVehicles.ContainsByPredicate([VehicleObject](const FWeakObjectPtr& Escaped) { return Escaped.Get() == VehicleObject; }) ? 1 : 0;
    }
    // None was ever placed: the set-up failed, the players aren't put out for it.
    const bool bStranded = State.NextVehicleId > 0 && VehiclesLeft == 0;
    if (State.PlayersAtStart.Num() > 0 && (Alive.Num() == 0 || bStranded))
    {
        UE_LOG(LogDaybreak, Log, TEXT("Impossible Escape: %d players and %d helicopters are left on the island, the match is over"), Alive.Num(), VehiclesLeft);
        GameMode->EndMatchForTeams(TArray<uint8_t>());
    }
#endif
}

void AFortAthenaMutator_Daybreak::OnGamePhaseChangedHK(AFortAthenaMutator_Daybreak* This, uint8_t NewPhase)
{
    DaybreakOnGamePhaseChanged(This, NewPhase);
    This->OnGamePhaseChanged(NewPhase);
}

uint8_t AFortAthenaMutator_Daybreak::OnFinishRestartPlayerHK(AFortAthenaMutator_Daybreak* This, AController* RestartedPlayer)
{
    const uint8_t Result = DaybreakOnFinishRestartPlayer(This, RestartedPlayer);
    if (RestartedPlayer && static_cast<APlayerState*>(RestartedPlayer->PlayerState))
    {
        MatchOf(This).PlayersWithPawn.AddUnique(FWeakObjectPtr(reinterpret_cast<UObject*>(static_cast<APlayerState*>(RestartedPlayer->PlayerState))));
    }
    This->TeleportPlayerToSpawnLocation(RestartedPlayer);
    return Result;
}

// The playlist skips the warmup and the bus, so SkipAircraft (16.40 0x457E67C) starts the safe zones and then restarts the players,
// and from that phase on PlayerCanRestart (0x4566808) goes by the respawn rule. The playlist has no RespawnType: the game state
// (0x1D35BB8) says no to everyone but for a mutator's yes, and no player got a pawn. Who has had one goes by the playlist,
// and so do the guards: their controllers ask this at their death (FortAthenaAIBotController.cpp).
uint8_t AFortAthenaMutator_Daybreak::IsRespawningAllowedHK(AFortAthenaMutator_Daybreak* This, bool& bOutAllowed, AFortPlayerStateAthena* PlayerState)
{
    const UObject* const State = reinterpret_cast<const UObject*>(PlayerState);
    if (State && Cast<AFortPlayerControllerAthena>(PlayerState->GetOwner()) && !MatchOf(This).PlayersWithPawn.ContainsByPredicate([State](const FWeakObjectPtr& Player) { return Player.Get() == State; }))
    {
        bOutAllowed = true;
        return 2;
    }
    return DaybreakIsRespawningAllowed(This, bOutAllowed, PlayerState);
}

// The removal is still under way: the check waits for the next tick.
uint8_t AFortAthenaMutator_Daybreak::CheckWinConditionOnPlayerRemovalHK(AFortAthenaMutator_Daybreak* This, void* Player, void* KillerPlayerState, void* FinisherPawn, void* FinishingWeapon, void* Param5, uintptr_t DeathCause, uintptr_t Param7)
{
    if (This->GetWorld())
    {
        This->GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(This, &AFortAthenaMutator_Daybreak::CheckMatchEnd));
    }
    return DaybreakCheckWinCondition(This, Player, KillerPlayerState, FinisherPawn, FinishingWeapon, Param5, DeathCause, Param7);
}

DEFINE_FUNCTION(AFortAthenaMutator_Daybreak::execInitializePOIMarkerWatchTowers)
{
    P_FINISH;
    static_cast<AFortAthenaMutator_Daybreak*>(Context)->InitializePOIMarkerWatchTowers();
}

DEFINE_FUNCTION(AFortAthenaMutator_Daybreak::execHandleStartUpEQSActorSpawningFinished)
{
    P_FINISH;
    static_cast<AFortAthenaMutator_Daybreak*>(Context)->HandleStartUpEQSActorSpawningFinished();
}

DEFINE_FUNCTION(AFortAthenaMutator_Daybreak::execHandleEQSActorSpawned)
{
    P_GET_OBJECT(AActor, Z_Param_SpawnedActor);
    P_GET_OBJECT(UObject, Z_Param_EQSActorSpawner);
    P_FINISH;
    static_cast<AFortAthenaMutator_Daybreak*>(Context)->HandleEQSActorSpawned(Z_Param_SpawnedActor, Z_Param_EQSActorSpawner);
}

DEFINE_FUNCTION(AFortAthenaMutator_Daybreak::execHandleEQSActorSpawningPhaseEnded)
{
    P_GET_OBJECT(UObject, Z_Param_EQSActorSpawner);
    P_FINISH;
    static_cast<AFortAthenaMutator_Daybreak*>(Context)->HandleEQSActorSpawningPhaseEnded(Z_Param_EQSActorSpawner);
}

// The spawner's queries run on the EQS manager's tick, so the params are in time.
DEFINE_FUNCTION(AFortAthenaMutator_Daybreak::execHandlePrepareEQS)
{
    static UProperty* const InstanceProperty = HandlePrepareEQSFunction->FindPropertyByName(FName(L"EQSInstance", FNAME_Find));
    UObject* const Instance = P_STACK.Locals && InstanceProperty ? *InstanceProperty->ContainerPtrToValuePtr<UObject*>(P_STACK.Locals) : nullptr;
    P_FINISH;
    AFortAthenaMutator_Daybreak* const This = static_cast<AFortAthenaMutator_Daybreak*>(Context);
    UEnvQueryInstanceBlueprintWrapper* const Wrapper = Cast<UEnvQueryInstanceBlueprintWrapper>(Instance);
    const int32_t PhaseIndex = MatchOf(This).PhaseIndex;
    TStructArray<FDaybreakEQSActorSpawnerData>& Phases = This->EQSActorSpawnerDataInOrder;
    if (!Wrapper || PhaseIndex < 0 || PhaseIndex >= Phases.Num())
    {
        return;
    }
    TStructArray<FEnvNamedValue>& PhaseParams = Phases[PhaseIndex].Params;
    for (int32_t Index = 0; Index < PhaseParams.Num(); ++Index)
    {
        Wrapper->SetNamedParam(PhaseParams[Index].ParamName, PhaseParams[Index].Value);
    }
}

DEFINE_FUNCTION(AFortAthenaMutator_Daybreak::execRegisterLevelExitVehicle)
{
    P_GET_OBJECT(AActor, Z_Param_Vehicle);
    P_FINISH;
    static_cast<AFortAthenaMutator_Daybreak*>(Context)->RegisterLevelExitVehicle(Z_Param_Vehicle);
}

DEFINE_FUNCTION(AFortAthenaMutator_Daybreak::execHandleLevelExitVehicleDestroyed)
{
    P_GET_OBJECT(AActor, Z_Param_InVehicle);
    P_FINISH;
    static_cast<AFortAthenaMutator_Daybreak*>(Context)->HandleLevelExitVehicleDestroyed(Z_Param_InVehicle);
}

DEFINE_FUNCTION(AFortAthenaMutator_Daybreak::execHandleLevelExitVehiclePartAdded)
{
    Reflection::FParams Params(StaticFunction_HandleLevelExitVehiclePartAdded(), true);
    Params.Step(TheStack);
    static_cast<AFortAthenaMutator_Daybreak*>(Context)->HandleLevelExitVehiclePartAdded(Params.Take<UObject*>(L"DaybreakVehiclePartReplacementComponent"), Params.Take<AActor*>(L"PlayerStateThatAddedPart"),
        Params.Take<UObject*>(L"ItemDefinitionPartAdded"), Params.Take<UClass*>(L"ActorClassPartAdded"), Params.Take<int32_t>(L"NumberOfPartsStillNeeded"));
}

static void HandlePawnSeat(UFunction* Function, UObject* Context, void* TheStack, bool bEntered)
{
    Reflection::FParams Params(Function, true);
    Params.Step(TheStack);
    // A TScriptInterface by reference: its object.
    UObject* const* const Vehicle = static_cast<UObject* const*>(Params.GetSteppedAddress(L"VehicleInterface"));
    static_cast<AFortAthenaMutator_Daybreak*>(Context)->HandlePawnInLevelExitVehicleChanged(Vehicle ? reinterpret_cast<AActor*>(*Vehicle) : nullptr, Params.Take<AFortPlayerPawn*>(L"PlayerPawn"), bEntered);
}

DEFINE_FUNCTION(AFortAthenaMutator_Daybreak::execHandlePawnEnteredLevelExitVehicle)
{
    HandlePawnSeat(StaticFunction_HandlePawnEnteredLevelExitVehicle(), Context, TheStack, true);
}

DEFINE_FUNCTION(AFortAthenaMutator_Daybreak::execHandlePawnExitedLevelExitVehicle)
{
    HandlePawnSeat(StaticFunction_HandlePawnExitedLevelExitVehicle(), Context, TheStack, false);
}

DEFINE_FUNCTION(AFortAthenaMutator_Daybreak::execActivateDistantLevelExit)
{
    Reflection::FParams Params(StaticFunction_ActivateDistantLevelExit(), true);
    Params.Step(TheStack);
    const FVector* const Location = Params.Get<FVector>(L"Location");
    *static_cast<ADaybreakLevelExit**>(RESULT_PARAM) = Location ? static_cast<AFortAthenaMutator_Daybreak*>(Context)->ActivateDistantLevelExit(*Location) : nullptr;
}

#if WITH_SERVER_CODE
// The vtable slot of the function that logs Text, -1 when it isn't among the table's first NumSlots.
static int32_t FindSlotByString(void** VTable, const wchar_t* Text, int32_t NumSlots)
{
    for (const uintptr_t Reference : Finder::StringRefs(Text))
    {
        const uintptr_t Function = Finder::FunctionStart(Reference);
        for (int32_t Index = 0; Function && Index < NumSlots; ++Index)
        {
            if (Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[Index])) == Function)
            {
                return Index;
            }
        }
    }
    return -1;
}
#endif

#if WITH_SERVER_CODE
// The mutators' slot AFortGameStateAthena::IsRespawningAllowed asks (21.40's FortGameStateAthena_IsRespawningAllowed), 2 being an
// answer. 16.40 0x35A5BB2, in its cold half:
//   mov [rbp+Allowed], bl; lea rdx, [rbp+Allowed]; mov rax, [rcx]; mov r8, rdi; call [rax+8F8h]; lea rcx, [Iterator]; cmp al, 2
static int32_t FindIsRespawningAllowedSlot()
{
    const int32_t Pattern[] = { 0x88, 0x5D, -1, 0x48, 0x8D, 0x55, -1, 0x48, 0x8B, 0x01, 0x4C, 0x8B, 0xC7, 0xFF, 0x90, -1, -1, 0x00, 0x00, 0x48, 0x8D, 0x4D, -1, 0x3C, 0x02 };
    const uintptr_t Found = Finder::FindBytes(Finder::TextBegin(), Finder::TextEnd(), Pattern, std::size(Pattern));
    if (!Found || Finder::FindBytes(Found + 1, Finder::TextEnd(), Pattern, std::size(Pattern)))
    {
        return -1;
    }
    return *reinterpret_cast<const int32_t*>(Found + 15) / static_cast<int32_t>(sizeof(void*));
}
#endif

void AFortAthenaMutator_Daybreak::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !IsAvailable())
    {
        return;
    }
    bHooked = true;
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        UE_LOG(LogDaybreak, Warning, TEXT("Finder: FFrame::Step not found, Impossible Escape isn't restored"));
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(StaticClass()->GetDefaultObject(false));
    // OnGamePhaseChanged's slot is the one the base's UFunction calls.
    UFunction* const PhaseFunction = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_GameModeBase:OnGamePhaseChanged");
    const auto Calls = PhaseFunction && PhaseFunction->GetNativeFunc() ? Finder::DecodedVirtualCallDisplacements(reinterpret_cast<uintptr_t>(PhaseFunction->GetNativeFunc())) : std::vector<int32_t>();
    const int32_t PhaseIndex = Calls.size() == 1 && Calls.front() % 8 == 0 ? Calls.front() / 8 : -1;
    // Two that only Midas' Revenge overrides with something to go by, of the same base class.
    UObject* const ArsenicDefault = AFortAthenaMutator_ArsenicCore::StaticClass() ? AFortAthenaMutator_ArsenicCore::StaticClass()->GetDefaultObject(false) : nullptr;
    void** const ArsenicVTable = ArsenicDefault ? *reinterpret_cast<void***>(ArsenicDefault) : nullptr;
    const int32_t RestartIndex = ArsenicVTable ? FindSlotByString(ArsenicVTable, L"AFortAthenaMutator_ArsenicCore::FortGameModeAthena_OnFinishRestartPlayer: Failed: RestartedPlayer is null.", PhaseIndex) : -1;
    const int32_t WinIndex = ArsenicVTable ? FindSlotByString(ArsenicVTable, L"AFortAthenaMutator_ArsenicCore::FortGameModeAthena_CheckWinConditionOnPlayerRemoval: Failed: There are no teams with participating members!", PhaseIndex) : -1;
    SpawnTransformsOffset = UEnvQueryContext_DaybreakPlayerSpawnLocations::FindSpawnTransformsOffset();
    const UFunction* const PrepareSignature = SpawnerMutatorClass()->FindDelegateSignature(L"OnPrepareEQS");
    if (PhaseIndex < 0 || RestartIndex < 0 || WinIndex < 0 || SpawnTransformsOffset <= 0 || !PrepareSignature)
    {
        UE_LOG(LogDaybreak, Warning, TEXT("Finder: AFortAthenaMutator_Daybreak's slots not found (phase 0x%X, restart 0x%X, win check 0x%X, spawn locations +0x%X, the spawner's delegates %d), Impossible Escape isn't restored"),
            PhaseIndex, RestartIndex, WinIndex, SpawnTransformsOffset, PrepareSignature ? 1 : 0);
        return;
    }
    HandlePrepareEQSFunction = StaticClass()->AddNativeFunction(L"HandlePrepareEQS", &execHandlePrepareEQS, PrepareSignature);
    // Each of these execs is shared by every empty function with the same parameters: the functions get natives of their own.
    FindStaticFunction_InitializePOIMarkerWatchTowers()->SetNativeFunc(&execInitializePOIMarkerWatchTowers);
    FindStaticFunction_HandleEQSActorSpawned()->SetNativeFunc(&execHandleEQSActorSpawned);
    FindStaticFunction_HandleEQSActorSpawningPhaseEnded()->SetNativeFunc(&execHandleEQSActorSpawningPhaseEnded);
    FindStaticFunction_HandleStartUpEQSActorSpawningFinished()->SetNativeFunc(&execHandleStartUpEQSActorSpawningFinished);
    FindStaticFunction_RegisterLevelExitVehicle()->SetNativeFunc(&execRegisterLevelExitVehicle);
    FindStaticFunction_HandleLevelExitVehicleDestroyed()->SetNativeFunc(&execHandleLevelExitVehicleDestroyed);
    FindStaticFunction_HandleLevelExitVehiclePartAdded()->SetNativeFunc(&execHandleLevelExitVehiclePartAdded);
    FindStaticFunction_HandlePawnEnteredLevelExitVehicle()->SetNativeFunc(&execHandlePawnEnteredLevelExitVehicle);
    FindStaticFunction_HandlePawnExitedLevelExitVehicle()->SetNativeFunc(&execHandlePawnExitedLevelExitVehicle);
    FindStaticFunction_ActivateDistantLevelExit()->SetNativeFunc(&execActivateDistantLevelExit);
    ADaybreakLevelExit::HookNatives();
    UDaybreakPlayerComponent::HookNatives();
    const bool bContexts = UEnvQueryContext_DaybreakGameplayActors::HookVTables();
    const bool bTowers = UEnvQueryTest_DaybreakWatchTowerOverlap::HookRunTest();
    const bool bParts = UDaybreakVehiclePartReplacementComponent::HookVTables();
    // The playlists' mutators are Blueprint children, which share the native class's vtable.
    Hooks::SwapVTable(L"AFortAthenaMutator_Daybreak::OnGamePhaseChanged", VTable, PhaseIndex, reinterpret_cast<void*>(&OnGamePhaseChangedHK), reinterpret_cast<void**>(&DaybreakOnGamePhaseChanged));
    Hooks::SwapVTable(L"AFortAthenaMutator_Daybreak::FortGameModeAthena_OnFinishRestartPlayer", VTable, RestartIndex, reinterpret_cast<void*>(&OnFinishRestartPlayerHK), reinterpret_cast<void**>(&DaybreakOnFinishRestartPlayer));
    Hooks::SwapVTable(L"AFortAthenaMutator_Daybreak::FortGameModeAthena_CheckWinConditionOnPlayerRemoval", VTable, WinIndex, reinterpret_cast<void*>(&CheckWinConditionOnPlayerRemovalHK), reinterpret_cast<void**>(&DaybreakCheckWinCondition));
    UE_LOG(LogDaybreak, Log, TEXT("Finder: AFortAthenaMutator_Daybreak's server half is stripped, restored (phase slot 0x%X, restart 0x%X, win check 0x%X, spawn locations +0x%X, the actors' context %d, the watch towers' test %d, the parts %d)"),
        PhaseIndex, RestartIndex, WinIndex, SpawnTransformsOffset, bContexts ? 1 : 0, bTowers ? 1 : 0, bParts ? 1 : 0);
    const int32_t RespawningIndex = FindIsRespawningAllowedSlot();
    if (RespawningIndex > 0 && RespawningIndex < PhaseIndex)
    {
        Hooks::SwapVTable(L"AFortAthenaMutator_Daybreak::FortGameStateAthena_IsRespawningAllowed", VTable, RespawningIndex, reinterpret_cast<void*>(&IsRespawningAllowedHK), reinterpret_cast<void**>(&DaybreakIsRespawningAllowed));
    }
    else
    {
        UE_LOG(LogDaybreak, Warning, TEXT("Finder: the mutators' IsRespawningAllowed slot not found, Impossible Escape's players get no pawn"));
    }
    AFortAthenaMutator_AdHocSquads::HookVTables(RestartIndex);
    // Only here, where its one tested user is: 16.00 to 16.30 lost the same.
    AFortAthenaMutator_EQSActorSpawner::HookVTables();
#endif
}
