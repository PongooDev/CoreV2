#include "pch.h"
#include "Building/BuildingSMActor.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Building/BuildingContainer.h"
#include "Building/BuildingTrap.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "Components/PrimitiveComponent.h"
#include "Abilities/FortPlayerAttrSet.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Kismet/KismetMathLibrary.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Math/Rotator.h"
#include "Pawns/FortPawn.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerState.h"
#include "Quests/FortQuestManager.h"
#include "ReflectionParams.h"
#include "UObject/UnrealType.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortGameState.h"
#include "FortKismetLibrary.h"
#include "FortWorldManager.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Natives.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "Vehicles/FortCharacterVehicle_Ostrich.h"

#include <vector>

DEFINE_LOG_CATEGORY_STATIC(LogFortBuilding, Log, All);

bool ABuildingSMActor::HasAttachedTrap() const
{
    for (ABuildingActor* const Attached : GetAttachedBuildingActors())
    {
        if (Attached && !Attached->IsPendingKill() && Attached->IsA(ABuildingTrap::StaticClass()))
        {
            return true;
        }
    }
    return false;
}

bool ABuildingSMActor::CanBeEditedInto(UClass* NewBuildingClass) const
{
    // The client picks the class from the tiles it cut, which the server isn't told. Its candidates are the zone game
    // state's buildable classes with the old piece's ResourceType, building type and level (15.10: UBuildingEditModeSupport
    // 0x2430250 asks 0x270CBE0, which walks the ResourceType's list), told apart by their EditModePatternData. The query is
    // the same from 4.1 (0xC4E250) on.
    const ABuildingSMActor* NewDefault = NewBuildingClass && NewBuildingClass->IsChildOf(StaticClass()) ? Cast<ABuildingSMActor>(NewBuildingClass->GetDefaultObject()) : nullptr;
    if (!NewDefault)
    {
        return false;
    }
    if (!Member_EditModePatternData.IsAvailable() || !EditModePatternData || (NewDefault->EditModePatternData && NewDefault->ResourceType == ResourceType))
    {
        return true;
    }
    // Refused only on builds whose zone game state has AllPlayerBuildableClasses (8.51 0x130B810); older ones only tell it.
    const bool bRefused = AFortGameStateZone::HasAllPlayerBuildableClasses();
    UE_LOG(LogFortBuilding, Warning, TEXT("%s edited into %s: %s%s"), *GetName(), *NewBuildingClass->GetName(),
        NewDefault->EditModePatternData ? TEXT("another material") : TEXT("a piece without an edit pattern"), bRefused ? TEXT("") : TEXT(", let through"));
    return !bRefused;
}

AFortWorldManager* ABuildingSMActor::GetWorldManager() const
{
    UWorld* World = GetWorld();
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    return GameState ? static_cast<AFortWorldManager*>(GameState->WorldManager) : nullptr;
}

int32_t ABuildingSMActor::GetWorldLevel() const
{
    AFortWorldManager* WorldManager = GetWorldManager();
    if (!WorldManager)
    {
        return -1;
    }
    UWorld* World = WorldManager->GetWorld();
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    return GameState ? static_cast<int32_t>(GameState->WorldLevel) : 0;
}

void ABuildingSMActor::UpdateActorRecord(AFortWorldManager* WorldManager, EFortBuildingPersistentState State, bool bForce)
{
    if (WorldManager && (Natives::AFortWorldManager_UpdateActorRecord || Finder::ResolveBuildingLootLive()))
    {
        Natives::AFortWorldManager_UpdateActorRecord(WorldManager, this, State, bForce);
    }
}

void ABuildingSMActor::SetMeshSet(const FMeshSet& MeshSet)
{
    if (Natives::ABuildingSMActor_SetMeshSetIndex < 0 && !Finder::ResolveBuildingLootLive())
    {
        return;
    }
    using FSetMeshSet = void (*)(ABuildingSMActor* This, const FMeshSet& MeshSet);
    reinterpret_cast<FSetMeshSet>((*reinterpret_cast<void***>(this))[Natives::ABuildingSMActor_SetMeshSetIndex])(this, MeshSet);
}

void ABuildingSMActor::SelectMeshSet(int32_t LootTier)
{
    if (Natives::ABuildingSMActor_SelectMeshSet || Finder::ResolveBuildingLootLive())
    {
        Natives::ABuildingSMActor_SelectMeshSet(this, LootTier);
    }
}

void ABuildingSMActor::SelectMeshSet(FName LootTierKey)
{
    const int32_t LootTier = UFortLootTier::FindLootTierFromKey(LootTierKey);
    TStructArray<FTierMeshSets>& TierMeshSets = AlternateMeshes;
    FTierMeshSets* Selected = nullptr;
    for (int32_t Index = 0; Index < TierMeshSets.Num(); ++Index)
    {
        FTierMeshSets& Candidate = TierMeshSets[Index];
        const int32_t Tier = Candidate.Tier;
        if (Tier > LootTier || (Selected && Selected->Tier >= Tier))
        {
            continue;
        }
        if (Candidate.MeshSets.Num() <= 0)
        {
            UE_LOG(LogFortBuilding, Warning, TEXT("No alternative meshes on %s for tier %d"), *GetName(), Tier);
            continue;
        }
        Selected = &Candidate;
    }

    const int32_t MeshIndex = AltMeshIdx;
    if (Selected && MeshIndex != -1 && MeshIndex >= 0 && MeshIndex < Selected->MeshSets.Num())
    {
        SetMeshSet(Selected->MeshSets[MeshIndex]);
    }
    UE_LOG(LogFortBuilding, Verbose, TEXT("ABuildingSMActor::SelectMeshSet(FName LootTierKey) Building: %s, AltMeshIdx: %d"), *GetName(), static_cast<int32_t>(AltMeshIdx));
}

void ABuildingSMActor::PostUpdate(EFortBuildingPersistentState State, FFortBuildingRandomList* RandomList)
{
#if WITH_SERVER_CODE
    const FName CurrentKey = DestructionLootTierKey;
    if (!CurrentKey.IsNone())
    {
        SelectMeshSet(CurrentKey);
    }
    else if (!static_cast<FName>(DestructionLootTierGroup).IsNone())
    {
        int32_t LootTier = -1;
        const FChosenQuotaInfo& ChosenQuota = DestructionLootTierChosenQuotaInfo;
        if (ChosenQuota.IsSet())
        {
            DestructionLootTierKey = ChosenQuota.GetLootTierKey();
            LootTier = ChosenQuota.LootTier;
        }
        else
        {
            FName PickedKey = DestructionLootTierKey;
            UFortKismetLibrary::PickLootTierKeyAndLootTierFromTierGroup(PickedKey, LootTier, DestructionLootTierGroup, GetWorldLevel(), -1, StaticGameplayTags);
            DestructionLootTierKey = PickedKey;
        }
        SelectMeshSet(LootTier);

        EFortBuildingPersistentState NewState = EFortBuildingPersistentState::GetDefault();
        if (!UFortLootTier::ShouldDropLoot(DestructionLootTierKey, L"ABuildingSMActor::AttemptSpawnResources"))
        {
            DestructionLootTierKey = FName();
            NewState = EFortBuildingPersistentState::GetSearched();
        }
        if (AltMeshIdx != -1 && bPersistToWorld)
        {
            UpdateActorRecord(GetWorldManager(), NewState, true);
        }
    }
    UE_LOG(LogFortBuilding, Verbose, TEXT("ABuildingSMActor::PostUpdate() Building: %s, AltMeshIdx: %d"), *GetName(), static_cast<int32_t>(AltMeshIdx));
#endif
}

static float& ResourceRemainder(ABuildingSMActor* Building)
{
    // The fraction of a resource left over from the last hit: the native float after MaxResourcesToSpawn.
    return *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(&Building->GetMember_MaxResourcesToSpawn()) + sizeof(int32_t));
}

bool ABuildingSMActor::ResolveHarvest()
{
    // The mask is only set once the offset resolves, and the arguments are evaluated right to left.
    const ptrdiff_t AllowResourceDropOffset = Member_bAllowResourceDrop.GetOffsetChecked();
    return Finder::ResolveHarvestLive(AllowResourceDropOffset, Member_bAllowResourceDrop.GetFieldMask());
}

float ABuildingSMActor::DetermineMaxResourcesToSpawn(bool bRandomize)
{
    if (Natives::ABuildingSMActor_DetermineMaxResourcesToSpawnIndex < 0 && !ResolveHarvest())
    {
        return 0.0f;
    }
    using FDetermineMaxResourcesToSpawn = float (*)(ABuildingSMActor* This, bool bRandomize);
    return reinterpret_cast<FDetermineMaxResourcesToSpawn>((*reinterpret_cast<void***>(this))[Natives::ABuildingSMActor_DetermineMaxResourcesToSpawnIndex])(this, bRandomize);
}

bool ABuildingSMActor::ResolveLootQuota()
{
    return Natives::ABuildingSMActor_GetMaximumQuotaLevelBoundIndex >= 0 || Finder::ResolveLootQuotaLive(Member_MaximumQuotaLevelBound.GetOffsetChecked());
}

static void* GetQuotaFunction(ABuildingSMActor* Building, int32_t SlotFromBound)
{
    if (!ABuildingSMActor::ResolveLootQuota())
    {
        return nullptr;
    }
    return (*reinterpret_cast<void***>(Building))[Natives::ABuildingSMActor_GetMaximumQuotaLevelBoundIndex + SlotFromBound];
}

const FName& ABuildingSMActor::GetQuotaLootTierGroup()
{
    using FGetQuotaLootTierGroup = const FName* (*)(ABuildingSMActor* This);
    void* Function = GetQuotaFunction(this, -2);
    return Function ? *reinterpret_cast<FGetQuotaLootTierGroup>(Function)(this) : DestructionLootTierGroup;
}

bool ABuildingSMActor::CanSpawnAtLowerQuotaLevels()
{
    using FCanSpawnAtLowerQuotaLevels = bool (*)(ABuildingSMActor* This);
    void* Function = GetQuotaFunction(this, -1);
    return Function ? reinterpret_cast<FCanSpawnAtLowerQuotaLevels>(Function)(this) : bCanSpawnAtLowerQuotaLevels;
}

ELootQuotaLevel ABuildingSMActor::GetMaximumQuotaLevelBound()
{
    using FGetMaximumQuotaLevelBound = uint8_t* (*)(ABuildingSMActor* This, uint8_t* OutLevel);
    void* Function = GetQuotaFunction(this, 0);
    uint8_t Level = MaximumQuotaLevelBound;
    if (Function)
    {
        reinterpret_cast<FGetMaximumQuotaLevelBound>(Function)(this, &Level);
    }
    return ELootQuotaLevel{ Level };
}

void ABuildingSMActor::SetChosenQuotaInfo(const FName& LootTierKey, int32_t LootTier)
{
    using FSetChosenQuotaInfo = void (*)(ABuildingSMActor* This, const FName* LootTierKey, int32_t LootTier);
    if (void* Function = GetQuotaFunction(this, 1))
    {
        reinterpret_cast<FSetChosenQuotaInfo>(Function)(this, &LootTierKey, LootTier);
    }
}

void ABuildingSMActor::OnQuotaNotChosen()
{
    using FOnQuotaNotChosen = void (*)(ABuildingSMActor* This);
    if (void* Function = GetQuotaFunction(this, 3))
    {
        reinterpret_cast<FOnQuotaNotChosen>(Function)(this);
    }
}

#if WITH_SERVER_CODE
// The harvest's Collect event for the materials the hit gained ("Harvest Stone building resources with a pickaxe",
// collect_building_resources_*: Collect with the material's Building.Resource.* tag). The item gain itself sends no
// Collect for building materials (UFortItemCollectedParams::SendItemCollected), so a pickup or a give doesn't count
// (#652).
static void SendHarvestStatEvent(AFortPlayerController* PlayerController, UFortWorldItemDefinition* ResourceItem, int32_t ResourceCount)
{
    if (UFortQuestManager* QuestManager = PlayerController ? PlayerController->GetQuestManager(ESubGame::GetInvalid()) : nullptr)
    {
        QuestManager->SendItemStatEvent(EFortQuestObjectiveStatEvent::GetCollect(), ResourceItem, ResourceCount);
    }
}
#endif

void ABuildingSMActor::GiveResourcesToPlayer(AFortPlayerController* PlayerController, UFortWorldItemDefinition* ResourceItem, int32_t ResourceCount, bool bDestroyed, bool bJustHitWeakspot)
{
#if WITH_SERVER_CODE
    UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, ResourceItem, ResourceCount, false);
    AFortPlayerStateZone* PlayerState = Cast<AFortPlayerStateZone>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState)));
    const uint8_t StatType = UFortResourceItemDefinition::GetAccumulatingStatType(ResourceItem);
    if (OwnerPersistentID == -1 && PlayerState && StatType != EFortReplicatedStat::GetNone())
    {
        PlayerState->ModifyStat(EFortReplicatedStat{ StatType }, ResourceCount, ResourceCount, GetCentroid());
    }
    PlayerController->ClientReportDamagedResourceBuilding(this, EFortResourceType{ static_cast<uint8_t>(ResourceType) }, ResourceCount, bDestroyed, bJustHitWeakspot);
    SendHarvestStatEvent(PlayerController, ResourceItem, ResourceCount);
#endif
}

void ABuildingSMActor::GiveResourcesToPlayerHK(ABuildingSMActor* This, AFortPlayerController* PlayerController, FFortItemEntry* ItemEntry, bool bDestroyed, bool bJustHitWeakspot, bool, UFortResourceItemDefinition* ResourceItemDefinition, uint8_t, int32_t ResourceCount, int32_t)
{
    if (PlayerController && ResourceItemDefinition && ResourceCount > 0)
    {
        This->GiveResourcesToPlayer(PlayerController, ResourceItemDefinition, ResourceCount, bDestroyed, bJustHitWeakspot);
    }
}

void ABuildingSMActor::AttemptSpawnResources(AFortPawn* InstigatorPawn, float Damage, bool bJustHitWeakspot)
{
#if WITH_SERVER_CODE
    if (!InstigatorPawn || Damage <= 0.0f || Role != ROLE_Authority)
    {
        return;
    }
    AFortPlayerController* PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(InstigatorPawn->Controller)));
    // Core's Battle Royale bots (CoreV2 #233) harvest too: their pawn's controller is an AI controller, and the bot keeps
    // the materials itself.
    FCoreAthenaBotController* Bot = nullptr;
    if (!PlayerController)
    {
        FCoreAthenaBotManager* BotManager = FCoreAthenaBotManager::Get();
        Bot = BotManager ? BotManager->FindBot(reinterpret_cast<const UObject*>(InstigatorPawn)) : nullptr;
        if (!Bot)
        {
            return;
        }
    }

    UFortGameData* GameData = UFortAssetManager::Get().GetGameData();
    const uint8_t Resource = ResourceType;
    UFortWorldItemDefinition* ResourceItem = nullptr;
    if (GameData)
    {
        if (Resource == EFortResourceType::GetWood())
        {
            ResourceItem = GameData->GetWoodItemDefinition();
        }
        else if (Resource == EFortResourceType::GetStone())
        {
            ResourceItem = GameData->GetStoneItemDefinition();
        }
        else if (Resource == EFortResourceType::GetMetal())
        {
            ResourceItem = GameData->GetMetalItemDefinition();
        }
        else if (Resource == EFortResourceType::GetPermanite())
        {
            ResourceItem = GameData->GetPermaniteItemDefinition();
        }
    }

    UAbilitySystemComponent* AbilitySystemComponent = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(InstigatorPawn);
    int32_t ResourceCount = 0;
    float ResourcesPerHealth = 0.0f;
    bool bEarnsResources = true;
    if (ResourceItem)
    {
        if (MaxResourcesToSpawn < 0)
        {
            MaxResourcesToSpawn = static_cast<int32_t>(DetermineMaxResourcesToSpawn(true));
        }
        FGameplayTagContainer ResourceTags;
        ResourceTags.AppendTags(ResourceItem->GameplayTags);
        ResourcesPerHealth = static_cast<float>(MaxResourcesToSpawn) / GetMaxHealth();
        float Amount = ResourcesPerHealth * Damage;
        if (AbilitySystemComponent)
        {
            static FGameplayAttribute ResourceHarvesting;
            if (!ResourceHarvesting.IsValid() && UFortPlayerAttrSet::StaticClass())
            {
                ResourceHarvesting = FGameplayAttribute(UFortPlayerAttrSet::StaticClass()->FindPropertyByName(FName(L"ResourceHarvesting")));
            }
            bool bSuccess = false;
            const float Harvested = UAbilitySystemBlueprintLibrary::EvaluateAttributeValueWithTagsAndBase(AbilitySystemComponent, ResourceHarvesting, FGameplayTagContainer(), ResourceTags, Amount, bSuccess);
            if (bSuccess)
            {
                Amount = Harvested;
            }
        }
        // 🟡 The call's place is a best guess: after the player's own harvest bonus, before the fraction is carried over.
        UWorld* const AmountWorld = GetWorld();
        if (AFortGameStateAthena* const GameState = AmountWorld ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(AmountWorld->GetGameState())) : nullptr)
        {
            GameState->AdjustResourcesEarned(InstigatorPawn, Amount);
            bEarnsResources = Amount > 0.0f;
        }
        Amount += ResourceRemainder(this);
        ResourceCount = static_cast<int32_t>(Amount);
        ResourceRemainder(this) = Amount - static_cast<float>(ResourceCount);
    }

    UWorld* World = GetWorld();
    USceneComponent* Root = GetRootComponent();
    const FRotator SpawnRotation(0.0f, 0.0f, 0.0f);
    const auto SpawnLocation = [Root]()
    {
        FVector Origin;
        FVector BoxExtent;
        float SphereRadius = 0.0f;
        UKismetSystemLibrary::GetComponentBounds(Root, Origin, BoxExtent, SphereRadius);
        return Origin + UKismetMathLibrary::RandomUnitVector() * 200.0f;
    };
    UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();

    // Battle Royale's redirect (AFortGameModeAthena, 1.7.2 0x3FA190) maps every building's destruction tier group to None,
    // so a tree or rock drops no Save the World ingredients, and the materials go straight into the inventory.
    AFortGameModeAthena* AthenaGameMode = AFortGameModeAthena::GetCurrent(this);
    const bool bDropDestructionLoot = !AthenaGameMode || !AthenaGameMode->RedirectLootTierGroup(DestructionLootTierGroup).IsNone();

    bool bDestroyed = false;
    if (GetHealth() <= 0.0f)
    {
        bDestroyed = true;
        UAthenaNavSystem::AddDirtyArea(this);
        ResourceCount = FMath::Max(ResourceCount, ResourceItem && ResourcesPerHealth != 0.0f && bEarnsResources ? 1 : 0);

        const FName LootTierKey = DestructionLootTierKey;
        if (!LootTierKey.IsNone() && bDropDestructionLoot)
        {
            TStructArray<FFortItemEntry> LootDrops{};
            UFortLootPackage::PickLootDrops(LootDrops, GetWorldManager() ? GetWorldLevel() : -1, LootTierKey, AbilitySystemComponent, StaticGameplayTags, true, false);
            AFortPickup::CombineItemEntries(LootDrops, PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr);
            for (int32_t Index = 0; Index < LootDrops.Num(); ++Index)
            {
                UFortItemDefinition* ItemDefinition = LootDrops[Index].ItemDefinition;
                if (!Cast<UFortWorldItemDefinition>(ItemDefinition))
                {
                    UE_LOG(LogFortBuilding, Error, TEXT("Loot tier %s dropped entry with no item data!"), *LootTierKey.ToString());
                    continue;
                }

                const FVector Location = SpawnLocation();
                TArray<uint8_t> EntryStorage;
                EntryStorage.AddZeroed(static_cast<int32_t>(EntryStruct->GetStructureSize()));
                FFortItemEntry* Entry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
                FFortItemEntry::Construct(Entry, ItemDefinition, LootDrops[Index].Count, 0);
                Entry->SetStateValue(EFortItemEntryState::GetDoNotShowSpawnParticles(), 1);
                if (AFortPickup* Pickup = AFortPickup::CreatePickup(World, *Entry, &Location, &SpawnRotation))
                {
                    const FVector Direction = UKismetMathLibrary::RandomUnitVectorInCone(FVector(0.0f, 0.0f, 1.0f), 0.2617994f);
                    // Staggered by 0.3 s per drop from the first, computed in double as the native does.
                    const float FlyTime = static_cast<float>(static_cast<double>(Pickup->GetFlyTime()) + static_cast<double>(Index + 1) * 0.3);
                    Pickup->SetPickupTarget(InstigatorPawn, FlyTime, Direction, true);
                }
                EntryStruct->DestroyStruct(Entry);
            }
            LootDrops.Empty();
        }
    }

    if (Bot)
    {
        Bot->OnResourcesHarvested(this, ResourceItem, ResourceCount, bDestroyed);
    }
    else if (ResourceCount > 0 && AthenaGameMode)
    {
        bool bShared = false;
        if (AFortCharacterVehicle_Ostrich* const Vehicle = Cast<AFortCharacterVehicle_Ostrich>(InstigatorPawn))
        {
            // Until 10.20 a B.R.U.T.E.'s stomp and dash harvest: best guess, for both riders.
            TArray<uint8_t> EntryStorage;
            EntryStorage.AddZeroed(static_cast<int32_t>(EntryStruct->GetStructureSize()));
            FFortItemEntry* const Entry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
            FFortItemEntry::Construct(Entry, ResourceItem, ResourceCount, 0);
            bShared = Vehicle->AttemptShareInventoryWithAllSeats(this, Entry, bDestroyed, bJustHitWeakspot, Cast<UFortResourceItemDefinition>(ResourceItem), Resource);
            EntryStruct->DestroyStruct(Entry);
        }
        if (!bShared)
        {
            GiveResourcesToPlayer(PlayerController, ResourceItem, ResourceCount, bDestroyed, bJustHitWeakspot);
        }
    }
    else if (ResourceCount > 0)
    {
        TArray<uint8_t> EntryStorage;
        EntryStorage.AddZeroed(static_cast<int32_t>(EntryStruct->GetStructureSize()));
        FFortItemEntry* Entry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
        FFortItemEntry::Construct(Entry, ResourceItem, ResourceCount, 0);
        const FVector Location = SpawnLocation();
        Entry->SetStateValue(EFortItemEntryState::GetDoNotShowSpawnParticles(), 1);
        if (AFortPickup* Pickup = AFortPickup::CreatePickup(World, *Entry, &Location, &SpawnRotation))
        {
            if (OwnerPersistentID == -1)
            {
                AFortPlayerStateZone* PlayerState = Cast<AFortPlayerStateZone>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState)));
                const uint8_t StatType = UFortResourceItemDefinition::GetAccumulatingStatType(ResourceItem);
                if (PlayerState && StatType != EFortReplicatedStat::GetNone())
                {
                    PlayerState->ModifyStat(EFortReplicatedStat{ StatType }, ResourceCount, ResourceCount, GetCentroid());
                }
            }
            const FVector Direction = UKismetMathLibrary::RandomUnitVector();
            Pickup->SetPickupTarget(InstigatorPawn, Pickup->GetFlyTime(), Direction, true);
            PlayerController->ClientReportDamagedResourceBuilding(this, EFortResourceType{ Resource }, ResourceCount, bDestroyed, bJustHitWeakspot);
            SendHarvestStatEvent(PlayerController, ResourceItem, ResourceCount);
        }
        EntryStruct->DestroyStruct(Entry);
    }
#endif
}

int32_t ABuildingSMActor::FindDestructionLootTier()
{
    const FName LootTierKey = DestructionLootTierKey;
    return LootTierKey.IsNone() ? -1 : UFortLootTier::FindLootTierFromKey(LootTierKey);
}

DEFINE_FUNCTION(ABuildingSMActor::execFindDestructionLootTier)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<int32_t*>(RESULT_PARAM) = reinterpret_cast<ABuildingSMActor*>(Context)->FindDestructionLootTier();
    P_NATIVE_END;
}

// mov eax, -1; ret
static bool ReturnsNoLootTier(uintptr_t Function)
{
    return Finder::BodyIs(Function, { 0xB8, 0xFF, 0xFF, 0xFF, 0xFF, 0xC3 });
}

void ABuildingSMActor::HookVTables()
{
    HookPostLevelSaveSpawnCleanup();

    // 14.30's exec (0x2F0FA30) calls the shared return -1. Clip's High Caliber Harvest (GA_Perk_H_DeadDrop_T01_C) asks it
    // for the tier of the ore vein it broke, to pay the same ore again.
    if (UFunction* const FindTier = FindStaticFunction_FindDestructionLootTier(); FindTier && (Finder::StrippedBodyCall(FindTier, &ReturnsNoLootTier) || Finder::ExecOnlyReturns(FindTier, -1)))
    {
        FindTier->SetNativeFunc(&execFindDestructionLootTier);
        UE_LOG(LogFortBuilding, Log, TEXT("Finder: ABuildingSMActor::FindDestructionLootTier is stripped, restored"));
    }

    // 1.2: the resource spawn every building inherits is the shared empty function.
    if (Natives::ABuildingSMActor_AttemptSpawnResourcesIndex >= 0 || ResolveHarvest())
    {
        const int32_t HarvestIndex = Natives::ABuildingSMActor_AttemptSpawnResourcesIndex;
        for (TObjectIterator<UClass> It; It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[HarvestIndex])))
            {
                Hooks::SwapVTable(L"ABuildingSMActor::AttemptSpawnResources", VTable, HarvestIndex, reinterpret_cast<void*>(&AttemptSpawnResourcesHK));
            }
        }
    }

    if (Natives::ABuildingSMActor_PostUpdateIndex < 0 && !Finder::ResolveBuildingLootLive())
    {
        return;
    }
    if (!Natives::ABuildingSMActor_bPostUpdateStripped)
    {
        return;
    }

    // 1.2: every building's PostUpdate is the logging stub, or an override that calls it (foundations).
    const int32_t Index = Natives::ABuildingSMActor_PostUpdateIndex;
    const uintptr_t Stripped = Natives::ABuildingSMActor_PostUpdate;
    TArray<uintptr_t> Overrides;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        if (!Class->IsChildOf(StaticClass()) || Class->IsChildOf(ABuildingContainer::StaticClass()))
        {
            continue;
        }
        UObject* ClassDefault = Class->GetDefaultObject(false);
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (!VTable)
        {
            continue;
        }
        const uintptr_t Entry = reinterpret_cast<uintptr_t>(VTable[Index]);
        if (Entry == Stripped)
        {
            Hooks::SwapVTable(L"ABuildingSMActor::PostUpdate", VTable, Index, reinterpret_cast<void*>(&PostUpdateHK));
        }
        else if (Entry != reinterpret_cast<uintptr_t>(&PostUpdateHK))
        {
            Overrides.AddUnique(Entry);
        }
    }
    for (const uintptr_t Override : Overrides)
    {
        const std::vector<std::pair<uintptr_t, uintptr_t>> Calls = Finder::DirectCalls(Override, Finder::FunctionEnd(Override));
        bool bRedirected = false;
        for (const auto& [Site, Target] : Calls)
        {
            if (Target == Stripped)
            {
                Hooks::RedirectCall(L"ABuildingSMActor::PostUpdate (Super)", reinterpret_cast<uint8_t*>(Site), reinterpret_cast<void*>(&PostUpdateHK));
                bRedirected = true;
            }
        }
        // 7.00 (CL-4629139): ABuildingFoundation's override (0xD30260, AWorldTileFoundation's too) makes its Super::PostUpdate
        // call into the shared empty function the stripped body was folded into: "mov rdi, r8; mov rbx, rcx; call 0x29E850"
        // as its first call, where 6.31's (0xD81DD0) calls the stripped function. Only an override's first call, made
        // before anything else could take rcx.
        if (!bRedirected && !Calls.empty() && Natives::SharedEmptyFunction && Calls.front().second == reinterpret_cast<uintptr_t>(Natives::SharedEmptyFunction)
            && Calls.front().first - Override <= 0x20)
        {
            Hooks::RedirectCall(L"ABuildingSMActor::PostUpdate (Super, the empty function)", reinterpret_cast<uint8_t*>(Calls.front().first), reinterpret_cast<void*>(&PostUpdateHK));
        }
    }
}

// The level record spawner's batched post-update (12.21 0x1F4D8F0, "STAT_Record_Spawning_PostUpdate") calls
// ILevelSaveSpawnable::Execute_PostLevelSaveSpawnCleanup (0x29EDBD0) on every actor it spawned from a record (Creative islands,
// prefabs). A building left with its record's SavedDirectlySupportedStatus is tested against the world again once
// RetestSupportedByWorldTimerHandle fires.
void ABuildingSMActor::PostLevelSaveSpawnCleanup_Implementation()
{
#if WITH_SERVER_CODE
    // Super is ABuildingActor's, empty.
    if (Role == ROLE_Authority)
    {
        DelayedRetestSupportedByWorld();
    }
#endif
}

void ABuildingSMActor::DelayedRetestSupportedByWorld()
{
    if (Natives::ABuildingSMActor_DelayedRetestSupportedByWorld)
    {
        reinterpret_cast<void (*)(ABuildingSMActor*)>(Natives::ABuildingSMActor_DelayedRetestSupportedByWorld)(this);
    }
}

void ABuildingSMActor::AddToGrid()
{
    if (UFunction* const Function = FindStaticFunction_AddToGrid())
    {
        Reflection::FParams Params(Function, true);
        Params.Call(this);
    }
}

// ILevelSaveSpawnable's offset in every building (ABuildingActor declares it) and the overrides that lost their
// Super::PostLevelSaveSpawnCleanup_Implementation call, by interface vtable: Core's hook bookkeeping, not Epic's data.
static ptrdiff_t LevelSaveSpawnableOffset = -1;
static TMap<void**, void*> PostLevelSaveSpawnCleanupOverrides;

void ABuildingSMActor::PostLevelSaveSpawnCleanup_ImplementationHK(void* LevelSaveSpawnable)
{
    reinterpret_cast<ABuildingSMActor*>(static_cast<uint8_t*>(LevelSaveSpawnable) - LevelSaveSpawnableOffset)->PostLevelSaveSpawnCleanup_Implementation();
}

void ABuildingSMActor::PostLevelSaveSpawnCleanupOverrideHK(void* LevelSaveSpawnable)
{
    PostLevelSaveSpawnCleanup_ImplementationHK(LevelSaveSpawnable);
    void* const Override = PostLevelSaveSpawnCleanupOverrides.FindRef(*static_cast<void***>(LevelSaveSpawnable));
    if (Override)
    {
        reinterpret_cast<void (*)(void*)>(Override)(LevelSaveSpawnable);
    }
}

// 12.21 (CL-12353830) strips ABuildingSMActor::PostLevelSaveSpawnCleanup_Implementation: 12.10's (0x1AC1C80, the
// ILevelSaveSpawnable vtable at +0x278 slot 1 of ABuildingSMActor and the eleven buildings that don't override it) calls
// Super, then on authority DelayedRetestSupportedByWorld (0x1AAD950); 12.21 has the shared empty function there. The two
// overrides lost their Super call with it: ABuildingProp's (props, containers; 12.10 0x1A91960 calls 0x1AC1C80 first,
// 12.21 0x1ACB740 has no call) and ABuildingTrap's (12.10 0x1AF2C40; 12.21 0x1B3F3B0 calls the empty function first).
// 12.10 has the body: nothing changes there. Before 12.10 the slot is empty too but the build has no DelayedRetest to call.
void ABuildingSMActor::HookPostLevelSaveSpawnCleanup()
{
#if WITH_SERVER_CODE
    UClass* const Interface = FindObject<UClass>(nullptr, L"/Script/FortniteGame.LevelSaveSpawnable");
    UFunction* const Cleanup = Interface ? FindObject<UFunction>(nullptr, L"/Script/FortniteGame.LevelSaveSpawnable:PostLevelSaveSpawnCleanup") : nullptr;
    UObject* const Default = Cleanup && StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default)
    {
        return;
    }
    if (!Natives::UObject_GetInterfaceAddress)
    {
        Finder::ResolveSpottingLive(FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortSpottableActorInterface"));
    }
    void* const Spawnable = Natives::UObject_GetInterfaceAddress ? Natives::UObject_GetInterfaceAddress(Default, Interface) : nullptr;
    const int32_t Index = Spawnable ? Finder::InterfaceImplementationIndex(Cleanup) : -1;
    if (Index < 0)
    {
        UE_LOG(LogFortBuilding, Error, TEXT("Finder: ABuildingSMActor's ILevelSaveSpawnable::PostLevelSaveSpawnCleanup slot not found (interface %s), so loaded buildings keep their saved support"),
            (Spawnable != nullptr) ? TEXT("true") : TEXT("false"));
        return;
    }
    void** const VTable = *static_cast<void***>(Spawnable);
    if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])))
    {
        UE_LOG(LogFortBuilding, Log, TEXT("Finder: ABuildingSMActor::PostLevelSaveSpawnCleanup_Implementation is native in this build"));
        return;
    }
    if (SavedDirectlySupportedStatusOffset() < 0)
    {
        // Builds without the member have no saved support status for a level-save spawn to leave behind.
        UE_LOG(LogFortBuilding, Log, TEXT("Finder: ABuildingSMActor::PostLevelSaveSpawnCleanup_Implementation is empty in this build, which has no SavedDirectlySupportedStatus: left as the build has it"));
        return;
    }
    UObject* const BuildingDefault = ABuildingActor::StaticClass() ? ABuildingActor::StaticClass()->GetDefaultObject(false) : nullptr;
    bool bRetestsDirectly = false;
    if (!BuildingDefault || !Finder::ResolveDelayedRetestSupportedByWorldLive(*reinterpret_cast<void***>(BuildingDefault), 0x200, SavedDirectlySupportedStatusOffset(), &bRetestsDirectly))
    {
        if (bRetestsDirectly)
        {
            // 9.00 (CL-6337466) has the empty function in this slot and retests only from WorldOverlapCheck's direct call
            // (0x1132920 -> 0x11B2F00); 12.10's body (Super, then DelayedRetestSupportedByWorld) has nothing to call there.
            UE_LOG(LogFortBuilding, Log, TEXT("Finder: ABuildingSMActor::PostLevelSaveSpawnCleanup_Implementation is empty in this build and it has no DelayedRetestSupportedByWorld (pre-12.10): left as the build has it"));
        }
        else
        {
            UE_LOG(LogFortBuilding, Error, TEXT("Finder: ABuildingSMActor::PostLevelSaveSpawnCleanup_Implementation is stripped and not restored: DelayedRetestSupportedByWorld not found"));
        }
        return;
    }
    LevelSaveSpawnableOffset = static_cast<uint8_t*>(Spawnable) - reinterpret_cast<uint8_t*>(Default);

    TSet<void**> Seen;
    TArray<uintptr_t> Redirected;
    int32_t Swapped = 0;
    int32_t Wrapped = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* const Class = *It;
        UObject* const ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void* const ClassSpawnable = ClassDefault ? Natives::UObject_GetInterfaceAddress(ClassDefault, Interface) : nullptr;
        if (!ClassSpawnable || static_cast<uint8_t*>(ClassSpawnable) - reinterpret_cast<uint8_t*>(ClassDefault) != LevelSaveSpawnableOffset)
        {
            continue;
        }
        void** const ClassVTable = *static_cast<void***>(ClassSpawnable);
        if (Seen.Contains(ClassVTable))
        {
            continue;
        }
        Seen.Add(ClassVTable);
        const uintptr_t Entry = reinterpret_cast<uintptr_t>(ClassVTable[Index]);
        if (Entry == reinterpret_cast<uintptr_t>(&PostLevelSaveSpawnCleanup_ImplementationHK) || Entry == reinterpret_cast<uintptr_t>(&PostLevelSaveSpawnCleanupOverrideHK)
            || Redirected.Contains(Entry))
        {
            continue;
        }
        if (Finder::IsStubFunction(Entry))
        {
            Swapped += Hooks::SwapVTable(L"ABuildingSMActor::PostLevelSaveSpawnCleanup_Implementation", ClassVTable, Index, reinterpret_cast<void*>(&PostLevelSaveSpawnCleanup_ImplementationHK)) ? 1 : 0;
            continue;
        }
        // An override whose first call, made before anything could take rcx, is the empty function: its Super call.
        const std::vector<std::pair<uintptr_t, uintptr_t>> Calls = Finder::DecodedDirectCalls(Entry);
        if (!Calls.empty() && Calls.front().first - Entry <= 0x40 && Finder::IsStubFunction(Calls.front().second))
        {
            Hooks::RedirectCall(L"ABuildingSMActor::PostLevelSaveSpawnCleanup_Implementation (Super)", reinterpret_cast<uint8_t*>(Calls.front().first),
                reinterpret_cast<void*>(&PostLevelSaveSpawnCleanup_ImplementationHK));
            Redirected.Add(Entry);
            continue;
        }
        // The Super call compiled away with the empty body: ABuildingSMActor's runs first, where its Super call was.
        void* Override = nullptr;
        if (Hooks::SwapVTable(L"ABuildingSMActor::PostLevelSaveSpawnCleanup_Implementation (override's Super)", ClassVTable, Index,
            reinterpret_cast<void*>(&PostLevelSaveSpawnCleanupOverrideHK), &Override))
        {
            PostLevelSaveSpawnCleanupOverrides.Add(ClassVTable, Override);
            ++Wrapped;
        }
    }
    UE_LOG(LogFortBuilding, Log, TEXT("Finder: ABuildingSMActor::PostLevelSaveSpawnCleanup_Implementation is stripped (ILevelSaveSpawnable +0x%llX slot %d): restored in %d vtables, ")
        TEXT("Super restored in %d overrides by their call and %d by their slot"), static_cast<uint64_t>(LevelSaveSpawnableOffset), Index, Swapped, Redirected.Num(), Wrapped);
#endif
}

void ABuildingSMActor::HookClientVTables()
{
    // The mask is only set once the offset resolves.
    const ptrdiff_t ClearMIDOffset = Member_bClearMIDWhenReturningToUndamagedState.IsAvailable() ? Member_bClearMIDWhenReturningToUndamagedState.GetOffsetChecked() : -1;
    const ptrdiff_t AnimatingMIDsOffset = Member_AnimatingMIDs.IsAvailable() ? Member_AnimatingMIDs.GetOffsetChecked() : -1;
    if (ClearMIDOffset < 0 || AnimatingMIDsOffset < 0 || !Finder::ResolveClearAnimatingMIDsLive(ClearMIDOffset, Member_bClearMIDWhenReturningToUndamagedState.GetFieldMask(), AnimatingMIDsOffset))
    {
        return;
    }

    const int32_t Index = Natives::ABuildingSMActor_ClearAnimatingMIDsIndex;
    void* const Clear = reinterpret_cast<void*>(Natives::ABuildingSMActor_ClearAnimatingMIDs);
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Clear)
        {
            Hooks::SwapVTable(L"ABuildingSMActor::ClearAnimatingMIDs", VTable, Index, reinterpret_cast<void*>(&ClearAnimatingMIDsHK));
        }
    }
}

void ABuildingSMActor::ClearAnimatingMIDsHK(ABuildingSMActor* This)
{
    // Client side. A damaged building swaps every material of every static mesh component for an animating MID made
    // from it; back at full health (bClearMIDWhenReturningToUndamagedState) the game drops them by giving every
    // component its static mesh's own materials, so a material a blueprint put on a component is lost. Repair the
    // Shelter's canisters are Survivor_Shelter_Canister meshes, whose own material is Survivor_Shelter_Base (an
    // installed module); BP_RepairShelter shows the ones still to install with the hologram material, so the first
    // time the shelter was damaged in a raid and then healed, every canister looked installed (CoreV2 #79). The
    // building's main mesh keeps the game's reset (it takes its material from the building's texture data); every
    // other slot still showing one of the actor's animating MIDs gets back the material that MID was made from.
    struct FRestore
    {
        UPrimitiveComponent* Component;
        int32_t ElementIndex;
        UMaterialInterface* Material;
    };
    std::vector<FRestore> Restores;
    const TArray<UMaterialInstanceDynamic*>& MIDs = This->AnimatingMIDs;
    if (MIDs.Num() > 0)
    {
        UStaticMeshComponent* MainComponent = This->StaticMeshComponent;
        for (UActorComponent* Component : This->GetComponentsByClass(UStaticMeshComponent::StaticClass()))
        {
            UPrimitiveComponent* Primitive = static_cast<UPrimitiveComponent*>(Component);
            if (!Primitive || Primitive == MainComponent)
            {
                continue;
            }
            const int32_t NumMaterials = Primitive->GetNumMaterials();
            for (int32_t ElementIndex = 0; ElementIndex < NumMaterials; ++ElementIndex)
            {
                UMaterialInterface* Material = Primitive->GetMaterial(ElementIndex);
                UMaterialInterface* Parent = Material && MIDs.Contains(static_cast<UMaterialInstanceDynamic*>(Material)) ? static_cast<UMaterialInstanceDynamic*>(Material)->Parent : nullptr;
                if (Parent)
                {
                    Restores.push_back({ Primitive, ElementIndex, Parent });
                }
            }
        }
    }

    using FClearAnimatingMIDs = void (*)(ABuildingSMActor* This);
    reinterpret_cast<FClearAnimatingMIDs>(Natives::ABuildingSMActor_ClearAnimatingMIDs)(This);

    for (const FRestore& Restore : Restores)
    {
        if (Restore.Component->GetMaterial(Restore.ElementIndex) != Restore.Material)
        {
            Restore.Component->SetMaterial(Restore.ElementIndex, Restore.Material);
        }
    }
}

void ABuildingSMActor::AttemptSpawnResourcesHK(ABuildingSMActor* This, AFortPawn* InstigatorPawn, float Damage, bool bJustHitWeakspot)
{
    This->AttemptSpawnResources(InstigatorPawn, Damage, bJustHitWeakspot);
}

void ABuildingSMActor::PostUpdateHK(ABuildingSMActor* This, uint8_t State, FFortBuildingRandomList* RandomList)
{
    This->PostUpdate(EFortBuildingPersistentState{ State }, RandomList);
}
