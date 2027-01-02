#pragma once

#include "Components/ActorComponent.h"
#include "Containers/ScriptMap.h"
#include "Containers/UnrealString.h"
#include "GameFramework/OnlineReplStructs.h"
#include "Internationalization/Text.h"
#include "Reflection.h"
#include "StructArray.h"
#include "Templates/Function.h"
#include "Misc/DateTime.h"
#include "UObject/AssetPtr.h"
#include "UObject/PrimaryAssetId.h"
#include "UObject/ScriptDelegates.h"

#include <cstdint>

class AActor;
class AFortPlayerController;
class AFortVolume;
class UAsyncTaskQueue;
class UFortCreativeRealEstatePlotItem;

// The result the island's async steps report (7.00's FAsyncTaskResult): bSucceeded, and an ErrorCode and ErrorMessage.
struct FAsyncTaskResult
{
    DefineUnrealStruct(FAsyncTaskResult, FortniteGame)

public:
    DefineUProperty(bool, bSucceeded)
    DefineUProperty(FString, ErrorCode)
};

// An island's edit permissions (from 7.00): Permission (EFortCreativePlotPermission: Private 0, Public 1, everyone may
// edit) and the account ids that may edit it while it is Private. 7.30 keeps them per island, on its
// UFortLevelSaveComponent (PlotPermissions); 7.00 to 7.20 on the player's creative profile, one set for all their islands.
struct FFortCreativePlotPermissionData
{
    DefineUnrealStruct(FFortCreativePlotPermissionData, FortniteGame)

public:
    DefineUProperty(uint8_t, Permission)
    DefineUProperty(TArray<FString>, WhiteList)
};

// A text in one locale (8.20+; FLocalizedStringPair): the links service's and an island's description.
struct FLocalizedStringPair
{
    DefineUnrealStruct(FLocalizedStringPair, FortniteGame)

public:
    DefineUProperty(FString, Locale)
    DefineUProperty(FString, TextLiteral)
};

// A link's matchmaking (12.50 CL-13137020 FCreativeLoadedLinkData +0xE0, size 0x30): what the client's Matchmaking Portal
// checks before it queues (UFortControllerComponent_Portal::CanInitiatePortalMatchmkaing, 0x1CCA0B0 -> 0x1F00820: the
// party no bigger than PlayerCount, or PlayersPerTeam for MmsType respect_parties). The links service sends it as the
// link's metadata.matchmaking (the client's link reader, 0x1EBA390, converts that object into this struct).
struct FCreativeIslandMatchmakingSettings
{
    DefineUnrealStruct(FCreativeIslandMatchmakingSettings, FortniteGame)

public:
    DefineUProperty(int32_t, MinimumNumberOfPlayers)
    DefineUProperty(int32_t, MaximumNumberOfPlayers)
    DefineUProperty(FString, MmsType)
    DefineUProperty(int32_t, PlayerCount)
    DefineUProperty(int32_t, NumberOfTeams)
    DefineUProperty(int32_t, PlayersPerTeam)
    DefineUProperty(bool, bAllowJoinInProgress)
    // 14.60 (CL-14786821, +0x18): the playlist the link is played with.
    DefineUProperty(FString, Override_Playlist)
    static bool HasOverridePlaylist() { return Member_Override_Playlist.IsAvailable(); }
    static bool IsAvailable()
    {
        return StaticStruct() && Member_MinimumNumberOfPlayers.IsAvailable() && Member_MaximumNumberOfPlayers.IsAvailable() && Member_MmsType.IsAvailable()
            && Member_PlayerCount.IsAvailable() && Member_NumberOfTeams.IsAvailable() && Member_PlayersPerTeam.IsAvailable() && Member_bAllowJoinInProgress.IsAvailable();
    }
};

// The published island a volume holds (from 7.10; 21.40's FCreativeLoadedLinkData): its code (Mnemonic) and, from
// 8.00, the rest of its link. The game's mnemonic load fills it from the links service's answer and empties it for an
// island with no link (8.20 0x11EF4D0, LoadedLinkData at +0x280).
struct FCreativeLoadedLinkData
{
    DefineUnrealStruct(FCreativeLoadedLinkData, FortniteGame)

public:
    DefineUProperty(FString, Mnemonic)
    // The island's description, which the island menu's Description tab shows (checked on 10.40: UFortCreativeMoreInfoPanel::
    // InitializeData, 0x3A5D3B0: the name box from LinkTitle, the three description lines from IslandIntroduction split
    // at line breaks). 8.20+ keep them per locale (FLocalizedStringPair; the client picks its culture's, else the first);
    // 7.10 to 8.00 as plain strings, which the *String members resolve to there.
    DefineUStructArrayProperty(FLocalizedStringPair, LinkTitle)
    DefineUStructArrayProperty(FLocalizedStringPair, LinkTagline)
    DefineUStructArrayProperty(FLocalizedStringPair, IslandIntroduction)
    DefineRenamedUProperty(FString, LinkTitleString, LinkTitle)
    DefineRenamedUProperty(FString, LinkTaglineString, LinkTagline)
    DefineRenamedUProperty(FString, IslandIntroductionString, IslandIntroduction)
    DefineOptionalUProperty(FString, LinkYoutubeId)
    // The island's tags (in 14.50 to 15.30). The publish menu counts these, not the plot item's, against its
    // NumTagsRequiredToPublish (15.21 0x5B97040, through 0x2566F10).
    DefineOptionalUProperty(TArray<FString>, DescriptionTags)
    DefineUProperty(FString, CreatorName)
    DefineUProperty(FString, SupportCode)
    DefineUProperty(int32_t, Version)
    DefineUProperty(FString, ImageUrl)
    DefineUProperty(FString, IslandType)
    DefineUProperty(FString, QuestContextTag)
    DefineUProperty(FString, AccountId)
    // 12.10+ (the Matchmaking Portal's).
    DefineUStructProperty(FCreativeIslandMatchmakingSettings, MatchmakingSettings)
    // The rest of the link as 11.01's SetLoadedLinkData fills it.
    static bool HasCreator()
    {
        return Member_CreatorName.IsAvailable() && Member_SupportCode.IsAvailable() && Member_Version.IsAvailable() && Member_ImageUrl.IsAvailable()
            && Member_IslandType.IsAvailable() && Member_QuestContextTag.IsAvailable() && Member_AccountId.IsAvailable();
    }
    static bool HasLocalizedDescription() { return Member_LinkTitle.IsAvailable() && Member_LinkTagline.IsAvailable() && Member_IslandIntroduction.IsAvailable(); }
    static bool HasStringDescription() { return Member_LinkTitleString.IsAvailable() && Member_LinkTaglineString.IsAvailable() && Member_IslandIntroductionString.IsAvailable(); }
    // Core's (the links service's FOnlineLinkInfo conversion is the online subsystem's, which Core's backend calls
    // replace): the members 11.01's SetLoadedLinkData fills, from a links service answer (an empty one empties them).
    // False where the build's struct lacks them (before 8.20).
    bool SetFromLink(const FString& LinkJson);
};

// The MCP's answer to a profile command (UMcpProfileGroup's FMcpQueryResult): bSucceeded is its first member.
struct FMcpQueryResult;

// A Creative island's template (from 7.00; Temperate_Medium: "Island {islandIndex}", its BasePlayset and size).
class UFortCreativeRealEstatePlotItemDefinition : public UObject
{
    DefineUnrealClass(UFortCreativeRealEstatePlotItemDefinition, FortniteGame)

public:
    DefineUProperty(FText, UIDisplayName)
    // The island's playset (7.10 passes it to UFortLevelSaveComponent::OnAsyncLoadingOfPlaysetComplete).
    DefineUProperty(TAssetPtr<UObject>, BasePlayset)
    // The title file a restricted plot loads its record from (BeginRestrictedPlotLoad's title file step: "FeaturedIsland3.island"
    // for 11.00's featured rifts; empty on the hub's S11_Hub_01).
    DefineOptionalUProperty(FString, InitialSaveFileName)
};

// A row of UGameDataBR::CreativeRealEstatePlotTable: an island template, and whether players can make it.
struct FFortRealEstatePlotItemTableRow
{
    DefineUnrealStruct(FFortRealEstatePlotItemTableRow, FortniteGame)
    DefineOptionalUProperty(FPrimaryAssetId, RealEstatePlotItemId)
    DefineOptionalUProperty(bool, bIncluded)

    static bool IsAvailable() { return StaticStruct() && Member_RealEstatePlotItemId.IsAvailable() && Member_bIncluded.IsAvailable(); }
};

// A player's Creative island (from 7.00; the creative profile's CreativePlot items, Temperate_Medium: the island's
// template, its BasePlayset and size). The item's id names the island's file in the DSS. The profile makes its items
// with itself as their outer (UFortMcpProfile's item factory, slot 0x4F 0x113AD80 -> NewObject(this, Class), 0x94C670).
class UFortCreativeRealEstatePlotItem : public UObject
{
    DefineUnrealClass(UFortCreativeRealEstatePlotItem, FortniteGame)

public:
    DefineUProperty(int32_t, IslandIndex)
    DefineUProperty(FString, IslandName)
    // 7.40's (CL-5046157) description, from the item's title, tagline and youtube_video_id attributes (FString there;
    // 7.30's IslandTitle and IslandTagline are FText, so these don't resolve on it).
    DefineOptionalUProperty(FString, IslandTitle)
    DefineOptionalUProperty(FString, IslandTagline)
    DefineOptionalUProperty(FString, YoutubeVideoId)
    DefineOptionalUProperty(FString, IslandInfoLocale)
    // The item's descriptionTags attribute (in 14.50 to 15.30; 15.21's item loader 0x28B9500).
    DefineOptionalUProperty(TArray<FString>, DescriptionTags)
    // 7.30+: the island's own edit permissions, from the item's "permissions" attribute (10.40's loader 0x16DF540).
    DefineUStructProperty(FFortCreativePlotPermissionData, PermissionData)
    static bool HasPermissionData() { return Member_PermissionData.IsAvailable(); }
    DefineOptionalUProperty(FString, IslandIntroduction)
    static bool HasDescription() { return Member_IslandTitle.IsAvailable() && Member_IslandIntroduction.IsAvailable(); }
    // 9.00's publish info and dates (island_code, last_published_version, last_used_date, deleted_at; 10.10's item
    // loader 0x1743F30). DeletedAt is FDateTime::MaxValue for an island that isn't deleted.
    DefineOptionalUProperty(FString, IslandCode)
    DefineOptionalUProperty(int32_t, LastPublishedVersion)
    DefineOptionalUProperty(FDateTime, LastUsedDate)
    DefineOptionalUProperty(FDateTime, DeletedAt)
    bool IsDeleted() const;
    // UFortAccountItem's: the item's template, and its id (the MCP item's instance id), which GetInstanceId returns.
    DefineUProperty(UObject*, ItemDefinition)
    DefineUProperty(FString, InstanceId)
    // The item's id, through UMcpItem's virtual getter (the one ServerLoadPlotForPortal_Implementation names the plot by).
    FString GetItemId() const;
    // The island's name as the player sees it: its own (islandName, once named), else its template's UIDisplayName with
    // its number ("Island 2").
    FText GetIslandDisplayName() const;
    // The plot's playset, from its definition (null without one).
    const TAssetPtr<UObject>* GetBasePlayset() const;
};

// The record of what was built on an island (from 6.20's playspaces): the actors the playset came with and those placed,
// moved or deleted since, which it writes to a buffer (WriteToBuffer, 7.00 0x10941F0) and reads back (ReadFromBuffer).
class ULevelSaveRecord : public UObject
{
    DefineUnrealClass(ULevelSaveRecord, FortniteGame)

public:
    // The file's version; the class default's is the version this build writes (7.00+).
    DefineUProperty(int16_t, SaveVersion)
    // Where the island space stood as the record was written. In the file too; the end of its read puts the space's own place
    // there (ULevelSaveBaseComponent's answer to OnFinishedRead, 15.50 0x2B4BFC0), and the actors are spawned from that.
    DefineUProperty(FVector, Center)
    static bool HasCenter() { return Member_Center.IsAvailable(); }
    // Core's: moves the record's actors by Offset within their island space. Their number.
    int32_t MoveActors(const FVector& Offset);
    // Broadcast once the record's actors are spawned (the component's OnFinishSpawning is bound to it).
    DefineUProperty(FMulticastScriptDelegate, FinishSpawningDelegate)
    // 8.50+ (by actor name; 21.40 by FGuid): the island's settings machine, apart from its other actors.
    DefineUProperty(FScriptMap, VolumeInfoActorRecords)
    // The templates the record's actors share, by id (int32, FActorTemplateRecord), and the actors by name (FName,
    // FActorInstanceRecord, whose layout here is 11.00's; 12.00 keys it by FGuid, FActorInstanceRecordGuid).
    DefineUProperty(FScriptMap, TemplateRecords)
    DefineUProperty(FScriptMap, ActorInstanceRecords)
    static bool HasActorInstanceRecords() { return Member_TemplateRecords.IsAvailable() && Member_ActorInstanceRecords.IsAvailable(); }
    static bool HasVolumeInfoActorRecords() { return Member_VolumeInfoActorRecords.IsAvailable() && Member_FinishSpawningDelegate.IsAvailable(); }
    // The record from a saved file's bytes (Natives::ULevelSaveRecord_ReadFromBuffer). False without the native or
    // when the bytes don't read.
    bool ReadFromBuffer(const TArray<uint8_t>& Bytes);
    // The end of a read, the game's own (Natives::ULevelSaveRecord_NotifyFinishedRead): the records tidied, and
    // OnFinishedRead broadcast, which the component that made the record answers (ULevelSaveBaseComponent::
    // OnFinishedRecordRead: bValidRecord, and on 7.00 the record applied when bApplySaveAfterLoad).
    void NotifyFinishedRead(bool bSucceeded);
    // Its Serialize (see the .cpp).
    static void HookVTables();

private:
    void Serialize(void* Ar);
    static void SerializeHK(ULevelSaveRecord* This, void* Ar);
};

// A prefab, gallery or island. From 7.00 its cooked asset holds the record of its actors.
class UFortPlaysetItemDefinition : public UObject
{
    DefineUnrealClass(UFortPlaysetItemDefinition, FortniteGame)

public:
    DefineUProperty(ULevelSaveRecord*, LevelSaveRecord)
    // A prop playset (11.x on: a gallery, a prefab such as 12.30's PID_019_PG_Farmstead_S_Shack_a) has no LevelSaveRecord:
    // its record is made from its props' (the UFortPlaysetPropItemDefinitions it lists in AssociatedPlaysetProps).
    DefineBitfieldUProperty(bUsePlaysetProps)
    DefineUProperty(TArray<TAssetPtr<UObject>>, AssociatedPlaysetProps)
    DefineUProperty(UObject*, PlaysetPropLevelSaveRecordCollection)
    // An island's level, which its volume streams in.
    DefineUProperty(FSoftObjectPtr, PlaysetToSpawn)
    // TMap<TSoftClassPtr<AActor>, int32>: how many actors of each class the playset's record has.
    DefineUProperty(FScriptMap, ActorClassCount)
    static bool HasActorClassCount() { return Member_ActorClassCount.IsAvailable(); }
    ULevelSaveRecord* GetLevelSaveRecord() const { return Member_LevelSaveRecord.IsAvailable() ? LevelSaveRecord : nullptr; }

    // Loads the props in AssociatedPlaysetProps (21.40 PDB name), so their records can be found by path.
    void LoadPlaysetProps() const;
    // Core's: LevelSaveRecord made from the playset's source level, for a build whose cook left the playset without any
    // record (see the .cpp). True once this call made one; it stays on the playset, so the next call does nothing. False
    // where the playset already has a record, or no level fits (remembered too).
    bool RebuildLevelSaveRecord();
    // Whether RebuildLevelSaveRecord has one to make.
    bool NeedsLevelSaveRecord() const;
    // The same with its levels loaded in the background: true when the record isn't there yet, then OnReady is called once,
    // when it is made or no level fitted. False when there is nothing to wait for (OnReady isn't called). A record no
    // IsWanted asks for any more isn't made, and OnReady is called all the same; without an IsWanted it is always made.
    bool RebuildLevelSaveRecordAsync(UObject* WorldContextObject, TFunction<void()> OnReady, TFunction<bool()> IsWanted = TFunction<bool()>());
    // Core's: any asset loaded in the background, OnReady called once it is in memory or failed to load. False where that
    // can't be asked for (OnReady isn't called).
    static bool LoadAssetAsync(UObject* WorldContextObject, const FString& AssetPath, TFunction<void()> OnReady);
    // The playset's ILevelSaveRecordProvider slot 3 and its PostLoad (see the .cpp).
    static void HookVTables();

private:
    static ULevelSaveRecord* ProvideLevelSaveRecordHK(void* LevelSaveRecordProvider, UObject* Outer);
    void PostLoad();
    static void PostLoadHK(UFortPlaysetItemDefinition* This);
};

// The item a prefab or gallery is given and thrown as (Athena_PlaysetGrenade_Instance_*).
class UFortPlaysetGrenadeItemDefinition : public UObject
{
    DefineUnrealClass(UFortPlaysetGrenadeItemDefinition, FortniteGame)

public:
    DefineUProperty(TAssetPtr<UObject>, PlaysetToSpawn)
    // 21.40 PDB name (13.00: read by ServerAddItemToMoveTool's stripped body); loads it.
    UFortPlaysetItemDefinition* GetPlaysetToSpawn() const;
};

// A single prop of the Creative menu (PPID_*, 11.x on), saved out of the playsets it is part of.
class UFortPlaysetPropItemDefinition : public UObject
{
    DefineUnrealClass(UFortPlaysetPropItemDefinition, FortniteGame)

public:
    DefineUProperty(TArray<TAssetPtr<UObject>>, AssociatedPlaysets)
    // The prop's one actor (PPID_X:PlaysetPropActorSaveRecord).
    DefineUProperty(ULevelSaveRecord*, ActorSaveRecord)
    static bool HasAssociatedPlaysets() { return Member_AssociatedPlaysets.IsAvailable(); }
    // Its PostLoad (see the .cpp).
    static void HookVTables();

private:
    void PostLoad();
    static void PostLoadHK(UFortPlaysetPropItemDefinition* This);
};

// A volume's record of its actors (from 6.20): it keeps the record, saves it on a timer (TimeBetweenSaves) and applies
// it to the world.
class ULevelSaveBaseComponent : public UActorComponent
{
    DefineUnrealClass(ULevelSaveBaseComponent, FortniteGame)
    DefineUFunction(ApplySaveToWorld)
    DefineUFunction(ConstructNewLevelRecord)
    DefineUFunction(SaveOutLevelRecord)
    DefineUFunction(StartPeriodicSaveTimer)
    DefineUFunction(StopPeriodicSaveTimer)
    DefineUFunction(RegisterCreationToRollback)
    DefineUFunction(RegisterNewActor)

public:
    // 7.00: the record is applied as soon as it is read (OnFinishedRecordRead). 7.10 (CL-4667333) drops it, and its
    // OnFinishedRecordRead applies nothing.
    DefineBitfieldUProperty(bApplySaveAfterLoad)
    DefineUProperty(ULevelSaveRecord*, LevelRecord)

    void ApplySaveToWorld();
    // The island load's apply step (10.40+, Natives::ULevelSaveBaseComponent_ApplySaveToWorldAsync): ApplySaveToWorld,
    // returning the record's spawn end for the queue to wait on (null with no record or once applied).
    FMulticastScriptDelegate* ApplySaveToWorldAsync(bool bComplexShouldSpawn);
    void ConstructNewLevelRecord(AActor* Owner);
    void SaveOutLevelRecord();
    void StartPeriodicSaveTimer();
    void StopPeriodicSaveTimer();
    // An actor made during a game, which the island's rollback after the game destroys (the volume's clear: an AI pawn is
    // killed). False where the build has no RegisterCreationToRollback.
    bool RegisterCreationToRollback(AActor* Actor);
    // The game's own: the actor into the record (AddActorToSave; a settings machine into VolumeInfoActorRecords), as the
    // volume manager does for an actor that enters the volume (11.01 HandleActorEnteredVolume 0x1563F90).
    bool RegisterNewActor(AActor* Actor);
    static bool HasRegisterCreationToRollback() { return FindStaticFunction_RegisterCreationToRollback() != nullptr; }
    // Whether the record the component reads is applied by the read's own end (7.00 with bApplySaveAfterLoad).
    bool AppliesSaveAfterLoad() const { return Member_bApplySaveAfterLoad.IsAvailable() && bApplySaveAfterLoad; }
};

class ULevelSaveComponent : public ULevelSaveBaseComponent
{
    DefineUnrealClass(ULevelSaveComponent, FortniteGame)
};

// The island's record in the cloud (from 7.00): an AFortVolume's, which loads the island of the user its rift took
// (LoadedPlot, AccountIdOfOwner), saves it to the DSS while they build and checks it in when it unloads.
class UFortLevelSaveComponent : public ULevelSaveComponent
{
    DefineUnrealClass(UFortLevelSaveComponent, FortniteGame)
    DefineUFunction(CloudLoadFinished)
    DefineUFunction(OnAsyncLoadingOfPlaysetComplete)

public:
    DefineUProperty(FMulticastScriptDelegate, OnStartPlotLoadForUser)
    // 7.10+: the end of an island code's link query.
    DefineUProperty(FMulticastScriptDelegate, OnFinishedReadingMnemonicLink)
    DefineUProperty(FMulticastScriptDelegate, OnFinishedLoadingCloudFiles)
    DefineUProperty(UObject*, RestrictedPlotDefinition)
    DefineUProperty(bool, bLoadPlaysetFromPlot)
    // 10.40+: set on the hub volume's component (11.00: FortHubVolume). The hub's game starts the moment its first player is added
    // (11.00 AFortMinigame::StartMinigameCountdown 0x18A24C0) and has no time limit (SetMinigameState's InProgress, 0x189EFD0).
    DefineOptionalUProperty(bool, bCuratedHub)
    DefineOptionalUProperty(bool, bAutoLoadFromRestrictedPlotDefinition)
    // 7.10+: a featured island space's index into UFortRuntimeOptions::CuratedLinkCodes (-1 on every other volume). The
    // component's BeginPlay loads that code (11.00 CL-9562734 IDB 0x7FF6F9C57220: index >= 0, the options' code lookup,
    // then the mnemonic load), else, with bAutoLoadFromRestrictedPlotDefinition, its plot's title file. 10.40's and
    // 11.00's CP_Island_GroupMaster have six: FortVolumeActor17-20 (Featured_Temperate_Medium1-4, FeaturedIsland1-4.island)
    // and FortVolumeActor21-22 (a code only).
    DefineOptionalUProperty(int32_t, LinkCodeNumberToAutoLoad)
    static bool HasLinkCodeNumberToAutoLoad() { return Member_LinkCodeNumberToAutoLoad.IsAvailable(); }
    // Whether the hub keeps this island space for a featured island: the level gives it a place in CuratedLinkCodes, a
    // player's own space keeps the class's -1.
    bool IsFeaturedIslandSpace() const;
    // Whether CuratedLinkCodes names any island (each one a featured space's).
    static bool HasFeaturedCodes();
    static bool HasCuratedHub() { return Member_bCuratedHub.IsAvailable(); }
    // Broadcast by OnPlotLoadComplete (11.00 CL-9562734 0x1752430, +0x180) with the load's result.
    DefineUProperty(FMulticastScriptDelegate, OnFinishedReadingCloudFiles)
    static bool HasOnFinishedReadingCloudFiles() { return Member_OnFinishedReadingCloudFiles.IsAvailable(); }
    // Broadcast with the unload's result by the completion of the game's own unload (11.21 CL-10481509: UnloadPlot
    // 0x1855020 ends in 0x184B240, +0x1D0). The island's rift frees itself on it (OnUnloadPlotComplete).
    DefineUProperty(FMulticastScriptDelegate, OnPlotUnloaded)
    static bool HasOnPlotUnloaded() { return Member_OnPlotUnloaded.IsAvailable(); }
    DefineUStructProperty(FUniqueNetIdRepl, AccountIdOfOwner)
    DefineUProperty(UFortCreativeRealEstatePlotItem*, LoadedPlot)
    DefineUProperty(FString, LoadedPlotInstanceId)
    DefineUProperty(bool, bIsLoaded)
    DefineUProperty(bool, bIsSaving)
    // 7.10's (CL-4667333; PongooDev/CoreV2#488): the save in progress (bIsSaving's new name: the cloud save sets it,
    // 0xF887F3), the island menu's backup and restore states (EBackupSaveState Ready 0, InProgress 1, OnCooldown 2) and
    // the checkpoint's date, which replicate to the island's players, and the save's end.
    DefineUProperty(bool, bIsAutoSaving)
    DefineUProperty(uint8_t, BackupSaveState)
    DefineUProperty(uint8_t, RestoringState)
    DefineUProperty(FDateTime, LastCheckpointDateUtc)
    DefineUProperty(int32_t, PublishRateLimitSeconds)
    DefineUProperty(int32_t, BackupRateLimitSeconds)
    DefineUProperty(int32_t, RestoreRateLimitSeconds)
    DefineUProperty(FMulticastScriptDelegate, OnFinishedWritingCloudFiles)
    static bool HasBackupStates() { return Member_BackupSaveState.IsAvailable() && Member_RestoringState.IsAvailable(); }
    static bool HasLastCheckpointDate() { return Member_LastCheckpointDateUtc.IsAvailable(); }
    static bool HasBackupSaveState() { return Member_BackupSaveState.IsAvailable(); }
    static bool HasOnFinishedWritingCloudFiles() { return Member_OnFinishedWritingCloudFiles.IsAvailable(); }
    bool IsAutoSaving() const { return Member_bIsAutoSaving.IsAvailable() && bIsAutoSaving; }
    // The island tools' rate limits (config: 0 publish, 1 backup, 2 restore), or Fallback where the build has none.
    int32_t GetToolRateLimitSeconds(int32_t Tool, int32_t Fallback) const
    {
        if (Tool == 0 && Member_PublishRateLimitSeconds.IsAvailable()) return PublishRateLimitSeconds;
        if (Tool == 1 && Member_BackupRateLimitSeconds.IsAvailable()) return BackupRateLimitSeconds;
        if (Tool == 2 && Member_RestoreRateLimitSeconds.IsAvailable()) return RestoreRateLimitSeconds;
        return Fallback;
    }

    // The code of the published island loaded here (LoadedLinkData), empty for a player's own island and before 7.10.
    DefineUStructProperty(FCreativeLoadedLinkData, LoadedLinkData)
    static bool HasLoadedLinkData() { return Member_LoadedLinkData.IsAvailable(); }
    FString GetLoadedMnemonic() const { return Member_LoadedLinkData.IsAvailable() ? static_cast<FString>(LoadedLinkData.Mnemonic) : FString(); }
    // Core's (Epic's server half is stripped): the loaded plot's title, tagline, video and introduction into
    // LoadedLinkData, which the island menu's Description tab reads; run as a player's island loads and unloads (emptied
    // then) and after its description is saved (SetCreativePlotMetadata). A published island loaded by its code keeps
    // the link the game's mnemonic load gives it.
    void UpdateLoadedLinkDataFromPlot();

    static bool IsAvailable() { return StaticClass() && Member_LoadedPlot.IsAvailable() && Member_AccountIdOfOwner.IsAvailable(); }
    // Whether the island's playset comes with its plot (bLoadPlaysetFromPlot: the stream component streams the plot's).
    bool LoadsPlaysetFromPlot() const { return Member_bLoadPlaysetFromPlot.IsAvailable() && bLoadPlaysetFromPlot; }

    // Once the island's record is in the volume manager's spawn queue: a player's goes ahead of the published ones (#918).
    void PrioritizePlayersRecord();
    // Restored (7.00 strips it with the server's half of the rifts; its log lines are left in the build, unreferenced):
    // loads UserId's island PlotItem into the volume, as steps on the volume's task queue, the way the game's own
    // restricted plot load (BeginRestrictedPlotLoad, 0xF363B0) queues a featured island: the volume emptied, the plot's
    // playset streamed in (LoadPlaysetAsync, then the stream component's LoadPlaysetAsyncNoCallback), then the island's
    // file from the DSS (LoadFromDssAsync). Its end, CloudLoadFinished, finds the queue empty and finishes the load
    // (bIsLoaded, the volume Ready, the rift told). 10.40+ (AppliesSaveAsQueueStep) queue the record's apply after the
    // file, as BeginRestrictedPlotLoad does, and start the queue with OnPlotLoadComplete as its completion. Steps a reset
    // queued before (a player leaving) run first. The island in the volume is saved first; not with bAsLastSaved
    // (ReloadPlot's), which gives up what was built since its last save.
    void LoadPlotForUser(const FUniqueNetIdRepl& UserId, UFortCreativeRealEstatePlotItem* PlotItem, bool bAsLastSaved = false);
    // Core's: the island's last save and checkin, then the volume back to its template for the next player (the
    // component's own EndPlay does the first half, 0xF41600, but only as the volume goes). It ends as the game's own
    // unload does, with OnPlotUnloaded, also when no island was loaded.
    void UnloadPlotForUser();
    // ServerReloadCreativePlot's: the island as it was last saved.
    void ReloadPlot();
    // Core's: from the restore's request to its answer, when no island may be saved over the checkpoint in FileName.
    static void SetRestoringFile(const FString& FileName, bool bRestoring);

    // The plot's playset loaded (the game's own step, Natives::UFortLevelSaveComponent_LoadPlaysetAsync): returns
    // OnFinishedPlaysetLoad, which OnAsyncLoadingOfPlaysetComplete broadcasts once the playset is the volume's.
    FMulticastScriptDelegate* LoadPlaysetAsync();
    // 7.10+'s (TSoftObjectPtr<UFortPlaysetItemDefinition> by value): the playset to load, the plot's, which the queue's
    // delegate carries as its payload the way the game's own BeginRestrictedPlotLoad binds the step (7.20 0x1068AF0).
    FMulticastScriptDelegate* LoadPlaysetAsync(FSoftObjectPtr PlaysetToLoad);
    // Core's: the steps that put an island's level in (QueuePlayset): the level of another playset out, the playset loaded,
    // its level in. They do nothing where the volume holds the playset already.
    FMulticastScriptDelegate* UnloadOtherPlaysetAsync(FString PlaysetPath);
    FMulticastScriptDelegate* LoadIslandPlaysetAsync(FString PlaysetPath, FSoftObjectPtr PlaysetToLoad);
    FMulticastScriptDelegate* StreamIslandPlaysetAsync();
    // Restored step (21.40's name): the island's file checked out of the DSS with its bytes; its answer goes to
    // FinalizeDownload, or LoadFromDefault when the island has no file yet. Returns OnFinishedLoadingCloudFiles, which
    // CloudLoadFinished broadcasts.
    FMulticastScriptDelegate* LoadFromDssAsync();
    // Restored (21.40's name): the downloaded island read into a new record ("Successfully downloaded %s - %s.",
    // "Loading level record of size %i with crc %i"), applied (10.40+: by the queue's next step), and the load finished.
    void FinalizeDownload(const TArray<uint8_t>& Contents);
    // Restored (21.40's name; "No cloud save found. Loading default record for user %s cloudsave=%s - %s."): a new
    // island gets its playset's own record (ResetLevelRecord), applied, and the load finishes. 10.40+ as the game's own
    // (11.00 CL-9562734 0x174D590): ResetLevelRecord, the record's NotifyFinishedRead(true), CloudLoadFinished; the
    // queue's ApplySaveToWorldAsync step applies it.
    void LoadFromDefault(uint32_t Status);
    void HandleRecordSpawned();
    // Core's step for the end of an island's reset: the settings machine back where the reset left the island none.
    FMulticastScriptDelegate* RestoreSettingsMachineAsync();
    // The game's own end of a load (Natives::UFortLevelSaveComponent_OnPlotLoadComplete), the queue's completion.
    void OnPlotLoadComplete(const FAsyncTaskResult& Result);
    // Core's: one LoadPlotForUser or LoadPlotFromMnemonic, the plot (none for a published island) and the load's number.
    // Its file step, apply step and completion do nothing once another load took the volume or the plot left it
    // (EndIfUnloaded), so the steps of what came after run on.
    struct FPlotLoad
    {
        FWeakObjectPtr Plot;
        int32_t Number = 0;
        bool bPublished = false;
    };
    FMulticastScriptDelegate* LoadPlotFileAsync(FPlotLoad Load);
    FMulticastScriptDelegate* ApplyPlotSaveAsync(FPlotLoad Load);
    void OnUserPlotLoadComplete(const FAsyncTaskResult& Result, FPlotLoad Load);
    // The game's own (Natives::UFortLevelSaveComponent_ResetLevelRecord): the record back to the volume's playset's.
    void ResetLevelRecord();

    // Core's defaults for the hub's island spaces that Epic's servers always filled, bound as their level is shown (their
    // BeginPlay has queued what it loads):
    // - the curated hub (11.00's FortHubVolume) when the playlist has no featured hub (PlaylistCuratedHub): its BeginPlay
    //   runs BeginRestrictedPlotLoad with S11_Hub_01, whose InitialSaveFileName is empty, so the title file step fails
    //   ("No title save file found: .") and the hub keeps only its playset's level. It gets its playset's own record
    //   (PID_Playset_30x30_Composed_Hub_01: the terrace, rocks, trees and the settings machine that blocks building), as
    //   LoadFromDefault gives an island whose title file doesn't exist;
    // - a featured island space (LinkCodeNumberToAutoLoad >= 0) whose index is past the CuratedLinkCodes the backend
    //   gave: FortVolumeActor17-20 ask for FeaturedIsland1-4.island, which no backend has (enumerate_title_file_not_found),
    //   and FortVolumeActor21-22 load nothing. A featured rift opens only on a loaded island (the rift's state update,
    //   11.00 IDB 0x7FF6F97A0A50: bPortalOpen from the component's bIsLoaded, or from the volume's streamed playset), so
    //   such rifts stay shut and invisible. FortVolumeActor17-20 load their plot's own record instead of the title file,
    //   so their rifts are always open, with a console; 21-22 open only with a code (LoadFeaturedIslandFallback), and
    //   their rifts then show their playset's name instead of the island's (the rift's refresh, 16.20 0x44DC490, takes
    //   it for a space without bAutoLoadFromRestrictedPlotDefinition): the client's own, nothing replicated changes it.
    static void BindRestrictedPlotDefaults(UObject* WorldContextObject);
    // The bound handler: when the restricted load ends at its title file step (enumerate_title_file_*), the default on the next tick.
    void HandleRestrictedPlotLoaded(bool bSucceeded, const FString& ErrorCode);
    // The island's file, as the game names it (0xF476E0): islands/personal/<owner's account id>/<plot item id>.island.
    FString GetCloudSaveFileName() const;
    // Its checkpoint, the island menu's backup (7.10's "islands/personal/%s/%s.%s" with "checkpoint.island", 0xF76CE0).
    FString GetCheckpointFileName() const;
    // 7.10's (0xF7EF90, "Attempting to load plot from mnemonic %s"): a published island by its code, loaded for UserId
    // on the volume's queue (the links service's link, its playset, its file from the DSS), as the game's own featured
    // rifts load theirs (the component's BeginPlay, 0xF5E610).
    // Restored where the build strips it (11.10+, HookLoadPlotFromMnemonic), as 11.01's (CL-9728272 0x174FD90): the checks,
    // then the volume's queue empties the volume and asks for the link, whose answer (QueryLinkByMnemonicComplete) queues
    // the playset, the file and the record's apply. The island has no owner and isn't saved.
    void LoadPlotFromMnemonic(const FUniqueNetIdRepl& UserId, const FString& Mnemonic);
    // Finds whether the build strips it, and then sends the component's BeginPlay (the featured rifts) to Core's.
    static void HookLoadPlotFromMnemonic();
    // Its steps: 11.01's QueryLinkByMnemonicAsync (0x1758AE0, answered by 0x1753C00), LoadFromDssAsync's half for a link
    // (0x174ED00: the link's _filePath downloaded, not checked out), the record's clear, and bNeverAllowSaving (0x175D4A0).
    FMulticastScriptDelegate* QueryLinkByMnemonicAsync(FString Mnemonic, FPlotLoad Load);
    FMulticastScriptDelegate* LoadFromMnemonicLinkAsync(FString FilePath, FPlotLoad Load);
    FMulticastScriptDelegate* StopVolumeSavingAsync(FPlotLoad Load);
    FMulticastScriptDelegate* ClearLevelRecordAsync();
    FMulticastScriptDelegate* SetAllowVolumeSavingAsync(bool bAllowSaving);
    // The game's own cloud save (Natives::UFortLevelSaveComponent_CloudSave) in the build's shape: Operation is an
    // ESaveOperation (Natives.h), which builds before 7.30 take as bCheckin. 7.40+ get the record written out first, as
    // their own callers do; false when there is no valid record to write (nothing is saved then).
    bool SaveToCloudStorage(uint32_t Operation);

    AFortVolume* GetVolume() const;
    // The volume's own component (one per island space).
    static UFortLevelSaveComponent* GetForVolume(AActor* Volume);
    // Whether UserId owns the island loaded here (AccountIdOfOwner).
    bool IsOwnedBy(const FUniqueNetIdRepl& UserId) const;

    // The island's edit permissions (7.30+; 7.00 to 7.20 keep them on the creative profile), which replicate to its
    // players (OnRep_PlotPermissionsChanged shows who was given or lost island edit).
    DefineUStructProperty(FFortCreativePlotPermissionData, PlotPermissions)
    DefineUFunction(DoesPlayerHavePermissionToEdit)
    static bool HasPlotPermissions() { return Member_PlotPermissions.IsAvailable(); }
    // The game's own check (from 7.00; 7.30 0x106FBE0, 7.40 0x10A1D80): the island's owner, anyone on an island without
    // one, and from 7.30 anyone while PlotPermissions is Public, else the account ids in its WhiteList. What building
    // (AFortPlayerControllerAthena::HasPermissionToEditWorld, 7.30 0xD6ACF0 through 0xD500C0), 7.40's game controls
    // (0xD7E8C0) and Athena_PlayerController's HandlePermissions ask. False where the build has none.
    bool DoesPlayerHavePermissionToEdit(const FUniqueNetIdRepl& UserRequestingPermission) const;

    // 7.30+'s end of an island's permissions change (21.40's UPlayspaceComponent_CreativeToolsPermission::
    // OnModifyCreativePlotPermissionsComplete), as the MCP's ModifyCreativePlotPermissions answers the request the
    // island's owner made with AFortPlayerStateAthena::Server_SetCanEditCreativeIsland (7.30 0xDB0A30 ->
    // 0x109B900). The build's own sets PlotPermissions; the part it lost is restored after it (see the .cpp).
    void OnModifyCreativePlotPermissionsComplete(const FMcpQueryResult& Result, void* NewPermissions);
    // Binds Core's into the request's completion delegate in place of the build's (7.30+; nothing on older builds).
    static void HookPermissions();

private:
    static void OnModifyCreativePlotPermissionsCompleteHK(UFortLevelSaveComponent* This, const FMcpQueryResult* Result, void* NewPermissions);
    void QueryLinkByMnemonicComplete(const FString& Mnemonic, const FPlotLoad& Load, uint32_t Status, const FString& LinkJson);
    static void LoadPlotFromMnemonicHK(UFortLevelSaveComponent* This, const FUniqueNetIdRepl& UserId, const FString& Mnemonic);
    // 12.10: the stripped load inlined into BeginPlay, at its OnStartPlotLoadForUser broadcast of "not_authorized".
    static void InlinedLoadPlotFromMnemonicHK(FMulticastScriptDelegate* OnStartPlotLoad, void* Result);
    static bool HookInlinedLoadPlotFromMnemonic(uintptr_t BeginPlay);
    void RestoreSettingsMachine();
};
