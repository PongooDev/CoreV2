#include "pch.h"
#include "AI/FortAIEncounterInfo.h"
#include "AI/FortAIDirector.h"
#include "AI/FortAIGoalManager.h"
#include "Building/BuildingActor.h"
#include "Building/BuildingRift.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "Hooks.h"
#include "Items/FortItem.h"
#include "Items/FortLootPackage.h"
#include "Natives.h"
#include "Pawns/FortAIPawn.h"
#include "Pawns/FortPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortAI, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortAI)

namespace
{
    // What the stripped upgrade picked, captured from its own calls while it runs.
    struct FSpawnGroupUpgradeCapture
    {
        const FFortAISpawnGroupUpgrade* Upgrade = nullptr;
        float DifficultyLevel = 0.0f;
        FGameplayTagContainer EnemyTags;
    };
}

static FSpawnGroupUpgradeCapture* Capture = nullptr;

bool FFortEncounterSettings::InjectOverrideCategory(UClass* OptionClass)
{
    if (!OptionClass || (!Natives::FFortEncounterSettings_InjectOverrideCategory && !Finder::ResolveEncounterOverrideCategoryLive()))
    {
        return false;
    }
    Natives::FFortEncounterSettings_InjectOverrideCategory(OptionClass, this);
    return true;
}

bool UFortAIEncounterInfo::SpawnAIGroup(const UFortAISpawnGroup* SpawnGroupToSpawn, const FVector& SpawnLocation, const FRotator& SpawnRotation, bool bAllowAssigningToExternalSpawners)
{
    // The native (1.7.2 0x2D74B0) adds the group to ActiveSpawnGroups and queues one pending spawn per enemy with the
    // director, SecondsBetweenSpawns apart.
    UFunction* Function = FindStaticFunction_SpawnAIGroup();
    if (!Function)
    {
        return false;
    }
    Reflection::FParams Params(Function, true);
    Params.Set(L"SpawnGroupToSpawn", SpawnGroupToSpawn);
    Params.Set(L"SpawnLocation", SpawnLocation);
    Params.Set(L"SpawnRotation", SpawnRotation);
    Params.Set(L"SpawnSource", static_cast<UObject*>(nullptr));
    Params.Set(L"bAllowAssigningToExternalSpawners", bAllowAssigningToExternalSpawners);
    Params.Set(L"SecondsBetweenSpawns", 0.25f);
    return Params.Call(this);
}

void UFortAISpawnGroup::GetEnemyGameplayTags(int32_t EnemyIndex, FGameplayTagContainer& OutTags) const
{
    TStructArray<FSpawnGroupEnemy>& Enemies = EnemiesToSpawn;
    UClass* VariantClass = EnemyIndex >= 0 && EnemyIndex < Enemies.Num() ? static_cast<UClass*>(Enemies[EnemyIndex].EnemyVariantClass) : nullptr;
    const UFortAIPawnVariant* Variant = VariantClass && VariantClass->IsChildOf(UFortAIPawnVariant::StaticClass()) ? static_cast<const UFortAIPawnVariant*>(VariantClass->GetDefaultObject(false)) : nullptr;
    if (!Variant)
    {
        return;
    }
    TStructArray<FFortAIPawnVariantDefinition>& Definitions = Variant->PawnVariantDefinitions;
    for (int32_t Index = 0; Index < Definitions.Num(); ++Index)
    {
        UClass* PawnClass = Definitions[Index].PawnClass;
        if (PawnClass && PawnClass->IsChildOf(AFortAIPawn::StaticClass()))
        {
            if (const AFortPawn* PawnDefault = static_cast<const AFortPawn*>(PawnClass->GetDefaultObject(false)))
            {
                OutTags.AppendTags(PawnDefault->GameplayTags);
            }
            return;
        }
    }
}

void UFortAIEncounterInfo::GetAIPawnLootDropData(const FGameplayTagContainer& AITags, FFortAIPawnLootDropData& OutLootDropData) const
{
    // Each row's tags must all be among the pawn's (its tags or their parents). The rows are walked last to first, and
    // a later match only replaces the one found when its priority is higher.
    const auto HasAllTags = [&AITags](const FGameplayTagContainer& RowTags)
    {
        for (const FGameplayTag& Tag : RowTags.GameplayTags)
        {
            if (!AITags.HasTag(Tag))
            {
                return false;
            }
        }
        return true;
    };

    TStructArray<FFortAIBaseLootDropRow>& BaseRows = BaseLootDropRows;
    const FFortAIBaseLootDropRow* BaseRow = nullptr;
    for (int32_t Index = BaseRows.Num() - 1; Index >= 0; --Index)
    {
        const FFortAIBaseLootDropRow& Row = BaseRows[Index];
        if (!HasAllTags(Row.AITagsContainer))
        {
            continue;
        }
        if (!BaseRow || static_cast<int32_t>(BaseRow->Priority) < static_cast<int32_t>(Row.Priority))
        {
            BaseRow = &Row;
        }
    }
    if (!BaseRow)
    {
        return;
    }

    TStructArray<FFortAILootDropModifierRow>& ModifierRows = LootDropModifierRows;
    const FFortAILootDropModifierRow* ModifierRow = nullptr;
    for (int32_t Index = ModifierRows.Num() - 1; Index >= 0; --Index)
    {
        const FFortAILootDropModifierRow& Row = ModifierRows[Index];
        if (!HasAllTags(Row.AITagsContainer))
        {
            continue;
        }
        if (!ModifierRow || static_cast<int32_t>(ModifierRow->Priority) < static_cast<int32_t>(Row.Priority))
        {
            ModifierRow = &Row;
        }
    }

    OutLootDropData.WorldItemTierGroup = BaseRow->WorldItemLootTierGroup;
    OutLootDropData.AccountItemTierGroup = BaseRow->AccountItemLootTierGroup;
    if (FFortAIBaseLootDropRow::HasWorldItemInstancedLootTierGroup())
    {
        OutLootDropData.WorldItemInstancedTierGroup = BaseRow->WorldItemInstancedLootTierGroup;
    }
    // 6.20's (0xAC09D0, "UFortAIEncounterInfo::GetAIPawnLootDropData found multiple modifier rows of the same priority"):
    // the modifier row's WorldItemLootTierGroup, when it has one, is the world tier group ("mov rax, [modifier+10h]; test
    // rax, rax; jnz", else the base row's +10h).
    if (ModifierRow && FFortAILootDropModifierRow::HasWorldItemLootTierGroup() && !static_cast<FName>(ModifierRow->WorldItemLootTierGroup).IsNone())
    {
        OutLootDropData.WorldItemTierGroup = ModifierRow->WorldItemLootTierGroup;
    }
    if (FFortAIBaseLootDropRow::HasItemDropChance())
    {
        // 4.2 (0x8B3AE0): one chance, the modifier's ItemDropChanceMultiplier times the row's ItemDropChance.
        const float Multiplier = ModifierRow ? static_cast<float>(ModifierRow->ItemDropChanceMultiplier) : 1.0f;
        const float Chance = FMath::Clamp(Multiplier * static_cast<float>(BaseRow->ItemDropChance), 0.0f, 1.0f);
        OutLootDropData.bSingleChance = true;
        OutLootDropData.WorldItemLootDropChance = Chance;
        OutLootDropData.AccountItemLootDropChance = Chance;
        return;
    }
    const float WorldMultiplier = ModifierRow ? static_cast<float>(ModifierRow->WorldItemDropChanceMultiplier) : 1.0f;
    const float AccountMultiplier = ModifierRow ? static_cast<float>(ModifierRow->AccountItemDropChanceMultiplier) : 1.0f;
    OutLootDropData.WorldItemLootDropChance = FMath::Clamp(WorldMultiplier * static_cast<float>(BaseRow->WorldItemDropChance), 0.0f, 1.0f);
    OutLootDropData.AccountItemLootDropChance = FMath::Clamp(AccountMultiplier * static_cast<float>(BaseRow->AccountItemDropChance), 0.0f, 1.0f);
}

void UFortAIEncounterInfo::GetAIPawnLootDropTags(const AFortAIPawn* Pawn, FGameplayTagContainer& OutAITags) const
{
    // The queue (4.0 0x8DABE0) takes the encounter's tags (0x8C32D0, of which only its own ModifierTags and
    // GameContextTags are reflected; the director's and the mutators' tags it adds there aren't kept, and none of 4.0's
    // loot rows asks for an encounter tag), then the group instance's UpgradeTags, its spawn group's tags and the enemy's.
    OutAITags.AppendTags(ModifierTags);
    OutAITags.AppendTags(GameContextTags);

    const FGuid GroupGuid = Pawn->SpawnGroupGuid;
    TStructArray<FSpawnGroupInstanceInfo>& Groups = ActiveSpawnGroups;
    const FSpawnGroupInstanceInfo* Instance = nullptr;
    for (int32_t Index = 0; Index < Groups.Num(); ++Index)
    {
        if (Groups[Index].GroupGuid == GroupGuid)
        {
            Instance = &Groups[Index];
        }
    }
    UFortAISpawnGroup* SpawnGroup = Instance ? static_cast<UFortAISpawnGroup*>(Instance->SpawnGroup) : nullptr;
    if (!SpawnGroup)
    {
        return;
    }
    OutAITags.AppendTags(Instance->UpgradeTags);
    OutAITags.AppendTags(SpawnGroup->SpawnGroupGameplayTags);
    SpawnGroup->GetEnemyGameplayTags(Pawn->EnemyIndexInSpawnGroup, OutAITags);
}

void UFortAIEncounterInfo::RollSpawnGroupUpgradeModifiers(const FGuid& GroupGuid, const FFortAISpawnGroupUpgrade& Upgrade, float DifficultyLevel, const FGameplayTagContainer& EnemyTags)
{
#if WITH_SERVER_CODE
    // The upgrade applies to the last instance with the guid.
    FSpawnGroupInstanceInfo* Instance = nullptr;
    TStructArray<FSpawnGroupInstanceInfo>& Groups = ActiveSpawnGroups;
    for (int32_t Index = 0; Index < Groups.Num(); ++Index)
    {
        if (Groups[Index].GroupGuid == GroupGuid)
        {
            Instance = &Groups[Index];
        }
    }
    UFortAISpawnGroup* SpawnGroup = Instance ? Instance->SpawnGroup : nullptr;
    if (!SpawnGroup)
    {
        return;
    }

    FGameplayTagContainer ContextTags = SpawnGroup->SpawnGroupGameplayTags;
    ContextTags.AppendTags(EnemyTags);

    const int32_t WorldLevel = static_cast<int32_t>(DifficultyLevel);
    FName LootTierKey;
    int32_t LootTier = -1;
    if (!UFortKismetLibrary::PickLootTierKeyAndLootTierFromTierGroup(LootTierKey, LootTier, Upgrade.AdditionalModifiersLootTierGroup, WorldLevel, -1, ContextTags))
    {
        return;
    }

    TStructArray<FFortItemEntry> LootDrops{};
    UFortLootPackage::PickLootDrops(LootDrops, WorldLevel, LootTierKey, nullptr, ContextTags, true, false);
    for (int32_t Index = 0; Index < LootDrops.Num(); ++Index)
    {
        UFortItemDefinition* ItemDefinition = LootDrops[Index].ItemDefinition;
        if (ItemDefinition && ItemDefinition->IsA(UFortGameplayModifierItemDefinition::StaticClass()))
        {
            Instance->ModifiersForAllPawns.Add(ItemDefinition);
        }
    }
    LootDrops.Empty();
#endif
}

void UFortAIEncounterInfo::HookCallSites()
{
#if WITH_SERVER_CODE
    // 1.10 holds FFortAISpawnGroupUpgradeData instead; the roll this restores was cut on 1.2 only, so its game keeps its own.
    if (!Member_AvailableUpgrades.IsAvailable())
    {
        UE_LOG(LogFortAI, Log, TEXT("UFortAIEncounterInfo: AvailableUpgrades isn't FFortAISpawnGroupUpgrade in this build, spawn group upgrades are the game's own"));
        return;
    }

    Finder::FSpawnGroupUpgradeSites Sites;
    if (!Finder::ResolveSpawnGroupUpgradeLive(Member_AvailableUpgrades.GetOffsetChecked(), Member_ActiveSpawnGroups.GetOffsetChecked(), FSpawnGroupInstanceInfo::Member_TotalGroupCost.GetOffsetChecked(), FSpawnGroupInstanceInfo::Member_PawnUpgrades.GetOffsetChecked(), FSpawnGroupInstanceInfo::Member_ModifiersForAllPawns.GetOffsetChecked(), Sites))
    {
        return;
    }

    // 1.2 cut the roll of the chosen upgrade's modifiers: capture the upgrade, difficulty and enemy tags it still uses, then roll.
    if (!Sites.bRollsModifiers)
    {
        Hooks::RedirectCall(L"UFortAISpawnGroup::GetSpawnGroupCost (upgrade)", Sites.GroupCostCall, reinterpret_cast<void*>(&GetSpawnGroupCostCall));
        Hooks::RedirectCall(L"FFortAISpawnGroupUpgrade::PickPawnUpgrade", Sites.PawnUpgradeCall, reinterpret_cast<void*>(&PickPawnUpgradeCall));
        Hooks::RedirectCall(L"UFortAIEncounterInfo::TryUpgradeSpawnGroup", Sites.TryUpgradeCall, reinterpret_cast<void*>(&TryUpgradeSpawnGroupCall));
    }
#endif
}

void UFortAIEncounterInfo::TryUpgradeSpawnGroupCall(UFortAIEncounterInfo* This, const FGuid& GroupGuid, bool bForEnemySpawner)
{
    FSpawnGroupUpgradeCapture Captured;
    Capture = &Captured;
    Natives::UFortAIEncounterInfo_TryUpgradeSpawnGroup(This, &GroupGuid, bForEnemySpawner);
    Capture = nullptr;

    if (Captured.Upgrade)
    {
        This->RollSpawnGroupUpgradeModifiers(GroupGuid, *Captured.Upgrade, Captured.DifficultyLevel, Captured.EnemyTags);
    }
}

int32_t UFortAIEncounterInfo::GetSpawnGroupCostCall(UFortAISpawnGroup* SpawnGroup, const FFortAISpawnGroupUpgrade* Upgrade, float DifficultyLevel, int32_t NumPlayers)
{
    if (Capture)
    {
        Capture->Upgrade = Upgrade;
        Capture->DifficultyLevel = DifficultyLevel;
    }
    return Natives::UFortAISpawnGroup_GetSpawnGroupCost(SpawnGroup, Upgrade, DifficultyLevel, NumPlayers);
}

void UFortAIEncounterInfo::PickPawnUpgradeCall(const FFortAISpawnGroupUpgrade* Upgrade, const FGameplayTagContainer& EnemyTags, int32_t NumPlayers, void* OutPawnUpgrade)
{
    if (Capture)
    {
        Capture->EnemyTags.AppendTags(EnemyTags);
    }
    Natives::FFortAISpawnGroupUpgrade_PickPawnUpgrade(Upgrade, &EnemyTags, NumPlayers, OutPawnUpgrade);
}

UFortAIAssignment* UFortAIEncounterInfo::GetPrimaryAssignment()
{
#if WITH_SERVER_CODE
    AFortAIGoalManager* const GoalManager = AFortAIGoalManager::GetCurrent(this);
    if (!GoalManager)
    {
        return nullptr;
    }
    UScriptStruct* const IdentifierStruct = FFortAIAssignmentIdentifier::StaticStruct();
    TArray<uint8_t> Storage;
    Storage.AddZeroed(IdentifierStruct->GetStructureSize());
    FFortAIAssignmentIdentifier& Identifier = *reinterpret_cast<FFortAIAssignmentIdentifier*>(Storage.GetData());
    IdentifierStruct->InitializeStruct(&Identifier);
    Identifier.AssignmentType = EAssignmentType::GetEncounter();
    Identifier.AssignmentTeam = EFortTeam::GetMonster();
    UObject* const Assignment = GoalManager->FindAssignment(Identifier, this);
    IdentifierStruct->DestroyStruct(&Identifier);
    return static_cast<UFortAIAssignment*>(Assignment);
#else
    return nullptr;
#endif
}

// 15.50's InitializeEncounter from 0x1FACC12 on. 16.00's (0x4034408) lost the lookup and all of the first branch: it always
// makes another assignment, which has no goal, after the ones it was started with.
UFortAIAssignment* UFortAIEncounterInfo::InitializePrimaryAssignmentCall(UFortAIEncounterInfo* This, UFortAIAssignmentSettings* AssignmentSettings, AActor* GoalActor)
{
#if WITH_SERVER_CODE
    UFortAIAssignment* const Assignment = This->GetPrimaryAssignment();
    if (!Assignment)
    {
        UFortAIAssignment* const Created = CreateEncounterAssignmentOG(This, AssignmentSettings, GoalActor);
        UE_LOG(LogFortAI, Log, TEXT("UFortAIEncounterInfo: %s starts without goals of its own, assignment %s"), *This->GetName(), Created ? *Created->GetName() : TEXT("none"));
        return Created;
    }

    TArray<AActor*> GoalActors;
    Assignment->GetGoalActors(GoalActors);
    if (!Assignment->GetAssignmentSettings())
    {
        AFortAIGoalManager* const GoalManager = AFortAIGoalManager::GetCurrent(This);
        // The enemies' settings where the assignment names no goal.
        UFortAIAssignmentSettings* Settings = GoalActors.Num() ? nullptr : static_cast<UFortAIAssignmentSettings*>(GoalManager->DefaultEnemyAssignmentSettings);
        Settings = Settings ? Settings : static_cast<UFortAIAssignmentSettings*>(This->DefaultEncounterAssignmentSettings);
        Settings = Settings ? Settings : static_cast<UFortAIAssignmentSettings*>(GoalManager->DefaultEncounterAssignmentSettings);
        Assignment->AssignmentSettings = reinterpret_cast<UObject*>(Settings);
    }
    This->TargetObjective = Assignment->Goals.Num() ? reinterpret_cast<AActor*>(static_cast<const FWeakObjectPtr&>(Assignment->Goals[0].GetGoalInfo().Actor).Get()) : nullptr;

    // The goal actors' data managers, through which the damage they take tells on the encounter's intensity.
    AFortAIDirector* const AIDirector = This->MyAIDirector;
    UObject* const TrackingSettings = AIDirector ? static_cast<UObject*>(AIDirector->DataTrackingSettings) : nullptr;
    UProperty* const ManagerClassProperty = TrackingSettings ? TrackingSettings->GetClass()->FindPropertyByName(FName(L"EncounterDataManager", FNAME_Find)) : nullptr;
    UClass* const ManagerClass = ManagerClassProperty ? *ManagerClassProperty->ContainerPtrToValuePtr<UClass*>(TrackingSettings) : nullptr;
    UWorld* const World = AIDirector ? AIDirector->GetWorld() : nullptr;
    UFunction* const OnGoalTakeDamage = FindStaticFunction_OnGoalTakeDamage();
    if (ManagerClass && World && OnGoalTakeDamage && Finder::ResolveEncounterDataManagerLive(*reinterpret_cast<void***>(ManagerClass->GetDefaultObject()), AActor::StaticClass()->GetPropertiesSize()))
    {
        for (AActor* const Goal : GoalActors)
        {
            ABuildingActor* const Building = Cast<ABuildingActor>(reinterpret_cast<UObject*>(Goal));
            AFortPawn* const Pawn = Building ? nullptr : Cast<AFortPawn>(reinterpret_cast<UObject*>(Goal));
            if (!Building && !Pawn)
            {
                continue;
            }
            FActorSpawnParameters SpawnParameters;
            SpawnParameters.Owner = AIDirector;
            AActor* const Manager = World->SpawnActor(ManagerClass, nullptr, SpawnParameters);
            if (Manager)
            {
                CallVirtual<void>(Manager, Natives::AFortAIDirectorDataManager_InitializeDataManagerIndex, Goal);
            }
            This->DataManagers.Add(FFortGoalActorEncounterDataManagerPair{ Goal, Manager });
            if (Building)
            {
                Building->OnDamaged.AddDynamic(This, OnGoalTakeDamage->GetFName());
            }
            else
            {
                Pawn->OnDamaged.AddDynamic(This, OnGoalTakeDamage->GetFName());
            }
        }
    }
    AActor* const Target = This->TargetObjective;
    UObject* const Settings = Assignment->GetAssignmentSettings();
    UE_LOG(LogFortAI, Log, TEXT("UFortAIEncounterInfo: %s has %d goal(s), first %s, settings %s, %d tracked"), *This->GetName(), Assignment->Goals.Num(), Target ? *reinterpret_cast<UObject*>(Target)->GetName() : TEXT("none"),
        Settings ? *Settings->GetName() : TEXT("none"), This->DataManagers.Num());
    return Assignment;
#else
    return nullptr;
#endif
}

void UFortAIEncounterInfo::HookEncounterAssignments()
{
#if WITH_SERVER_CODE
    // Finder's API (std::vector out parameter), kept by rule.
    std::vector<uint8_t*> GoalManagerCalls;
    uint8_t* InitializeEncounterCall = nullptr;
    if (!Finder::EncounterAssignmentCalls(FindStaticFunction_CreateEncounterAssignment(), GoalManagerCalls, InitializeEncounterCall))
    {
        return;
    }
    CreateEncounterAssignmentOG = reinterpret_cast<decltype(CreateEncounterAssignmentOG)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(InitializeEncounterCall), 1, 5));
    for (uint8_t* const Call : GoalManagerCalls)
    {
        Hooks::RedirectCall(L"UFortAIEncounterInfo::CreateEncounterAssignment AFortAIGoalManager::GetCurrent", Call, reinterpret_cast<void*>(&AFortAIGoalManager::GetCurrent));
    }
    Hooks::RedirectCall(L"UFortAIEncounterInfo::InitializeEncounter CreateEncounterAssignment", InitializeEncounterCall, reinterpret_cast<void*>(&InitializePrimaryAssignmentCall));

    if (uint8_t* const SpawnTransformCall = ABuildingRift::HasSpawnUsingRiftRotation() ? Finder::EncounterSpawnTransformCall(ABuildingRift::SpawnUsingRiftRotationOffset()) : nullptr)
    {
        FindSpawnTransformOG = reinterpret_cast<decltype(FindSpawnTransformOG)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(SpawnTransformCall), 1, 5));
        Hooks::RedirectCall(L"UFortAIEncounterInfo's spawn transform", SpawnTransformCall, reinterpret_cast<void*>(&FindSpawnTransformCall));
    }
#endif
}

bool UFortAIEncounterInfo::GetPrimaryGoalsCenter(FVector& OutCenter)
{
    OutCenter = FVector(0.0f, 0.0f, 0.0f);
    TArray<AActor*> GoalActors;
    if (UFortAIAssignment* const Assignment = GetPrimaryAssignment())
    {
        Assignment->GetGoalActors(GoalActors);
    }
    for (AActor* const Goal : GoalActors)
    {
        OutCenter = OutCenter + Goal->GetTransform().GetLocation();
    }
    if (GoalActors.Num() > 0)
    {
        OutCenter = OutCenter * (1.0f / static_cast<float>(GoalActors.Num()));
    }
    return GoalActors.Num() > 0;
}

// 16.00 kept what 15.50 does for an encounter without goals: a random direction, or away from the rift. With goals the pawn
// faces their middle, unless its rift gives the direction.
bool UFortAIEncounterInfo::FindSpawnTransformCall(UFortAIEncounterInfo* This, void* SpawnGroup, uint8_t* SpawnPoint)
{
    const bool bFound = FindSpawnTransformOG(This, SpawnGroup, SpawnPoint);
#if WITH_SERVER_CODE
    // The spawn point's location, rotation and rift (16.00: movsd [rbx+14h], [rbx+20h]; mov [rbx+30h], rax). It has no rift where
    // the encounter names its places.
    ABuildingRift* const Rift = bFound ? Cast<ABuildingRift>(*reinterpret_cast<UObject**>(SpawnPoint + 0x30)) : nullptr;
    FVector Center;
    if (bFound && !(Rift && Rift->bSpawnUsingRiftRotation) && This->GetPrimaryGoalsCenter(Center))
    {
        *reinterpret_cast<FRotator*>(SpawnPoint + 0x20) = (Center - *reinterpret_cast<const FVector*>(SpawnPoint + 0x14)).Rotation();
    }
#endif
    return bFound;
}
