#include "pch.h"
#include "Missions/FortMissionLibrary.h"
#include "AI/FortAIDirector.h"
#include "AI/FortAIGoalManager.h"
#include "Building/BuildingActor.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "FortGameState.h"
#include "FortKismetLibrary.h"
#include "FortWorldManager.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortLootPackage.h"
#include "Items/FortPickup.h"
#include "Items/FortSchematicItemDefinition.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerState.h"
#include "ReflectionParams.h"
#include "STW/GameDataSTW.h"
#include "StructArray.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/ObjectMacros.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

DEFINE_LOG_CATEGORY_STATIC(LogFortAIDirector, Log, All);
DEFINE_LOG_CATEGORY_STATIC(LogFortMission, Log, All);

static UFunction* ClientGivePlayerLocalAccountItemFunction = nullptr;
static void (*ClientGivePlayerLocalAccountItem_Implementation)(AFortPlayerController* This, UFortItemDefinition* ItemDefinition, int32_t Count) = nullptr;

// The zone's loot level, as UFortMissionLibrary::GiveMissionRewardsToPlayer (Cert 0x61E660) reads it for its tier
// pick (0x61E6DC); -1, which lets every world level's rows drop, only without a world manager (#66).
static int32_t GetRewardWorldLevel(UWorld* World)
{
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    AFortWorldManager* WorldManager = GameState ? static_cast<AFortWorldManager*>(GameState->WorldManager) : nullptr;
    return WorldManager ? WorldManager->GetWorldLevel() : -1;
}

// The gift a mission's rewards come in: UGameDataSTW::MissionRewardPackItemDefinition (12.60 DefaultGameDataSTW:
// SecondaryMissionRewardItemDefinition, S_LootGift, "Collect Reward"), the single game data's before 10.10. Null on a
// build without it, whose rewards stay loose pickups.
static UFortWorldItemDefinition* GetMissionRewardPackItemDefinition()
{
    UFortAssetManager& AssetManager = UFortAssetManager::Get();
    if (UGameDataSTW* GameDataSTW = AssetManager.GetGameDataSTW())
    {
        if (UFortWorldItemDefinition* RewardPack = GameDataSTW->MissionRewardPackItemDefinition.LoadSynchronous())
        {
            return RewardPack;
        }
    }
    UFortGameData* GameData = AssetManager.GetGameData();
    return GameData ? GameData->GetMissionRewardPackItemDefinition() : nullptr;
}

void UFortMissionLibrary::ExecuteMissionEvent(UObject* WorldContextObject, FName EventType, UObject* Params)
{
    Reflection::FParams Parms(StaticFunction_ExecuteMissionEvent(), true);
    Parms.Set(L"WorldContextObject", WorldContextObject);
    Parms.Set(L"EventType", EventType);
    Parms.Set(L"Params", Params);
    Parms.Call(StaticClass()->GetDefaultObject());
}

void UFortMissionLibrary::ExecuteMissionEvent(UObject* WorldContextObject, FName EventType, const FGuid& MissionGuid, const FGameplayTagContainer& ObjectiveHandle, UObject* Params)
{
    Reflection::FParams Parms(StaticFunction_ExecuteMissionEvent(), true);
    Parms.Set(L"WorldContextObject", WorldContextObject);
    Parms.Set(L"EventType", EventType);
    Parms.Set(L"MissionGuid", MissionGuid);
    Parms.Set(L"ObjectiveHandle", ObjectiveHandle);
    Parms.Set(L"Params", Params);
    Parms.Call(StaticClass()->GetDefaultObject());
}

void UFortMissionLibrary::LoadMission(UObject* WorldContextObject, UFortMissionInfo* MissionInfo)
{
    Reflection::FParams Parms(StaticFunction_LoadMission(), true);
    Parms.Set(L"WorldContextObject", WorldContextObject);
    Parms.Set(L"MissionInfo", MissionInfo);
    Parms.Call(StaticClass()->GetDefaultObject());
}

void UFortMissionLibrary::SpawnAndCollectPlayerPickups(UObject* WorldContextObject, AFortPlayerController* PlayerController, const FVector& StartPosition, FName LootTierGroup, int32_t LootTier)
{
#if WITH_SERVER_CODE
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!World || !PlayerController)
    {
        return;
    }
    // Null while the player waits to respawn. The wave and activity rewards (Mission_Endless, MaydayMission_BugHunt and
    // MaydayMission_FeelinBlu, 13.30) call this for every player controller without asking for a pawn.
    AFortPawn* TargetPawn = PlayerController->MyFortPawn;

    Reflection::FParams Params(UFortKismetLibrary::StaticFunction_PickLootDrops(), true);
    Params.Set(L"TierGroupName", LootTierGroup);
    Params.Set(L"WorldLevel", GetRewardWorldLevel(World));
    Params.Set(L"ForcedLootTier", LootTier);
    if (!Params.Call(UFortKismetLibrary::StaticClass()->GetDefaultObject()) || !Params.Take<bool>(L"ReturnValue"))
    {
        return;
    }

    TStructArray<FFortItemEntry>* LootToDrop = Params.Get<TStructArray<FFortItemEntry>>(L"OutLootToDrop");
    if (LootToDrop)
    {
        AFortPickup::CombineItemEntries(*LootToDrop, PlayerController->WorldInventory);
    }
    const FRotator SpawnRotation(0.0f, 0.0f, 0.0f);
    for (int32_t Index = 0; LootToDrop && Index < LootToDrop->Num(); ++Index)
    {
        if (!TargetPawn)
        {
            // Best guess, every build's body is cut: no pawn to fly to, so the items go where the pickups would have taken them.
            // A pickup left at StartPosition would be lost: BP_HiddenCache (13.00) takes it from the missing pawn, so it is the map's origin.
            FFortItemEntry& Entry = (*LootToDrop)[Index];
            UFortWorldItemDefinition* ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Entry.ItemDefinition));
            UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, ItemDefinition, Entry.Count, true, FMath::Max(static_cast<int32_t>(Entry.Level), 1), Entry.LoadedAmmo > 0);
            continue;
        }
        if (AFortPickup* Pickup = AFortPickup::CreatePickup(World, (*LootToDrop)[Index], &StartPosition, &SpawnRotation))
        {
            Pickup->SetPickupTarget(TargetPawn);
        }
    }
#endif
}

DEFINE_FUNCTION(UFortMissionLibrary::execSpawnAndCollectPlayerPickups)
{
    P_GET_OBJECT(UObject, Z_Param_WorldContextObject);
    P_GET_OBJECT(AFortPlayerController, Z_Param_PlayerController);
    P_GET_STRUCT(FVector, Z_Param_StartPosition);
    P_GET_PROPERTY(UNameProperty, Z_Param_LootTierGroup);
    P_GET_PROPERTY(UIntProperty, Z_Param_LootTier);
    P_FINISH;
    P_NATIVE_BEGIN;
    SpawnAndCollectPlayerPickups(Z_Param_WorldContextObject, Z_Param_PlayerController, Z_Param_StartPosition, Z_Param_LootTierGroup, Z_Param_LootTier);
    P_NATIVE_END;
}

void UFortMissionLibrary::GiveMissionRewardsToPlayer(UObject* WorldContextObject, AFortPlayerController* PlayerController, FName LootTierGroup, int32_t LootTier)
{
#if WITH_SERVER_CODE
    // Cert's (0x61E660): the world's loot level, then for each player (the one given, else every player controller in
    // the world) with a FortPlayerState, the tier group's key and tier (0x5DF790, ForcedLootTier = LootTier) and that
    // tier's drops (0x5F1D70) with the player state's ability system and bonus drops allowed. Cert hands the drops'
    // world level the tier the pick chose, not the loot level (edx = the picked tier at 0x61EBE1), and Core does too.
    // The rest is cut even in Cert: the drops are rolled and released. Here they go to the player's world inventory as
    // K2_GiveItemToPlayer gives them (with a notification), at their rolled level; account items can't go there.
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!World || LootTierGroup.IsNone())
    {
        return;
    }

    const int32_t WorldLevel = GetRewardWorldLevel(World);
    TArray<AFortPlayerController*> PlayerControllers;
    if (PlayerController)
    {
        PlayerControllers.Add(PlayerController);
    }
    else
    {
        for (FConstPlayerControllerIterator Iterator = World->GetPlayerControllerIterator(); Iterator; ++Iterator)
        {
            AFortPlayerController* const WorldController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Iterator->Get()));
            if (WorldController)
            {
                PlayerControllers.Add(WorldController);
            }
        }
    }

    for (AFortPlayerController* Controller : PlayerControllers)
    {
        AFortPlayerState* PlayerState = Controller ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
        if (!PlayerState)
        {
            continue;
        }

        FName LootTierKey;
        int32_t PickedLootTier = LootTier;
        const FGameplayTagContainer ContextTags;
        if (!UFortKismetLibrary::PickLootTierKeyAndLootTierFromTierGroup(LootTierKey, PickedLootTier, LootTierGroup, WorldLevel, LootTier, ContextTags))
        {
            UE_LOG(LogFortMission, Warning, TEXT("GiveMissionRewardsToPlayer: no loot tier in %s for world level %d"), *LootTierGroup.ToString(), WorldLevel);
            continue;
        }

        TStructArray<FFortItemEntry> LootToDrop{};
        UFortLootPackage::PickLootDrops(LootToDrop, PickedLootTier, LootTierKey, PlayerState->AbilitySystemComponent, ContextTags, true, false);
        int32_t Given = 0;
        for (int32_t Index = 0; Index < LootToDrop.Num(); ++Index)
        {
            FFortItemEntry& Entry = LootToDrop[Index];
            UFortItemDefinition* ItemDefinition = Entry.ItemDefinition;
            UFortWorldItemDefinition* WorldItemDefinition = Cast<UFortWorldItemDefinition>(ItemDefinition);
            if (WorldItemDefinition && Entry.Count > 0)
            {
                UFortKismetLibrary::K2_GiveItemToPlayer(Controller, WorldItemDefinition, Entry.Count, true, FMath::Max(static_cast<int32_t>(Entry.Level), 1));
                ++Given;
            }
        }
        UE_LOG(LogFortMission, Log, TEXT("GiveMissionRewardsToPlayer: %s gets %d of %d drops from %s (%s)"), *Controller->GetName(), Given, LootToDrop.Num(), *LootTierGroup.ToString(), *LootTierKey.ToString());
        LootToDrop.Empty();
    }
#endif
}

DEFINE_FUNCTION(UFortMissionLibrary::execGiveMissionRewardsToPlayer)
{
    // Its parameters differ between builds (7.x added RewardDisplayTime; the event's guid and the two texts only name the
    // reward), so they are stepped by the build's own UFunction and read by name.
    UFunction* Function = StaticFunction_GiveMissionRewardsToPlayer();
    TArray<uint8_t> Parms;
    Parms.AddZeroed(static_cast<int32_t>(FMath::Max<size_t>(Function->ParmsSize, Function->GetPropertiesSize()) + sizeof(uint64_t)));
    Function->InitializeStruct(Parms.GetData());
    for (UProperty* Property = Function->GetChildProperties(); Property; Property = Property->Next)
    {
        if ((Property->PropertyFlags & (CPF_Parm | CPF_ReturnParm)) == CPF_Parm)
        {
            P_STACK.StepCompiledIn<UProperty>(Parms.GetData() + Property->GetOffset_ForInternal());
        }
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    const auto Parm = [Function, &Parms](const wchar_t* Name, size_t Size) -> const void*
    {
        UProperty* Property = Function->FindPropertyByName(FName(Name, FNAME_Find));
        return Property && static_cast<size_t>(Property->GetSize()) == Size ? Parms.GetData() + Property->GetOffset_ForInternal() : nullptr;
    };
    const void* WorldContextObject = Parm(L"WorldContextObject", sizeof(UObject*));
    const void* PlayerController = Parm(L"PlayerController", sizeof(AFortPlayerController*));
    const void* LootTierGroup = Parm(L"LootTierGroup", sizeof(FName));
    const void* LootTier = Parm(L"LootTier", sizeof(int32_t));
    GiveMissionRewardsToPlayer(WorldContextObject ? *static_cast<UObject* const*>(WorldContextObject) : nullptr, PlayerController ? *static_cast<AFortPlayerController* const*>(PlayerController) : nullptr,
        LootTierGroup ? *static_cast<const FName*>(LootTierGroup) : FName(), LootTier ? *static_cast<const int32_t*>(LootTier) : -1);
    P_NATIVE_END;
    Function->DestroyStruct(Parms.GetData());
}

void UFortMissionLibrary::GiveMissionRewardsToPlayerAsPickups(UObject* WorldContextObject, const FGuid& MissionGUID, AFortPlayerController* PlayerController, const FVector& StartPosition, float Radius, FName LootTierGroup, int32_t LootTier)
{
#if WITH_SERVER_CODE
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    // Null while the player waits to respawn. The encampment's RewardPlayers calls this for every controller, by the damage
    // each did (GetPawnDamageLootTier, kept by controller), so the reward still goes down and waits for its owner.
    AFortPawn* TargetPawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    if (!World || !PlayerController)
    {
        return;
    }

    Reflection::FParams Params(UFortKismetLibrary::StaticFunction_PickLootDrops(), true);
    Params.Set(L"TierGroupName", LootTierGroup);
    Params.Set(L"WorldLevel", GetRewardWorldLevel(World));
    Params.Set(L"ForcedLootTier", LootTier);
    if (!Params.Call(UFortKismetLibrary::StaticClass()->GetDefaultObject()) || !Params.Take<bool>(L"ReturnValue"))
    {
        return;
    }

    TStructArray<FFortItemEntry>* LootToDrop = Params.Get<TStructArray<FFortItemEntry>>(L"OutLootToDrop");
    if (LootToDrop)
    {
        AFortPickup::CombineItemEntries(*LootToDrop, PlayerController->WorldInventory);
    }
    const FRotator SpawnRotation(0.0f, 0.0f, 0.0f);

    // Core's best guess of Epic's: the body is cut from every build on this PC (21.40's is empty, 0x14A410240, as is
    // AFortPickup::GivePickupTo 0x14A29CA80). The data names a gift for it, and AFortPickup carries other items in
    // MultiItemPickupEntries, as the death backpack does: the player's drops go into one gift of their own (their
    // OptionalOwnerID, so only they take it), tossed within Radius as each loose drop was. AFortPickup::GivePickupToPlayer
    // gives its contents and not the gift.
    // The client confirms the owner-only gift: 12.60's AFortPickup::CanInteract (0x7FF6179C7EC0, the interact interface
    // thunk; 21.40 0x14A284380) lets only the controller whose player state's WorldPlayerId is the pickup's OptionalOwnerID
    // interact, and always when the primary item is EFortItemType::BackpackPickup (3, what UFortBackpackItemDefinition's
    // constructor sets and SecondaryMissionRewardItemDefinition keeps; its OwnerPickupText is "Reward"). CreateFromData
    // (12.60 0x7FF6179C9890) sets OptionalOwnerID from the PlayerController passed here. MultiItemPickupEntries is
    // replicated (CPF_Net); the client only checks it on pickups without an owner.
    UFortWorldItemDefinition* RewardPack = LootToDrop && LootToDrop->Num() > 0 ? GetMissionRewardPackItemDefinition() : nullptr;
    if (RewardPack)
    {
        UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
        TArray<uint8_t> EntryStorage;
        EntryStorage.AddZeroed(static_cast<int32_t>(EntryStruct->GetStructureSize()));
        FFortItemEntry* PackEntry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
        FFortItemEntry::Construct(PackEntry, RewardPack, 1, 0);
        AFortPickup* Pickup = AFortPickup::CreatePickup(World, *PackEntry, &StartPosition, &SpawnRotation, PlayerController);
        EntryStruct->DestroyStruct(PackEntry);
        if (Pickup)
        {
            TStructArray<FFortItemEntry>& Contents = Pickup->MultiItemPickupEntries;
            for (int32_t Index = 0; Index < LootToDrop->Num(); ++Index)
            {
                EntryStruct->CopyScriptStruct(&Contents.AddDefaulted(), &(*LootToDrop)[Index]);
            }
            const float Angle = Natives::FMath_SRand() * 6.2831853f;
            const float Distance = Natives::FMath_SRand() * Radius;
            const FVector FinalLocation(StartPosition.X + FMath::Cos(Angle) * Distance, StartPosition.Y + FMath::Sin(Angle) * Distance, StartPosition.Z);
            Pickup->SetOptionalMissionGuid(MissionGUID);
            Pickup->TossPickup(FinalLocation, TargetPawn, 0);
            UE_LOG(LogFortMission, Log, TEXT("GiveMissionRewardsToPlayerAsPickups: %s's %d drops from %s go into %s (%s)"), *PlayerController->GetName(), Contents.Num(), *LootTierGroup.ToString(), *RewardPack->GetName(), *Pickup->GetName());
            return;
        }
        UE_LOG(LogFortMission, Warning, TEXT("GiveMissionRewardsToPlayerAsPickups: no %s pickup for %s, the drops go down loose"), *RewardPack->GetName(), *PlayerController->GetName());
    }

    for (int32_t Index = 0; LootToDrop && Index < LootToDrop->Num(); ++Index)
    {
        const float Angle = Natives::FMath_SRand() * 6.2831853f;
        const float Distance = Natives::FMath_SRand() * Radius;
        const FVector FinalLocation(StartPosition.X + FMath::Cos(Angle) * Distance, StartPosition.Y + FMath::Sin(Angle) * Distance, StartPosition.Z);
        if (AFortPickup* Pickup = AFortPickup::CreatePickup(World, (*LootToDrop)[Index], &StartPosition, &SpawnRotation, PlayerController))
        {
            Pickup->SetOptionalMissionGuid(MissionGUID);
            Pickup->TossPickup(FinalLocation, TargetPawn, 0);
        }
    }
#endif
}

DEFINE_FUNCTION(UFortMissionLibrary::execGiveMissionRewardsToPlayerAsPickups)
{
    P_GET_OBJECT(UObject, Z_Param_WorldContextObject);
    P_GET_STRUCT(FGuid, Z_Param_MissionGUID);
    P_GET_OBJECT(AFortPlayerController, Z_Param_PlayerController);
    P_GET_STRUCT(FVector, Z_Param_StartPosition);
    P_GET_PROPERTY(UFloatProperty, Z_Param_Radius);
    P_GET_PROPERTY(UNameProperty, Z_Param_LootTierGroup);
    P_GET_PROPERTY(UIntProperty, Z_Param_LootTier);
    P_FINISH;
    P_NATIVE_BEGIN;
    GiveMissionRewardsToPlayerAsPickups(Z_Param_WorldContextObject, Z_Param_MissionGUID, Z_Param_PlayerController, Z_Param_StartPosition, Z_Param_Radius, Z_Param_LootTierGroup, Z_Param_LootTier);
    P_NATIVE_END;
}

AFortPickup* UFortMissionLibrary::SpawnMissionItemPickupInWorld(UObject* WorldContextObject, const FGuid& MissionGuid, UFortWorldItemDefinition* ItemDefinition, int32_t NumberToSpawn, const FVector& Position, const FVector& Direction, int32_t OverrideMaxStackCount)
{
#if WITH_SERVER_CODE
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!World || !ItemDefinition || NumberToSpawn <= 0)
    {
        return nullptr;
    }

    UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
    TArray<uint8_t> EntryStorage;
    EntryStorage.AddZeroed(static_cast<int32_t>(EntryStruct->GetStructureSize()));
    FFortItemEntry* ItemEntry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
    FFortItemEntry::Construct(ItemEntry, ItemDefinition, NumberToSpawn, 0);

    const FRotator SpawnRotation = Direction.Rotation();
    AFortPickup* Pickup = AFortPickup::CreatePickup(World, *ItemEntry, &Position, &SpawnRotation);
    EntryStruct->DestroyStruct(ItemEntry);

    if (Pickup)
    {
        Pickup->SetOptionalMissionGuid(MissionGuid);
        Pickup->TossPickup(Position, nullptr, OverrideMaxStackCount);
    }
    return Pickup;
#else
    return nullptr;
#endif
}

DEFINE_FUNCTION(UFortMissionLibrary::execSpawnMissionItemPickupInWorld)
{
    P_GET_OBJECT(UObject, Z_Param_WorldContextObject);
    P_GET_STRUCT(FGuid, Z_Param_MissionGuid);
    P_GET_OBJECT(UFortWorldItemDefinition, Z_Param_ItemDefinition);
    P_GET_PROPERTY(UIntProperty, Z_Param_NumberToSpawn);
    P_GET_STRUCT(FVector, Z_Param_Position);
    P_GET_STRUCT(FVector, Z_Param_Direction);
    P_GET_PROPERTY(UIntProperty, Z_Param_OverrideMaxStackCount);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<AFortPickup**>(RESULT_PARAM) = SpawnMissionItemPickupInWorld(Z_Param_WorldContextObject, Z_Param_MissionGuid, Z_Param_ItemDefinition, Z_Param_NumberToSpawn, Z_Param_Position, Z_Param_Direction, Z_Param_OverrideMaxStackCount);
    P_NATIVE_END;
}

bool UFortMissionLibrary::GiveMissionSchematicItemDirectlyToPlayer(UObject* WorldContextObject, AFortPlayerController* TargetPlayer, const FGuid& MissionGuid, UFortSchematicItemDefinition* SchematicDefinition)
{
#if WITH_SERVER_CODE
    if (!TargetPlayer || !SchematicDefinition || TargetPlayer->Role != ROLE_Authority || !ClientGivePlayerLocalAccountItem_Implementation)
    {
        return false;
    }

    ClientGivePlayerLocalAccountItem_Implementation(TargetPlayer, SchematicDefinition, 1);

    Reflection::FParams Params(ClientGivePlayerLocalAccountItemFunction, true);
    Params.Set(L"ItemDefinition", static_cast<UFortItemDefinition*>(SchematicDefinition));
    Params.Set(L"Count", 1);
    Params.Call(TargetPlayer);
    return true;
#else
    return false;
#endif
}

DEFINE_FUNCTION(UFortMissionLibrary::execGiveMissionSchematicItemDirectlyToPlayer)
{
    P_GET_OBJECT(UObject, Z_Param_WorldContextObject);
    P_GET_OBJECT(AFortPlayerController, Z_Param_TargetPlayer);
    P_GET_STRUCT(FGuid, Z_Param_MissionGuid);
    P_GET_OBJECT(UFortSchematicItemDefinition, Z_Param_SchematicDefinition);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<bool*>(RESULT_PARAM) = GiveMissionSchematicItemDirectlyToPlayer(Z_Param_WorldContextObject, Z_Param_TargetPlayer, Z_Param_MissionGuid, Z_Param_SchematicDefinition);
    P_NATIVE_END;
}

void UFortMissionLibrary::StopAIEncounter(UObject* WorldContextObject, UFortAIEncounterInfo* ActiveEncounter, EFortObjectiveStatus EncounterStopReason)
{
#if WITH_SERVER_CODE
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (World && ActiveEncounter)
    {
        if (AFortAIDirector* AIDirector = AFortAIDirector::GetCurrent(World))
        {
            AIDirector->StopEncounter(ActiveEncounter, EncounterStopReason);
        }
    }
    else
    {
        UE_LOG(LogFortAIDirector, Warning, TEXT("UFortMissionLibrary::StopAIEncounter: No ActiveEncounter or WorldContext!"));
    }
#endif
}

DEFINE_FUNCTION(UFortMissionLibrary::execStopAIEncounter)
{
    P_GET_OBJECT(UObject, Z_Param_WorldContextObject);
    P_GET_OBJECT(UFortAIEncounterInfo, Z_Param_ActiveEncounter);
    P_GET_PROPERTY(UByteProperty, Z_Param_EncounterStopReason);
    P_FINISH;
    P_NATIVE_BEGIN;
    StopAIEncounter(Z_Param_WorldContextObject, Z_Param_ActiveEncounter, EFortObjectiveStatus{ Z_Param_EncounterStopReason });
    P_NATIVE_END;
}

TArray<ABuildingActor*> UFortMissionLibrary::FindActorsWithTags(UObject* WorldContextObject, const FGameplayTagContainer& Tags)
{
    TArray<ABuildingActor*> Actors;
#if WITH_SERVER_CODE
    // Best guess from the name and Mission_MimicSurvivor's use. Epic's likely asked UFortTaggedActorsManager's index, whose
    // members are stripped (see UFortTaggedActorsManager::FindPlacementActors), so the actors come from the world.
    UWorld* const World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!World || Tags.Num() == 0)
    {
        return Actors;
    }
    for (TObjectIterator<ABuildingActor> It; It; ++It)
    {
        ABuildingActor* const Building = *It;
        if (Building->GetWorld() != World || Building->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || Building->IsPendingKill() || Building->bDestroyed)
        {
            continue;
        }
        const FGameplayTagContainer& StaticTags = Building->StaticGameplayTags;
        if (!Tags.GameplayTags.ContainsByPredicate([&](const FGameplayTag& Tag) { return !StaticTags.HasTag(Tag) && !Building->HasDefaultTag(Tag); }))
        {
            Actors.Add(Building);
        }
    }
    UE_LOG(LogFortMission, Log, TEXT("FindActorsWithTags: %d actor(s) for %s"), Actors.Num(), *GetNameSafe(WorldContextObject));
#endif
    return Actors;
}

DEFINE_FUNCTION(UFortMissionLibrary::execFindActorsWithTags)
{
    P_GET_OBJECT(UObject, Z_Param_WorldContextObject);
    FGameplayTagContainer Z_Param_Out_TagsTemp;
    const FGameplayTagContainer& Z_Param_Out_Tags = P_STACK.StepCompiledInRef<UStructProperty, FGameplayTagContainer>(&Z_Param_Out_TagsTemp);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<TArray<ABuildingActor*>*>(RESULT_PARAM) = FindActorsWithTags(Z_Param_WorldContextObject, Z_Param_Out_Tags);
    P_NATIVE_END;
}

static FNativeFuncPtr TeleportPawnNearLocationOG = nullptr;

// 16.00's exec (0x4DF51B0) is intact and does the teleport here too. Wrapped all the same, the owner's exception for a server
// crash in Epic's own script: GA_NPC_Parent_AttemptToGetUnstuck_Terrestrial, which every animal has, teleports its pawn when its
// move fails and nobody is near. It then hands its parent (GA_NPC_Parent_EQS_Move) the failed move's result, the parent calls
// NPC EQS MoveFailed, and that teleports again, inside itself, until the stack is used up (0xC00000FD). The client has no limit
// on script recursion; Epic's servers most likely had UE4's (RECURSE_LIMIT). At the second teleport of one frame the ability
// loses its destination, so its script goes the way it has for that (QueryAndMove): another query, another move, later.
DEFINE_FUNCTION(UFortMissionLibrary::execTeleportPawnNearLocation)
{
    UObject* const Caller = static_cast<FFrame*>(TheStack)->Object;
    TeleportPawnNearLocationOG(Context, TheStack, RESULT_PARAM);
    UClass* const CallerClass = Caller ? Caller->GetClass() : nullptr;
    UProperty* const PawnProperty = CallerClass && CallerClass->FindPropertyByName(FName(L"CanTeleportToFixNavigation", FNAME_Find)) ? CallerClass->FindPropertyByName(FName(L"NPC ActivatingFortAIPawn", FNAME_Find)) : nullptr;
    UProperty* const DestinationProperty = PawnProperty ? CallerClass->FindPropertyByName(FName(L"MoveDestinationLocation", FNAME_Find)) : nullptr;
    AActor* const Pawn = DestinationProperty ? *PawnProperty->ContainerPtrToValuePtr<AActor*>(Caller) : nullptr;
    UWorld* const World = Pawn ? Pawn->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    static FWeakObjectPtr LastCaller;
    static float LastTime = -1.0f;
    if (LastCaller.Get() == Caller && LastTime == World->GetTimeSeconds())
    {
        *DestinationProperty->ContainerPtrToValuePtr<FVector>(Caller) = FVector(0.0f, 0.0f, 0.0f);
        UE_LOG(LogFortMission, Verbose, TEXT("%s's move out of where it is stuck failed: it looks for another"), *reinterpret_cast<UObject*>(Pawn)->GetName());
    }
    LastCaller = FWeakObjectPtr(Caller);
    LastTime = World->GetTimeSeconds();
}

void UFortMissionLibrary::HookNatives()
{
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        return;
    }

    if (UFunction* Function = StaticFunction_SpawnAndCollectPlayerPickups())
    {
        Function->SetNativeFunc(&execSpawnAndCollectPlayerPickups);
        UE_LOG(LogFort, Log, TEXT("Hook UFortMissionLibrary::SpawnAndCollectPlayerPickups: native"));
    }
    // GiveMissionRewardsToPlayer's roll went with the rest of the loot code where the build's PickLootDrops is cut (1.2
    // on): 7.10's (0x10DC270, from its exec 0x162C210) only formats the reward's title and description texts and gives
    // nothing, so Frostnite's starting kit never came (#491). Cert's still rolls (the loot package pick and its FindRow
    // context, "UFortLootPackage::PickLootDrops", are in the build), and is left alone.
    if (UFunction* Function = FindStaticFunction_GiveMissionRewardsToPlayer(); Function && Finder::StringRefs(L"UFortLootPackage::PickLootDrops").empty())
    {
        Function->SetNativeFunc(&execGiveMissionRewardsToPlayer);
        UE_LOG(LogFort, Log, TEXT("Hook UFortMissionLibrary::GiveMissionRewardsToPlayer: native"));
    }
    if (UFunction* Function = StaticFunction_GiveMissionRewardsToPlayerAsPickups())
    {
        Function->SetNativeFunc(&execGiveMissionRewardsToPlayerAsPickups);
        UE_LOG(LogFort, Log, TEXT("Hook UFortMissionLibrary::GiveMissionRewardsToPlayerAsPickups: native"));
    }
    if (UFunction* Function = StaticFunction_SpawnMissionItemPickupInWorld())
    {
        Function->SetNativeFunc(&execSpawnMissionItemPickupInWorld);
        UE_LOG(LogFort, Log, TEXT("Hook UFortMissionLibrary::SpawnMissionItemPickupInWorld: native"));
    }
    if (UFunction* Function = StaticFunction_StopAIEncounter())
    {
        Function->SetNativeFunc(&execStopAIEncounter);
        UE_LOG(LogFort, Log, TEXT("Hook UFortMissionLibrary::StopAIEncounter: native"));
    }
#if WITH_SERVER_CODE
    // 14.00's exec (0x307E830) steps the two parameters and calls the empty-array stub.
    if (UFunction* Function = FindStaticFunction_FindActorsWithTags(); Function && Function->NumParms == 3 && Finder::HasStrippedBody(Function, &Finder::IsEmptyArrayReturn))
    {
        Function->SetNativeFunc(&execFindActorsWithTags);
        UE_LOG(LogFort, Log, TEXT("Hook UFortMissionLibrary::FindActorsWithTags: native"));
    }
#endif

    ClientGivePlayerLocalAccountItemFunction = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerController:ClientGivePlayerLocalAccountItem");
    const int32_t LocalAccountItemIndex = Finder::ImplementationIndex(ClientGivePlayerLocalAccountItemFunction);
    UObject* PlayerControllerDefault = LocalAccountItemIndex >= 0 ? AFortPlayerController::StaticClass()->GetDefaultObject(false) : nullptr;
    if (!PlayerControllerDefault)
    {
        UE_LOG(LogFort, Error, TEXT("Finder: AFortPlayerController::ClientGivePlayerLocalAccountItem_Implementation slot not found"));
        return;
    }
    ClientGivePlayerLocalAccountItem_Implementation = reinterpret_cast<decltype(ClientGivePlayerLocalAccountItem_Implementation)>((*reinterpret_cast<void***>(PlayerControllerDefault))[LocalAccountItemIndex]);

    if (UFunction* Function = StaticFunction_GiveMissionSchematicItemDirectlyToPlayer())
    {
        Function->SetNativeFunc(&execGiveMissionSchematicItemDirectlyToPlayer);
        UE_LOG(LogFort, Log, TEXT("Hook UFortMissionLibrary::GiveMissionSchematicItemDirectlyToPlayer: native"));
    }
#if WITH_SERVER_CODE
    if (UFunction* const Function = Finder::HasColdPieces() ? FindStaticFunction_TeleportPawnNearLocation() : nullptr; Function && !TeleportPawnNearLocationOG)
    {
        TeleportPawnNearLocationOG = Function->GetNativeFunc();
        Function->SetNativeFunc(&execTeleportPawnNearLocation);
        UE_LOG(LogFort, Log, TEXT("Hook UFortMissionLibrary::TeleportPawnNearLocation: native"));
    }
#endif
}
