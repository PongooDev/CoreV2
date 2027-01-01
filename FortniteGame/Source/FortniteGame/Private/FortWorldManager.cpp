#include "pch.h"
#include "FortWorldManager.h"
#include "Missions/FortMissionManager.h"
#include "Athena/FortGameModeAthena.h"
#include "BlueprintGameplayTagLibrary.h"
#include "Building/BuildingActor.h"
#include "Building/BuildingFoundation.h"
#include "Building/BuildingSMActor.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "FortGameData.h"
#include "STW/GameDataSTW.h"
#include "FortGameInstance.h"
#include "FortGameMode.h"
#include "FortAssetManager.h"
#include "FortGameState.h"
#include "FortTheaterInfo.h"
#include "FortZoneTheme.h"
#include "Finder.h"
#include "FortWorldRecord.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Hooks.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Items/FortInventory.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortQuickBars.h"
#include "Missions/FortMission.h"
#include "Missions/FortMissionLibrary.h"
#include "Missions/FortSharedMissionLists.h"
#include "Natives.h"
#include "Online/FortMcpProfileWorld.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerState.h"
#include "Quests/FortQuestManager.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/Casts.h"
#include "UI/FrontEnd/FortMissionGenerator.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"

#include <intrin.h>

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

DEFINE_LOG_CATEGORY_STATIC(LogFortWorld, Log, All);
DEFINE_LOG_CATEGORY_STATIC(LogFortLootQuota, Log, All);

// The detoured originals (AFortWorldManager::Hook).
static void (*ServerTickLoadingOrCreatingWorldOG)(AFortWorldManager* This) = nullptr;
static void (*SendNewPlayerEventOG)(AFortPlayerController* PlayerController) = nullptr;

static void ServerTickLoadingOrCreatingWorldHK(AFortWorldManager* This);
static void SendNewPlayerEventHK(AFortPlayerController* PlayerController);
static bool UpdatePlayerQuickBarRecordsCall(AFortWorldManager* This, AFortPlayerController* PlayerController);
static void ConditionalFoundationQuotaCall(AFortWorldManager* This);
static void GetLootQuotasForCategoryCall(const FName* QuotaCategory, FFortTileLootData* OutLootData, int32_t WorldLevel);
static int32_t ZoneLootWorldLevelCall(AFortWorldManager* This);
static int32_t TileLootWorldLevelCall(AFortWorldManager* This);
static FString* SetTileMapNameCall(FString* RecordMapName, const FString* PickedMapName);
static FFortTileLootData* GetTileRecordCall(AFortWorldManager* This, void* TileInfo, int32_t TileIndex, TArray<int32_t>& OutLevelIndices);
static AFortWorldManager* ConditionalFoundationContextCall(AFortWorldManager* This);
static bool SelectConditionalFoundationsCall(AFortWorldManager* This, const void* Query, TArray<AActor*>& OutSelected, void* OutUnselected, void* RandomStream, float MinDistance, bool bFlag);
static TArray<AActor*>* SpawnExplorationActorsCall(TArray<AActor*>* Result, UWorld* World, const FFortPlacementActorFinderInfo* FinderInfo, bool* bOutSucceeded, void* RandomStream);
static bool SelectConditionalFoundations(AFortWorldManager* WorldManager, const FScriptArray& Requests, TArray<AActor*>& OutSelected, void* RandomStream);

static float RandomStreamFraction(void* RandomStream)
{
    if (!RandomStream)
    {
        return Natives::FMath_SRand();
    }
    uint8_t* Stream = static_cast<uint8_t*>(RandomStream);
    const float* Values = *reinterpret_cast<float**>(Stream);
    int32_t& Index = *reinterpret_cast<int32_t*>(Stream + 0x10);
    const int32_t Num = *reinterpret_cast<int32_t*>(Stream + 0x14);
    if (Num <= 0 || !Values)
    {
        return 0.0f;
    }
    if (Index >= Num)
    {
        Index = 0;
    }
    return Values[Index++];
}

static bool MatchesQuery(const FGameplayTagContainer& Tags, const FGameplayTagQuery& Query)
{
    return Query.IsEmpty() || UBlueprintGameplayTagLibrary::DoesContainerMatchTagQuery(Tags, Query);
}

// AFortPlayerController::OnHasFinishedLoading (21.40 0x14AB75520), the virtual that sends the NewPlayer mission event
// once client and server have finished loading (from ServerSetClientHasFinishedLoading_Implementation); the other
// function with its error string only checks the player state and logs.
static uintptr_t FindNewPlayerEventSender()
{
    uintptr_t Sender = 0;
    int32_t Matches = 0;
    for (const uintptr_t Ref : Finder::StringRefs(L"PlayerState Must subclass FortPlayerState!"))
    {
        const uintptr_t Function = Finder::FunctionStart(Ref);
        const uintptr_t End = Function ? Finder::FunctionEnd(Function) : 0;
        if (End && Function != Sender && Finder::DirectCalls(Function, End).size() > 4)
        {
            Sender = Function;
            ++Matches;
        }
    }
    return Matches == 1 ? Sender : 0;
}

#if WITH_SERVER_CODE
// A reflected member of Container (an object or struct of type Owner), or null when the build doesn't have it:
// FFortZoneInstanceDetails gained its alert members over the builds (MissionAlertCategoryName from 1.7.2).
static const UProperty* FindMember(const UStruct* Owner, const wchar_t* Name, EClassCastFlags Kind)
{
    const UProperty* Property = Owner ? Owner->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    return Property && Property->GetClass()->HasAnyCastFlag(Kind) ? Property : nullptr;
}
namespace
{

    // The elements of a reflected TArray of structs Container.Name: the inner struct, the array, and its stride.
    struct FStructArrayView
    {
        const UScriptStruct* Struct = nullptr;
        const FScriptArray* Array = nullptr;
        int32_t Stride = 0;

        int32_t Num() const { return Array ? Array->Num() : 0; }
        const uint8_t* operator[](int32_t Index) const { return static_cast<const uint8_t*>(Array->GetData()) + static_cast<size_t>(Index) * Stride; }
    };
}

static FStructArrayView StructArrayMember(const UStruct* Owner, const void* Container, const wchar_t* Name)
{
    const UArrayProperty* Property = static_cast<const UArrayProperty*>(FindMember(Owner, Name, CASTCLASS_UArrayProperty));
    const UProperty* Inner = Property && Container ? static_cast<const UProperty*>(Property->Inner) : nullptr;
    if (!Inner || !Inner->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty))
    {
        return {};
    }
    return { static_cast<const UStructProperty*>(Inner)->Struct, Property->ContainerPtrToValuePtr<FScriptArray>(Container), Inner->ElementSize };
}

// Save the World mission alerts (Core-Backend #129). world/validate's reply is the world record's ZoneInstanceInfo
// (FFortZoneInstanceDetails): ZoneModifiers (the mission's and the alert's GameplayModifier items), MissionAlertRewards
// and MissionAlertCategoryName. The game applies them itself, on the path Core's zone flow takes:
// - AFortWorldManager HandleWorldQueryComplete (1.9 0x658980, 1.9.1 0x658810; ticked once the record's query is
//   complete) hands the details to the game state's vtable +0x860 (1.9 0x5CCE10, 1.9.1 0x5CCA80) whenever their
//   ZoneThemeClass is set, which world/validate always echoes (the same call sets the zone theme and the mission
//   generator Core's mission generation reads). That registers each ZoneModifiers item that is a
//   UFortGameplayModifierItemDefinition (found by template id through the asset manager, once per quantity) into
//   ActiveGameplayModifiers on the authority, and copies MissionAlertRewards' items into MissionAlertRewards.
// - AFortGameMode::OnInitWorldRecordComplete (1.9 0x5BF350) looks MissionAlertCategoryName up in MissionAlertCategories
//   and adds the row's CategoryTagsContainer (StormCategory/StormLowCategory: Stat.MissionAlert.Storm) to the game
//   mode's GameContextTags, the context of every quest stat event (complete_stormzone*).
// This only reports the result, once the zone starts loading (before missions, players and AI exist).
static void LogMissionAlert(AFortWorldManager* WorldManager)
{
    UFortWorldRecord* Record = WorldManager->CurrentWorldRecord;
    const UStructProperty* DetailsProperty = Record ? static_cast<const UStructProperty*>(FindMember(UFortWorldRecord::StaticClass(), L"ZoneInstanceInfo", CASTCLASS_UStructProperty)) : nullptr;
    const UScriptStruct* DetailsStruct = DetailsProperty ? static_cast<UScriptStruct*>(DetailsProperty->Struct) : nullptr;
    if (!DetailsStruct)
    {
        return;
    }
    const void* Details = DetailsProperty->ContainerPtrToValuePtr<void>(Record);

    const UProperty* CategoryProperty = FindMember(DetailsStruct, L"MissionAlertCategoryName", CASTCLASS_UStrProperty);
    const FString Category = CategoryProperty ? *CategoryProperty->ContainerPtrToValuePtr<FString>(Details) : FString();

    // An FMcpLootResult member's Items (FMcpLootEntry: ItemType is the template id).
    const auto LootItems = [&](const wchar_t* Name) -> TArray<TPair<FString, int32_t>>
    {
        TArray<TPair<FString, int32_t>> Items;
        const UStructProperty* Result = static_cast<const UStructProperty*>(FindMember(DetailsStruct, Name, CASTCLASS_UStructProperty));
        const UScriptStruct* ResultStruct = Result ? static_cast<UScriptStruct*>(Result->Struct) : nullptr;
        const FStructArrayView Entries = StructArrayMember(ResultStruct, ResultStruct ? Result->ContainerPtrToValuePtr<void>(Details) : nullptr, L"Items");
        const UProperty* ItemType = FindMember(Entries.Struct, L"ItemType", CASTCLASS_UStrProperty);
        const UProperty* Quantity = FindMember(Entries.Struct, L"Quantity", CASTCLASS_UIntProperty);
        for (int32_t Index = 0; ItemType && Quantity && Index < Entries.Num(); ++Index)
        {
            Items.Add({ *ItemType->ContainerPtrToValuePtr<FString>(Entries[Index]), *Quantity->ContainerPtrToValuePtr<int32_t>(Entries[Index]) });
        }
        return Items;
    };
    const auto Modifiers = LootItems(L"ZoneModifiers");
    const auto Rewards = LootItems(L"MissionAlertRewards");
    if (Category.IsEmpty() && Modifiers.Num() == 0 && Rewards.Num() == 0)
    {
        return;
    }

    int32_t ExpectedModifiers = 0;
    FString Expected;
    for (const auto& [TemplateId, Quantity] : Modifiers)
    {
        ExpectedModifiers += TemplateId.StartsWith(L"GameplayModifier:", ESearchCase::IgnoreCase) ? Quantity : 0;
        Expected += Expected.IsEmpty() ? L"" : L", ";
        Expected += TemplateId;
        Expected += Quantity != 1 ? FString::Printf(L" x%d", Quantity) : FString();
    }

    UWorld* World = WorldManager->GetWorld();
    UObject* GameState = World ? reinterpret_cast<UObject*>(World->GetGameState()) : nullptr;
    const UClass* GameStateClass = GameState ? GameState->GetClass() : nullptr;
    const UStructProperty* ActiveProperty = static_cast<const UStructProperty*>(FindMember(GameStateClass, L"ActiveGameplayModifiers", CASTCLASS_UStructProperty));
    const UScriptStruct* ActiveStruct = ActiveProperty ? static_cast<UScriptStruct*>(ActiveProperty->Struct) : nullptr;
    const FStructArrayView Active = StructArrayMember(ActiveStruct, ActiveStruct ? ActiveProperty->ContainerPtrToValuePtr<void>(GameState) : nullptr, L"Items");
    const UProperty* ModifierDef = FindMember(Active.Struct, L"ModifierDef", CASTCLASS_UObjectPropertyBase);
    FString Registered;
    for (int32_t Index = 0; ModifierDef && Index < Active.Num(); ++Index)
    {
        UObject* Definition = *ModifierDef->ContainerPtrToValuePtr<UObject*>(Active[Index]);
        Registered += Registered.IsEmpty() ? L"" : L", ";
        Registered += Definition ? Definition->GetName() : FString(L"None");
    }

    const UArrayProperty* RewardsProperty = static_cast<const UArrayProperty*>(FindMember(GameStateClass, L"MissionAlertRewards", CASTCLASS_UArrayProperty));
    const int32_t GameStateRewards = RewardsProperty ? RewardsProperty->ContainerPtrToValuePtr<FScriptArray>(GameState)->Num() : -1;

    UE_LOG(LogFort, Log, TEXT("Mission alert: %s, modifiers: %s registered, rewards: %d (record: %d modifier items [%s], %d reward items)"), Category.IsEmpty() ? L"none" : *Category, Registered.IsEmpty() ? L"none" : *Registered,
        GameStateRewards, Modifiers.Num(), Expected.IsEmpty() ? L"none" : *Expected, Rewards.Num());
    if (Active.Num() < ExpectedModifiers || (GameStateRewards >= 0 && GameStateRewards < Rewards.Num()))
    {
        UE_LOG(LogFort, Warning, TEXT("Mission alert: the game state has %d of the record's %d gameplay modifiers and %d of its %d alert rewards"), Active.Num(), ExpectedModifiers, GameStateRewards, Rewards.Num());
    }
}
namespace
{

    // The shared-mission rules of the surviving client check (AFortTheaterMapViewer::GetMissionQuestValidity -> 0x611AE0).
    struct FGlobalMissionFilter
    {
        UFortSharedMissionLists* SharedMissionLists = nullptr;
        FFortTheaterMapData* TheaterMapData = nullptr;
        TStructArray<FFortMissionRecord>* MissionRecords = nullptr;
        const FGameplayTagContainer* GameContextTags = nullptr;
        UFortZoneTheme* ZoneTheme = nullptr;
        FGameplayTagContainer PrimaryMissionTags;
        EFortTheaterType TheaterType = EFortTheaterType::GetMax_None();
        float GameDifficulty = 0.0f;
        bool bIsTestMap = false;

        explicit FGlobalMissionFilter(AFortWorldManager* WorldManager)
        {
            UWorld* World = WorldManager->GetWorld();
            AFortGameMode* GameMode = World ? Cast<AFortGameMode>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
            SharedMissionLists = GameMode ? GameMode->GetSharedMissionLists() : nullptr;
            if (!SharedMissionLists)
            {
                return;
            }

            AFortGameStateZone* GameState = Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState()));
            GameDifficulty = GameState ? static_cast<float>(GameState->GameDifficulty) : 0.0f;
            ZoneTheme = GameState ? static_cast<UFortZoneTheme*>(GameState->ZoneTheme) : nullptr;
            GameContextTags = &static_cast<const FGameplayTagContainer&>(GameMode->GameContextTags);

            if (!Natives::AFortWorldManager_GetTheaterMapData)
            {
                Finder::ResolveTheaterMapDataLive();
            }
            TheaterMapData = Natives::AFortWorldManager_GetTheaterMapData ? static_cast<FFortTheaterMapData*>(Natives::AFortWorldManager_GetTheaterMapData(WorldManager)) : nullptr;
            TheaterType = TheaterMapData ? TheaterMapData->RuntimeInfo.TheaterType : EFortTheaterType::GetMax_None();
            bIsTestMap = TheaterType == EFortTheaterType::GetTestIfAvailable() || TheaterType == EFortTheaterType::GetMax_None();

            FFortMissionManagerRecord& Record = WorldManager->MissionManagerRecord;
            MissionRecords = &static_cast<TStructArray<FFortMissionRecord>&>(Record.MissionRecords);
            for (int32_t Index = 0; Index < MissionRecords->Num(); ++Index)
            {
                FFortMissionEntry& MissionEntry = (*MissionRecords)[Index].MissionEntry;
                UFortMissionInfo* MissionInfo = MissionEntry.MissionInfo;
                if (MissionInfo && MissionInfo->MissionType == EFortMissionType::GetPrimary())
                {
                    UBlueprintGameplayTagLibrary::AppendGameplayTagContainers(PrimaryMissionTags, MissionInfo->MissionTags);
                }
            }
        }

        const wchar_t* Reject(FFortGlobalMission& SharedMission) const
        {
            if (!MatchesQuery(PrimaryMissionTags, SharedMission.PrimaryMissionTagQuery))
            {
                return L"primary mission tag query";
            }

            const float MinDifficultyLevel = SharedMission.MinDifficultyLevel;
            const float MaxDifficultyLevel = SharedMission.MaxDifficultyLevel;
            if ((MinDifficultyLevel >= 0.0f && GameDifficulty < MinDifficultyLevel) || (MaxDifficultyLevel >= 0.0f && GameDifficulty > MaxDifficultyLevel))
            {
                return L"difficulty";
            }

            if ((SharedMission.bIsPrototype && TheaterType != EFortTheaterType::GetTestIfAvailable()) || (bIsTestMap && !SharedMission.bAllowInTestMaps))
            {
                return L"prototype or test map";
            }

            if (TheaterMapData)
            {
                const TArray<EFortTheaterType>& AllowedTheaterTypes = SharedMission.AllowedTheaterTypes;
                if ((AllowedTheaterTypes.Num() > 0 && !AllowedTheaterTypes.Contains(TheaterType)) || !MatchesQuery(TheaterMapData->RuntimeInfo.TheaterTags, SharedMission.TheaterTagQuery))
                {
                    return L"theater";
                }
            }

            if (ZoneTheme)
            {
                const TArray<EFortZoneType>& AllowedZoneTypes = SharedMission.AllowedZoneTypes;
                if ((AllowedZoneTypes.Num() > 0 && !AllowedZoneTypes.Contains(ZoneTheme->ZoneType)) || !MatchesQuery(ZoneTheme->ZoneTags, SharedMission.ZoneTagQuery))
                {
                    return L"zone type or tags";
                }
            }

            if (!MatchesQuery(*GameContextTags, SharedMission.RegionTagQuery))
            {
                return L"region tag query";
            }
            return nullptr;
        }

        FString ContextTags() const
        {
            FString Text;
            for (int32_t Index = 0; GameContextTags && Index < GameContextTags->GameplayTags.Num(); ++Index)
            {
                Text += Text.IsEmpty() ? L"" : L", ";
                Text += GameContextTags->GameplayTags[Index].TagName.ToString();
            }
            return Text.IsEmpty() ? FString(L"none") : Text;
        }

        bool IsGenerated(UFortMissionInfo* MissionInfo) const
        {
            for (int32_t Index = 0; MissionRecords && Index < MissionRecords->Num(); ++Index)
            {
                FFortMissionEntry& MissionEntry = (*MissionRecords)[Index].MissionEntry;
                if (static_cast<UFortMissionInfo*>(MissionEntry.MissionInfo) == MissionInfo)
                {
                    return true;
                }
            }
            return false;
        }
    };
}
#endif

AActor* AFortWorldManager::SpawnPlayerSpawnPad(const FFortPlayerSpawnPadPlacementData& PlacementData, const FTransform& SpawnTransform)
{
#if WITH_SERVER_CODE
    UClass* ActorToPlace = PlacementData.ActorToPlace.LoadSynchronous();
    if (!ActorToPlace || !ActorToPlace->GetDefaultObject())
    {
        UE_LOG(LogFortWorld, Error, TEXT("SpawnPlayerSpawnPad: 'Actor To Place' has null CDO!  (I.E. Actor To Place is apparently unspecified.)  Cannot spawn player spawn pad."));
        return nullptr;
    }

    AActor* SpawnPad = UGameplayStatics::BeginDeferredActorSpawnFromClass(this, ActorToPlace, SpawnTransform, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (SpawnPad)
    {
        SpawnPad = UGameplayStatics::FinishSpawningActor(SpawnPad, SpawnTransform);
    }

    if (!SpawnPad)
    {
        UE_LOG(LogFortWorld, Error, TEXT("SpawnPlayerSpawnPad: Failed to spawn actor %s."), *ActorToPlace->GetName());
    }
    return SpawnPad;
#else
    return nullptr;
#endif
}

void AFortWorldManager::ServerTickLoadingOrCreatingWorld()
{
#if WITH_SERVER_CODE
    if (!bHasCreatedMissions)
    {
        // Epic's place is UFortAssetManager::ChangeGameSubMode (21.40: PreloadSubgameStartupAssets fills both maps again).
        // 7.40 to 13.30 fill them only in PostInitialAssetScan, from the items in memory: a client has its sub game's by
        // then, a server changes to Campaign as the zone's world comes up, so they stay empty. No crafting below a
        // schematic's tier, and Ventures' vending machines have no price (UFortAssetManager::GetSourceSchematic).
        // ChangeGameSubMode is intact, and its broadcasts (UFortGameInstance::SubGameChanged too) don't wait for the items'
        // bundles, so it is done here: the zone's tiles, whose machines ask as they begin play, are loaded below.
        UWorld* const ZoneWorld = GetWorld();
        if (ZoneWorld && !Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(ZoneWorld->GetAuthGameMode())))
        {
            UFortAssetManager::InitializeItemMaps();
        }

        if (!bCreatedMissionRecord)
        {
            LogMissionAlert(this);

            UWorld* World = GetWorld();
            AFortGameMode* GameMode = World ? Cast<AFortGameMode>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;

            UScriptStruct* RecordStruct = FFortMissionManagerRecord::StaticStruct();
            TArray<uint8_t> RecordStorage;
            RecordStorage.AddZeroed(static_cast<int32_t>(RecordStruct->GetStructureSize()));
            FFortMissionManagerRecord* Record = reinterpret_cast<FFortMissionManagerRecord*>(RecordStorage.GetData());
            FFortMissionManagerRecord::Construct(Record, GameMode ? static_cast<UClass*>(GameMode->MissionManagerClass) : nullptr);
            RecordStruct->CopyScriptStruct(&static_cast<FFortMissionManagerRecord&>(MissionManagerRecord), Record);
            RecordStruct->DestroyStruct(Record);
            bCreatedMissionRecord = true;

            FFortStartingMissionInfo& StartingMissions = StartingMissionInfo;
            TArray<UFortMissionInfo*>& StartingMissionList = StartingMissions.StartingMissions;
            AFortGameStateZone* GameState = World ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
            UFortMissionGenerator* MissionGenerator = GameState ? GameState->GetMissionGenerator() : nullptr;
            if (!MissionGenerator)
            {
                AddMissionsToMissionManagerRecord(StartingMissionList, EMissionGenerationCategory::GetPrimary());
            }
            else
            {
                const TAssetPtr<UFortMissionInfo>& PrimaryMissionInfo = MissionGenerator->PrimaryMissionInfo;
                if (UFortMissionInfo* PrimaryMission = PrimaryMissionInfo.LoadSynchronous())
                {
                    UE_LOG(LogFortWorld, Log, TEXT("Mission Generator %s adds Primary mission %s"), *MissionGenerator->GetName(), *PrimaryMission->GetName());
                    AddMissionsToMissionManagerRecord({ PrimaryMission }, EMissionGenerationCategory::GetPrimary(), MissionGenerator);
                }

                if (!Natives::AFortWorldManager_GetTheaterMapData)
                {
                    Finder::ResolveTheaterMapDataLive();
                }
                FFortTheaterMapData* TheaterMapData = Natives::AFortWorldManager_GetTheaterMapData ? static_cast<FFortTheaterMapData*>(Natives::AFortWorldManager_GetTheaterMapData(this)) : nullptr;
                const bool bAllowPrototypes = TheaterMapData && TheaterMapData->RuntimeInfo.TheaterType == EFortTheaterType::GetTestIfAvailable();

                const TPair<TStructArray<FFortPossibleMission>*, EMissionGenerationCategory> Lists[] = {
                    { &static_cast<TStructArray<FFortPossibleMission>&>(MissionGenerator->SecondaryMissionList), EMissionGenerationCategory::GetSecondary() },
                    { &static_cast<TStructArray<FFortPossibleMission>&>(MissionGenerator->TertiaryMissionList), EMissionGenerationCategory::GetTertiary() },
                    { &static_cast<TStructArray<FFortPossibleMission>&>(MissionGenerator->SurvivorMissionList), EMissionGenerationCategory::GetSurvivor() },
                };
                void* RandomStream = Natives::AFortWorldManager_MissionGenerationRandomStream > 0 ? reinterpret_cast<uint8_t*>(this) + Natives::AFortWorldManager_MissionGenerationRandomStream : nullptr;
                FFortMissionManagerRecord& ManagerRecord = MissionManagerRecord;
                for (const auto& [PossibleMissions, Category] : Lists)
                {
                    TArray<UFortMissionInfo*> Generated;
                    float TotalWeight = 0.0f;
                    for (int32_t Index = 0; Index < PossibleMissions->Num(); ++Index)
                    {
                        FFortPossibleMission& Possible = (*PossibleMissions)[Index];
                        const TAssetPtr<UFortMissionInfo>& PossibleInfo = Possible.MissionInfo;
                        const bool bExcluded = Possible.bIsPrototype && !bAllowPrototypes;
                        UFortMissionInfo* Info = bExcluded ? nullptr : PossibleInfo.LoadSynchronous();
                        for (int32_t Count = 0; Info && Count < Possible.MinAlwaysGenerated; ++Count)
                        {
                            Generated.Add(Info);
                        }
                        TotalWeight += !bExcluded && Possible.Weight > 0.0f ? static_cast<float>(Possible.Weight) : 0.0f;
                    }
                    (&static_cast<int32_t&>(ManagerRecord.NumRequiredMissionsOfType))[static_cast<int32_t>(Category)] = Generated.Num();

                    const float Chance = (&static_cast<float&>(MissionGenerator->MissionGenerationChance))[static_cast<int32_t>(Category)];
                    const int32_t WholePicks = static_cast<int32_t>(Chance);
                    const int32_t Picks = Chance > 0.0f ? WholePicks + (RandomStreamFraction(RandomStream) < Chance - static_cast<float>(WholePicks) ? 1 : 0) : 0;
                    if (Picks > 0 && TotalWeight <= 0.0f)
                    {
                        UE_LOG(LogFortWorld, Warning, TEXT("Mission Generator %s group %d has no valid weights "), *MissionGenerator->GetName(), static_cast<int32_t>(Category));
                    }
                    for (int32_t Pick = 0; Pick < Picks && TotalWeight > 0.0f; ++Pick)
                    {
                        float Roll = RandomStreamFraction(RandomStream) * TotalWeight;
                        int32_t Selected = -1;
                        for (int32_t Index = 0; Index < PossibleMissions->Num() && Selected < 0; ++Index)
                        {
                            FFortPossibleMission& Possible = (*PossibleMissions)[Index];
                            const float Weight = !(Possible.bIsPrototype && !bAllowPrototypes) && Possible.Weight > 0.0f ? static_cast<float>(Possible.Weight) : 0.0f;
                            Selected = Weight > 0.0f && Roll < Weight ? Index : -1;
                            Roll -= Weight;
                        }
                        // Loaded in place: 1.10+ (UE 4.19) holds a soft pointer 8 bytes longer than Core's type, so a copy's path is empty.
                        if (UFortMissionInfo* Info = Selected >= 0 ? static_cast<const TAssetPtr<UFortMissionInfo>&>((*PossibleMissions)[Selected].MissionInfo).LoadSynchronous() : nullptr)
                        {
                            Generated.Add(Info);
                        }
                        else
                        {
                            UE_LOG(LogFortWorld, Warning, TEXT("Mission Generator %s group %d selected invalid mission index %d"), *MissionGenerator->GetName(), static_cast<int32_t>(Category), Selected);
                        }
                    }
                    for (UFortMissionInfo* Info : Generated)
                    {
                        UE_LOG(LogFortWorld, Log, TEXT("Mission Generator %s adds %s mission %s"), *MissionGenerator->GetName(), *Category.ToString(), *Info->GetName());
                    }
                    if (Generated.Num() > 0)
                    {
                        AddMissionsToMissionManagerRecord(Generated, Category, MissionGenerator);
                    }
                }
            }

            if (!StartingMissions.bDisableSharedMissionLoading)
            {
                AddSharedMissionsToMissionManagerRecord();
            }
        }
        bHasCreatedMissions = true;
    }
#endif

    ServerTickLoadingOrCreatingWorldOG(this);
}

void AFortWorldManager::AddSharedMissionsToMissionManagerRecord()
{
#if WITH_SERVER_CODE
    FGlobalMissionFilter Filter(this);
    UFortSharedMissionLists* SharedMissionLists = Filter.SharedMissionLists;
    if (!SharedMissionLists)
    {
        return;
    }

    auto AllowedGlobalMission = [&](FFortGlobalMission& SharedMission) -> UFortMissionInfo*
    {
        if (Filter.Reject(SharedMission))
        {
            return nullptr;
        }

        const TAssetPtr<UFortMissionInfo>& SharedMissionInfo = SharedMission.MissionInfo;
        UFortMissionInfo* MissionInfo = SharedMissionInfo.LoadSynchronous();
        return MissionInfo && !Filter.IsGenerated(MissionInfo) ? MissionInfo : nullptr;
    };

    TArray<UFortMissionInfo*> SharedMissions;
    TStructArray<FFortGlobalMission>& SharedMissionList = SharedMissionLists->SharedMissionList;
    for (int32_t Index = 0; Index < SharedMissionList.Num(); ++Index)
    {
        if (UFortMissionInfo* MissionInfo = AllowedGlobalMission(SharedMissionList[Index]))
        {
            SharedMissions.Add(MissionInfo);
        }
    }

    UWorld* World = GetWorld();
    UFortGameInstance* GameInstance = Cast<UFortGameInstance>(reinterpret_cast<UObject*>(World->OwningGameInstance));
    TArray<UFortRegisteredPlayerInfo*> RegisteredPlayers;
    if (GameInstance)
    {
        RegisteredPlayers = GameInstance->RegisteredPlayers;
    }
    const TArray<FFortQuestDrivenMission*> QuestDrivenMissions = SharedMissionLists->GetQuestDrivenMissions();
    UE_LOG(LogFortWorld, Log, TEXT("Checking %d quest-driven missions against %d registered players"), QuestDrivenMissions.Num(), RegisteredPlayers.Num());
    for (int32_t Index = 0; Index < QuestDrivenMissions.Num(); ++Index)
    {
        FFortQuestDrivenMission& QuestDrivenMission = *QuestDrivenMissions[Index];
        UFortQuestItemDefinition* RequiredQuest = QuestDrivenMission.RequiredQuest;
        bool bQuestActive = !RequiredQuest;
        for (int32_t PlayerIndex = 0; PlayerIndex < RegisteredPlayers.Num() && !bQuestActive; ++PlayerIndex)
        {
            UFortRegisteredPlayerInfo* PlayerInfo = RegisteredPlayers[PlayerIndex];
            UFortQuestManager* QuestManager = PlayerInfo ? PlayerInfo->GetCampaignQuestManager() : nullptr;
            bQuestActive = QuestManager && QuestManager->HasActiveQuest(RequiredQuest);
        }
        if (const wchar_t* Reason = bQuestActive && RequiredQuest ? Filter.Reject(QuestDrivenMission) : nullptr)
        {
            UE_LOG(LogFortWorld, Log, TEXT("Quest-driven mission for %s is not allowed in this zone (%s; zone context tags %s)"), *reinterpret_cast<UObject*>(RequiredQuest)->GetName(), Reason, *Filter.ContextTags());
        }
        UFortMissionInfo* MissionInfo = bQuestActive ? AllowedGlobalMission(QuestDrivenMission) : nullptr;
        if (MissionInfo && !SharedMissions.Contains(MissionInfo))
        {
            UE_LOG(LogFortWorld, Log, TEXT("Adding quest-driven mission %s for %s"), *MissionInfo->GetName(), RequiredQuest ? *reinterpret_cast<UObject*>(RequiredQuest)->GetName() : TEXT("no quest"));
            SharedMissions.Add(MissionInfo);
        }
    }

    for (UFortMissionInfo* MissionInfo : SharedMissions)
    {
        UE_LOG(LogFortWorld, Log, TEXT("Adding shared mission %s (theater map data %s)"), *MissionInfo->GetName(), Filter.TheaterMapData ? TEXT("found") : TEXT("missing"));
    }
    if (SharedMissions.Num() > 0)
    {
        AddMissionsToMissionManagerRecord(SharedMissions);
    }
#endif
}

// Players whose quest needs a quest-driven mission the zone does not run yet (joined after the world was created, or their
// quests were not loaded then) get it before the mission manager sends their NewPlayer event, so its blueprint sees them.
void AFortWorldManager::LoadQuestDrivenMissionsForPlayer(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    UWorld* World = GetWorld();
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    AFortMissionManager* MissionManager = GameState ? static_cast<AFortMissionManager*>(GameState->MissionManager) : nullptr;
    UFortQuestManager* QuestManager = PlayerController ? PlayerController->GetQuestManager(ESubGame::GetCampaign()) : nullptr;
    if (!bHasCreatedMissions || !MissionManager || !QuestManager)
    {
        return;
    }

    FGlobalMissionFilter Filter(this);
    UFortSharedMissionLists* SharedMissionLists = Filter.SharedMissionLists;
    const TArray<FFortQuestDrivenMission*> QuestDrivenMissions = SharedMissionLists ? SharedMissionLists->GetQuestDrivenMissions() : TArray<FFortQuestDrivenMission*>();
    for (int32_t Index = 0; Index < QuestDrivenMissions.Num(); ++Index)
    {
        FFortQuestDrivenMission& QuestDrivenMission = *QuestDrivenMissions[Index];
        UFortQuestItemDefinition* RequiredQuest = QuestDrivenMission.RequiredQuest;
        if (!RequiredQuest || !QuestManager->HasActiveQuest(RequiredQuest))
        {
            continue;
        }

        if (const wchar_t* Reason = Filter.Reject(QuestDrivenMission))
        {
            UE_LOG(LogFortWorld, Log, TEXT("Quest-driven mission for %s is not allowed in this zone (%s; zone context tags %s)"), *reinterpret_cast<UObject*>(RequiredQuest)->GetName(), Reason, *Filter.ContextTags());
            continue;
        }

        const TAssetPtr<UFortMissionInfo>& QuestMissionInfo = QuestDrivenMission.MissionInfo;
        UFortMissionInfo* MissionInfo = QuestMissionInfo.LoadSynchronous();
        const TArray<AFortMission*>& Missions = MissionManager->Missions;
        bool bLoaded = !MissionInfo;
        for (int32_t MissionIndex = 0; MissionIndex < Missions.Num() && !bLoaded; ++MissionIndex)
        {
            AFortMission* Mission = Missions[MissionIndex];
            bLoaded = Mission && static_cast<UFortMissionInfo*>(Mission->MissionInfo) == MissionInfo;
        }
        if (!bLoaded)
        {
            UE_LOG(LogFortWorld, Log, TEXT("Loading quest-driven mission %s for %s (%s joined)"), *MissionInfo->GetName(), *reinterpret_cast<UObject*>(RequiredQuest)->GetName(), *PlayerController->GetName());
            UFortMissionLibrary::LoadMission(this, MissionInfo);
        }
    }
#endif
}

void AFortWorldManager::AddMissionsToMissionManagerRecord(const TArray<UFortMissionInfo*>& Missions, EMissionGenerationCategory GenerationCategory, UFortMissionGenerator* MissionGenerator)
{
#if WITH_SERVER_CODE
    if (!bCreatedMissionRecord)
    {
        UE_LOG(LogFortWorld, Error, TEXT("Trying to add mission manager records before the mission manager record has been created."));
        return;
    }

    UWorld* World = GetWorld();
    AFortGameStateZone* GameState = World ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const float GameDifficulty = GameState ? static_cast<float>(GameState->GameDifficulty) : 0.0f;
    AGameModeBase* GameMode = World ? World->GetAuthGameMode() : nullptr;
    UFortGameData* GameData = UFortAssetManager::Get().GetGameData();
    if (Natives::UFortGameData_MissionGenerationData < 0)
    {
        Finder::ResolveMissionGenerationLive();
    }
    const TAssetPtr<UObject>* GenerationDataPtr = GameData && Natives::UFortGameData_MissionGenerationData > 0 ? reinterpret_cast<const TAssetPtr<UObject>*>(reinterpret_cast<uint8_t*>(GameData) + Natives::UFortGameData_MissionGenerationData) : nullptr;
    UObject* GenerationData = GenerationDataPtr ? GenerationDataPtr->LoadSynchronous() : nullptr;
    void* RandomStream = Natives::AFortWorldManager_MissionGenerationRandomStream > 0 ? reinterpret_cast<uint8_t*>(this) + Natives::AFortWorldManager_MissionGenerationRandomStream : nullptr;

    FFortMissionManagerRecord& Record = MissionManagerRecord;
    TStructArray<FFortMissionRecord>& MissionRecords = Record.MissionRecords;
    for (int32_t Index = 0; Index < Missions.Num(); ++Index)
    {
        UFortMissionInfo* MissionInfo = Missions[Index];
        if (!MissionInfo)
        {
            continue;
        }

        FFortMissionRecord& MissionRecord = MissionRecords.AddDefaulted();
        FFortMissionEntry& MissionEntry = MissionRecord.MissionEntry;
        MissionEntry.Weight = 1.0f;
        MissionEntry.WorldMinLevel = -1;
        MissionEntry.WorldMaxLevel = -1;
        MissionEntry.MissionGenerator = MissionGenerator;
        MissionEntry.MissionInfo = MissionInfo;
        MissionEntry.GenerationCategory = GenerationCategory;
        if (GenerationData && RandomStream)
        {
            FFortGeneratedDifficultyOptions& GeneratedDifficultyOptions = MissionEntry.GeneratedDifficultyOptions;
            MissionInfo->GenerateMissionDifficultyOptions(GeneratedDifficultyOptions, RandomStream, GameDifficulty, GameMode, GenerationData);
        }
        MissionRecord.MissionGenerator = MissionGenerator;
        MissionRecord.MissionGuid = FGuid::NewGuid();
    }
#endif
}

void AFortWorldManager::CreateMissionManager()
{
#if WITH_SERVER_CODE
    UWorld* World = GetWorld();
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (!GameState || !bCreatedMissionRecord || GameState->MissionManager)
    {
        return;
    }

    FFortMissionManagerRecord& Record = MissionManagerRecord;
    TStructArray<FFortMissionRecord>& MissionRecords = Record.MissionRecords;
    for (int32_t Index = 0; Index < MissionRecords.Num(); ++Index)
    {
        FFortMissionEntry& MissionEntry = MissionRecords[Index].MissionEntry;
        UFortMissionInfo* MissionInfo = MissionEntry.MissionInfo;
        const EMissionGenerationCategory Category = MissionEntry.GenerationCategory;
        const FScriptArray& LookupData = MissionEntry.BlueprintLookupData;
        UE_LOG(LogFortWorld, Log, TEXT("Mission record %s (%s): %d placed actors and reserved locations"), MissionInfo ? *MissionInfo->GetName() : TEXT("None"), *Category.ToString(), LookupData.Num());
    }

    GameState->SpawnMissionManager(MissionManagerRecord);
#endif
}

FFortLootQuotaData& FFortTileLootData::GetLootQuota(uint8_t QuotaLevel) const
{
    uint8_t* LootQuotas = reinterpret_cast<uint8_t*>(&GetMember_LootQuotas());
    return *reinterpret_cast<FFortLootQuotaData*>(LootQuotas + static_cast<size_t>(QuotaLevel) * FFortLootQuotaData::StaticStruct()->GetStructureSize());
}

int32_t& FFortTileLootData::GetLootDrops(uint8_t QuotaLevel) const
{
    return (&GetMember_LootDrops())[QuotaLevel];
}

int32_t AFortWorldManager::GetWorldLevel() const
{
    UWorld* World = GetWorld();
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    return GameState ? static_cast<int32_t>(GameState->WorldLevel) : 0;
}

FFortBuildingRandomList* AFortWorldManager::GetLootRandomList()
{
    const ptrdiff_t Offset = Natives::AFortWorldManager_LootRandomList;
    return Offset > 0 ? reinterpret_cast<FFortBuildingRandomList*>(reinterpret_cast<uint8_t*>(this) + Offset) : nullptr;
}

FFortBuildingRandomList* AFortWorldManager::GetInfluenceRandomList()
{
    FFortBuildingRandomList* const LootRandomList = GetLootRandomList();
    return LootRandomList ? LootRandomList - 1 : nullptr;
}

void AFortWorldManager::SpawnTileLoot(FFortTileLootData* TileLootData, const TArray<int32_t>& LevelIndices)
{
#if WITH_SERVER_CODE
    struct FQuotaBuilding
    {
        ABuildingSMActor* Building = nullptr;
        TArray<FFortLootTierRow> LootTierRows;
    };

    UWorld* World = GetWorld();
    const bool bSpawnAllLoot = FParse::Param(FCommandLine::Get(), L"SpawnAllLoot");
    UFortGameData* GameData = UFortAssetManager::Get().GetGameData();
    if (!TileManager || !GameData || !GameData->HasLootTierDataTables() || !TileLootData || bSpawnAllLoot || !World || WorldManagerState != EFortWorldManagerState::GetWMS_CreatingNewWorld())
    {
        return;
    }
    // Save the World's tile quotas only. Battle Royale's chests and ammo boxes spawn by the map info's percents
    // (AFortGameModeAthena::ApplyContainerSpawnPercents). On 10.10 Tiered_Chest_Athena is quota-bound (class default
    // MaximumQuotaLevelBound Level6), and this pass excluded 750 of the map's 777 chests: the container's
    // OnExcludedFromQuota (CL-7955722 slot 0x151, 0x13CA920) calls HideContainer (0x13C7D40), which for a chest takes
    // its SetSearched (0x13D0EA0) branch, so they stood opened and empty from the start (#775).
    if (AFortGameModeAthena::GetCurrent(this))
    {
        return;
    }

    const uint8_t UnlimitedQuota = ELootQuotaLevel::GetUnlimited();
    const uint8_t NumQuotaLevels = ELootQuotaLevel::GetNumLevels();
    TArray<TArray<FQuotaBuilding>> Buildings;
    Buildings.AddDefaulted(NumQuotaLevels);
    TStructArray<FFortLevelStreamingInfo>& Levels = StreamedLevels;
    int32_t NumLoadedLevels = 0;
    for (const int32_t LevelIndex : LevelIndices)
    {
        if (LevelIndex < 0 || LevelIndex >= Levels.Num())
        {
            continue;
        }
        ULevelStreaming* LevelStreaming = World->GetLevelStreamingForPackageName(Levels[LevelIndex].PackageName);
        ULevel* Level = LevelStreaming ? static_cast<ULevel*>(LevelStreaming->LoadedLevel) : LevelIndex == 0 ? static_cast<ULevel*>(World->PersistentLevel) : nullptr;
        if (!Level)
        {
            continue;
        }
        ++NumLoadedLevels;
        for (AActor* Actor : Level->GetActors())
        {
            ABuildingSMActor* Building = Actor ? Cast<ABuildingSMActor>(reinterpret_cast<UObject*>(Actor)) : nullptr;
            if (!Building)
            {
                continue;
            }
            uint8_t QuotaLevel = Building->GetMaximumQuotaLevelBound();
            if (QuotaLevel != UnlimitedQuota && QuotaLevel <= NumQuotaLevels)
            {
                Buildings[QuotaLevel == NumQuotaLevels ? NumQuotaLevels - 1 : QuotaLevel].Add({ Building, {} });
            }
        }
    }

    const int32_t WorldLevel = GetWorldLevel();
    FFortBuildingRandomList* RandomList = GetLootRandomList();
    int32_t NumQuotaBuildings = 0;
    for (const TArray<FQuotaBuilding>& LevelBuildings : Buildings)
    {
        NumQuotaBuildings += LevelBuildings.Num();
    }
    int32_t NumChosen = 0;
    int32_t NumHidden = 0;
    int32_t NumKept = 0;
    for (int32_t QuotaLevel = NumQuotaLevels - 1; QuotaLevel >= 1; --QuotaLevel)
    {
        TArray<FQuotaBuilding>& Candidates = Buildings[QuotaLevel];
        int32_t& LootDrops = TileLootData->GetLootDrops(static_cast<uint8_t>(QuotaLevel));
        // Core's: counts for the per-level line below.
        const int32_t LevelDrops = LootDrops;
        const int32_t LevelCandidates = Candidates.Num();
        int32_t LevelChosen = 0;
        int32_t LevelMoved = 0;
        int32_t LevelHidden = 0;
        int32_t LevelKept = 0;
        while (LootDrops > 0 && Candidates.Num() > 0)
        {
            const float Roll = RandomList ? RandomList->Next() : 0.0f;
            const int32_t Index = static_cast<int32_t>((static_cast<float>(Candidates.Num()) - 0.0000099999997f) * Roll);
            FQuotaBuilding& Candidate = Candidates[Index];
            ABuildingSMActor* Building = Candidate.Building;
            if (Candidate.LootTierRows.Num() == 0)
            {
                float TotalWeight = 0.0f;
                UFortLootTier::GetLootTierRows(Candidate.LootTierRows, TotalWeight, Building->GetQuotaLootTierGroup(), WorldLevel, -1, Building->StaticGameplayTags, NumQuotaLevels);
            }

            FName LootTierKey;
            int32_t LootTier = 0;
            if (Candidate.LootTierRows.Num() == 0)
            {
                ++LevelHidden;
                Building->OnQuotaNotChosen();
            }
            else if (UFortLootTier::PickLootTierForQuotaLevel(LootTierKey, LootTier, Candidate.LootTierRows, static_cast<uint8_t>(QuotaLevel), nullptr))
            {
                --LootDrops;
                ++LevelChosen;
                Building->SetChosenQuotaInfo(LootTierKey, LootTier);
            }
            else if (Building->CanSpawnAtLowerQuotaLevels())
            {
                uint8_t LowerQuotaLevel = 0;
                for (const FFortLootTierRow& Row : Candidate.LootTierRows)
                {
                    const uint8_t RowQuotaLevel = Row.LootTierData->QuotaLevel;
                    if (RowQuotaLevel > LowerQuotaLevel && RowQuotaLevel < QuotaLevel)
                    {
                        LowerQuotaLevel = RowQuotaLevel;
                    }
                }
                if (LowerQuotaLevel)
                {
                    ++LevelMoved;
                    Buildings[LowerQuotaLevel].Add({ Building, Candidate.LootTierRows });
                }
                else
                {
                    ++LevelKept;
                }
            }
            else
            {
                ++LevelHidden;
                Building->OnQuotaNotChosen();
            }

            Candidates.RemoveAtSwap(Index);
        }

        if (Candidates.Num() == 0 && LootDrops > 0)
        {
            UE_LOG(LogFortLootQuota, Log, TEXT("Attempted to give a tile more loot drops than it has valid locations for. Check quota max."));
        }
        for (FQuotaBuilding& Remaining : Candidates)
        {
            if (!Remaining.Building->CanSpawnAtLowerQuotaLevels())
            {
                ++LevelHidden;
                Remaining.Building->OnQuotaNotChosen();
            }
            else if (QuotaLevel - 1 > 0)
            {
                ++LevelMoved;
                Buildings[QuotaLevel - 1].Add(Remaining);
            }
            else
            {
                ++LevelKept;
            }
        }

        // Core's: one line per quota level that had drops or candidates. A candidate counts at every level it reaches
        // (its own bound, then each level it is moved down to); "kept" ones are left as placed (no quota tier set,
        // not hidden), only "hidden" ones go through OnQuotaNotChosen (12.60 containers: HideContainer). On a zone built
        // without tiles (bConstructTileWorld clear) the drops are the zone's: Epic's HandleWorldQueryComplete scales each
        // level's quota by NumNonAutoconstructedTiles (12.60 0x7FF61792E0F0: clamp(N * Quota, N * Min, N * Max), the
        // fraction rolled; N is the class default 4, ctor 0x7FF61791C920, on Zone_Temperate_Suburban).
        if (LevelDrops > 0 || LevelCandidates > 0)
        {
            UE_LOG(LogFortLootQuota, Log, TEXT("Tile loot quota Level%d: %d drops, %d candidates; %d chosen, %d moved to a lower level, %d hidden, %d kept as placed, %d drops unfilled"),
                QuotaLevel, LevelDrops, LevelCandidates, LevelChosen, LevelMoved, LevelHidden, LevelKept, LootDrops);
        }
        NumChosen += LevelChosen;
        NumHidden += LevelHidden;
        NumKept += LevelKept;
    }
    // Core's: a line per tile (one for the whole zone on a zone built without tiles: Epic's GetTileRecord then hands
    // tile 0 the zone's LootData with every streamed level), so a server log shows what the quota pass did.
    UE_LOG(LogFortLootQuota, Log, TEXT("Tile loot: %d of %d quota-bound buildings chosen, %d hidden, %d kept as placed (world level %d, %d of %d levels loaded)"),
        NumChosen, NumQuotaBuildings, NumHidden, NumKept, WorldLevel, NumLoadedLevels, LevelIndices.Num());
#endif
}

ptrdiff_t AFortWorldManager::ZoneFinishedOffset()
{
    return Member_bZoneFinished.GetOffsetChecked();
}

ptrdiff_t AFortWorldManager::ZoneCompletedOffset()
{
    return Member_bZoneCompleted.GetOffsetChecked();
}

int32_t AFortWorldManager::GetOrAllocatePlayerID(const FString& UniqueId, const FString& DisplayName)
{
#if WITH_SERVER_CODE
    UFortWorldRecord* WorldRecord = CurrentWorldRecord;
    if (!WorldRecord || UniqueId.IsEmpty())
    {
        return -1;
    }

    TStructArray<FFortPlayerRecord>& SavedPlayers = WorldRecord->SavedPlayers;
    for (int32_t Index = 0; Index < SavedPlayers.Num(); ++Index)
    {
        FString& SavedUniqueId = SavedPlayers[Index].UniqueId;
        if (_wcsicmp(*SavedUniqueId, *UniqueId) == 0)
        {
            return Index;
        }
    }

    FFortPlayerRecord& PlayerRecord = SavedPlayers.AddDefaulted();
    PlayerRecord.UniqueId = UniqueId;
    PlayerRecord.DisplayName = DisplayName;
    PlayerRecord.bPlayerIsNew = true;
    return SavedPlayers.Num() - 1;
#else
    return -1;
#endif
}

static bool GetPlayerQuickBarRecords(AFortWorldManager* WorldManager, AFortPlayerController* PlayerController, FQuickBar*& OutPrimary, FQuickBar*& OutSecondary)
{
#if WITH_SERVER_CODE
    UFortRegisteredPlayerInfo* PlayerInfo = PlayerController ? static_cast<UFortRegisteredPlayerInfo*>(PlayerController->MyPlayerInfo) : nullptr;
    if (UFortMcpProfileWorld* WorldProfile = PlayerInfo ? static_cast<UFortMcpProfileWorld*>(PlayerInfo->WorldProfile) : nullptr)
    {
        FFortWorldPlayerLoadout& Loadout = WorldProfile->CachedPlayerLoadout;
        OutPrimary = &static_cast<FQuickBar&>(Loadout.PrimaryQuickBarRecord);
        OutSecondary = &static_cast<FQuickBar&>(Loadout.SecondaryQuickBarRecord);
        return true;
    }

    // 7.40 (CL-5046157)'s player record has no quickbar records.
    AFortPlayerState* PlayerState = PlayerController && FFortPlayerRecord::HasQuickBarRecords() ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState))) : nullptr;
    UFortWorldRecord* WorldRecord = WorldManager->CurrentWorldRecord;
    const int32_t WorldPlayerId = PlayerState ? static_cast<int32_t>(PlayerState->WorldPlayerId) : -1;
    if (!WorldRecord || WorldPlayerId < 0)
    {
        return false;
    }

    TStructArray<FFortPlayerRecord>& SavedPlayers = WorldRecord->SavedPlayers;
    if (WorldPlayerId >= SavedPlayers.Num())
    {
        return false;
    }

    FFortPlayerRecord& PlayerRecord = SavedPlayers[WorldPlayerId];
    OutPrimary = &static_cast<FQuickBar&>(PlayerRecord.PrimaryQuickBarRecord);
    OutSecondary = &static_cast<FQuickBar&>(PlayerRecord.SecondaryQuickBarRecord);
    return true;
#else
    return false;
#endif
}

bool AFortWorldManager::UpdatePlayerQuickBarRecords(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    FQuickBar* PrimaryRecord = nullptr;
    FQuickBar* SecondaryRecord = nullptr;
    UScriptStruct* QuickBarStruct = FQuickBar::StaticStruct();
    // 7.40 (CL-5046157): the client's own quickbars, as it last sent them (ServerUpdateQuickBarRecordsCache).
    if (!AFortPlayerController::HasQuickBars())
    {
        FQuickBar* CachedPrimary = nullptr;
        FQuickBar* CachedSecondary = nullptr;
        if (!PlayerController || !PlayerController->GetQuickBarRecordsCache(CachedPrimary, CachedSecondary) || !GetPlayerQuickBarRecords(this, PlayerController, PrimaryRecord, SecondaryRecord))
        {
            return false;
        }
        QuickBarStruct->CopyScriptStruct(PrimaryRecord, CachedPrimary);
        QuickBarStruct->CopyScriptStruct(SecondaryRecord, CachedSecondary);
        return true;
    }

    AFortQuickBars* QuickBars = PlayerController ? static_cast<AFortQuickBars*>(PlayerController->QuickBars) : nullptr;
    if (!QuickBars || !GetPlayerQuickBarRecords(this, PlayerController, PrimaryRecord, SecondaryRecord))
    {
        return false;
    }

    QuickBarStruct->CopyScriptStruct(PrimaryRecord, &QuickBars->GetQuickBar(EFortQuickBars::GetPrimary()));
    QuickBarStruct->CopyScriptStruct(SecondaryRecord, &QuickBars->GetQuickBar(EFortQuickBars::GetSecondary()));
#endif
    return true;
}

static bool CachePlayerQuickBarRecords(AFortWorldManager* WorldManager, AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    // 7.40 (CL-5046157) builds the quickbars on the client (ClientQuickBars), and only once it has been handed the saved
    // layout: AFortPlayerController's quickbar setup (0x1431460, the controller classes Save the World plays) waits on
    // bHasReceivedQuickBarRecords (+0x1445), which only ClientUpdateQuickBarRecordsCache_Implementation (0x13F4D20)
    // sets. The server's call is stripped (the exe has no caller of the RPC). Core's: the player's saved layout (their
    // world profile's loadout, theater0's player_loadout, as up to 7.30) or, without one, empty records go into the
    // controller's CachedPrimary/SecondaryQuickBarRecord here, at login; AFortPlayerController::Possess sends them, as the
    // controller has no connection yet during Login (UWorld::SpawnPlayActor 0x2959210 calls SetPlayer after it, #533).
    FQuickBar* CachedPrimaryRecord = nullptr;
    FQuickBar* CachedSecondaryRecord = nullptr;
    if (!PlayerController || !PlayerController->GetQuickBarRecordsCache(CachedPrimaryRecord, CachedSecondaryRecord))
    {
        return false;
    }
    FQuickBar& CachedPrimary = *CachedPrimaryRecord;
    FQuickBar& CachedSecondary = *CachedSecondaryRecord;
    FQuickBar* PrimaryRecord = nullptr;
    FQuickBar* SecondaryRecord = nullptr;
    const bool bSaved = GetPlayerQuickBarRecords(WorldManager, PlayerController, PrimaryRecord, SecondaryRecord);
    if (bSaved)
    {
        UScriptStruct* QuickBarStruct = FQuickBar::StaticStruct();
        QuickBarStruct->CopyScriptStruct(&CachedPrimary, PrimaryRecord);
        QuickBarStruct->CopyScriptStruct(&CachedSecondary, SecondaryRecord);
    }
    UE_LOG(LogFortWorld, Log, TEXT("RestorePlayerQuickBars: %s gets its quickbar layout (%s, %d and %d slots)"), *GetNameSafe(PlayerController),
        bSaved ? TEXT("saved") : TEXT("none saved"), CachedPrimary.Slots.Num(), CachedSecondary.Slots.Num());
    return true;
#else
    return false;
#endif
}

bool AFortWorldManager::RestorePlayerQuickBars(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    if (!AFortPlayerController::HasQuickBars())
    {
        return CachePlayerQuickBarRecords(this, PlayerController);
    }

    AFortQuickBars* QuickBars = PlayerController ? static_cast<AFortQuickBars*>(PlayerController->QuickBars) : nullptr;
    AFortInventory* Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    FQuickBar* Records[2] = {};
    if (!QuickBars || !Inventory || !GetPlayerQuickBarRecords(this, PlayerController, Records[0], Records[1]))
    {
        return false;
    }

    struct FSlottedItem
    {
        EFortQuickBars QuickBar;
        int32_t Slot;
        FGuid Item;
    };
    TArray<FSlottedItem> SlottedItems;
    for (EFortQuickBars Bar : { EFortQuickBars::GetPrimary(), EFortQuickBars::GetSecondary() })
    {
        TStructArray<FQuickBarSlot>& Slots = Records[static_cast<int32_t>(Bar)]->Slots;
        for (int32_t SlotIndex = 0; SlotIndex < Slots.Num(); ++SlotIndex)
        {
            const TArray<FGuid>& Items = Slots[SlotIndex].Items;
            for (int32_t Index = 0; Index < Items.Num(); ++Index)
            {
                SlottedItems.Add({ Bar, SlotIndex, Items[Index] });
            }
        }
    }

    for (const FSlottedItem& Slotted : SlottedItems)
    {
        UFortWorldItem* Item = Slotted.Slot < QuickBars->GetQuickBar(Slotted.QuickBar).Slots.Num() && !QuickBars->ContainsItem(Slotted.Item) ? Inventory->FindWorldItem(Slotted.Item) : nullptr;
        FFortItemEntry* ItemEntry = Item ? &static_cast<FFortItemEntry&>(Item->ItemEntry) : nullptr;
        UFortItemDefinition* ItemDefinition = ItemEntry ? static_cast<UFortItemDefinition*>(ItemEntry->ItemDefinition) : nullptr;
        if (ItemDefinition && QuickBars->GetSlotData(Slotted.QuickBar, Slotted.Slot).AcceptedItemTypes.Contains(ItemDefinition->ItemType))
        {
            QuickBars->ServerAddItemInternal(Slotted.Item, Slotted.QuickBar, Slotted.Slot);
        }
    }
    return true;
#else
    return false;
#endif
}

// 4.0 added item caches (UFortItemCacheItemDefinition, a Mini-Boss's drop) and the world manager's
// UnsavedPlayerEarnedItemCaches (TArray<FFortPlayerEarnedItemCaches>, 4.0 +0x9E0): the caches each player picked up,
// which EndPrimaryMission sends as EarnedItemCaches for the MCP to give. The client exe strips everything that touched
// them: UFortItemCacheItemDefinition::StaticClass (4.0 0x1192F80) and FFortPlayerEarnedItemCaches' struct (0x1284110)
// are only called by their own registration, and Core sends EndPrimaryMission itself (Finder::ResolveZoneEndLive).
// The client's own half is there: UFortMcpContext::GetPendingItemCacheRewards (0xDFEC00) lists the campaign profile's
// card packs with pack_source "ItemCache", and ClaimItemCacheReward (0xDED0E0) opens one with OpenCardPack.
bool AFortWorldManager::HasEarnedItemCaches()
{
    return UFortItemCacheItemDefinition::StaticClass() && FFortPlayerEarnedItemCaches::StaticStruct() && Member_UnsavedPlayerEarnedItemCaches.IsAvailable();
}

// The player's entry in UnsavedPlayerEarnedItemCaches, by their net id; -1 when they have none.
static int32_t FindEarnedItemCaches(TStructArray<FFortPlayerEarnedItemCaches>& EarnedItemCaches, const FUniqueNetIdRepl& PlayerID)
{
    if (!PlayerID.IsValid())
    {
        return -1;
    }
    const FString PlayerIdString = PlayerID.ToString();
    for (int32_t Index = 0; Index < EarnedItemCaches.Num(); ++Index)
    {
        const FUniqueNetIdRepl& EntryId = EarnedItemCaches[Index].PlayerID;
        if (EntryId.IsValid() && EntryId.ToString().Equals(PlayerIdString))
        {
            return Index;
        }
    }
    return -1;
}

static FUniqueNetIdRepl* PlayerIdOf(AFortPlayerController* PlayerController)
{
    APlayerState* PlayerState = PlayerController ? static_cast<APlayerState*>(PlayerController->PlayerState) : nullptr;
    return PlayerState ? &static_cast<FUniqueNetIdRepl&>(PlayerState->UniqueId) : nullptr;
}

bool AFortWorldManager::AddEarnedItemCache(AFortPlayerController* PlayerController, UFortItemCacheItemDefinition* ItemCache)
{
#if WITH_SERVER_CODE
    FUniqueNetIdRepl* PlayerID = PlayerIdOf(PlayerController);
    if (!ItemCache || !HasEarnedItemCaches() || !PlayerID || !PlayerID->IsValid())
    {
        return false;
    }

    TStructArray<FFortPlayerEarnedItemCaches>& EarnedItemCaches = UnsavedPlayerEarnedItemCaches;
    int32_t Index = FindEarnedItemCaches(EarnedItemCaches, *PlayerID);
    if (Index < 0)
    {
        FFortPlayerEarnedItemCaches& Entry = EarnedItemCaches.AddDefaulted();
        FUniqueNetIdRepl::StaticStruct()->CopyScriptStruct(&static_cast<FUniqueNetIdRepl&>(Entry.PlayerID), PlayerID);
        Index = EarnedItemCaches.Num() - 1;
    }
    TArray<UFortItemCacheItemDefinition*>& PlayerCaches = EarnedItemCaches[Index].EarnedItemCaches;
    PlayerCaches.Add(ItemCache);
    UE_LOG(LogFort, Log, TEXT("Item cache: %s earned %s (%d this mission)"), *PlayerController->GetName(), *ItemCache->GetName(), PlayerCaches.Num());
    return true;
#else
    return false;
#endif
}

void AFortWorldManager::TakeEarnedItemCaches(AFortPlayerController* PlayerController, TArray<FString>& OutEarnedItemCaches)
{
#if WITH_SERVER_CODE
    FUniqueNetIdRepl* PlayerID = PlayerIdOf(PlayerController);
    if (!HasEarnedItemCaches() || !PlayerID)
    {
        return;
    }

    TStructArray<FFortPlayerEarnedItemCaches>& EarnedItemCaches = UnsavedPlayerEarnedItemCaches;
    const int32_t Index = FindEarnedItemCaches(EarnedItemCaches, *PlayerID);
    if (Index < 0)
    {
        return;
    }
    // EndPrimaryMission names each cache by its template id, as EarnedBadgeData does a badge (GetPersistentName).
    for (UFortItemCacheItemDefinition* ItemCache : static_cast<TArray<UFortItemCacheItemDefinition*>&>(EarnedItemCaches[Index].EarnedItemCaches))
    {
        if (ItemCache)
        {
            OutEarnedItemCaches.Add(ItemCache->GetPersistentName());
        }
    }
    EarnedItemCaches.RemoveAt(Index);
#endif
}

void AFortWorldManager::Hook()
{
    // OnWorldRecordQueryComplete (12.61 +0x1F88920) isn't detoured: the lobby release runs from the game's own delegates
    // on every build (1.7.2, 7.40, 10.40, 11.31, 12.00, 12.61, 21.40). Its success broadcast reaches
    // AFortGameMode::OnInitWorldRecordComplete (21.40 0x149E2E230), which hands the zone details to GameState->
    // LobbyGameState (AFortLobbyBeaconState::SetZoneInstanceDetails 0x14A6525A0); that sets bWorldRecordLoaded and
    // broadcasts WorldRecordLoadedChanged, which AFortLobbyBeaconHost::SetupLobbyState (0x14A6533D0) binds to the host's
    // OnWorldRecordLoadedChanged (0x14A63E070: host bit, then EvaluatePermissionToProceedToLobby).
    // Detours on intact functions, each kept for want of a trigger of the game's own (Area FQ, 12.61 CL-13498980 RVAs):
    // - ServerTickLoadingOrCreatingWorld (+0x1F86DC0): the mission-record block Epic has inline under
    //   !bHasCreatedMissions is compiled out, leaving only the flag set; Core's pre-call puts that block back.
    // - AFortPlayerController::OnHasFinishedLoading, the NewPlayer event sender (+0x2389B50; Area FT): 21.40 sends
    //   NewPlayerHasBegunPlay / PlayerReconnected and counts the player in only from AFortGameModeZone::AddKnownPlayer
    //   (0x149E0AEA0), stripped whole from the client builds, and its caller is compiled out even of 21.40's exe (no
    //   code reference); the player state's SetHasFinishedLoading only sets a bit, with no delegate to bind. So Core's
    //   AddKnownPlayer runs from here, the moment client and server have both loaded. The quest-driven missions'
    //   loader (Core's LoadQuestDrivenMissionsForPlayer) has no symbol in 21.40 under the world manager, mission
    //   manager, game mode, controller or quest manager; the only player-quest mission check left
    //   (UFortSharedMissionLists::DoesMissionMatchPlayerCriteria) is the frontend's (AFortTheaterMapViewer
    //   GetMissionQuestValidity), so it runs before NewPlayer, where its missions see the player.
    Hooks::Detour(L"AFortWorldManager::ServerTickLoadingOrCreatingWorld", reinterpret_cast<void*>(Natives::AFortWorldManager_ServerTickLoadingOrCreatingWorld), &ServerTickLoadingOrCreatingWorldHK, &ServerTickLoadingOrCreatingWorldOG);

    if (const uintptr_t NewPlayerEventSender = FindNewPlayerEventSender())
    {
        Hooks::Detour(L"AFortPlayerController NewPlayer mission event", reinterpret_cast<void*>(NewPlayerEventSender), &SendNewPlayerEventHK, &SendNewPlayerEventOG);
    }
    else
    {
        Log::Error(L"Finder: AFortPlayerController NewPlayer mission event sender not found");
    }
}

void AFortWorldManager::HookCallSites()
{
    // On the game thread: Hook runs before the engine's WinMain on unpacked builds (1.1-1.9), where StaticFindObject's
    // hash table lock isn't made yet (#311).
    if (HasEarnedItemCaches())
    {
        UE_LOG(LogFort, Log, TEXT("Item caches: picked-up caches are kept in UnsavedPlayerEarnedItemCaches (+0x%X) for EndPrimaryMission's EarnedItemCaches"), Member_UnsavedPlayerEarnedItemCaches.GetOffsetChecked());
    }

    // 7.40 (CL-5046157) keeps the quickbars on the client only (AFortQuickBars is an AFortClientOnlyActor): the server's
    // change handler is gone, and the player record no longer holds quickbars.
    if (!AFortPlayerController::HasQuickBars())
    {
        UE_LOG(LogFort, Log, TEXT("Finder: no server quickbars in this build, so no AFortQuickBars change handler to redirect"));
    }
    else if (uint8_t* Call = Finder::QuickBarChangedWorldManagerCall())
    {
        Hooks::RedirectCall(L"AFortQuickBars quickbar changed -> AFortWorldManager::UpdatePlayerQuickBarRecords", Call, reinterpret_cast<void*>(&UpdatePlayerQuickBarRecordsCall));
    }

    Finder::FConditionalFoundationQuotaSites QuotaSites;
    // 10.10 (CL-7955722) reads the quota from UGameDataSTW.
    const ptrdiff_t QuotaOffset = UGameDataSTW::HasConditionalFoundationQuota() ? UGameDataSTW::ConditionalFoundationQuotaOffset() : UFortGameData::ConditionalFoundationQuotaOffset();
    // The mask is only set once the offset resolves.
    const ptrdiff_t ConditionalOffset = Finder::HasColdPieces() ? ABuildingFoundation::ConditionalFoundationOffset() : -1;
    const bool bFoundationQuota = Finder::ResolveConditionalFoundationQuotaLive(QuotaOffset, QuotaSites, ConditionalOffset, ConditionalOffset > 0 ? ABuildingFoundation::ConditionalFoundationMask() : 0);
    if (bFoundationQuota && QuotaSites.StreamInFoundation)
    {
        Natives::AFortWorldManager_ConditionalFoundationQuota = reinterpret_cast<decltype(Natives::AFortWorldManager_ConditionalFoundationQuota)>(QuotaSites.Quota);
        Natives::AFortWorldManager_ConditionalFoundationTierIndex = QuotaSites.TierIndexOffset;
        Natives::ABuildingFoundation_StreamInConditionalFoundation = reinterpret_cast<decltype(Natives::ABuildingFoundation_StreamInConditionalFoundation)>(QuotaSites.StreamInFoundation);
        Natives::AFortWorldManager_ConditionalFoundationRandomList = QuotaSites.RandomListOffset;
        Hooks::RedirectCall(L"AFortWorldManager conditional foundation quota pass", QuotaSites.QuotaCall, reinterpret_cast<void*>(&ConditionalFoundationQuotaCall));
    }
    else if (bFoundationQuota)
    {
        Natives::AFortWorldManager_ConditionalFoundationRequestSize = QuotaSites.RequestSize;
        Natives::AFortWorldManager_ConditionalFoundationRequestClasses = QuotaSites.RequestClassesOffset;
        Natives::AFortWorldManager_ConditionalFoundationRequestsArray = QuotaSites.RequestsArrayOffset;
        Natives::AFortWorldManager_ConditionalFoundationQuota = reinterpret_cast<decltype(Natives::AFortWorldManager_ConditionalFoundationQuota)>(QuotaSites.Quota);
        Natives::AFortWorldManager_ConditionalFoundationTierIndex = QuotaSites.TierIndexOffset;
        Hooks::RedirectCall(L"AFortWorldManager conditional foundation quota context", QuotaSites.ContextCall, reinterpret_cast<void*>(&ConditionalFoundationContextCall));
        Hooks::RedirectCall(L"AFortWorldManager conditional foundation quota selection", QuotaSites.SelectCall, reinterpret_cast<void*>(&SelectConditionalFoundationsCall));
        if (QuotaSites.QuotaCall)
        {
            Hooks::RedirectCall(L"AFortWorldManager conditional foundation quota pass", QuotaSites.QuotaCall, reinterpret_cast<void*>(&ConditionalFoundationQuotaCall));
        }
    }

    HookWorldLoot();

    // 6.10 (CL-4480234) has no exploration actors: the world manager's ExplorationActorClass, NumExplorationActors,
    // distance range, required tags and SpawnedExplorationActors, the game mode's
    // bSpawnExplorationActorsAtWorldInitialization and the RespawnOutlanderFragments mission event are all gone from the
    // build, so there is no SpawnExplorationActors to give its placement finder back to.
    if (!Member_ExplorationActorDistanceRangeMin.IsAvailable() || !Member_ExplorationActorDistanceRangeMax.IsAvailable())
    {
        UE_LOG(LogFort, Log, TEXT("AFortWorldManager::SpawnExplorationActors: this build's world manager has no exploration actors"));
        return;
    }

    // The offsets resolve in their own statements: the arguments are evaluated right to left.
    const ptrdiff_t DistanceRangeMinOffset = Member_ExplorationActorDistanceRangeMin.GetOffsetChecked();
    const ptrdiff_t DistanceRangeMaxOffset = Member_ExplorationActorDistanceRangeMax.GetOffsetChecked();
    if (uint8_t* Call = Finder::ExplorationActorFinderCall(DistanceRangeMinOffset, DistanceRangeMaxOffset))
    {
        Hooks::RedirectCall(L"AFortWorldManager::SpawnExplorationActors placement finder", Call, reinterpret_cast<void*>(&SpawnExplorationActorsCall));
    }
}

static int32_t (*GetWorldLevelNative)(AFortWorldManager* This) = nullptr;
static FString* (*SetTileMapNameNative)(FString* RecordMapName, const FString* PickedMapName) = nullptr;

// 16.00: the map pick knows the tile's loot category, its caller the tile's record. Its groups begin with the map's name.
static struct FPendingTileLoot
{
    ptrdiff_t CategoryOffset = -1;
    ptrdiff_t RecordMapNameOffset = -1;
    FString MapName;
    FName QuotaCategory;
    int32_t WorldLevel = 0;
    bool bPicked = false;
} PendingTileLoot;

void AFortWorldManager::HookWorldLoot()
{
    // The mask is only set once the offset resolves, and the arguments are evaluated right to left.
    const ptrdiff_t ConstructTileWorldOffset = Member_bConstructTileWorld.GetOffsetChecked();
    Finder::FWorldLootSites LootSites;
    if (!Finder::ResolveWorldLootLive(Member_DefaultLootQuotaCategory.GetOffsetChecked(), Member_LootData.GetOffsetChecked(), ConstructTileWorldOffset, Member_bConstructTileWorld.GetFieldMask(), LootSites))
    {
        return;
    }

    // 1.2: the quota fill the zone and tile setups call is the shared empty function.
    bool bTileQuotasFilled = true;
    if (LootSites.GetWorldLevel)
    {
        // 16.00: no fill is called any more, only GetWorldLevel for its last argument.
        GetWorldLevelNative = reinterpret_cast<decltype(GetWorldLevelNative)>(LootSites.GetWorldLevel);
        SetTileMapNameNative = reinterpret_cast<decltype(SetTileMapNameNative)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(LootSites.TileMapNameSetCall), 1, 5));
        PendingTileLoot.CategoryOffset = LootSites.TileGroupCategoryOffset;
        PendingTileLoot.RecordMapNameOffset = LootSites.TileMapNameOffset;
        Hooks::RedirectCall(L"FFortLootQuotaData::GetLootQuotasForCategory (zone)", LootSites.ZoneWorldLevelCall, reinterpret_cast<void*>(&ZoneLootWorldLevelCall));
        bTileQuotasFilled = Hooks::RedirectCall(L"FFortLootQuotaData::GetLootQuotasForCategory (tiles, the category)", LootSites.TileWorldLevelCall, reinterpret_cast<void*>(&TileLootWorldLevelCall))
            && Hooks::RedirectCall(L"FFortLootQuotaData::GetLootQuotasForCategory (tiles)", LootSites.TileMapNameSetCall, reinterpret_cast<void*>(&SetTileMapNameCall));
    }
    else if (Finder::IsStubFunction(LootSites.Quota))
    {
        Hooks::RedirectCall(L"FFortLootQuotaData::GetLootQuotasForCategory (zone)", LootSites.ZoneQuotaCall, reinterpret_cast<void*>(&GetLootQuotasForCategoryCall));
        bTileQuotasFilled = LootSites.TileQuotaCall && Hooks::RedirectCall(L"FFortLootQuotaData::GetLootQuotasForCategory (tiles)", LootSites.TileQuotaCall, reinterpret_cast<void*>(&GetLootQuotasForCategoryCall));
        if (!bTileQuotasFilled)
        {
            UE_LOG(LogFort, Error, TEXT("Finder: the tile loot quota call was not found; the tile loot distribution stays off"));
        }
    }

    // 1.2: the tick still fetches each new tile's loot record but no longer hands its quota-bound buildings their tiers.
    // Without the tiles' quotas every quota-bound building would be hidden, so it needs the tile fill too.
    if (!LootSites.bSpawnsTileLoot && bTileQuotasFilled && LootSites.TileRecordCall && ABuildingSMActor::ResolveLootQuota())
    {
        Hooks::RedirectCall(L"AFortWorldManager::SpawnTileLoot", LootSites.TileRecordCall, reinterpret_cast<void*>(&GetTileRecordCall));
    }
}

static void GetLootQuotasForCategoryCall(const FName* QuotaCategory, FFortTileLootData* OutLootData, int32_t WorldLevel)
{
    FFortLootQuotaData::GetLootQuotasForCategory(*QuotaCategory, *OutLootData, WorldLevel);
}

static int32_t ZoneLootWorldLevelCall(AFortWorldManager* This)
{
    const int32_t WorldLevel = GetWorldLevelNative(This);
#if WITH_SERVER_CODE
    FFortLootQuotaData::GetLootQuotasForCategory(This->DefaultLootQuotaCategory, This->LootData, WorldLevel);
#endif
    return WorldLevel;
}

static int32_t TileLootWorldLevelCall(AFortWorldManager* This)
{
    const int32_t WorldLevel = GetWorldLevelNative(This);
#if WITH_SERVER_CODE
    CONTEXT Registers;
    // The map pick's rdi is its array of groups, r14 the picked one's offset in it (16.00 0x4BF85E4).
    PendingTileLoot.bPicked = Hooks::CallerRegisters(_ReturnAddress(), Registers);
    if (PendingTileLoot.bPicked)
    {
        const uint8_t* const Group = *reinterpret_cast<const uint8_t* const*>(Registers.Rdi) + Registers.R14;
        const FName GroupCategory = *reinterpret_cast<const FName*>(Group + PendingTileLoot.CategoryOffset);
        PendingTileLoot.QuotaCategory = GroupCategory.IsNone() ? static_cast<FName>(This->DefaultLootQuotaCategory) : GroupCategory;
        PendingTileLoot.MapName = *reinterpret_cast<const FString*>(Group);
        PendingTileLoot.WorldLevel = WorldLevel;
    }
#endif
    return WorldLevel;
}

static FString* SetTileMapNameCall(FString* RecordMapName, const FString* PickedMapName)
{
#if WITH_SERVER_CODE
    // A map a tile is told to have comes here without a pick.
    if (PendingTileLoot.bPicked && *PickedMapName == PendingTileLoot.MapName)
    {
        FFortTileLootData* const TileLootData = reinterpret_cast<FFortTileLootData*>(reinterpret_cast<uint8_t*>(RecordMapName) - PendingTileLoot.RecordMapNameOffset);
        FFortLootQuotaData::GetLootQuotasForCategory(PendingTileLoot.QuotaCategory, *TileLootData, PendingTileLoot.WorldLevel);
    }
    PendingTileLoot.bPicked = false;
#endif
    return SetTileMapNameNative(RecordMapName, PickedMapName);
}

static FFortTileLootData* GetTileRecordCall(AFortWorldManager* This, void* TileInfo, int32_t TileIndex, TArray<int32_t>& OutLevelIndices)
{
    FFortTileLootData* TileLootData = static_cast<FFortTileLootData*>(Natives::AFortWorldManager_GetTileRecord(This, TileInfo, TileIndex, &OutLevelIndices));
    if (TileLootData)
    {
        This->SpawnTileLoot(TileLootData, OutLevelIndices);
    }
    return TileLootData;
}

static void ServerTickLoadingOrCreatingWorldHK(AFortWorldManager* This)
{
    This->ServerTickLoadingOrCreatingWorld();
}

static void SendNewPlayerEventHK(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    UWorld* World = PlayerController && PlayerController->Role == ROLE_Authority ? PlayerController->GetWorld() : nullptr;
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (AFortWorldManager* WorldManager = GameState ? static_cast<AFortWorldManager*>(GameState->WorldManager) : nullptr)
    {
        WorldManager->LoadQuestDrivenMissionsForPlayer(PlayerController);
    }
#endif
    SendNewPlayerEventOG(PlayerController);

#if WITH_SERVER_CODE
    // Save the World's AddKnownPlayer (NewPlayerHasBegunPlay, or PlayerReconnected for a player the zone already knows,
    // and the PlayerStartupController's count), stripped whole with its caller. Battle Royale and Creative have no
    // NewPlayerHasBegunPlay mission. The OG sends nothing for a player state that isn't a FortPlayerState.
    AGameModeBase* GameMode = World ? World->GetAuthGameMode() : nullptr;
    AFortGameModeZone* ZoneGameMode = GameMode ? Cast<AFortGameModeZone>(reinterpret_cast<UObject*>(GameMode)) : nullptr;
    APlayerState* PlayerState = ZoneGameMode && !Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(GameMode)) ? static_cast<APlayerState*>(PlayerController->PlayerState) : nullptr;
    if (PlayerState && Cast<AFortPlayerState>(reinterpret_cast<UObject*>(PlayerState)))
    {
        const FUniqueNetIdRepl& UniqueId = PlayerState->UniqueId;
        ZoneGameMode->AddKnownPlayer(UniqueId, PlayerController);
    }
#endif
}

static bool UpdatePlayerQuickBarRecordsCall(AFortWorldManager* This, AFortPlayerController* PlayerController)
{
    return This->UpdatePlayerQuickBarRecords(PlayerController);
}

int32_t AFortWorldManager::GetConditionalFoundationTierIndex() const
{
    const ptrdiff_t Offset = Natives::AFortWorldManager_ConditionalFoundationTierIndex;
    return Offset > 0 ? *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(this) + Offset) : -1;
}

static void ConditionalFoundationQuotaCall(AFortWorldManager* This)
{
#if WITH_SERVER_CODE
    static const AFortWorldManager* LastWorldManager = nullptr;
    static uint8_t LastState = 0xFF;
    static int32_t LastTier = -2;
    const uint8_t State = This ? static_cast<uint8_t>(This->WorldManagerState) : 0xFF;
    const int32_t Tier = This ? This->GetConditionalFoundationTierIndex() : -1;
    if (This && (This != LastWorldManager || State != LastState || Tier != LastTier))
    {
        LastWorldManager = This;
        LastState = State;
        LastTier = Tier;
        UFortAssetManager& AssetManager = UFortAssetManager::Get();
        const FScriptArray* Tiers = nullptr;
        if (UGameDataSTW* GameDataSTW = AssetManager.GetGameDataSTW())
        {
            Tiers = reinterpret_cast<const FScriptArray*>(reinterpret_cast<const uint8_t*>(GameDataSTW) + UGameDataSTW::ConditionalFoundationQuotaOffset());
        }
        else if (UFortGameData* GameData = AssetManager.GetGameData())
        {
            Tiers = reinterpret_cast<const FScriptArray*>(reinterpret_cast<const uint8_t*>(GameData) + UFortGameData::ConditionalFoundationQuotaOffset());
        }
        const EFortWorldManagerState WorldState = This->WorldManagerState;
        UE_LOG(LogFortWorld, Log, TEXT("Conditional foundation quota pass: %s, tier %d of %d"), *WorldState.ToString(), Tier, Tiers ? Tiers->Num() : -1);
    }
    // The pass counts the tier up, so its foundations come first.
    if (This && Natives::ABuildingFoundation_StreamInConditionalFoundation)
    {
        This->ChooseConditionalFoundations();
    }
#endif
    Natives::AFortWorldManager_ConditionalFoundationQuota(This);
}

static AFortWorldManager* ConditionalFoundationContextCall(AFortWorldManager* This)
{
#if WITH_SERVER_CODE
    UE_LOG(LogFortWorld, Log, TEXT("Conditional foundation quota: tier %d context"), This ? This->GetConditionalFoundationTierIndex() : -1);
    return This;
#else
    return nullptr;
#endif
}

static bool SelectConditionalFoundationsCall(AFortWorldManager* This, const void* Query, TArray<AActor*>& OutSelected, void*, void* RandomStream, float, bool)
{
    const ptrdiff_t RequestsOffset = Natives::AFortWorldManager_ConditionalFoundationRequestsArray;
    return This && Query && RequestsOffset >= 0 && SelectConditionalFoundations(This, *reinterpret_cast<const FScriptArray*>(static_cast<const uint8_t*>(Query) + RequestsOffset), OutSelected, RandomStream);
}

#if WITH_SERVER_CODE
// Adds a random actor of Classes that isn't in OutSelected yet; false without one.
static bool SelectConditionalFoundation(UWorld* World, const TArray<UClass*>& Classes, TArray<AActor*>& OutSelected, void* RandomStream)
{
    TArray<AActor*> Candidates;
    for (TObjectIterator<AActor> It; It; ++It)
    {
        AActor* Actor = *It;
        if (Actor->GetWorld() == World && !OutSelected.Contains(Actor) && Classes.ContainsByPredicate([Actor](UClass* Class) { return Class && Actor->IsA(Class); }))
        {
            Candidates.Add(Actor);
        }
    }
    if (Candidates.Num() == 0)
    {
        return false;
    }

    const int32_t NumCandidates = Candidates.Num();
    AActor* Selected = Candidates[FMath::Min(static_cast<int32_t>(RandomStreamFraction(RandomStream) * NumCandidates), NumCandidates - 1)];
    OutSelected.Add(Selected);
    UE_LOG(LogFortWorld, Log, TEXT("Conditional foundation quota selects %s (%d candidates)"), *Selected->GetName(), NumCandidates);
    return true;
}
#endif

// 15.21's pass (0x281C160), which 16.00 only has the class load and the tier count of: MinFoundations to MaxFoundations by the random
// list, each chosen one streamed in and kept in ChosenBuildingFoundations.
void AFortWorldManager::ChooseConditionalFoundations()
{
#if WITH_SERVER_CODE
    UGameDataSTW* const GameDataSTW = UFortAssetManager::Get().GetGameDataSTW();
    UWorld* const World = GetWorld();
    const int32_t Tier = GetConditionalFoundationTierIndex();
    if (!GameDataSTW || !World || WorldManagerState != EFortWorldManagerState::GetWMS_CreatingNewWorld() || Tier < 0)
    {
        return;
    }
    const TStructArray<FConditionalFoundationQuotaTier>& Tiers = GameDataSTW->ConditionalFoundationQuota.Tiers;
    if (Tier >= Tiers.Num())
    {
        return;
    }
    const FConditionalFoundationQuotaTier& Quota = Tiers[Tier];
    const TArray<TAssetSubclassOf<ABuildingFoundation>>& SoftClasses = Quota.FoundationClasses;
    TArray<UClass*> Classes;
    for (int32_t Index = 0; Index < SoftClasses.Num(); ++Index)
    {
        if (UClass* const FoundationClass = SoftElementAt(SoftClasses, Index).LoadSynchronous())
        {
            Classes.Add(FoundationClass);
        }
    }
    if (Classes.Num() == 0)
    {
        return;
    }

    void* const RandomList = reinterpret_cast<uint8_t*>(this) + Natives::AFortWorldManager_ConditionalFoundationRandomList;
    const int32_t Range = Quota.MaxFoundations - Quota.MinFoundations + 1;
    const int32_t NumWanted = Quota.MinFoundations + (Range > 0 ? static_cast<int32_t>((Range - 0.00001f) * RandomStreamFraction(RandomList)) : 0);
    TArray<AActor*> Selected;
    while (Selected.Num() < NumWanted && SelectConditionalFoundation(World, Classes, Selected, RandomList))
    {
    }
    UE_LOG(LogFortWorld, Log, TEXT("Conditional foundation quota: %d of %d foundations for tier %d"), Selected.Num(), NumWanted, Tier);
    for (AActor* const Actor : Selected)
    {
        ABuildingFoundation* const Foundation = Cast<ABuildingFoundation>(reinterpret_cast<UObject*>(Actor));
        if (!Foundation)
        {
            continue;
        }
        Natives::ABuildingFoundation_StreamInConditionalFoundation(Foundation, RandomList);
        FlushNetDormancy();
        ChosenBuildingFoundations.Add(Foundation);
    }
#endif
}

static bool SelectConditionalFoundations(AFortWorldManager* WorldManager, const FScriptArray& Requests, TArray<AActor*>& OutSelected, void* RandomStream)
{
#if WITH_SERVER_CODE
    const int32_t RequestSize = Natives::AFortWorldManager_ConditionalFoundationRequestSize;
    const ptrdiff_t ClassesOffset = Natives::AFortWorldManager_ConditionalFoundationRequestClasses;
    UWorld* World = WorldManager->GetWorld();
    UE_LOG(LogFortWorld, Log, TEXT("Conditional foundation quota: %d requests for tier %d"), Requests.Num(), WorldManager->GetConditionalFoundationTierIndex());
    if (!World || RequestSize <= 0 || ClassesOffset < 0)
    {
        return false;
    }

    for (int32_t Index = 0; Index < Requests.Num(); ++Index)
    {
        const TArray<UClass*>& Classes = *reinterpret_cast<const TArray<UClass*>*>(static_cast<const uint8_t*>(Requests.GetData()) + static_cast<size_t>(Index) * RequestSize + ClassesOffset);
        if (!SelectConditionalFoundation(World, Classes, OutSelected, RandomStream))
        {
            UE_LOG(LogFortWorld, Warning, TEXT("Conditional foundation quota: no foundation left for request %d of %d"), Index + 1, Requests.Num());
            break;
        }
    }
    return OutSelected.Num() == Requests.Num();
#else
    return false;
#endif
}

// AFortWorldManager::SpawnExplorationActors (world initialization when the game mode's bSpawnExplorationActorsAtWorldInitialization
// is set, an outpost's storm shield defense, the RespawnOutlanderFragments mission event) asks for NumExplorationActors (16) of
// ExplorationActorClass, the Outlander fragment container B_Fragment_Container, at placement actors with
// ExplorationActorRequiredTags (PlacementActor.EnemySpawner, the tiles' DormantSpawnerPlacementActors) with a 6000 to 60000 uu
// distance range, and keeps what comes back in SpawnedExplorationActors. The client build strips the finder to an empty array, so no fragment machine ever spawned.
// The finder's rules are a guess: random matching placement actors not used yet, each new one within the distance range of
// the nearest spot already chosen (the one farthest from the others when none is), spawned at the placement actor.
static TArray<AActor*>* SpawnExplorationActorsCall(TArray<AActor*>* Result, UWorld* World, const FFortPlacementActorFinderInfo* FinderInfo, bool* bOutSucceeded, void* RandomStream)
{
    new (Result) TArray<AActor*>();
#if WITH_SERVER_CODE
    TStructArray<FFortPlacementActorFinderEntry>* Entries = FinderInfo ? &static_cast<TStructArray<FFortPlacementActorFinderEntry>&>(FinderInfo->BuildingData) : nullptr;
    if (!World || !Entries)
    {
        return Result;
    }

    const float MinDistance = FinderInfo->DistanceRangeMin;
    const float MaxDistance = FinderInfo->DistanceRangeMax;
    TArray<ABuildingActor*> Used;
    TArray<FVector> Chosen;
    int32_t NumCandidates = 0;
    UClass* SpawnedClass = nullptr;
    for (int32_t Index = 0; Index < Entries->Num(); ++Index)
    {
        FFortPlacementActorFinderEntry& Entry = (*Entries)[Index];
        UClass* BuildingToSpawn = Entry.BuildingToSpawn.LoadSynchronous();
        if (!BuildingToSpawn)
        {
            continue;
        }

        const TArray<UClass*>& ClassesToFind = Entry.BuildingClassesToFind;
        const FGameplayTagContainer& RequiredTags = Entry.RequiredTags;
        const FGameplayTagContainer& PreferredTags = Entry.PreferredTags;
        const FGameplayTagContainer& ExclusionTags = Entry.ExlusionTags;
        const auto HasTag = [](ABuildingActor* Building, const FGameplayTag& Tag)
        {
            const FGameplayTagContainer& StaticTags = Building->StaticGameplayTags;
            return StaticTags.HasTag(Tag) || Building->HasDefaultTag(Tag);
        };

        TArray<ABuildingActor*> Candidates;
        TArray<ABuildingActor*> Preferred;
        for (TObjectIterator<ABuildingActor> It; It; ++It)
        {
            ABuildingActor* Building = *It;
            const bool bClass = ClassesToFind.Num() > 0 ? ClassesToFind.ContainsByPredicate([Building](UClass* Class) { return Class && Building->IsA(Class); }) : Building->IsA(AFortPlacementActor::StaticClass());
            if (!bClass || Building->GetWorld() != World || Building->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || Used.Contains(Building)
                || RequiredTags.GameplayTags.ContainsByPredicate([&](const FGameplayTag& Tag) { return !HasTag(Building, Tag); })
                || ExclusionTags.GameplayTags.ContainsByPredicate([&](const FGameplayTag& Tag) { return HasTag(Building, Tag); }))
            {
                continue;
            }
            Candidates.Add(Building);
            if (PreferredTags.Num() > 0 && !PreferredTags.GameplayTags.ContainsByPredicate([&](const FGameplayTag& Tag) { return !HasTag(Building, Tag); }))
            {
                Preferred.Add(Building);
            }
        }
        NumCandidates = FMath::Max(NumCandidates, Candidates.Num());
        TArray<ABuildingActor*>& Pool = Preferred.Num() == 0 ? Candidates : Preferred;
        if (Pool.Num() == 0)
        {
            continue;
        }

        const auto NearestChosen = [&Chosen](ABuildingActor* Building)
        {
            const FVector Location = Building->GetTransform().GetLocation();
            float Nearest = -1.0f;
            for (const FVector& Other : Chosen)
            {
                const float Distance = FMath::Sqrt(FVector::DistSquared(Location, Other));
                Nearest = Nearest < 0.0f || Distance < Nearest ? Distance : Nearest;
            }
            return Nearest;
        };
        TArray<ABuildingActor*> InRange;
        for (ABuildingActor* Building : Pool)
        {
            const float Nearest = NearestChosen(Building);
            if (Nearest < 0.0f || (Nearest >= MinDistance && (MaxDistance <= 0.0f || Nearest <= MaxDistance)))
            {
                InRange.Add(Building);
            }
        }

        ABuildingActor* Spot = nullptr;
        if (InRange.Num() > 0)
        {
            const int32_t NumInRange = InRange.Num();
            Spot = InRange[FMath::Min(static_cast<int32_t>(RandomStreamFraction(RandomStream) * NumInRange), NumInRange - 1)];
        }
        else
        {
            // The first of the farthest from the spots already chosen.
            Spot = Pool[0];
            float Farthest = NearestChosen(Spot);
            for (int32_t PoolIndex = 1; PoolIndex < Pool.Num(); ++PoolIndex)
            {
                const float Nearest = NearestChosen(Pool[PoolIndex]);
                if (Farthest < Nearest)
                {
                    Spot = Pool[PoolIndex];
                    Farthest = Nearest;
                }
            }
        }

        const FTransform SpawnTransform = Spot->GetTransform();
        AActor* Spawned = UGameplayStatics::BeginDeferredActorSpawnFromClass(Spot, BuildingToSpawn, SpawnTransform, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        Spawned = Spawned ? UGameplayStatics::FinishSpawningActor(Spawned, SpawnTransform) : nullptr;
        if (Spawned)
        {
            Result->Add(Spawned);
            Used.Add(Spot);
            Chosen.Add(SpawnTransform.GetLocation());
            SpawnedClass = BuildingToSpawn;        }
    }

    if (bOutSucceeded)
    {
        *bOutSucceeded = Result->Num() == Entries->Num();
    }
    UE_LOG(LogFortWorld, Log, TEXT("Exploration actors: spawned %d of %d %s (%d placement actors to choose from)"), Result->Num(), Entries->Num(), SpawnedClass ? *SpawnedClass->GetName() : TEXT("None"), NumCandidates);
#endif
    return Result;
}
