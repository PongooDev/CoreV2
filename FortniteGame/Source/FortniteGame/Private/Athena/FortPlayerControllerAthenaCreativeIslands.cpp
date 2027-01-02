#include "pch.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/GameDataBR.h"
#include "BackendRequest.h"
#include "Creative/FortAthenaCreativePortal.h"
#include "Creative/FortLevelSaveComponent.h"
#include "Creative/FortVolume.h"
#include "Engine/DataTable.h"
#include "Finder.h"
#include "FortAssetManager.h"
#include "FortRuntimeOptions.h"
#include "GameFramework/PlayerState.h"
#include "GameThread.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet/KismetTextLibrary.h"
#include "Log.h"
#include "Natives.h"
#include "Player/FortPlayerState.h"
#include "Online/FortMcpProfileCreative.h"
#include "Online/NotForLicensees/FortMcpConfig.h"
#include "Pawns/FortPlayerPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/Stack.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"
#include "HAL/PlatformTime.h"
#include "Misc/DateTime.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/ObjectKey.h"

#include <vector>

#include <Windows.h>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCreative, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortCreative)

// 7.10's (CL-4667333) island tools (PongooDev/CoreV2#488): the island menu's Publish Island, Backup Island and Restore
// (UFortCreativePublishOptions), and an island code entered at a rift (UFortCreativeIslandLinkScreen). The client sends
// AFortPlayerControllerAthena's PublishMyCurrentCreativePlot, ServerSaveIslandCheckpoint, ServerLoadIslandCheckpoint and
// ServerLoadPlotForPortalFromMnemonic; 7.10's server keeps the last one (0xC84E10) but for its call into the rift, and
// strips the others' bodies (0x3918A0, which only destroys the publish's by-value options; the shared empty function for
// both checkpoints). What the build keeps around them:
// - the published island's load: UFortLevelSaveComponent's mnemonic load (0xF7EF90) asks the links service for the code
//   (0xF85FC0, FOnlineLinksServiceMcp's QueryLinkByMnemonic), loads the link's plot playset (metadata islandType) and its
//   file from the DSS (metadata _filePath, 0xF7DF50), as the featured rifts do from their BeginPlay (0xF5E610);
// - the checkpoint's file name ("islands/personal/%s/%s.%s" with "checkpoint.island", 0xF76CE0, whose checkpoint caller
//   is gone), the publish's ("islands/public/%s/%s/%s.island", no reference left) and the links service's CreateLink
//   (POST /api/`namespace/author/`accountid, 0x4A0390, whose only caller was the server's publish);
// - the save, its end OnFinishedWritingCloudFiles (broadcast by 0xF619A0 from the upload's answer), and the replicated
//   BackupSaveState, RestoringState and LastCheckpointDateUtc the island menu shows.
// Core's restorations, through the game's own save and Core-Backend's links service and DSS (Core's own requests to it
// with the DedicatedServer client, as SidecarSys.cpp's checkout):
// - publish: the island saved (the game's cloud save, OnFinishedWritingCloudFiles), then CreateLink for the player with
//   the island's file as its source (the backend copies the save to the code's islands/public file), and the client told
//   (ClientPublishMyCurrentCreativePlotComplete: no error code and the link's JSON, or the error);
// - backup: the island saved, then copied to its checkpoint (the DSS restore operation, from the island's file);
// - restore: the checkpoint copied back over the island's file, and the island loaded again from it (ReloadPlot);
// - a code at a rift: the rift's island space loads it (UFortLevelSaveComponent::LoadPlotFromMnemonic).
// Nothing here runs before 7.10: 7.00 has none of these RPCs, and HookCreativeIslandTools returns at once.

namespace
{
    namespace EBackupSaveState
    {
        inline constexpr uint8_t Ready = 0;
        inline constexpr uint8_t InProgress = 1;
    }

    enum class EIslandSaveFor : uint8_t
    {
        Publish,
        Checkpoint
    };

    // What an island's save is waiting to be finished for (one at a time per island).
    struct FPendingIslandSave
    {
        EIslandSaveFor For = EIslandSaveFor::Publish;
        FWeakObjectPtr Controller;
        FString AccountId;
        FString PlotItemId;
        FString IslandType;
        FString IslandFile;
        FString CheckpointFile;
        FString Title;
        FString Tagline;
        FString Locale;
        FString YoutubeVideoId;
        TArray<FString> DescriptionTags;
    };
}

static TMap<FObjectKey, FPendingIslandSave> PendingSaves;
// When each island last published, backed up or restored (the component's PublishRateLimitSeconds and the rest).
// FPlatformTime::Seconds of each use.
static TMap<TPair<FObjectKey, int32_t>, double> LastToolUse;
static UFunction* IslandSavedHandler = nullptr;

static FString PlayerNameOf(AFortPlayerControllerAthena* Controller)
{
    APlayerState* PlayerState = Controller ? static_cast<APlayerState*>(reinterpret_cast<AController*>(Controller)->PlayerState) : nullptr;
    return PlayerState ? PlayerState->GetPlayerName() : FString(L"a player");
}

static const FUniqueNetIdRepl* UniqueIdOf(AFortPlayerControllerAthena* Controller)
{
    APlayerState* PlayerState = Controller ? static_cast<APlayerState*>(reinterpret_cast<AController*>(Controller)->PlayerState) : nullptr;
    return PlayerState ? &static_cast<const FUniqueNetIdRepl&>(PlayerState->UniqueId) : nullptr;
}

// A string for a JSON body: quoted, with everything outside printable ASCII as \u escapes (UTF-16 units, as JSON reads them).
static FString JsonString(const FString& Text)
{
    FString Out = TEXT("\"");
    for (int32_t Index = 0; Index < Text.Len(); ++Index)
    {
        const wchar_t Character = (*Text)[Index];
        if (Character == L'"' || Character == L'\\')
        {
            Out.AppendChar(L'\\');
            Out.AppendChar(Character);
        }
        else if (Character >= 0x20 && Character < 0x7F)
        {
            Out.AppendChar(Character);
        }
        else
        {
            Out += FString::Printf(TEXT("\\u%04x"), static_cast<uint32_t>(static_cast<uint16_t>(Character)));
        }
    }
    return Out + TEXT("\"");
}

// The link's top-level descriptionTags for a publish (15.21's link parser 0x12A3F20 reads them beside metadata), or nothing.
static FString JsonDescriptionTags(const TArray<FString>& Tags)
{
    FString Out;
    for (const FString& Tag : Tags)
    {
        Out += (Out.IsEmpty() ? FString(TEXT("\"descriptionTags\":[")) : FString(TEXT(","))) + JsonString(Tag);
    }
    return Out.IsEmpty() ? Out : Out + TEXT("],");
}

// Whether the island's tool (0 publish, 1 backup, 2 restore) is within its rate limit (the component's config, else a
// minute), and if not, records its use now.
static bool RateLimited(UFortLevelSaveComponent* Component, int Tool)
{
    const int32_t Seconds = Component->GetToolRateLimitSeconds(Tool, 60);
    const double Now = FPlatformTime::Seconds();
    const TPair<FObjectKey, int32_t> Key{ FObjectKey(reinterpret_cast<UObject*>(Component)), Tool };
    const double* const Found = LastToolUse.Find(Key);
    if (Found && Now - *Found < static_cast<double>(FMath::Max<int32_t>(Seconds, 0)))
    {
        return true;
    }
    LastToolUse.Add(Key, Now);
    return false;
}

static void SetBackupState(UFortLevelSaveComponent* Component, bool bRestore, uint8_t State)
{
    if (!UFortLevelSaveComponent::HasBackupStates())
    {
        return;
    }
    if (bRestore)
    {
        Component->RestoringState = State;
    }
    else
    {
        Component->BackupSaveState = State;
    }
    if (AActor* Owner = reinterpret_cast<AActor*>(Component->GetVolume()))
    {
        Owner->ForceNetUpdate();
    }
}

// FDateTime's ticks of a Unix time in milliseconds (ticks are 100 ns since 0001-01-01; the Unix epoch is
// 621355968000000000 of them).
static int64_t TicksOfUnixMs(int64_t Milliseconds)
{
    return 621355968000000000LL + Milliseconds * 10000LL;
}

static void SetCheckpointDate(UFortLevelSaveComponent* Component, int64_t UnixMs)
{
    if (!UFortLevelSaveComponent::HasLastCheckpointDate())
    {
        return;
    }
    // No checkpoint is FDateTime::MaxValue, as the game has it (PongooDev/CoreV2#489).
    FDateTime Date = FDateTime::MaxValue();
    if (UnixMs > 0)
    {
        Date.Ticks = TicksOfUnixMs(UnixMs);
    }
    Component->LastCheckpointDateUtc = Date;
    if (AActor* Owner = reinterpret_cast<AActor*>(Component->GetVolume()))
    {
        Owner->ForceNetUpdate();
    }
}

static int64_t UnixMsNow()
{
    return FDateTime::UtcNow().ToUnixTimestampMilliseconds();
}

// The island's save is done: the publish or the backup it was for goes on.
static void OnIslandSaved(UFortLevelSaveComponent* Component, bool bSucceeded)
{
    const FPendingIslandSave* const Found = PendingSaves.Find(reinterpret_cast<UObject*>(Component));
    if (!Found)
    {
        return;
    }
    const FPendingIslandSave Pending = *Found;
    PendingSaves.Remove(reinterpret_cast<UObject*>(Component));
    AFortPlayerControllerAthena* Controller = static_cast<AFortPlayerControllerAthena*>(Pending.Controller.Get());
    const FWeakObjectPtr WeakController = Pending.Controller;
    const FWeakObjectPtr WeakComponent(reinterpret_cast<UObject*>(Component));
    if (Pending.For == EIslandSaveFor::Checkpoint)
    {
        if (!bSucceeded)
        {
            UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s's island backup failed: its save failed"), *Pending.AccountId);
            SetBackupState(Component, false, EBackupSaveState::Ready);
            return;
        }
        // The island's file copied to its checkpoint: the DSS's restore operation on the checkpoint.
        const FString Path = FString::Printf(TEXT("/api/dss/v1/creative/%s/restore?from=%s"), *Pending.CheckpointFile, *Pending.IslandFile);
        BackendRequest::PostJson(FString::Printf(TEXT("backup of %s"), *Pending.IslandFile), Path, FString(), FFortMcpConfig::DedicatedServerClientId,
            FFortMcpConfig::DedicatedServerClientSecret, [WeakComponent, Pending](uint32_t Status, const FString&)
        {
            GameThread::Enqueue([WeakComponent, Pending, Status]()
            {
                UFortLevelSaveComponent* Saved = static_cast<UFortLevelSaveComponent*>(WeakComponent.Get());
                if (!Saved)
                {
                    return;
                }
                const bool bBackedUp = Status >= 200 && Status < 300;
                if (bBackedUp)
                {
                    SetCheckpointDate(Saved, UnixMsNow());
                }
                SetBackupState(Saved, false, EBackupSaveState::Ready);
                UE_LOG(LogFortCreative, Log, TEXT("Creative: %s's island %s %s"), *Pending.AccountId, *Pending.PlotItemId, bBackedUp ? L"is backed up (its checkpoint)" : L"wasn't backed up");
            });
        });
        return;
    }
    if (!Controller)
    {
        return;
    }
    if (!bSucceeded)
    {
        Controller->ClientPublishMyCurrentCreativePlotComplete(FString(L"save_failed"), FString());
        return;
    }
    // CreateLink for the player (the links service's POST /api/`namespace/author/`accountid), the island's file as its
    // source, whose save the backend publishes.
    // youtube_video_id: the publish menu's video, which Epic's links carried in their metadata and Core-Backend makes the
    // island's picture from (PongooDev/CoreV2#1087).
    const FString Body = FString::Printf(TEXT("{\"linkType\":\"Creative:Island\",%s\"metadata\":{\"title\":%s,\"tagline\":%s,\"locale\":%s,\"islandType\":%s,\"youtube_video_id\":%s,\"_sourcePath\":%s}}"),
        *JsonDescriptionTags(Pending.DescriptionTags), *JsonString(Pending.Title), *JsonString(Pending.Tagline), *JsonString(Pending.Locale), *JsonString(Pending.IslandType), *JsonString(Pending.YoutubeVideoId),
        *JsonString(Pending.IslandFile));
    BackendRequest::PostJson(FString::Printf(TEXT("publish of %s"), *Pending.IslandFile), FString::Printf(TEXT("/links/api/fn/author/%s"), *Pending.AccountId), Body,
        FFortMcpConfig::DedicatedServerClientId, FFortMcpConfig::DedicatedServerClientSecret, [WeakController, Pending](uint32_t Status, const FString& Answer)
    {
        GameThread::Enqueue([WeakController, Pending, Status, Answer]()
        {
            AFortPlayerControllerAthena* Publisher = static_cast<AFortPlayerControllerAthena*>(WeakController.Get());
            if (!Publisher)
            {
                return;
            }
            if (Status == 200)
            {
                const FString Mnemonic = BackendRequest::JsonField(Answer, L"mnemonic");
                const int32_t Version = FCString::Atoi(*BackendRequest::JsonField(Answer, L"version"));
                UE_LOG(LogFortCreative, Log, TEXT("Creative: %s published their island %s as %s version %d"), *PlayerNameOf(Publisher), *Pending.PlotItemId, *Mnemonic, Version);
                Publisher->OnServerPublishCreativePlotComplete(Pending.PlotItemId, Mnemonic, Version);
                Publisher->ClientPublishMyCurrentCreativePlotComplete(FString(), Answer);
                return;
            }
            const FString Error = BackendRequest::JsonField(Answer, L"errorCode");
            UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s's publish of %s failed (HTTP %u): %s"), *PlayerNameOf(Publisher), *Pending.PlotItemId, Status, *Error);
            Publisher->ClientPublishMyCurrentCreativePlotComplete(Error.IsEmpty() ? FString(L"publish_failed") : Error, FString());
        });
    });
}

// OnFinishedWritingCloudFiles' handler on the island's component (Core's native, the delegate's signature): its
// FAsyncTaskResult's bSucceeded, read where the broadcast put it (the frame's Locals).
static DEFINE_FUNCTION(ExecHandleIslandSaved)
{
    bool bSucceeded = false;
    uint8_t* const Locals = Natives::FFrame_Locals >= 0 ? P_STACK.Locals : nullptr;
    for (const UProperty* Field = Locals && IslandSavedHandler ? IslandSavedHandler->GetChildProperties() : nullptr; Field; Field = Field->Next)
    {
        if (!Field->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty))
        {
            continue;
        }
        const UStructProperty* Property = reinterpret_cast<const UStructProperty*>(Field);
        UScriptStruct* Struct = Property->Struct;
        const UProperty* Succeeded = Struct ? Struct->FindPropertyByName(FName(L"bSucceeded", FNAME_Find)) : nullptr;
        if (Succeeded)
        {
            bSucceeded = *(Locals + Property->GetOffset_ForInternal() + Succeeded->GetOffset_ForInternal()) != 0;
        }
        break;
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    OnIslandSaved(static_cast<UFortLevelSaveComponent*>(Context), bSucceeded);
    P_NATIVE_END;
}

// The island saved now for Pending (the game's own cloud save, as its timer saves it), or once the save in progress
// ends: OnFinishedWritingCloudFiles calls Core's handler either way. False when it can't be saved.
static bool SaveIslandFor(UFortLevelSaveComponent* Component, FPendingIslandSave Pending)
{
    if (!IslandSavedHandler || !Natives::UFortLevelSaveComponent_CloudSave || !UFortLevelSaveComponent::HasOnFinishedWritingCloudFiles())
    {
        return false;
    }
    UObject* Key = reinterpret_cast<UObject*>(Component);
    if (PendingSaves.Contains(Key))
    {
        return false;
    }
    FMulticastScriptDelegate& Written = Component->OnFinishedWritingCloudFiles;
    Written.AddUniqueDynamic(Key, IslandSavedHandler->GetFName());
    PendingSaves.Add(Key, Pending);
    const bool bSaving = Component->IsAutoSaving();
    if (!bSaving && !Component->SaveToCloudStorage(Natives::ESaveOperation::Save))
    {
        PendingSaves.Remove(Key);
        Written.RemoveDynamic(Key, IslandSavedHandler->GetFName());
        return false;
    }
    return true;
}

// Helpers as HookCreativeVTables has them: the slot's stub swapped in every controller class that has it there.
static void SwapInSubclasses(int32_t Index, void* Stub, void* Replacement, const FString& HookName)
{
    UClass* AthenaClass = AFortPlayerControllerAthena::StaticClass();
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(AthenaClass) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Stub)
        {
            Hooks::SwapVTable(*HookName, VTable, Index, Replacement);
        }
    }
}

static void** ControllerVTable()
{
    UObject* Default = AFortPlayerControllerAthena::StaticClass() ? AFortPlayerControllerAthena::StaticClass()->GetDefaultObject(false) : nullptr;
    return Default ? *reinterpret_cast<void***>(Default) : nullptr;
}

// The RPC's _Validate restored where the build's is a stub (a return-zero one refuses every call and disconnects).
static void RestoreValidate(UFunction* Function, void* Replacement, const wchar_t* Name)
{
    void** VTable = ControllerVTable();
    const int32_t Index = Function ? Finder::ValidateIndex(Function) : -1;
    if (!VTable || Index < 0 || !Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])))
    {
        return;
    }
    SwapInSubclasses(Index, VTable[Index], Replacement, FString::Printf(TEXT("AFortPlayerControllerAthena::%s_Validate"), Name));
}

// The RPC's _Implementation restored where the build's is a stub; false when it is the game's.
static bool RestoreImplementation(UFunction* Function, void* Replacement, const wchar_t* Name)
{
    void** VTable = ControllerVTable();
    const int32_t Index = Function ? Finder::ImplementationIndex(Function) : -1;
    if (!VTable || Index < 0)
    {
        UE_LOG(LogFortCreative, Error, TEXT("Finder: AFortPlayerControllerAthena::%s_Implementation slot not found"), Name);
        return false;
    }
    if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])))
    {
        UE_LOG(LogFortCreative, Log, TEXT("Finder: AFortPlayerControllerAthena::%s_Implementation (slot 0x%X) is native in this build"), Name, Index);
        return false;
    }
    SwapInSubclasses(Index, VTable[Index], Replacement, FString::Printf(TEXT("AFortPlayerControllerAthena::%s_Implementation"), Name));
    return true;
}

// Whether an RPC's _Implementation is the stripped body that only destroys the struct it takes by value: a few dozen
// bytes by its unwind entry, or, with no frame and so no entry, the struct moved into rcx and a tail jump to its
// destructor (11.30 CL-10708866 PublishCreativePlot 0x15BD060: mov rcx, r8; jmp 0x15934C0).
static bool IsByValueDestructorBody(const void* Body)
{
    const uintptr_t Start = reinterpret_cast<uintptr_t>(Body);
    const uintptr_t End = Start ? Finder::FunctionEnd(Start) : 0;
    if (End)
    {
        return End - Start <= 0x80;
    }
    return Finder::BodyIs(Start, { 0x49, 0x8B, 0xC8, 0xE9 }) || Finder::BodyIs(Start, { 0x48, 0x8B, 0xCA, 0xE9 });
}

static uintptr_t FunctionReferencing(const wchar_t* Text)
{
    // std::vector: the Finder's own return.
    const std::vector<uintptr_t> Refs = Finder::StringRefs(Text);
    return Refs.empty() ? 0 : Finder::FunctionStart(Refs.front());
}

void AFortPlayerControllerAthena::ClientPublishMyCurrentCreativePlotComplete(const FString& ResultErrorCode, const FString& LinkJson)
{
    // 7.40 (CL-5046157) names it ClientPublishCreativePlotComplete, with the same parameters.
    UFunction* Complete = FindStaticFunction_ClientPublishMyCurrentCreativePlotComplete();
    Reflection::FParams Params(Complete ? Complete : FindStaticFunction_ClientPublishCreativePlotComplete(), true);
    if (Params.Set(L"ResultErrorCode", ResultErrorCode) && Params.Set(L"LinkJson", LinkJson))
    {
        Params.Call(this);
    }
}

// The island in Volume, when it is the player's and loaded (its component), else null with Why set.
static UFortLevelSaveComponent* GetOwnLoadedIslandIn(AFortPlayerControllerAthena* PlayerController, AFortVolume* Volume, const wchar_t*& Why)
{
    UFortLevelSaveComponent* Component = UFortLevelSaveComponent::GetForVolume(reinterpret_cast<AActor*>(Volume));
    const FUniqueNetIdRepl* UserId = UniqueIdOf(PlayerController);
    Why = !Component ? L"not on an island"
        : !UserId || !Component->IsOwnedBy(*UserId) ? L"the island isn't theirs"
        : !static_cast<UFortCreativeRealEstatePlotItem*>(Component->LoadedPlot) || !Component->bIsLoaded ? L"the island isn't loaded"
        : nullptr;
    return Why ? nullptr : Component;
}

// The same for the island the player is on (Portal's, else the one they stand in or their rift's).
static UFortLevelSaveComponent* GetOwnLoadedIsland(AFortPlayerControllerAthena* PlayerController, AFortAthenaCreativePortal* Portal, const wchar_t*& Why)
{
    return GetOwnLoadedIslandIn(PlayerController, Portal ? static_cast<AFortVolume*>(Portal->LinkedVolume) : PlayerController->GetCreativeVolume(), Why);
}

void AFortPlayerControllerAthena::OnServerPublishCreativePlotComplete(const FString& PlotItemId, const FString& LinkCode, int32_t LinkVersion)
{
#if WITH_SERVER_CODE
    // 21.40's name for the server's half after a publish: the plot's code and version into the creative profile
    // (UpdatePlotPublishInfo), which 10.10's Island Select shows. 7.40 has the command; earlier builds don't, and nothing
    // reads the code there.
    UObject* Profile = reinterpret_cast<UObject*>(GetCreativeProfile());
    UFortMcpProfileCreative* CreativeProfile = Profile && UFortMcpProfileCreative::StaticClass() && Profile->IsA(UFortMcpProfileCreative::StaticClass())
        ? reinterpret_cast<UFortMcpProfileCreative*>(Profile) : nullptr;
    if (CreativeProfile && UFortMcpProfileCreative::FindStaticFunction_UpdatePlotPublishInfo() && !CreativeProfile->UpdatePlotPublishInfo(PlotItemId, LinkCode, LinkVersion))
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s's island %s publish info wasn't sent (UFortMcpProfileCreative::UpdatePlotPublishInfo)"), *PlayerNameOf(this), *PlotItemId);
    }
#endif
}

void AFortPlayerControllerAthena::PublishMyCurrentCreativePlot_Implementation(const FCreativePublishOptions& MyPublishOptions)
{
    PublishCreativePlot_Implementation(GetCreativeVolume(), MyPublishOptions);
}

void AFortPlayerControllerAthena::PublishCreativePlot_Implementation(AFortVolume* VolumeToPublish, const FCreativePublishOptions& MyPublishOptions)
{
#if WITH_SERVER_CODE
    // The game's _Validate (7.10 0xC81590, 7.40 0xDA39A0) has checked the lengths (a title of 3 to 40, a description up to
    // 150, a locale up to 10). The island published is the one in the volume (7.10 to 7.30: the one the player is on),
    // theirs and loaded.
    const wchar_t* Why = nullptr;
    UFortLevelSaveComponent* Component = GetOwnLoadedIslandIn(this, VolumeToPublish, Why);
    if (!Member_bIsAllowedToPublish.IsAvailable() || !bIsAllowedToPublish)
    {
        Why = L"they may not publish (no Support-A-Creator code)";
    }
    else if (Component && RateLimited(Component, 0))
    {
        Why = L"they published a moment ago";
    }
    if (Why || !Component)
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s's publish refused: %s"), *PlayerNameOf(this), Why ? Why : L"no island");
        ClientPublishMyCurrentCreativePlotComplete(FString(L"publish_refused"), FString());
        return;
    }
    UFortCreativeRealEstatePlotItem* Plot = Component->LoadedPlot;
    UObject* Definition = static_cast<UObject*>(Plot->ItemDefinition);
    FPendingIslandSave Pending;
    Pending.For = EIslandSaveFor::Publish;
    Pending.Controller = FWeakObjectPtr(reinterpret_cast<UObject*>(this));
    Pending.AccountId = static_cast<const FUniqueNetIdRepl&>(Component->AccountIdOfOwner).ToString();
    Pending.PlotItemId = Plot->GetItemId();
    // The plot definition's primary asset id, as the link's islandType names it (7.10 0xE7BA30 splits it at ':').
    Pending.IslandType = Definition ? L"CreativePlot:" + Definition->GetName() : FString();
    Pending.IslandFile = Component->GetCloudSaveFileName();
    Pending.Title = MyPublishOptions.UserTitle;
    Pending.Tagline = MyPublishOptions.UserDescription;
    Pending.Locale = MyPublishOptions.UserLocale;
    Pending.YoutubeVideoId = MyPublishOptions.UserYoutubeVideoId;
    Pending.DescriptionTags = MyPublishOptions.DescriptionTags;
    if (!SaveIslandFor(Component, MoveTemp(Pending)))
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s's publish refused: the island is being saved for another tool, or its save wasn't found"), *PlayerNameOf(this));
        ClientPublishMyCurrentCreativePlotComplete(FString(L"save_failed"), FString());
        return;
    }
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s publishes their island %s (\"%s\"): saving it first"), *PlayerNameOf(this), *Plot->GetItemId(), *MyPublishOptions.UserTitle);
#endif
}

void AFortPlayerControllerAthena::UpdateCreativePlotData_Implementation(AFortVolume* VolumeToPublish, const FCreativeIslandInfo& MyInfo)
{
#if WITH_SERVER_CODE
    // 7.40's island menu, Description tab (UFortCreativeMoreInfoPanel's Apply, 0x3200F90): the client binds its
    // OnPublishComplete to the controller's publish-complete delegate (+0x2600), shows its spinner and sends this with
    // its CreativePlotLinkedVolume; ClientPublishCreativePlotComplete (0xD80DC0) broadcasts it, and an empty result
    // closes the tab as saved, any other shows "Try Again later. Error: <result>". The game's _Validate (0xDB4340) has
    // checked the lengths (a title of 3 to 40, an introduction up to 1024, a locale up to 10). The island is the
    // volume's, theirs and loaded; FCreativeIslandInfo has no tagline, tags or video, so the plot keeps its own.
    const wchar_t* Why = nullptr;
    UFortLevelSaveComponent* Component = GetOwnLoadedIslandIn(this, VolumeToPublish, Why);
    UMcpProfile* Profile = Component ? GetCreativeProfile() : nullptr;
    UFortMcpProfileCreative* CreativeProfile = Profile && UFortMcpProfileCreative::StaticClass() && reinterpret_cast<UObject*>(Profile)->IsA(UFortMcpProfileCreative::StaticClass())
        ? static_cast<UFortMcpProfileCreative*>(Profile) : nullptr;
    if (Component && !CreativeProfile)
    {
        Why = L"the server has no creative profile for them";
    }
    UFortCreativeRealEstatePlotItem* Plot = Component ? static_cast<UFortCreativeRealEstatePlotItem*>(Component->LoadedPlot) : nullptr;
    if (!Why && Plot)
    {
        UFortMcpProfileCreative::FOnQueryComplete Callback = UFortMcpProfileCreative::FOnQueryComplete::CreateUObject(this, &AFortPlayerControllerAthena::OnUpdateCreativePlotDataComplete);
        const FString Tagline = Plot->IslandTagline;
        const TArray<FString> DescriptionTags = Plot->DescriptionTags;
        const FString Video = Plot->YoutubeVideoId;
        const auto Completed = [](UObject* Object, const void* Result)
        {
            if (Object && Result)
            {
                reinterpret_cast<AFortPlayerControllerAthena*>(Object)->OnUpdateCreativePlotDataComplete(*static_cast<const FMcpQueryResult*>(Result));
            }
        };
        if (CreativeProfile->SetCreativePlotMetadata(Plot->GetItemId(), MyInfo.UserLocale, MyInfo.IslandTitle, Tagline, DescriptionTags, Video, MyInfo.IslandIntroduction, Callback,
            reinterpret_cast<UObject*>(this), +Completed))
        {
            UE_LOG(LogFortCreative, Log, TEXT("Creative: %s renames their island %s to \"%s\""), *PlayerNameOf(this), *Plot->GetItemId(), *MyInfo.IslandTitle);
            return;
        }
        Why = L"UFortMcpProfileCreative::SetCreativePlotMetadata wasn't sent (not found, or its context's layout wasn't decoded)";
    }
    UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s's island description refused: %s"), *PlayerNameOf(this), Why ? Why : L"no island");
    ClientPublishMyCurrentCreativePlotComplete(FString(L"update_refused"), FString());
#endif
}

void AFortPlayerControllerAthena::OnUpdateCreativePlotDataComplete(const FMcpQueryResult& Result)
{
#if WITH_SERVER_CODE
    // FMcpQueryResult begins with FOnlineError: bSucceeded, ErrorRaw (+0x08), ErrorCode (+0x18) (7.40's
    // FOnlineError::ToLogString, 0x3A97D0). The profile's own answer has already updated the plot item, and its
    // ItemsUpdatedDelegate the controller's CreativeIslands (OnCreativeProfileItemsUpdated).
    const uint8_t* Bytes = reinterpret_cast<const uint8_t*>(&Result);
    const bool bSucceeded = *reinterpret_cast<const bool*>(Bytes);
    FString ErrorCode = bSucceeded ? FString() : *reinterpret_cast<const FString*>(Bytes + 0x18);
    if (!bSucceeded && ErrorCode.IsEmpty())
    {
        ErrorCode = FString(L"update_failed");
    }
    if (!bSucceeded)
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s's island description wasn't saved: %s"), *PlayerNameOf(this), *ErrorCode);
    }
    else if (UMcpProfile* Profile = GetCreativeProfile())
    {
        // The Description tab reads the island's LoadedLinkData (10.40 0x3A5D3B0), not the plot item.
        for (TObjectIterator<UFortLevelSaveComponent> It; It; ++It)
        {
            UFortCreativeRealEstatePlotItem* Plot = It->LoadedPlot;
            if (Plot && reinterpret_cast<UObject*>(Plot)->GetOuter() == reinterpret_cast<UObject*>(Profile))
            {
                It->UpdateLoadedLinkDataFromPlot();
            }
        }
    }
    ClientPublishMyCurrentCreativePlotComplete(ErrorCode, FString());
#endif
}

void AFortPlayerControllerAthena::ClientBroadcastOnMakeNewCreativePlotFinished(bool bSuccess, const FString& Reason)
{
    Reflection::FParams Params(FindStaticFunction_ClientBroadcastOnMakeNewCreativePlotFinished(), true);
    const FText ReasonText = UKismetTextLibrary::Conv_StringToText(Reason);
    if (ReasonText.HasTextData() && Params.Set(L"bSuccess", bSuccess) && Params.Set(L"Reason", ReasonText))
    {
        Params.Call(this);
    }
}

// Whether UGameDataBR::CreativeRealEstatePlotTable includes the template (16.10 CL-15913292: the game data's 0x2CA55A0 keeps
// the included rows' ids, 0x2C99420 looks in them). True where the build has no such table or it has no rows.
static bool IsInRealEstatePlotTable(UObject* PlotType)
{
    UGameDataBR* const GameDataBR = UGameDataBR::HasCreativeRealEstatePlotTable() && FFortRealEstatePlotItemTableRow::IsAvailable() ? UFortAssetManager::Get().GetGameDataBR() : nullptr;
    UDataTable* const Table = GameDataBR ? GameDataBR->CreativeRealEstatePlotTable.LoadSynchronous() : nullptr;
    UScriptStruct* const RowStruct = Table ? static_cast<UScriptStruct*>(Table->RowStruct) : nullptr;
    const FPrimaryAssetId PlotId = UKismetSystemLibrary::GetPrimaryAssetIdFromObject(PlotType);
    if (!RowStruct || !RowStruct->IsChildOf(FFortRealEstatePlotItemTableRow::StaticStruct()) || Table->GetRowMap().Num() <= 0 || !PlotId.IsValid())
    {
        return true;
    }
    for (auto& Pair : Table->GetRowMap())
    {
        FFortRealEstatePlotItemTableRow* const Row = reinterpret_cast<FFortRealEstatePlotItemTableRow*>(Pair.Value);
        if (Row && Row->bIncluded && Row->RealEstatePlotItemId == PlotId)
        {
            return true;
        }
    }
    return false;
}

void AFortPlayerControllerAthena::MakeNewCreativePlot_Implementation(const UFortCreativeRealEstatePlotItemDefinition* PlotType, const FString& Locale, const FString& Title)
{
#if WITH_SERVER_CODE
    // As 16.10 (CL-15913292, 0x4414128) has it: the template is in the table, the limit, then the profile's CreateNewIsland,
    // whose answer is OnMakeNewCreativePlotComplete. The game's _Validate (16.20 0x1B263C0) has checked PlotType isn't null.
    // The new item reaches CreativeIslands by the profile's changed items (OnCreativeProfileItemsUpdated).
    // Not here: 16.10's first check (0x46B81F0, "Player does not have access to"), the template's gameplay tags against the
    // creative profile's. It isn't reflected, and 16.20's copy hasn't been looked for.
    // Core's: 16.10 answers the client nothing when it refuses a template or has no profile.
    UMcpProfile* const Profile = GetCreativeProfile();
    UFortMcpProfileCreative* const CreativeProfile = Cast<UFortMcpProfileCreative>(reinterpret_cast<UObject*>(Profile));
    UObject* const PlotObject = reinterpret_cast<UObject*>(const_cast<UFortCreativeRealEstatePlotItemDefinition*>(PlotType));
    const UFortItemDefinition* const Definition = Cast<UFortItemDefinition>(PlotObject);
    if (!Definition || !IsInRealEstatePlotTable(PlotObject))
    {
        UE_LOG(LogFortCreative, Warning, TEXT("AFortPlayerControllerAthena::MakeNewCreativePlot - Player attempted to use %s when it was not in the data table."), PlotObject ? *PlotObject->GetName() : L"None");
        ClientBroadcastOnMakeNewCreativePlotFinished(false, FString(L"Reason: this island can't be made"));
        return;
    }
    if (!CreativeProfile)
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s's new island refused: the server has no creative profile for them"), *PlayerNameOf(this));
        ClientBroadcastOnMakeNewCreativePlotFinished(false, FString(L"Reason: no creative profile"));
        return;
    }

    // IsUnderPlotLimit (16.20 0x458E23C, the game's), as MakeNewCreativePlotFromLinkCode and DuplicateCreativePlot ask it.
    Reflection::FParams Limit(FindStaticFunction_IsUnderPlotLimit(), true);
    if (Limit.Set(L"bIncludeDeleted", false) && Limit.Call(this) && !Limit.Take<bool>(L"ReturnValue"))
    {
        const FString Reason = FString::Printf(TEXT("Too many islands (Max = %d, Current = %d). Delete some to make space."), Limit.Take<int32_t>(L"MaxIslands"), Limit.Take<int32_t>(L"NumIslands"));
        UE_LOG(LogFortCreative, Warning, TEXT("AFortPlayerControllerAthena::MakeNewCreativePlot - %s"), *Reason);
        ClientBroadcastOnMakeNewCreativePlotFinished(false, Reason);
        return;
    }

    const auto Completed = [](UObject* Object, const void* Result)
    {
        if (Object && Result)
        {
            reinterpret_cast<AFortPlayerControllerAthena*>(Object)->OnMakeNewCreativePlotComplete(*static_cast<const FMcpQueryResult*>(Result));
        }
    };
    const FString TemplateId = Definition->GetPersistentName();
    if (!CreativeProfile->CreateNewIsland(TemplateId, Locale, Title, reinterpret_cast<UObject*>(this), +Completed))
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s's new island (%s) wasn't sent (UFortMcpProfileCreative::CreateNewIsland)"), *PlayerNameOf(this), *TemplateId);
        ClientBroadcastOnMakeNewCreativePlotFinished(false, FString(L"Reason: CreateNewIsland wasn't sent"));
        return;
    }
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s makes a new island: %s, \"%s\""), *PlayerNameOf(this), *TemplateId, *Title);
#endif
}

void AFortPlayerControllerAthena::OnMakeNewCreativePlotComplete(const FMcpQueryResult& Result)
{
#if WITH_SERVER_CODE
    // 16.20's (0x4590DCC) is intact, bound by MakeNewCreativePlotFromLinkCode alone, and private to the exe: the same here.
    // FMcpQueryResult as OnUpdateCreativePlotDataComplete reads it.
    const uint8_t* const Bytes = reinterpret_cast<const uint8_t*>(&Result);
    const bool bSucceeded = *reinterpret_cast<const bool*>(Bytes);
    const FString Reason = bSucceeded ? FString(L"Complete") : FString(L"Reason: ") + *reinterpret_cast<const FString*>(Bytes + 0x18);
    UE_LOG(LogFortCreative, Log, TEXT("AFortPlayerControllerAthena::OnMakeNewCreativePlotComplete - %s"), *Reason);
    ClientBroadcastOnMakeNewCreativePlotFinished(bSucceeded, Reason);
#endif
}

void AFortPlayerControllerAthena::MakeNewCreativePlot_ImplementationHK(AFortPlayerControllerAthena* This, const UFortCreativeRealEstatePlotItemDefinition* PlotType, const FString& Locale, const FString& Title)
{
    This->MakeNewCreativePlot_Implementation(PlotType, Locale, Title);
}

void AFortPlayerControllerAthena::ServerSaveIslandCheckpoint_Implementation(AFortAthenaCreativePortal* Portal)
{
#if WITH_SERVER_CODE
    // The game's _Validate (7.10 0xC84DF0) has checked Portal is the player's own rift (OwnedPortal).
    const wchar_t* Why = nullptr;
    UFortLevelSaveComponent* Component = GetOwnLoadedIsland(this, Portal, Why);
    if (!Why && UFortLevelSaveComponent::HasBackupStates() && Component->BackupSaveState != EBackupSaveState::Ready)
    {
        Why = L"a backup is in progress";
    }
    if (!Why && RateLimited(Component, 1))
    {
        Why = L"they backed it up a moment ago";
    }
    if (Why)
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s's island backup refused: %s"), *PlayerNameOf(this), Why);
        return;
    }
    FPendingIslandSave Pending;
    Pending.For = EIslandSaveFor::Checkpoint;
    Pending.Controller = FWeakObjectPtr(reinterpret_cast<UObject*>(this));
    Pending.AccountId = static_cast<const FUniqueNetIdRepl&>(Component->AccountIdOfOwner).ToString();
    Pending.PlotItemId = static_cast<UFortCreativeRealEstatePlotItem*>(Component->LoadedPlot)->GetItemId();
    Pending.IslandFile = Component->GetCloudSaveFileName();
    Pending.CheckpointFile = Component->GetCheckpointFileName();
    SetBackupState(Component, false, EBackupSaveState::InProgress);
    if (!SaveIslandFor(Component, MoveTemp(Pending)))
    {
        SetBackupState(Component, false, EBackupSaveState::Ready);
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s's island backup refused: the island is being saved for another tool, or its save wasn't found"), *PlayerNameOf(this));
        return;
    }
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s backs up their island: saving it first"), *PlayerNameOf(this));
#endif
}

void AFortPlayerControllerAthena::ServerLoadIslandCheckpoint_Implementation(AFortAthenaCreativePortal* Portal)
{
#if WITH_SERVER_CODE
    const wchar_t* Why = nullptr;
    UFortLevelSaveComponent* Component = GetOwnLoadedIsland(this, Portal, Why);
    if (!Why && UFortLevelSaveComponent::HasBackupStates() && Component->RestoringState != EBackupSaveState::Ready)
    {
        Why = L"a restore is in progress";
    }
    if (!Why && PendingSaves.Contains(reinterpret_cast<UObject*>(Component)))
    {
        Why = L"the island is being saved for a backup or a publish";
    }
    if (!Why && RateLimited(Component, 2))
    {
        Why = L"they restored it a moment ago";
    }
    if (Why)
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s's island restore refused: %s"), *PlayerNameOf(this), Why);
        return;
    }
    // No save on the timer while the checkpoint goes over the island's file: the island loads again from it.
    Component->StopPeriodicSaveTimer();
    SetBackupState(Component, true, EBackupSaveState::InProgress);
    const FString IslandFile = Component->GetCloudSaveFileName();
    UFortLevelSaveComponent::SetRestoringFile(IslandFile, true);
    const FString Path = FString::Printf(TEXT("/api/dss/v1/creative/%s/restore?from=%s"), *IslandFile, *Component->GetCheckpointFileName());
    const FWeakObjectPtr WeakComponent(reinterpret_cast<UObject*>(Component));
    const FWeakObjectPtr WeakController(reinterpret_cast<UObject*>(this));
    BackendRequest::PostReport(FString::Printf(TEXT("restore of %s"), *IslandFile), Path, FString(), FFortMcpConfig::DedicatedServerClientId,
        FFortMcpConfig::DedicatedServerClientSecret, [WeakComponent, WeakController, IslandFile](uint32_t Status, bool bSent, const FString&)
    {
        GameThread::Enqueue([WeakComponent, WeakController, IslandFile, Status, bSent]()
        {
            const bool bRestored = Status >= 200 && Status < 300;
            // The backend may have restored it although no answer (or a server error) came: which file is there isn't known,
            // so the island is read from it as well, and what the volume holds never goes over it.
            const bool bMayBeRestored = !bRestored && bSent && (Status == 0 || Status >= 500);
            UFortLevelSaveComponent* Restored = static_cast<UFortLevelSaveComponent*>(WeakComponent.Get());
            // Another island may be in the volume by now. A load of this one begun meanwhile reads the restored file anyway:
            // its checkout is behind the restore in the same queue.
            if (Restored && Restored->GetCloudSaveFileName().Equals(IslandFile, ESearchCase::IgnoreCase))
            {
                if (bRestored || bMayBeRestored)
                {
                    Restored->ReloadPlot();
                }
                else if (Restored->bIsLoaded)
                {
                    Restored->StartPeriodicSaveTimer();
                }
            }
            // The load begun above keeps the old island from being saved from here on (IsPlotRecordWhole).
            UFortLevelSaveComponent::SetRestoringFile(IslandFile, false);
            if (!Restored)
            {
                return;
            }
            SetBackupState(Restored, true, EBackupSaveState::Ready);
            UE_LOG(LogFortCreative, Log, TEXT("Creative: %s's island %s %s"), *PlayerNameOf(static_cast<AFortPlayerControllerAthena*>(WeakController.Get())), *IslandFile,
                bRestored ? L"is restored from its checkpoint and loads again" : bMayBeRestored ? L"may be restored (the DSS gave no answer), so it loads again from its file" : L"wasn't restored (no checkpoint, or the DSS refused)");
        });
    });
#endif
}

void AFortPlayerControllerAthena::ServerStartInteractWithIslandPortal_Implementation(AFortAthenaCreativePortal* Portal)
{
#if WITH_SERVER_CODE
    // Best guess of Epic's body (21.40 keeps only the name): the rift told of the player's pawn. The rift's Blueprint
    // checks the rest itself (StartTeleportByInteractionOnServer: authority, PortalTeleportsByInteraction, the pawn
    // overlapping the rift) before StartTeleport.
    AFortPlayerPawn* const Pawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(static_cast<AFortPawn*>(MyFortPawn)));
    if (!Portal || !Pawn)
    {
        return;
    }
    static bool bLogged = false;
    if (!bLogged)
    {
        bLogged = true;
        UE_LOG(LogFortCreative, Log, TEXT("Creative: %s interacts with the rift %s (restored ServerStartInteractWithIslandPortal_Implementation)"), *GetName(), *Portal->GetName());
    }
    Portal->ServerOnInteractWithIslandPortal(Pawn);
#endif
}

bool AFortPlayerControllerAthena::ServerLoadPlotForPortalFromMnemonic_Validate(AFortAthenaCreativePortal* Portal, const FString& Mnemonic)
{
#if WITH_SERVER_CODE
    // 7.10's (0xC84F20, ServerLoadPlotForPortal's own check): a rift with an island space that is no player's building or
    // the player's own. False disconnects the client (RPC_ValidateFailed).
    if (!Portal || !static_cast<AFortVolume*>(Portal->LinkedVolume) || Mnemonic.IsEmpty())
    {
        return false;
    }
    AFortPlayerState* RiftOwner = Portal->GetOwningPlayerState();
    APlayerState* PlayerState = static_cast<APlayerState*>(reinterpret_cast<AController*>(this)->PlayerState);
    return !RiftOwner || reinterpret_cast<UObject*>(RiftOwner) == reinterpret_cast<UObject*>(PlayerState);
#else
    return true;
#endif
}

void AFortPlayerControllerAthena::ServerLoadPlotForPortalFromMnemonic_Implementation(AFortAthenaCreativePortal* Portal, const FString& Mnemonic)
{
#if WITH_SERVER_CODE
    // 7.10's (0xC84E10): a code of two or more characters, the rift no other player's, then the rift's load for the
    // player's id (0x12C45F0).
    if (!Portal || Mnemonic.Num() <= 1 || !ServerLoadPlotForPortalFromMnemonic_Validate(Portal, Mnemonic))
    {
        return;
    }
    if (const FUniqueNetIdRepl* UserId = UniqueIdOf(this))
    {
        Portal->LoadPlotFromMnemonicForUser(*UserId, Mnemonic);
    }
#endif
}

void AFortPlayerControllerAthena::QueryPublishingPermission()
{
#if WITH_SERVER_CODE
    // Core-Backend's /core/api/creative/publishing: an enabled Support-A-Creator creator, or an account the admin lets
    // publish (the links service's CreateLink takes no one else). The server code that set bIsAllowedToPublish is
    // stripped from 7.10 (only the constructor writes it, 0xC525AD); Epic's server most likely had it from the profiles
    // InitializeMcpProfile queries, which is where Core asks. The client reads it once, as the island menu is built:
    // 10.40's UFortCreativePublishOptions::NativeConstruct (0xFFFF8008964562A0; 11.00 0x7FF6FC1F62E0) shows Publish for it
    // and PublishingEnabledForWhitelistedAccounts, else Epic's Creative FAQ button. That menu (CreativeMyIslandModal) is
    // made when AthenaInventoryPanel is constructed, a child of AthenaHUDMenu's NamedContentSwitcher, so with the HUD:
    // asked when the player claimed their rift (at Possess, 4.6 s after Login on the #482 server), it came too late.
    const FUniqueNetIdRepl* UserId = Member_bIsAllowedToPublish.IsAvailable() && IsCreativeMatch(this) ? UniqueIdOf(this) : nullptr;
    if (!UserId || !UserId->IsValid() || (!FindStaticFunction_PublishMyCurrentCreativePlot() && !FindStaticFunction_PublishCreativePlot()))
    {
        return;
    }
    const FString AccountId = UserId->ToString();
    const FWeakObjectPtr WeakController(reinterpret_cast<UObject*>(this));
    BackendRequest::GetJson(FString::Printf(TEXT("publishing permission of %s"), *AccountId), FString::Printf(TEXT("/core/api/creative/publishing/%s"), *AccountId),
        FFortMcpConfig::DedicatedServerClientId, FFortMcpConfig::DedicatedServerClientSecret, [WeakController](uint32_t Status, const FString& Body)
    {
        const bool bAllowed = Status == 200 && BackendRequest::JsonField(Body, L"allowed").Equals(TEXT("true"));
        const FString Creator = BackendRequest::JsonField(Body, L"creatorName");
        GameThread::Enqueue([WeakController, bAllowed, Creator]()
        {
            AFortPlayerControllerAthena* Controller = static_cast<AFortPlayerControllerAthena*>(WeakController.Get());
            if (!Controller)
            {
                return;
            }
            if (Controller->bIsAllowedToPublish == bAllowed)
            {
                return;
            }
            Controller->bIsAllowedToPublish = bAllowed;
            Controller->ForceNetUpdate();
            if (bAllowed)
            {
                UE_LOG(LogFortCreative, Log, TEXT("Creative: %s may publish islands (as %s)"), *PlayerNameOf(Controller), *Creator);
            }
        });
    });
#endif
}

void AFortPlayerControllerAthena::RecordCreativeIslandHistory(AFortVolume* Volume)
{
#if WITH_SERVER_CODE
    // 8.20's (CL-5625478) island code screen lists the islands the player played (FortMcpUtils: GET
    // <IslandHistoryUrl>/history/<accountId>?limit=%d, 0x144CB90, and DELETE .../history/<accountId>/<mnemonic>,
    // 0x1457770), but neither the client nor the server sends anything that adds to it. Epic's service learned the play
    // server side; the build only keeps the request's "history" and "%s/%s/%s/%s" strings, unreferenced. So the player
    // is recorded as Core's restored rift teleport links them to the island (SetCreativePlotLinkedVolume, whose server
    // calls with an island every build strips), to Core-Backend's /core/api/creative/history.
    UFortLevelSaveComponent* Island = UFortLevelSaveComponent::GetForVolume(reinterpret_cast<AActor*>(Volume));
    const FString Mnemonic = Island ? Island->GetLoadedMnemonic() : FString();
    const FUniqueNetIdRepl* UserId = UniqueIdOf(this);
    if (Mnemonic.IsEmpty() || !UserId || !UserId->IsValid())
    {
        return;
    }
    const FString AccountId = UserId->ToString();
    BackendRequest::PostJson(FString::Printf(TEXT("island history of %s (%s)"), *AccountId, *Mnemonic),
        FString::Printf(TEXT("/core/api/creative/history/%s/%s"), *AccountId, *Mnemonic), FString(),
        FFortMcpConfig::DedicatedServerClientId, FFortMcpConfig::DedicatedServerClientSecret);
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s played the island %s"), *PlayerNameOf(this), *Mnemonic);
#endif
}

void AFortPlayerControllerAthena::PublishMyCurrentCreativePlot_ImplementationHK(AFortPlayerControllerAthena* This, FCreativePublishOptions* MyPublishOptions)
{
    if (This && MyPublishOptions)
    {
        This->PublishMyCurrentCreativePlot_Implementation(*MyPublishOptions);
    }
    // The stripped body: the options' destructor, as the callee owns its by-value parameters.
    PublishMyCurrentCreativePlot_ImplementationOG(This, MyPublishOptions);
}

void AFortPlayerControllerAthena::PublishCreativePlot_ImplementationHK(AFortPlayerControllerAthena* This, AFortVolume* VolumeToPublish, FCreativePublishOptions* MyPublishOptions)
{
    if (This && MyPublishOptions)
    {
        This->PublishCreativePlot_Implementation(VolumeToPublish, *MyPublishOptions);
    }
    // The stripped body: the options' destructor.
    PublishCreativePlot_ImplementationOG(This, VolumeToPublish, MyPublishOptions);
}

void AFortPlayerControllerAthena::UpdateCreativePlotData_ImplementationHK(AFortPlayerControllerAthena* This, AFortVolume* VolumeToPublish, FCreativeIslandInfo* MyInfo)
{
    if (This && MyInfo)
    {
        This->UpdateCreativePlotData_Implementation(VolumeToPublish, *MyInfo);
    }
    // The stripped body: the info's destructor.
    UpdateCreativePlotData_ImplementationOG(This, VolumeToPublish, MyInfo);
}

void AFortPlayerControllerAthena::ServerSaveIslandCheckpoint_ImplementationHK(AFortPlayerControllerAthena* This, AFortAthenaCreativePortal* Portal)
{
    This->ServerSaveIslandCheckpoint_Implementation(Portal);
}

void AFortPlayerControllerAthena::ServerLoadIslandCheckpoint_ImplementationHK(AFortPlayerControllerAthena* This, AFortAthenaCreativePortal* Portal)
{
    This->ServerLoadIslandCheckpoint_Implementation(Portal);
}

void AFortPlayerControllerAthena::ServerStartInteractWithIslandPortal_ImplementationHK(AFortPlayerControllerAthena* This, AFortAthenaCreativePortal* Portal)
{
    This->ServerStartInteractWithIslandPortal_Implementation(Portal);
}

bool AFortPlayerControllerAthena::ServerIslandCheckpoint_ValidateHK(AFortPlayerControllerAthena* This, AFortAthenaCreativePortal* Portal)
{
    // 7.10's (0xC84DF0): the rift is the player's own.
    return Portal && This->GetOwnedPortal() == Portal;
}

bool AFortPlayerControllerAthena::ServerLoadPlotForPortalFromMnemonic_ValidateHK(AFortPlayerControllerAthena* This, AFortAthenaCreativePortal* Portal, const FString& Mnemonic)
{
    return This->ServerLoadPlotForPortalFromMnemonic_Validate(Portal, Mnemonic);
}

void AFortPlayerControllerAthena::ServerLoadPlotForPortalFromMnemonic_ImplementationHK(AFortPlayerControllerAthena* This, AFortAthenaCreativePortal* Portal, const FString& Mnemonic)
{
    This->ServerLoadPlotForPortalFromMnemonic_Implementation(Portal, Mnemonic);
}

// The featured rifts' codes from Core-Backend into UFortRuntimeOptions' CuratedLinkCodes, before the hub begins play.
static void LoadCuratedLinkCodes()
{
#if WITH_SERVER_CODE
    // Epic's servers had the hotfix's CuratedLinkCodes before the hub loaded. Core's 7.10 server asks for its hotfix only
    // after the playlist's levels have begun play (a headless Creative server: the featured spaces' "Attempting to load
    // playset plot for restricted plot" at 16:44:13.575, DefaultRuntimeOptions.ini asked for at 16:44:15), so their
    // BeginPlay (0xF5E610) found the array empty and loaded the build's own featured islands. So the server sets the array
    // as it starts, from the same list the hotfix carries (Core-Backend /core/api/creative/featured); the hotfix's
    // ClearArray and codes later set it to the same.
    if (!UFortRuntimeOptions::HasCuratedLinkCodes())
    {
        return;
    }
    BackendRequest::GetJson(L"featured Creative islands", L"/core/api/creative/featured", FFortMcpConfig::DedicatedServerClientId,
        FFortMcpConfig::DedicatedServerClientSecret, [](uint32_t Status, const FString& Body)
    {
        // {"codes":["1234-5678-9012",...]}: the codes are digits and dashes only.
        TArray<FString> Codes;
        const int32_t List = Status == 200 ? Body.Find(L"[", ESearchCase::CaseSensitive) : -1;
        const int32_t ListEnd = List < 0 ? -1 : Body.Find(L"]", ESearchCase::CaseSensitive, ESearchDir::FromStart, List);
        const int32_t End = ListEnd < 0 ? INT32_MAX : ListEnd;
        for (int32_t At = List; At >= 0 && At < End;)
        {
            const int32_t Open = Body.Find(L"\"", ESearchCase::CaseSensitive, ESearchDir::FromStart, At + 1);
            const int32_t Close = Open < 0 || Open > End ? -1 : Body.Find(L"\"", ESearchCase::CaseSensitive, ESearchDir::FromStart, Open + 1);
            if (Close < 0)
            {
                break;
            }
            Codes.Add(Body.Mid(Open + 1, Close - Open - 1));
            At = Close;
        }
        GameThread::Enqueue([Codes, Status]()
        {
            UFortRuntimeOptions* Options = const_cast<UFortRuntimeOptions*>(UFortRuntimeOptions::Get());
            if (!Options || Status != 200)
            {
                UE_LOG(LogFortCreative, Warning, TEXT("Creative: the featured islands weren't read (HTTP %u), so the featured rifts load the build's own"), Status);
                return;
            }
            TArray<FString>& Curated = Options->CuratedLinkCodes;
            Curated.Empty();
            FString Listed;
            for (const FString& Code : Codes)
            {
                Curated.Add(Code);
                Listed += (Listed.IsEmpty() ? L"" : L", ") + Code;
            }
            UE_LOG(LogFortCreative, Log, TEXT("Creative: the featured rifts load %s"), Codes.Num() == 0 ? L"the build's own islands (none featured)" : *Listed);
        });
    });
#endif
}

void AFortPlayerControllerAthena::HookCreativeIslandTools()
{
#if WITH_SERVER_CODE
    // 7.10's RPCs; 7.00 and older have none of them.
    UFunction* FromMnemonic = FindStaticFunction_ServerLoadPlotForPortalFromMnemonic();
    if (!AFortAthenaCreativePortal::StaticClass() || !FromMnemonic || !ControllerVTable())
    {
        return;
    }
    LoadCuratedLinkCodes();
    const auto Address = [](uintptr_t Function) { return Function ? Function - Finder::ImageBase() : 0; };

    // The component's mnemonic load, which a code at a rift and the featured rifts use.
    Natives::UFortLevelSaveComponent_LoadPlotFromMnemonic = reinterpret_cast<decltype(Natives::UFortLevelSaveComponent_LoadPlotFromMnemonic)>(
        FunctionReferencing(L"Attempting to load plot from mnemonic %s"));
    UFortLevelSaveComponent::HookLoadPlotFromMnemonic();

    // ServerLoadPlotForPortalFromMnemonic: 7.10's body is the game's but for the rift's load, a call to the shared empty
    // function with the rift, the player's id and the code (0xC84EA0, after the id from 0x12C45F0). Where the whole body
    // is a stub, Core's (and its _Validate where that is one too).
    void** VTable = ControllerVTable();
    const int32_t MnemonicIndex = Finder::ImplementationIndex(FromMnemonic);
    const uintptr_t MnemonicImplementation = MnemonicIndex >= 0 ? reinterpret_cast<uintptr_t>(VTable[MnemonicIndex]) : 0;
    FString MnemonicState = TEXT("slot not found");
    if (MnemonicImplementation && Finder::IsStubFunction(MnemonicImplementation))
    {
        RestoreValidate(FromMnemonic, reinterpret_cast<void*>(&ServerLoadPlotForPortalFromMnemonic_ValidateHK), L"ServerLoadPlotForPortalFromMnemonic");
        RestoreImplementation(FromMnemonic, reinterpret_cast<void*>(&ServerLoadPlotForPortalFromMnemonic_ImplementationHK), L"ServerLoadPlotForPortalFromMnemonic");
        MnemonicState = L"stripped: restored";
    }
    else if (MnemonicImplementation)
    {
        MnemonicState = L"its stripped rift call not found";
        for (const auto& [Site, Target] : Finder::DecodedDirectCalls(MnemonicImplementation))
        {
            if (Finder::IsStubFunction(Target))
            {
                Hooks::RedirectCall(L"AFortPlayerControllerAthena::ServerLoadPlotForPortalFromMnemonic_Implementation's AFortAthenaCreativePortal::LoadPlotFromMnemonicForUser",
                    reinterpret_cast<uint8_t*>(Site), reinterpret_cast<void*>(&AFortAthenaCreativePortal::LoadPlotFromMnemonicForUserHK));
                MnemonicState = FString::Printf(TEXT("0x%llX, its rift call at 0x%llX redirected"), static_cast<uint64_t>(Address(MnemonicImplementation)), static_cast<uint64_t>(Address(Site)));
                break;
            }
        }
        // 16.00 (CL 15685441, 0x4321888) has the rift's empty function inlined: the function ends with the id made and
        // destroyed, and has let go of the code. So the whole of it is Core's, which makes the same checks.
        if (Finder::HasColdPieces() && MnemonicState == L"its stripped rift call not found" && Finder::FunctionStart(MnemonicImplementation) == MnemonicImplementation
            && Finder::FunctionEnd(MnemonicImplementation) - MnemonicImplementation < 0xA0)
        {
            SwapInSubclasses(MnemonicIndex, VTable[MnemonicIndex], reinterpret_cast<void*>(&ServerLoadPlotForPortalFromMnemonic_ImplementationHK),
                L"AFortPlayerControllerAthena::ServerLoadPlotForPortalFromMnemonic_Implementation");
            MnemonicState = L"its rift call inlined: Core's";
        }
    }

    // PublishMyCurrentCreativePlot: 7.10's body (0x3918A0) only destroys the options it takes by value, a few dozen bytes;
    // the game's publish would be far longer. Swapped, with the stripped body kept to destroy them after.
    // 7.40 (CL-5046157) has PublishCreativePlot in its place (slot 0x457, 0xDA3950: the same destructor-only body).
    UFunction* Publish = FindStaticFunction_PublishMyCurrentCreativePlot();
    const bool bPublishTakesVolume = !Publish && FindStaticFunction_PublishCreativePlot();
    Publish = bPublishTakesVolume ? FindStaticFunction_PublishCreativePlot() : Publish;
    const int32_t PublishIndex = Publish ? Finder::ImplementationIndex(Publish) : -1;
    void* const PublishBody = PublishIndex >= 0 ? VTable[PublishIndex] : nullptr;
    FString PublishState = TEXT("slot not found");
    if (PublishBody && IsByValueDestructorBody(PublishBody))
    {
        if (bPublishTakesVolume)
        {
            PublishCreativePlot_ImplementationOG = reinterpret_cast<decltype(PublishCreativePlot_ImplementationOG)>(PublishBody);
            SwapInSubclasses(PublishIndex, PublishBody, reinterpret_cast<void*>(&PublishCreativePlot_ImplementationHK), L"AFortPlayerControllerAthena::PublishCreativePlot_Implementation");
        }
        else
        {
            PublishMyCurrentCreativePlot_ImplementationOG = reinterpret_cast<decltype(PublishMyCurrentCreativePlot_ImplementationOG)>(PublishBody);
            SwapInSubclasses(PublishIndex, PublishBody, reinterpret_cast<void*>(&PublishMyCurrentCreativePlot_ImplementationHK), L"AFortPlayerControllerAthena::PublishMyCurrentCreativePlot_Implementation");
        }
        PublishState = FString::Printf(TEXT("stripped (0x%llX, slot 0x%X): restored"), static_cast<uint64_t>(Address(reinterpret_cast<uintptr_t>(PublishBody))), PublishIndex);
    }
    else if (PublishBody)
    {
        PublishState = FString::Printf(TEXT("native in this build (slot 0x%X)"), PublishIndex);
    }

    // UpdateCreativePlotData (7.40): its body (0xDB4300, slot 0x455) only destroys the info it takes by value.
    UFunction* UpdatePlot = FindStaticFunction_UpdateCreativePlotData();
    const int32_t UpdatePlotIndex = UpdatePlot ? Finder::ImplementationIndex(UpdatePlot) : -1;
    void* const UpdatePlotBody = UpdatePlotIndex >= 0 ? VTable[UpdatePlotIndex] : nullptr;
    FString UpdatePlotState = UpdatePlot ? TEXT("slot not found") : TEXT("not in this build");
    if (UpdatePlotBody && IsByValueDestructorBody(UpdatePlotBody))
    {
        UpdateCreativePlotData_ImplementationOG = reinterpret_cast<decltype(UpdateCreativePlotData_ImplementationOG)>(UpdatePlotBody);
        SwapInSubclasses(UpdatePlotIndex, UpdatePlotBody, reinterpret_cast<void*>(&UpdateCreativePlotData_ImplementationHK), L"AFortPlayerControllerAthena::UpdateCreativePlotData_Implementation");
        UpdatePlotState = FString::Printf(TEXT("stripped (0x%llX, slot 0x%X): restored"), static_cast<uint64_t>(Address(reinterpret_cast<uintptr_t>(UpdatePlotBody))), UpdatePlotIndex);
    }
    else if (UpdatePlotBody)
    {
        UpdatePlotState = FString::Printf(TEXT("native in this build (slot 0x%X)"), UpdatePlotIndex);
    }

    // MakeNewCreativePlot: only 16.20 and 16.30 are known to strip it. 10.10's takes the plot alone, so Core's goes only
    // where the RPC has the name and the locale.
    UFunction* const MakePlot = FindStaticFunction_MakeNewCreativePlot();
    if (MakePlot && MakePlot->FindPropertyByName(FName(L"Locale", FNAME_Find)) && MakePlot->FindPropertyByName(FName(L"Title", FNAME_Find)))
    {
        RestoreImplementation(MakePlot, reinterpret_cast<void*>(&MakeNewCreativePlot_ImplementationHK), L"MakeNewCreativePlot");
    }

    // The checkpoints.
    UFunction* SaveCheckpoint = FindStaticFunction_ServerSaveIslandCheckpoint();
    UFunction* LoadCheckpoint = FindStaticFunction_ServerLoadIslandCheckpoint();
    RestoreValidate(SaveCheckpoint, reinterpret_cast<void*>(&ServerIslandCheckpoint_ValidateHK), L"ServerSaveIslandCheckpoint");
    RestoreValidate(LoadCheckpoint, reinterpret_cast<void*>(&ServerIslandCheckpoint_ValidateHK), L"ServerLoadIslandCheckpoint");
    RestoreImplementation(SaveCheckpoint, reinterpret_cast<void*>(&ServerSaveIslandCheckpoint_ImplementationHK), L"ServerSaveIslandCheckpoint");
    RestoreImplementation(LoadCheckpoint, reinterpret_cast<void*>(&ServerLoadIslandCheckpoint_ImplementationHK), L"ServerLoadIslandCheckpoint");

    // A rift that teleports by interaction (12.21 on; no _Validate: its exec calls the slot straight away).
    FString InteractState = TEXT("not in this build");
    if (UFunction* StartInteract = FindStaticFunction_ServerStartInteractWithIslandPortal())
    {
        InteractState = AFortAthenaCreativePortal::FindStaticFunction_ServerOnInteractWithIslandPortal()
            ? (RestoreImplementation(StartInteract, reinterpret_cast<void*>(&ServerStartInteractWithIslandPortal_ImplementationHK), L"ServerStartInteractWithIslandPortal") ? TEXT("stripped: restored") : TEXT("not restored"))
            : TEXT("not restored: the rift has no ServerOnInteractWithIslandPortal");
    }

    // The save's end, which the publish and the backup wait for: Core's native on the component's class, with
    // OnFinishedWritingCloudFiles' signature.
    UClass* SaveClass = UFortLevelSaveComponent::StaticClass();
    const UFunction* Signature = SaveClass ? SaveClass->FindDelegateSignature(L"OnFinishedWritingCloudFiles") : nullptr;
    IslandSavedHandler = Signature && Finder::ResolveClassFunctionMap() ? SaveClass->AddNativeFunction(L"HandleIslandSavedForTools", &ExecHandleIslandSaved, Signature) : nullptr;

    UE_LOG(LogFortCreative, Log, TEXT("Finder: Creative's island tools: UFortLevelSaveComponent's mnemonic load 0x%llX; ServerLoadPlotForPortalFromMnemonic %s; %s %s; ")
        TEXT("UpdateCreativePlotData %s; ServerStartInteractWithIslandPortal %s; the save's end handler %s"), Address(reinterpret_cast<uintptr_t>(Natives::UFortLevelSaveComponent_LoadPlotFromMnemonic)), *MnemonicState,
        bPublishTakesVolume ? L"PublishCreativePlot" : L"PublishMyCurrentCreativePlot", *PublishState, *UpdatePlotState, *InteractState,
        IslandSavedHandler ? L"added" : L"not added");
    if (!Natives::UFortLevelSaveComponent_LoadPlotFromMnemonic || !IslandSavedHandler || !Natives::UFortLevelSaveComponent_CloudSave)
    {
        UE_LOG(LogFortCreative, Error, TEXT("Finder: Creative's island tools are missing a part, so island codes, publishing or backups don't work (see the line above)"));
    }
#endif
}
