#include "pch.h"
#include "Creative/FortCreativePersistenceComponent.h"
#include "Creative/FortPlayerSaveComponent.h"
#include "Creative/FortVolume.h"
#include "Finder.h"
#include "GameFramework/PlayerState.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Logging/LogMacros.h"
#include "Minigame/FortMinigame.h"
#include "Natives.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerState.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/StructOnScope.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCreativePersistence, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortCreativePersistence)

static AFortPlayerController* ControllerOf(AFortPlayerState* PlayerState)
{
    AActor* const Owner = PlayerState ? reinterpret_cast<AActor*>(PlayerState)->GetOwner() : nullptr;
    return Owner ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Owner)) : nullptr;
}

// Whether OutEntry holds a save of the player's. A player whose save couldn't be had has none, as one who never saved.
bool UFortCreativePersistenceComponent::GetPlayerData(AFortPlayerState* PlayerState, AFortMinigame* Minigame, FFortInventory_SaveEntry& OutEntry) const
{
    AFortVolume* const Volume = Minigame ? static_cast<AFortVolume*>(Minigame->Volume) : nullptr;
    UActorComponent* const PlayerSaveComponent = Volume ? static_cast<UActorComponent*>(Volume->PlayerSaveComponent) : nullptr;
    if (!PlayerSaveComponent || !PlayerState)
    {
        return false;
    }
    GetData(PlayerSaveComponent, &reinterpret_cast<APlayerState*>(PlayerState)->GetMember_UniqueId(), nullptr, &OutEntry);
    const FDateTime& SavedAt = OutEntry.MostRecentUseTime;
    return SavedAt.GetTicks() != 0;
}

void UFortCreativePersistenceComponent::LoadPlayersDataNeededBeforeSpawn(AFortMinigame* Minigame)
{
#if WITH_SERVER_CODE
    // Who still waited for their save when the last game ended gets it from this one's loads.
    static_cast<TStructArray<FPendingToApplyData>&>(PendingToApplyData).Empty();
    const FFortInventory_SaveEntrySettings& Settings = SaveEntrySettings;
    AFortVolume* const Volume = Minigame ? static_cast<AFortVolume*>(Minigame->Volume) : nullptr;
    if (!Volume || (!Settings.bIncludeCheckpoints && !Settings.bIncludePlayerLocation))
    {
        return;
    }
    for (AFortPlayerState* const PlayerState : Minigame->GetParticipatingPlayers())
    {
        FStructOnScope Storage(FFortInventory_SaveEntry::StaticStruct());
        FFortInventory_SaveEntry& SaveEntry = *reinterpret_cast<FFortInventory_SaveEntry*>(Storage.GetStructMemory());
        if (!GetPlayerData(PlayerState, Minigame, SaveEntry))
        {
            continue;
        }
        if (Settings.bIncludeCheckpoints && SaveEntry.Checkpoints.bHasBeenStored)
        {
            UpdateCheckpointsFromSave(this, PlayerState, Minigame, &SaveEntry.Checkpoints.GetMember_CheckpointsList());
        }
        const FFortInventory_SaveEntryTransform& Saved = SaveEntry.PlayerTransform;
        if (Settings.bIncludePlayerLocation && Saved.bHasBeenStored)
        {
            const FTransform VolumeTransform = reinterpret_cast<AActor*>(Volume)->GetTransform();
            const FVector Location = VolumeTransform.TransformPosition(Saved.LocationValue);
            if (Volume->ContainsLocation(Location))
            {
                Minigame->AddPlayerPersistentStartPoint(reinterpret_cast<APlayerState*>(PlayerState)->UniqueId, Location, VolumeTransform.Rotation * static_cast<FQuat>(Saved.RotationValue));
            }
        }
    }
#endif
}

void UFortCreativePersistenceComponent::LoadPlayersDataNeededAfterSpawn(AFortMinigame* Minigame)
{
#if WITH_SERVER_CODE
    for (AFortPlayerState* const PlayerState : Minigame ? Minigame->GetParticipatingPlayers() : TArray<AFortPlayerState*>())
    {
        FStructOnScope Storage(FFortInventory_SaveEntry::StaticStruct());
        FFortInventory_SaveEntry& SaveEntry = *reinterpret_cast<FFortInventory_SaveEntry*>(Storage.GetStructMemory());
        if (GetPlayerData(PlayerState, Minigame, SaveEntry))
        {
            ApplyPlayerData(PlayerState, SaveEntry, Minigame);
        }
    }
#endif
}

void UFortCreativePersistenceComponent::LoadPlayerRelatedData(AFortPlayerState* PlayerState, AFortMinigame* Minigame)
{
#if WITH_SERVER_CODE
    FStructOnScope Storage(FFortInventory_SaveEntry::StaticStruct());
    FFortInventory_SaveEntry& SaveEntry = *reinterpret_cast<FFortInventory_SaveEntry*>(Storage.GetStructMemory());
    if (!GetPlayerData(PlayerState, Minigame, SaveEntry))
    {
        return;
    }
    const FFortInventory_SaveEntrySettings& Settings = SaveEntrySettings;
    if (Settings.bIncludeCheckpoints && SaveEntry.Checkpoints.bHasBeenStored)
    {
        UpdateCheckpointsFromSave(this, PlayerState, Minigame, &SaveEntry.Checkpoints.GetMember_CheckpointsList());
    }
    ApplyPlayerData(PlayerState, SaveEntry, Minigame);
    // 🟡 A player already in the game goes to the saved place at once (at a game's start it is where they start).
    AFortVolume* const Volume = Minigame->Volume;
    AFortPlayerPawn* const Pawn = PlayerState->GetCurrentPawn();
    const FFortInventory_SaveEntryTransform& Saved = SaveEntry.PlayerTransform;
    if (Pawn && !Pawn->bIsDying && Settings.bIncludePlayerLocation && Saved.bHasBeenStored && !Minigame->IsPlayerTeleportingOrRespawningForGameplay(PlayerState))
    {
        const FTransform VolumeTransform = reinterpret_cast<AActor*>(Volume)->GetTransform();
        const FVector Location = VolumeTransform.TransformPosition(Saved.LocationValue);
        if (Volume->ContainsLocation(Location) && !Pawn->GetVehicleActor())
        {
            reinterpret_cast<AActor*>(Pawn)->TeleportTo(Location, (VolumeTransform.Rotation * static_cast<FQuat>(Saved.RotationValue)).Rotator());
        }
    }
#endif
}

// Gone from every build (21.40 too): the members of the entry as the build's own StorePlayerRelatedData fills them (0x46A7164), each
// where the device's options still ask for it.
void UFortCreativePersistenceComponent::ApplyPlayerData(AFortPlayerState* PlayerState, const FFortInventory_SaveEntry& SaveEntry, AFortMinigame* Minigame)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = ControllerOf(PlayerState);
    if (!PlayerController)
    {
        return;
    }
    AFortPlayerPawn* const Pawn = PlayerState->GetCurrentPawn();
    if (!Pawn || Pawn->bIsDying || Minigame->IsPlayerTeleportingOrRespawningForGameplay(PlayerState))
    {
        // While a player is in PendingToApplyData the build stores nothing of theirs (0x4E1F7B0), so the save stays until they have it.
        TStructArray<FPendingToApplyData>& Pending = PendingToApplyData;
        for (int32_t Index = Pending.Num() - 1; Index >= 0; --Index)
        {
            // The newest load is the one they get.
            const AFortPlayerController* const Waiting = Pending[Index].PlayerController.Get();
            if (!Waiting || Waiting == PlayerController)
            {
                Pending.RemoveAt(Index);
            }
        }
        FPendingToApplyData& Entry = Pending.AddDefaulted();
        Entry.PlayerController = TWeakObjectPtr<AFortPlayerController>(PlayerController);
        Entry.PlayerState = TWeakObjectPtr<AFortPlayerState>(PlayerState);
        Entry.Minigame = TWeakObjectPtr<AFortMinigame>(Minigame);
        static_cast<UScriptStruct*>(FFortInventory_SaveEntry::StaticStruct())->CopyScriptStruct(&Entry.GetMember_SaveEntry(), &SaveEntry);
        static_cast<FMulticastScriptDelegate&>(Minigame->OnPawnTeleportedForMinigame).AddUniqueDynamic(this, StaticFunction_OnPlayerPawnFinishedTeleported()->GetFName());
        static_cast<FMulticastScriptDelegate&>(Minigame->OnMinigamePlayerSpawned).AddUniqueDynamic(this, SpawnedFunction->GetFName());
        UE_LOG(LogFortCreativePersistence, Log, TEXT("%s gets their save back once they have spawned"), *reinterpret_cast<APlayerState*>(PlayerState)->GetPlayerName());
        return;
    }

    const FFortInventory_SaveEntrySettings& Settings = SaveEntrySettings;
    // The team and the class first: both give the player items of their own, which the saved ones replace.
    if (Settings.bIncludeTeamIndex && SaveEntry.TeamIndex.bHasBeenStored)
    {
        Minigame->SetTeamForPlayer(PlayerState, SaveEntry.TeamIndex.Value);
    }
    if (Settings.bIncludeClassSlot && SaveEntry.ClassSlot.bHasBeenStored)
    {
        Minigame->SetClassSlotForPlayer(PlayerState, SaveEntry.ClassSlot.Value, FScriptDelegate(), false, false, false, 0.0f);
    }
    if (Settings.bIncludeMinigameStats && SaveEntry.MinigameStats.bHasBeenStored)
    {
        const TStructArray<FFortInventory_PlayerStatEntry>& Stats = SaveEntry.MinigameStats.PlayerStatsList;
        for (int32_t Index = 0; Index < Stats.Num(); ++Index)
        {
            Minigame->RestoreStatForPlayer(PlayerState, Stats[Index].StatFilter, Stats[Index].Value);
        }
    }
    if (Settings.bIncludeInventory && SaveEntry.Items.bHasBeenStored)
    {
        ApplyItems(PlayerController, SaveEntry);
    }
    if (Settings.bIncludeHealthAndShield && SaveEntry.Health.bHasBeenStored && SaveEntry.Health.Value > 0.0f)
    {
        Pawn->SetHealth(FMath::Min(static_cast<float>(SaveEntry.Health.Value), Pawn->GetMaxHealth()));
    }
    if (Settings.bIncludeHealthAndShield && SaveEntry.Shield.bHasBeenStored)
    {
        Pawn->SetShield(FMath::Min(static_cast<float>(SaveEntry.Shield.Value), Pawn->GetMaxShield()));
    }
    UE_LOG(LogFortCreativePersistence, Log, TEXT("%s has their save back (team %d, class %d, stats %d, items %d, health %d)"), *reinterpret_cast<APlayerState*>(PlayerState)->GetPlayerName(),
        SaveEntry.TeamIndex.bHasBeenStored ? SaveEntry.TeamIndex.Value : -1, SaveEntry.ClassSlot.bHasBeenStored ? SaveEntry.ClassSlot.Value : -1,
        SaveEntry.MinigameStats.bHasBeenStored ? SaveEntry.MinigameStats.PlayerStatsList.Num() : -1, SaveEntry.Items.bHasBeenStored ? SaveEntry.Items.FortItemEntries.Num() : -1,
        SaveEntry.Health.bHasBeenStored ? static_cast<int32_t>(SaveEntry.Health.Value) : -1);

    struct FOnPlayerDataLoadedParms
    {
        AFortPlayerController* FortPlayerController;
    } Parms{ PlayerController };
    static_cast<FMulticastScriptDelegate&>(OnPlayerDataLoaded).ProcessMulticastDelegate(&Parms);
#endif
}

// What the build's save takes of an inventory (0x46A7164).
bool UFortCreativePersistenceComponent::IsSavedItem(UObject* ItemDefinition) const
{
    const TArray<UClass*>& NotToSave = ItemClassesNotToSave;
    return ItemDefinition && !NotToSave.Contains(ItemDefinition->GetClass()) && (SaveEntrySettings.bIncludeResources || !ItemDefinition->IsA(UFortResourceItemDefinition::StaticClass()));
}

// The player's items become the saved ones. What they already have just as it was saved stays (their pickaxe, in their hands).
void UFortCreativePersistenceComponent::ApplyItems(AFortPlayerController* PlayerController, const FFortInventory_SaveEntry& SaveEntry) const
{
#if WITH_SERVER_CODE
    AFortInventory* const Inventory = PlayerController->WorldInventory;
    if (!Inventory)
    {
        return;
    }
    const TStructArray<FFortItemEntry>& Saved = SaveEntry.Items.FortItemEntries;
    TArray<int32_t> ToAdd;
    for (int32_t Index = 0; Index < Saved.Num(); ++Index)
    {
        if (IsSavedItem(static_cast<UFortItemDefinition*>(Saved[Index].ItemDefinition)))
        {
            ToAdd.Add(Index);
        }
    }
    // A copy: what is removed leaves the list.
    FFortItemList& ItemList = Inventory->Inventory;
    const TArray<UFortWorldItem*> Items = static_cast<TArray<UFortWorldItem*>&>(ItemList.ItemInstances);
    for (UFortWorldItem* const Item : Items)
    {
        if (!Item || !IsSavedItem(Item->GetItemDefinitionBP()))
        {
            continue;
        }
        const FFortItemEntry& Entry = Item->ItemEntry;
        int32_t Same = INDEX_NONE;
        for (int32_t Index = 0; Index < ToAdd.Num() && Same == INDEX_NONE; ++Index)
        {
            const FFortItemEntry& Candidate = Saved[ToAdd[Index]];
            Same = Candidate.ItemDefinition == Entry.ItemDefinition && Candidate.Count == Entry.Count && Candidate.LoadedAmmo == Entry.LoadedAmmo && Candidate.Level == Entry.Level
                && Candidate.Durability == Entry.Durability ? Index : INDEX_NONE;
        }
        if (Same != INDEX_NONE)
        {
            ToAdd.RemoveAt(Same);
        }
        else
        {
            Inventory->RemoveWorldItem(Item);
        }
    }
    for (const int32_t Index : ToAdd)
    {
        Inventory->AddWorldItemCopy(PlayerController, Saved[Index], Saved[Index].Count, 1);
    }
#endif
}

void UFortCreativePersistenceComponent::OnPlayerPawnFinishedTeleported(AFortPlayerPawn* FortPlayerPawn)
{
    AController* const Controller = FortPlayerPawn ? static_cast<AController*>(reinterpret_cast<APawn*>(FortPlayerPawn)->Controller) : nullptr;
    OnPlayerPawnSpawnedApplyData(Controller ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Controller)) : nullptr);
}

void UFortCreativePersistenceComponent::OnPlayerPawnSpawnedApplyData(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    TStructArray<FPendingToApplyData>& Pending = PendingToApplyData;
    for (int32_t Index = 0; PlayerController && Index < Pending.Num(); ++Index)
    {
        if (Pending[Index].PlayerController.Get() != PlayerController)
        {
            continue;
        }
        AFortPlayerState* const PlayerState = Pending[Index].PlayerState.Get();
        AFortMinigame* const Minigame = Pending[Index].Minigame.Get();
        FStructOnScope Storage(FFortInventory_SaveEntry::StaticStruct());
        FFortInventory_SaveEntry& SaveEntry = *reinterpret_cast<FFortInventory_SaveEntry*>(Storage.GetStructMemory());
        static_cast<UScriptStruct*>(FFortInventory_SaveEntry::StaticStruct())->CopyScriptStruct(&SaveEntry, &Pending[Index].GetMember_SaveEntry());
        Pending.RemoveAt(Index);
        if (PlayerState && Minigame)
        {
            // Still on their way: they wait again, for the next of the two.
            ApplyPlayerData(PlayerState, SaveEntry, Minigame);
        }
        return;
    }
#endif
}

DEFINE_FUNCTION(UFortCreativePersistenceComponent::execLoadPlayerRelatedData)
{
    P_GET_OBJECT(AFortPlayerState, Z_Param_PlayerState);
    P_GET_OBJECT(AFortMinigame, Z_Param_Minigame);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCreativePersistenceComponent*>(Context)->LoadPlayerRelatedData(Z_Param_PlayerState, Z_Param_Minigame);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCreativePersistenceComponent::execLoadPlayersDataNeededBeforeSpawn)
{
    P_GET_OBJECT(AFortMinigame, Z_Param_Minigame);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCreativePersistenceComponent*>(Context)->LoadPlayersDataNeededBeforeSpawn(Z_Param_Minigame);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCreativePersistenceComponent::execLoadPlayersDataNeededAfterSpawn)
{
    P_GET_OBJECT(AFortMinigame, Z_Param_Minigame);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCreativePersistenceComponent*>(Context)->LoadPlayersDataNeededAfterSpawn(Z_Param_Minigame);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCreativePersistenceComponent::execOnPlayerPawnFinishedTeleported)
{
    P_GET_OBJECT(AFortPlayerPawn, Z_Param_FortPlayerPawn);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCreativePersistenceComponent*>(Context)->OnPlayerPawnFinishedTeleported(Z_Param_FortPlayerPawn);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCreativePersistenceComponent::execOnPlayerPawnSpawnedApplyData)
{
    P_GET_OBJECT(AFortPlayerController, Z_Param_SpawningPlayer);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCreativePersistenceComponent*>(Context)->OnPlayerPawnSpawnedApplyData(Z_Param_SpawningPlayer);
    P_NATIVE_END;
}

void UFortCreativePersistenceComponent::HookNatives()
{
#if WITH_SERVER_CODE
    if (!UFortPlayerSaveComponent::IsAvailable())
    {
        return;
    }
    UFunction* const Load = FindStaticFunction_LoadPlayerRelatedData();
    UFunction* const Before = FindStaticFunction_LoadPlayersDataNeededBeforeSpawn();
    UFunction* const After = FindStaticFunction_LoadPlayersDataNeededAfterSpawn();
    UFunction* const Teleported = FindStaticFunction_OnPlayerPawnFinishedTeleported();
    const bool bReflected = Load && Before && After && Teleported && FFortInventory_SaveEntry::StaticStruct() && FPendingToApplyData::StaticStruct()
        && (Natives::FFrame_Step || Finder::ResolveScriptFrame());
    // std::vector: the Finder's own returns. All three execs hold the loop's body: the entry made, read and destroyed. After's ends with
    // those three calls (0x4E1EB86: 0x46A277C, 0x46B6564, 0x46A29CC); Before's (0x4E1ECF1) has the checkpoints (0x46BED90) next after the read.
    const auto AfterCalls = bReflected ? Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(After->GetNativeFunc())) : decltype(Finder::DecodedDirectCalls(0))();
    const auto BeforeCalls = bReflected ? Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(Before->GetNativeFunc())) : decltype(Finder::DecodedDirectCalls(0))();
    const uintptr_t Make = AfterCalls.size() >= 3 ? AfterCalls[AfterCalls.size() - 3].second : 0;
    const uintptr_t Read = Make ? AfterCalls[AfterCalls.size() - 2].second : 0;
    uintptr_t Checkpoints = 0;
    for (size_t Index = 1; Read && Index + 1 < BeforeCalls.size(); ++Index)
    {
        if (BeforeCalls[Index].second == Read && BeforeCalls[Index - 1].second == Make)
        {
            Checkpoints = BeforeCalls[Index + 1].second;
        }
    }
    const UFunction* const Signature = Checkpoints && AFortMinigame::HasOnMinigamePlayerSpawned() && Finder::ResolveClassFunctionMap()
        ? AFortMinigame::StaticClass()->FindDelegateSignature(L"OnMinigamePlayerSpawned") : nullptr;
    SpawnedFunction = Signature ? StaticClass()->AddNativeFunction(L"OnPlayerPawnSpawnedApplyData", &execOnPlayerPawnSpawnedApplyData, Signature) : nullptr;
    if (!SpawnedFunction)
    {
        UE_LOG(LogFortCreativePersistence, Error, TEXT("Finder: UFortCreativePersistenceComponent::ApplyPlayerData not restored (natives %s, the save's reader %s, checkpoints %s), so the Save Point device gives nothing back"),
            bReflected ? L"found" : L"not found", Read ? L"found" : L"not found", Checkpoints ? L"found" : L"not found");
        return;
    }
    GetData = reinterpret_cast<decltype(GetData)>(Read);
    UpdateCheckpointsFromSave = reinterpret_cast<decltype(UpdateCheckpointsFromSave)>(Checkpoints);
    Load->SetNativeFunc(&execLoadPlayerRelatedData);
    Before->SetNativeFunc(&execLoadPlayersDataNeededBeforeSpawn);
    After->SetNativeFunc(&execLoadPlayersDataNeededAfterSpawn);
    Teleported->SetNativeFunc(&execOnPlayerPawnFinishedTeleported);
    UE_LOG(LogFortCreativePersistence, Log, TEXT("Finder: UFortCreativePersistenceComponent's loads dropped what they read, restored (the save's reader 0x%llX, checkpoints 0x%llX)"),
        Read - Finder::ImageBase(), Checkpoints - Finder::ImageBase());
#endif
}

void UFortVolumePersistenceOptions::UpdateAllowPlayerToClearData()
{
    // 🟡 Any device that lets them is enough.
    bool bAllow = false;
    for (const auto& [Component, bComponentAllows] : GetOptionsMap())
    {
        bAllow = bAllow || (Component && bComponentAllows);
    }
    bAllowPlayerToClearData = bAllow;
}

void UFortVolumePersistenceOptions::RegistryFortCreativePersistenceComponent(UFortCreativePersistenceComponent* Component, bool bComponentAllowsPlayerToClearData)
{
    if (Component)
    {
        GetOptionsMap().FindOrAdd(static_cast<UObject*>(Component)) = bComponentAllowsPlayerToClearData;
        UpdateAllowPlayerToClearData();
    }
}

void UFortVolumePersistenceOptions::UnregistryFortCreativePersistenceComponent(UFortCreativePersistenceComponent* Component)
{
    GetOptionsMap().Remove(static_cast<UObject*>(Component));
    UpdateAllowPlayerToClearData();
}

UFortCreativePersistenceComponent* UFortVolumePersistenceOptions::GetFirstOrderedPersistenceComponent() const
{
    for (const auto& [Component, bComponentAllows] : GetOptionsMap())
    {
        if (Component)
        {
            return static_cast<UFortCreativePersistenceComponent*>(Component);
        }
    }
    return nullptr;
}

// FFortCreativePersistenceOptions as its parameter: the struct is its bAllowPlayerToClearData alone.
struct FFortCreativePersistenceOptionsParam
{
    bool bAllowPlayerToClearData = false;
    uint8_t Rest[15] = {};
};

// UpdatePersistenceComponent's too: both put the component's options in the map.
DEFINE_FUNCTION(UFortVolumePersistenceOptions::execRegistryFortCreativePersistenceComponent)
{
    P_GET_OBJECT(UFortCreativePersistenceComponent, Z_Param_Component);
    P_GET_STRUCT(FFortCreativePersistenceOptionsParam, Z_Param_Options);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortVolumePersistenceOptions*>(Context)->RegistryFortCreativePersistenceComponent(Z_Param_Component, Z_Param_Options.bAllowPlayerToClearData);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortVolumePersistenceOptions::execUnregistryFortCreativePersistenceComponent)
{
    P_GET_OBJECT(UFortCreativePersistenceComponent, Z_Param_Component);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortVolumePersistenceOptions*>(Context)->UnregistryFortCreativePersistenceComponent(Z_Param_Component);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortVolumePersistenceOptions::execGetFirstOrderedPersistenceComponent)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<UFortCreativePersistenceComponent**>(RESULT_PARAM) = static_cast<UFortVolumePersistenceOptions*>(Context)->GetFirstOrderedPersistenceComponent();
    P_NATIVE_END;
}

void UFortVolumePersistenceOptions::HookNatives()
{
#if WITH_SERVER_CODE
    UFunction* const Registry = UFortPlayerSaveComponent::IsAvailable() && Member_FortCreativePersistenceOptionsMap.IsAvailable() ? FindStaticFunction_RegistryFortCreativePersistenceComponent() : nullptr;
    UFunction* const Update = Registry ? FindStaticFunction_UpdatePersistenceComponent() : nullptr;
    UFunction* const Unregistry = Update ? FindStaticFunction_UnregistryFortCreativePersistenceComponent() : nullptr;
    UFunction* const GetFirst = Unregistry ? FindStaticFunction_GetFirstOrderedPersistenceComponent() : nullptr;
    if (!GetFirst || !Finder::ExecHasNoBody(Registry))
    {
        return;
    }
    Registry->SetNativeFunc(&execRegistryFortCreativePersistenceComponent);
    Update->SetNativeFunc(&execRegistryFortCreativePersistenceComponent);
    Unregistry->SetNativeFunc(&execUnregistryFortCreativePersistenceComponent);
    GetFirst->SetNativeFunc(&execGetFirstOrderedPersistenceComponent);
    UE_LOG(LogFortCreativePersistence, Log, TEXT("Hook UFortVolumePersistenceOptions: its stripped natives (the Save Point devices' options)"));
#endif
}
