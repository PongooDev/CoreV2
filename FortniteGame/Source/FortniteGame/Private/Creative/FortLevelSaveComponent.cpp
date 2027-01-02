#include "pch.h"
#include "Creative/FortLevelSaveComponent.h"
#include "Algo/Sort.h"
#include "AsyncTaskQueue.h"
#include "Athena/Mutators/FortMutatorListComponent.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "BackendRequest.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Creative/FortActorOptionsComponent.h"
#include "Creative/FortAthenaCreativePortal.h"
#include "Creative/FortCreativePortalManager.h"
#include "Creative/FortCreativeMoveTool.h"
#include "Creative/FortMinigameSettingsBuilding.h"
#include "Creative/FortVolume.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Components/SceneComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/InheritableComponentHandler.h"
#include "Engine/Level.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortGameInstance.h"
#include "FortRuntimeOptions.h"
#include "GameFramework/Actor.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "HAL/PlatformFilemanager.h"
#include "HAL/PlatformTime.h"
#include "HAL/ThreadHeartBeat.h"
#include "Hooks.h"
#include "IPlatformFilePak.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet/KismetTextLibrary.h"
#include "Log.h"
#include "GameThread.h"
#include "Misc/Char.h"
#include "Natives.h"
#include "Online/NotForLicensees/FortMcpConfig.h"
#include "PlaysetLevelStreamComponent.h"
#include "ReflectionParams.h"
#include "SidecarSys.h"
#include "Templates/SharedPointer.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/ObjectKey.h"
#include "UObject/PrimaryAssetId.h"
#include "UObject/Stack.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtr.h"

#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <vector>

#include <Windows.h>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortLevelSaveComponent, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortLevelSaveComponent)

// The DSS app the islands are kept in: the game's own (7.00's app_name global, 0x512EDE0, set to "creative").
static constexpr const wchar_t* CreativeAppName = L"creative";

// Core's helpers for the island load, defined below.
static bool AppliesSaveAsQueueStep();
static void BindRecordSpawned(UFortLevelSaveComponent* Component);
static void CheckInLoadedPlot(UFortLevelSaveComponent* Component);
static FString DescribeLoadedIsland(const UFortLevelSaveComponent* Component);
static void FinishPlotLoad(UFortLevelSaveComponent* Component, bool bSucceeded, const FString& ErrorCode);
static void LoadFeaturedIslandFallback(UFortLevelSaveComponent* Component);
static void LoadRestrictedPlotFromDefault(UFortLevelSaveComponent* Component);
static bool QueuePlayset(UFortLevelSaveComponent* Component, UAsyncTaskQueue* Queue, AFortVolume* Volume, const TAssetPtr<UObject>* Playset);
static bool EndIfUnloaded(UFortLevelSaveComponent* Component, const UFortLevelSaveComponent::FPlotLoad& PlotLoad, const FString& User, const FString& FileName);
static void ResetIslandSettings(UFortLevelSaveComponent* Component);
static void SetLoadedLinkData(UFortLevelSaveComponent* Component, const FString& LinkJson);
static bool WaitForPlaysetRecord(UFortLevelSaveComponent* Component, TFunction<void()> OnReady);

#if WITH_SERVER_CODE
// The number of the last load LoadPlotForUser or LoadPlotFromMnemonic began on each component. The plot alone doesn't
// tell two loads of one island apart (chosen, another one chosen, and the first again before it was in).
static TMap<const UFortLevelSaveComponent*, int32_t> PlotLoadNumbers;
// The number of the last load that ended with the island's record whole (FinishPlotLoad).
static TMap<const UFortLevelSaveComponent*, int32_t> SucceededPlotLoads;
// The islands' files that are being replaced by their checkpoints (SetRestoringFile).
static TArray<FString> RestoringFiles;

static UFortLevelSaveComponent::FPlotLoad CurrentPlotLoad(const UFortLevelSaveComponent* Component)
{
    const int32_t* const Number = PlotLoadNumbers.Find(Component);
    return { FWeakObjectPtr(reinterpret_cast<UObject*>(static_cast<UFortCreativeRealEstatePlotItem*>(Component->LoadedPlot))), Number ? *Number : 0 };
}

// Begins the load of LoadedPlot, or with bPublished of a published island, which has none.
static UFortLevelSaveComponent::FPlotLoad StartPlotLoad(const UFortLevelSaveComponent* Component, bool bPublished)
{
    static int32_t LastNumber = 0;
    PlotLoadNumbers.Add(Component, ++LastNumber);
    UFortLevelSaveComponent::FPlotLoad Load = CurrentPlotLoad(Component);
    Load.bPublished = bPublished;
    return Load;
}

// Whether Load is the component's last one and its plot is still in the volume (none for a published island's).
static bool IsCurrentPlotLoad(const UFortLevelSaveComponent* Component, const UFortLevelSaveComponent::FPlotLoad& Load)
{
    const UFortLevelSaveComponent::FPlotLoad Current = CurrentPlotLoad(Component);
    return Load.Number == Current.Number && (Load.bPublished ? !static_cast<UFortCreativeRealEstatePlotItem*>(Component->LoadedPlot)
        : Load.Plot.Get() && Load.Plot.Get() == Current.Plot.Get());
}

// Whether the component's record is LoadedPlot's own island and whole: its load, the last one begun, ended with success.
static bool IsPlotRecordWhole(const UFortLevelSaveComponent* Component)
{
    const int32_t* const Number = PlotLoadNumbers.Find(Component);
    const int32_t* const Succeeded = SucceededPlotLoads.Find(Component);
    return Component->bIsLoaded && Number && Succeeded && *Number == *Succeeded;
}

static bool IsRestoringFile(const FString& FileName)
{
    return RestoringFiles.IndexOfByPredicate([&FileName](const FString& Restoring) { return Restoring.Equals(FileName, ESearchCase::IgnoreCase); }) >= 0;
}
#endif

void UFortLevelSaveComponent::SetRestoringFile(const FString& FileName, bool bRestoring)
{
#if WITH_SERVER_CODE
    RestoringFiles.RemoveAll([&FileName](const FString& Restoring) { return Restoring.Equals(FileName, ESearchCase::IgnoreCase); });
    if (bRestoring)
    {
        RestoringFiles.Add(FileName);
    }
#endif
}

namespace
{

    // An FAsyncTaskResult (the island steps' delegates take it as their one parameter), built and destroyed through its
    // script struct.
    class FAsyncTaskResultStorage
    {
    public:
        FAsyncTaskResultStorage(bool bSucceeded, const FString& ErrorCode)
        {
            UScriptStruct* Struct = FAsyncTaskResult::StaticStruct();
            if (!Struct)
            {
                return;
            }
            Storage.AddZeroed(Struct->GetStructureSize());
            Struct->InitializeStruct(Storage.GetData());
            Get().bSucceeded = bSucceeded;
            Get().ErrorCode = ErrorCode;
        }

        ~FAsyncTaskResultStorage()
        {
            if (Storage.Num() > 0)
            {
                FAsyncTaskResult::StaticStruct()->DestroyStruct(Storage.GetData());
            }
        }

        bool IsValid() const { return Storage.Num() > 0; }
        FAsyncTaskResult& Get() { return *reinterpret_cast<FAsyncTaskResult*>(Storage.GetData()); }

    private:
        TArray<uint8_t> Storage;
    };
}

static void CallNoParams(UObject* Object, UFunction* Function)
{
    Reflection::FParams Params(Function, true);
    if (Object && Function)
    {
        Params.Call(Object);
    }
}

FString UFortCreativeRealEstatePlotItem::GetItemId() const
{
    // UMcpItem's id getter, returned by value (the caller's FString), as ServerLoadPlotForPortal_Implementation and the
    // island's file name (0xF475F0) call it.
    FString Result;
    if (Natives::UMcpItem_GetItemIdIndex < 0)
    {
        // 7.20 strips ServerLoadPlotForPortal_Implementation, where Core finds the getter's slot: the getter
        // (UFortAccountItem::GetInstanceId, 7.20 slot 0x83 0x85E350: lea rdx, [rcx+0B8h]) copies the reflected InstanceId.
        if (Member_InstanceId.IsAvailable())
        {
            Result = InstanceId;
        }
        return Result;
    }
    using FGetItemId = FString* (*)(const UObject* This, FString* Out);
    void** VTable = *reinterpret_cast<void** const*>(this);
    reinterpret_cast<FGetItemId>(VTable[Natives::UMcpItem_GetItemIdIndex])(this, &Result);
    return Result;
}

bool UFortCreativeRealEstatePlotItem::IsDeleted() const
{
    return Member_DeletedAt.IsAvailable() && DeletedAt.Ticks != FDateTime::MaxValue().Ticks;
}

FText UFortCreativeRealEstatePlotItem::GetIslandDisplayName() const
{
    // The item's islandName attribute once the island has a name of its own (the client's SetCreativePlotIslandName,
    // which 7.00 can't send, so none has), from 7.40 its title (SetCreativePlotMetadata); else the template's
    // "Island {islandIndex}" with the item's number.
    FString Name = Member_IslandName.IsAvailable() ? IslandName : IslandTitle;
    if (Name.IsEmpty())
    {
        UObject* Definition = Member_ItemDefinition.IsAvailable() ? static_cast<UObject*>(ItemDefinition) : nullptr;
        UFortCreativeRealEstatePlotItemDefinition* PlotDefinition = Cast<UFortCreativeRealEstatePlotItemDefinition>(Definition);
        if (PlotDefinition)
        {
            Name = UKismetTextLibrary::Conv_TextToString(PlotDefinition->UIDisplayName);
        }
        const FString Number = FString::Printf(L"%d", Member_IslandIndex.IsAvailable() ? static_cast<int32_t>(IslandIndex) : 0);
        Name = Name.Replace(L"{islandIndex}", *Number, ESearchCase::CaseSensitive);
    }
    if (Name.IsEmpty())
    {
        Name = GetItemId();
    }
    return UKismetTextLibrary::Conv_StringToText(Name);
}

// The header ULevelSaveRecord::ReadFromArchive (11.10 CL-9901083 0x18BF4A0, 11.31 0x1B47B60; the header itself
// 11.10 0x18C7BB0, 11.31 0x1B51250, 11.40 0x1BC1200) reads before the record: PackageName (an FName, loaded as an
// FString), int16 SaveVersion, int32 bCompressed, from SaveVersion 14 an FString (record +0x268 on 11.31/11.40; empty
// in the 11.3x files seen, #983), then the record's bytes as a TArray<uint8>, a compressed block (PACKAGE_FILE_TAG
// 0x9E2A83C1 first) when bCompressed. The build's own version is what its constructor gives SaveVersion (11.31
// 0x1B2AE10: 15), so the class default's SaveVersion; 11.40's reader refuses a newer file itself, an older build has
// no reader for the newer header and would take the FString's length as the array's. ReadFromArchive never checks
// the archive's error before it decompresses: a file whose header doesn't read (a bad name length, a negative or too
// long array) leaves the array empty, and FArchiveLoadCompressedProxy reads the block's tag from a null pointer (#980,
// 11.10: memcpy from 0x0 under ReadFromBuffer). Epic's DSS only ever served the game files its own servers wrote;
// Core-Backend serves whatever an island's file holds. Empty when the header reads, else what's wrong with it.
static FString DescribeLevelRecordHeaderProblem(const TArray<uint8_t>& Bytes, int16_t BuildSaveVersion)
{
    const int32_t Size = Bytes.Num();
    int32_t At = 0;
    const auto ReadInt32 = [&Bytes, Size, &At](int32_t& Out)
    {
        if (Size - At < static_cast<int32_t>(sizeof(int32_t)))
        {
            return false;
        }
        FMemory::Memcpy(&Out, Bytes.GetData() + At, sizeof(int32_t));
        At += sizeof(int32_t);
        return true;
    };

    int32_t NameLength = 0;
    if (!ReadInt32(NameLength))
    {
        return L"too short for a record header";
    }
    // An FString: ANSI with its terminator when positive, UTF-16 when negative.
    const auto SkipString = [&Bytes, Size, &At](int32_t Length, const wchar_t* What) -> FString
    {
        constexpr int32_t MaxLength = 1024;
        if (Length < -MaxLength || Length > MaxLength)
        {
            return FString::Printf(TEXT("its %s's length %d isn't a string's"), What, Length);
        }
        const int32_t StringBytes = Length < 0 ? -Length * static_cast<int32_t>(sizeof(char16_t)) : Length;
        if (Size - At < StringBytes)
        {
            return FString::Printf(TEXT("its %s (%d bytes) runs past the file"), What, StringBytes);
        }
        if (StringBytes > 0 && (Bytes[At + StringBytes - 1] != 0 || (Length < 0 && Bytes[At + StringBytes - 2] != 0)))
        {
            return FString::Printf(TEXT("its %s has no terminator"), What);
        }
        At += StringBytes;
        return FString();
    };
    if (FString Problem = SkipString(NameLength, L"record name"); !Problem.IsEmpty())
    {
        return Problem;
    }

    if (Size - At < static_cast<int32_t>(sizeof(int16_t)))
    {
        return L"it ends before its SaveVersion";
    }
    int16_t SaveVersion = 0;
    FMemory::Memcpy(&SaveVersion, Bytes.GetData() + At, sizeof(int16_t));
    At += sizeof(int16_t);
    if (BuildSaveVersion > 0 && SaveVersion > BuildSaveVersion)
    {
        return FString::Printf(TEXT("it was saved by a newer build, SaveVersion %d; this build reads up to %d"), SaveVersion, BuildSaveVersion);
    }
    int32_t bCompressed = 0;
    if (!ReadInt32(bCompressed))
    {
        return L"it ends before its record's data";
    }
    if (SaveVersion >= 14)
    {
        int32_t StringLength = 0;
        if (!ReadInt32(StringLength))
        {
            return L"it ends before its record's data";
        }
        if (FString Problem = SkipString(StringLength, L"header string"); !Problem.IsEmpty())
        {
            return Problem;
        }
    }
    int32_t DataSize = 0;
    if (!ReadInt32(DataSize))
    {
        return L"it ends before its record's data";
    }
    if (DataSize < 0 || DataSize > Size - At)
    {
        return FString::Printf(TEXT("its record's data size %d doesn't fit the %d bytes after the header"), DataSize, Size - At);
    }
    constexpr uint8_t PackageFileTag[] = { 0xC1, 0x83, 0x2A, 0x9E };
    if (bCompressed != 0 && (DataSize < 8 || FMemory::Memcmp(Bytes.GetData() + At, PackageFileTag, sizeof(PackageFileTag)) != 0))
    {
        return FString::Printf(TEXT("its compressed record (%d bytes) doesn't start with a compressed block"), DataSize);
    }
    return FString();
}

bool ULevelSaveRecord::ReadFromBuffer(const TArray<uint8_t>& Bytes)
{
    if (!Natives::ULevelSaveRecord_ReadFromBuffer || Bytes.Num() == 0)
    {
        return false;
    }
    const ULevelSaveRecord* Default = Member_SaveVersion.IsAvailable() ? GetDefault<ULevelSaveRecord>() : nullptr;
    if (const FString Problem = DescribeLevelRecordHeaderProblem(Bytes, Default ? Default->SaveVersion : 0); !Problem.IsEmpty())
    {
        UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Creative: %d bytes aren't a level record the game can read (%s), so the build's ULevelSaveRecord::ReadFromBuffer isn't given them"),
            Bytes.Num(), *Problem);
        return false;
    }
    // ReadFromArchive's answer (7.00 0x10898F0: false on data it can't decompress).
    return Natives::ULevelSaveRecord_ReadFromBuffer(this, Bytes);
}

int32_t ULevelSaveRecord::MoveActors(const FVector& Offset)
{
    // ActorInstanceRecord has no reflected members: its layout is taken by its size.
    const UScriptStruct* const InstanceStruct = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.ActorInstanceRecord");
    const int32_t InstanceSize = InstanceStruct ? InstanceStruct->GetStructureSize() : 0;
    int32_t NumMoved = 0;
    const auto Move = [&](FScriptMap& Records)
    {
        if (InstanceSize == sizeof(FActorInstanceRecordGuid))
        {
            for (TPair<FGuid, FActorInstanceRecordGuid>& Pair : reinterpret_cast<TMap<FGuid, FActorInstanceRecordGuid>&>(Records))
            {
                Pair.Value.RelativeTransform.Translation = Pair.Value.RelativeTransform.Translation + Offset;
                ++NumMoved;
            }
        }
    };
    if (HasActorInstanceRecords())
    {
        Move(ActorInstanceRecords);
    }
    if (Member_VolumeInfoActorRecords.IsAvailable())
    {
        Move(VolumeInfoActorRecords);
    }
    return NumMoved;
}

void ULevelSaveRecord::NotifyFinishedRead(bool bSucceeded)
{
    if (Natives::ULevelSaveRecord_NotifyFinishedRead)
    {
        Natives::ULevelSaveRecord_NotifyFinishedRead(this, bSucceeded);
    }
}

void ULevelSaveBaseComponent::ApplySaveToWorld()
{
    // 7.10 (CL-4667333) takes bComplexShouldSpawn; the game's own native call of it (0x13649A3) passes false.
    UFunction* Function = FindStaticFunction_ApplySaveToWorld();
    Reflection::FParams Params(Function, true);
    if (Function && Params.Has(L"bComplexShouldSpawn"))
    {
        Params.Set(L"bComplexShouldSpawn", false);
    }
    if (Function)
    {
        Params.Call(this);
    }
}

FMulticastScriptDelegate* ULevelSaveBaseComponent::ApplySaveToWorldAsync(bool bComplexShouldSpawn)
{
    FMulticastScriptDelegate* const Spawned = Natives::ULevelSaveBaseComponent_ApplySaveToWorldAsync
        ? static_cast<FMulticastScriptDelegate*>(Natives::ULevelSaveBaseComponent_ApplySaveToWorldAsync(this, bComplexShouldSpawn)) : nullptr;
    if (UFortLevelSaveComponent* const FortComponent = Cast<UFortLevelSaveComponent>(static_cast<UObject*>(this)))
    {
        FortComponent->PrioritizePlayersRecord();
    }
    return Spawned;
}

void UFortLevelSaveComponent::PrioritizePlayersRecord()
{
    AActor* const Volume = GetOwner();
    AFortVolumeManager* const Manager = Volume && static_cast<UFortCreativeRealEstatePlotItem*>(LoadedPlot) ? AFortVolumeManager::Get(Volume) : nullptr;
    if (Manager)
    {
        Manager->PrioritizeLevelRecord(LevelRecord);
    }
}

const TAssetPtr<UObject>* UFortCreativeRealEstatePlotItem::GetBasePlayset() const
{
    UObject* Definition = ItemDefinition;
    UClass* DefinitionClass = UFortCreativeRealEstatePlotItemDefinition::StaticClass();
    if (!Definition || !DefinitionClass || !Definition->IsA(DefinitionClass))
    {
        return nullptr;
    }
    return &static_cast<const TAssetPtr<UObject>&>(static_cast<UFortCreativeRealEstatePlotItemDefinition*>(Definition)->BasePlayset);
}

void ULevelSaveBaseComponent::ConstructNewLevelRecord(AActor* Owner)
{
    Reflection::FParams Params(FindStaticFunction_ConstructNewLevelRecord(), true);
    if (Params.Set(L"Owner", Owner))
    {
        Params.Call(this);
    }
}

void ULevelSaveBaseComponent::SaveOutLevelRecord()
{
    CallNoParams(this, FindStaticFunction_SaveOutLevelRecord());
}

void ULevelSaveBaseComponent::StartPeriodicSaveTimer()
{
    CallNoParams(this, FindStaticFunction_StartPeriodicSaveTimer());
}

void ULevelSaveBaseComponent::StopPeriodicSaveTimer()
{
    CallNoParams(this, FindStaticFunction_StopPeriodicSaveTimer());
}

bool ULevelSaveBaseComponent::RegisterCreationToRollback(AActor* Actor)
{
    Reflection::FParams Params(FindStaticFunction_RegisterCreationToRollback(), true);
    return Params.Set(L"Actor", reinterpret_cast<UObject*>(Actor)) && Params.Call(this);
}

bool ULevelSaveBaseComponent::RegisterNewActor(AActor* Actor)
{
    Reflection::FParams Params(FindStaticFunction_RegisterNewActor(), true);
    return Params.Set(L"Actor", reinterpret_cast<UObject*>(Actor)) && Params.Call(this);
}

AFortVolume* UFortLevelSaveComponent::GetVolume() const
{
    return Cast<AFortVolume>(reinterpret_cast<UObject*>(GetOwner()));
}

UFortLevelSaveComponent* UFortLevelSaveComponent::GetForVolume(AActor* Volume)
{
    UClass* ComponentClass = StaticClass();
    const TArray<UActorComponent*> Components = Volume && ComponentClass ? Volume->GetComponentsByClass(ComponentClass) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UFortLevelSaveComponent*>(Components[0]) : nullptr;
}

bool UFortLevelSaveComponent::IsOwnedBy(const FUniqueNetIdRepl& UserId) const
{
    const FUniqueNetIdRepl& Owner = AccountIdOfOwner;
    return UserId.IsValid() && Owner.IsValid() && Owner.ToString().Equals(UserId.ToString());
}

bool UFortLevelSaveComponent::DoesPlayerHavePermissionToEdit(const FUniqueNetIdRepl& UserRequestingPermission) const
{
    UFunction* Function = FindStaticFunction_DoesPlayerHavePermissionToEdit();
    Reflection::FParams Params(Function, true);
    if (!Function || !Params.CopyStruct(L"UserRequestingPermission", &UserRequestingPermission) || !Params.Call(const_cast<UFortLevelSaveComponent*>(this)))
    {
        return false;
    }
    const bool* Result = Params.Get<bool>(L"ReturnValue");
    return Result && *Result;
}

// The island's owner and its PlotPermissions, with the players' names, for the permissions log line.
static FString DescribePlotPermissions(const UFortLevelSaveComponent* Component)
{
    // An account id as the player with it is named in the match ("Marvelco"), else the id itself.
    const auto NameOf = [Component](const FString& AccountId)
    {
        UWorld* World = Component->GetWorld();
        AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
        if (GameState && !AccountId.IsEmpty())
        {
            const TArray<APlayerState*>& Players = GameState->PlayerArray;
            for (int32_t Index = 0; Index < Players.Num(); ++Index)
            {
                APlayerState* Player = Players[Index];
                const FUniqueNetIdRepl* PlayerId = Player ? &static_cast<const FUniqueNetIdRepl&>(Player->UniqueId) : nullptr;
                if (PlayerId && PlayerId->IsValid() && PlayerId->ToString().Equals(AccountId, ESearchCase::IgnoreCase))
                {
                    return Player->GetPlayerName();
                }
            }
        }
        return AccountId;
    };
    const FUniqueNetIdRepl& Owner = Component->AccountIdOfOwner;
    const FString OwnerName = Owner.IsValid() ? NameOf(Owner.ToString()) : FString(L"no one");
    if (!UFortLevelSaveComponent::HasPlotPermissions())
    {
        return FString::Printf(TEXT("owner %s"), *OwnerName);
    }
    const FFortCreativePlotPermissionData& Permissions = Component->PlotPermissions;
    FString WhiteList;
    const TArray<FString>& Ids = Permissions.WhiteList;
    for (int32_t Index = 0; Index < Ids.Num(); ++Index)
    {
        WhiteList += (WhiteList.IsEmpty() ? TEXT("") : TEXT(", ")) + NameOf(Ids[Index]);
    }
    // EFortCreativePlotPermission: Private 0, Public 1.
    return FString::Printf(TEXT("owner %s, %s"), *OwnerName, static_cast<uint8_t>(Permissions.Permission) == 1 ? TEXT("Public (everyone may edit)")
        : *FString::Printf(TEXT("Private (whitelist: %s)"), WhiteList.IsEmpty() ? TEXT("empty") : *WhiteList));
}

void UFortLevelSaveComponent::OnModifyCreativePlotPermissionsCompleteHK(UFortLevelSaveComponent* This, const FMcpQueryResult* Result, void* NewPermissions)
{
    This->OnModifyCreativePlotPermissionsComplete(*Result, NewPermissions);
}

void UFortLevelSaveComponent::OnModifyCreativePlotPermissionsComplete(const FMcpQueryResult& Result, void* NewPermissions)
{
    // FMcpQueryResult's first member is bSucceeded, what the build's own tests first (7.30 0x108EE7F).
    const bool bSucceeded = *reinterpret_cast<const bool*>(&Result);
    // The build's own: bPermissionsSaveInProgress cleared, then on success PlotPermissions takes the new permissions
    // (7.30 0x108EE9B), which replicate to the island's players; on failure "Error changing perms %s". It takes the new
    // permissions by value and destroys them.
    Natives::UFortLevelSaveComponent_OnModifyCreativePlotPermissionsComplete(this, &Result, NewPermissions);

#if WITH_SERVER_CODE
    // What it lost: 7.10's and 7.20's end of a permissions change (AFortPlayerStateAthena's MCP completion, 7.10 0xCAC630,
    // 7.20 0xD89D50: ProcessMulticastDelegate on each controller's OnCreativePermissionsChanged, +0x2118 and +0x2148)
    // told every player in the owner's island its permissions had changed. 7.30 (CL-4834550) moved the permissions onto
    // the island's component and this completion has no such broadcast, nor has anything else in the build: the only
    // broadcaster of the delegate left is the controller's OnMinigameVolumeStateChanged (0xD70510, the island's state
    // changing for a game). Athena_PlayerController still binds PermissionsChanged to it, and its HandlePermissions is
    // what gives and takes the Creative phone; its recheck timer only runs for a player who already has the phone. So a
    // player given island edit got the building and flying the game's own checks allow (DoesPlayerHavePermissionToEdit,
    // 0x106FBE0, reads the whitelist) but no phone until they entered the island again (AFortVolumeManager's
    // HandleActorEnteredVolume -> OnEnterVolume), and one whose edit was taken kept it up to the timer's 10 s.
    // Core's: the broadcast restored here, after the build's own, to the players in this island (the volume manager's
    // GetAllPlayersInVolume; 7.20 asked it for the players in the volume its owner stood in). It runs on a failed change
    // too, as 7.20's did: they are re-checked against the permissions the island has.
    AFortVolume* Island = GetVolume();
    AFortVolumeManager* Manager = Island ? AFortVolumeManager::Get(this) : nullptr;
    const TArray<AController*> Players = Manager ? Manager->GetAllPlayersInVolume(Island) : TArray<AController*>();
    FString Told;
    int32_t Count = 0;
    for (AController* Controller : Players)
    {
        AFortPlayerControllerAthena* Player = Controller ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller)) : nullptr;
        if (!Player)
        {
            continue;
        }
        const FMulticastScriptDelegate& PermissionsChanged = Player->OnCreativePermissionsChanged;
        PermissionsChanged.ProcessMulticastDelegate(nullptr);
        APlayerState* State = static_cast<APlayerState*>(reinterpret_cast<AController*>(Player)->PlayerState);
        const bool bMayEdit = State && DoesPlayerHavePermissionToEdit(State->UniqueId);
        Told += FString::Printf(TEXT("%s%s (%s)"), Told.IsEmpty() ? TEXT("") : TEXT(", "), State ? *State->GetPlayerName() : TEXT("a player"),
            bMayEdit ? TEXT("may edit") : TEXT("may not edit"));
        ++Count;
    }
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: the island %s's edit permissions %s: %s; %d player(s) on it told (OnCreativePermissionsChanged)%s%s"),
        Island ? *Island->GetName() : L"(none)", bSucceeded ? L"changed" : L"didn't change (the MCP refused ModifyCreativePlotPermissions)",
        *DescribePlotPermissions(this), Count, Told.IsEmpty() ? L"" : L": ", *Told);
#endif
}

void UFortLevelSaveComponent::HookPermissions()
{
#if WITH_SERVER_CODE
    // 7.30+ only: the permissions on the island's component. 7.00 to 7.20 keep them on the creative profile, and their
    // completion (on AFortPlayerStateAthena) makes the broadcast itself.
    if (!IsAvailable() || !HasPlotPermissions() || !AFortPlayerControllerAthena::HasCreativePermissionsChanged())
    {
        return;
    }
    // The completion is the function that logs its failure (7.30 0x108EE70, 7.40 0x10B6800); the one place that takes
    // its address is the request's (7.30 0x109B900, 7.40 0x10C35F0), which binds it with the new permissions as the
    // delegate's payload (lea rax at 7.30 0x109B9CF, 7.40 0x10C36BF).
    // std::vector: the Finder's own returns.
    const std::vector<uintptr_t> Refs = Finder::StringRefs(L"Error changing perms %s");
    const uintptr_t Complete = Refs.empty() ? 0 : Finder::FunctionStart(Refs.front());
    const std::vector<uintptr_t> Binds = Complete ? Finder::AddressRefs(Complete) : std::vector<uintptr_t>();
    if (Binds.size() != 1 || !AFortVolumeManager::FindStaticFunction_GetAllPlayersInVolume() || !FindStaticFunction_DoesPlayerHavePermissionToEdit())
    {
        UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Finder: UFortLevelSaveComponent::OnModifyCreativePlotPermissionsComplete 0x%llX (%llu binding(s), AFortVolumeManager::GetAllPlayersInVolume %s), ")
            TEXT("so an island's players aren't told when its owner changes who may edit it (no Creative phone until they enter it again)"),
            Complete ? Complete - Finder::ImageBase() : 0, Binds.size(), AFortVolumeManager::FindStaticFunction_GetAllPlayersInVolume() ? L"found" : L"missing");
        return;
    }
    Natives::UFortLevelSaveComponent_OnModifyCreativePlotPermissionsComplete = reinterpret_cast<decltype(Natives::UFortLevelSaveComponent_OnModifyCreativePlotPermissionsComplete)>(Complete);
    const bool bBound = Hooks::RedirectAddress(L"UFortLevelSaveComponent::OnModifyCreativePlotPermissionsComplete", reinterpret_cast<uint8_t*>(Binds.front()),
        reinterpret_cast<void*>(&OnModifyCreativePlotPermissionsCompleteHK));
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Finder: UFortLevelSaveComponent::OnModifyCreativePlotPermissionsComplete 0x%llX, bound at 0x%llX: %s"), Complete - Finder::ImageBase(),
        Binds.front() - Finder::ImageBase(), bBound ? L"Core's tells the island's players their permissions changed" : L"not bound");
#endif
}

FString UFortLevelSaveComponent::GetCloudSaveFileName() const
{
    // 0xF476E0: islands/personal/%s/%s, the owner's account id and the plot's "%s.island" (0xF475F0).
    UFortCreativeRealEstatePlotItem* Plot = LoadedPlot;
    const FUniqueNetIdRepl& Owner = AccountIdOfOwner;
    if (!Plot || !Owner.IsValid())
    {
        return FString();
    }
    return FString::Printf(TEXT("islands/personal/%s/%s.island"), *Owner.ToString(), *Plot->GetItemId());
}

FString UFortLevelSaveComponent::GetCheckpointFileName() const
{
    // 7.10's 0xF76CE0 with its checkpoint flag: islands/personal/%s/%s.%s, "checkpoint.island" in place of "island".
    UFortCreativeRealEstatePlotItem* Plot = LoadedPlot;
    const FUniqueNetIdRepl& Owner = AccountIdOfOwner;
    if (!Plot || !Owner.IsValid())
    {
        return FString();
    }
    return FString::Printf(TEXT("islands/personal/%s/%s.checkpoint.island"), *Owner.ToString(), *Plot->GetItemId());
}

// The components whose link is being asked for (the restored load): the queue is empty while its last step runs.
static TSet<const UFortLevelSaveComponent*> PendingLinkQueries;

static void BroadcastResult(const FMulticastScriptDelegate& Delegate, bool bSucceeded, const FString& ErrorCode)
{
    FAsyncTaskResultStorage Result(bSucceeded, ErrorCode);
    if (Result.IsValid())
    {
        Delegate.ProcessMulticastDelegate(&Result.Get());
    }
}

// The plot template a link's islandType names ("CreativePlot:temperate_medium"), from the asset manager.
static UFortCreativeRealEstatePlotItemDefinition* FindPlotDefinition(const FString& IslandType)
{
    FString Type;
    FString Name;
    if (!UFortCreativeRealEstatePlotItemDefinition::StaticClass() || !IslandType.Split(L":", &Type, &Name))
    {
        return nullptr;
    }
    FPrimaryAssetId AssetId;
    AssetId.PrimaryAssetType.Name = FName(*Type);
    AssetId.PrimaryAssetName = FName(*Name);
    const FString Path = UKismetSystemLibrary::GetSoftObjectReferenceFromPrimaryAssetId(AssetId);
    return Path.IsEmpty() ? nullptr : Cast<UFortCreativeRealEstatePlotItemDefinition>(LoadObject<UObject>(nullptr, *Path));
}

// A published island now loads into the space: the hub rifts linked to it that nobody owns become published rifts (a
// featured island's, or a code a player entered at such a rift). 12.21 has no native caller of SetIsPublishedPortal
// (its server half is compiled out); best guess at Epic's place: the mnemonic load's start, which every published
// island's load goes through. A player's own rift keeps its owner, and LoadPlotForUser clears the flag. Returns how
// many rifts are linked to the space.
static int32_t SetLinkedRiftsPublished(UFortLevelSaveComponent* Component)
{
    AFortVolume* const Volume = Component->GetVolume();
    AFortCreativePortalManager* const Manager = Volume ? AFortCreativePortalManager::Get(reinterpret_cast<AActor*>(Volume)) : nullptr;
    if (!Manager)
    {
        return 0;
    }
    int32_t Linked = 0;
    const TArray<AFortAthenaCreativePortal*>& All = Manager->AllPortals;
    for (AFortAthenaCreativePortal* Portal : All)
    {
        if (Portal && !Portal->bReturnToCreativeHub && static_cast<AFortVolume*>(Portal->LinkedVolume) == Volume)
        {
            ++Linked;
            if (!Portal->HasOwner())
            {
                Portal->SetIsPublishedPortal(true);
            }
        }
    }
    return Linked;
}

void UFortLevelSaveComponent::LoadPlotFromMnemonic(const FUniqueNetIdRepl& UserId, const FString& Mnemonic)
{
#if WITH_SERVER_CODE
    if (!Natives::UFortLevelSaveComponent_LoadPlotFromMnemonic)
    {
        UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Creative: the island %s can't load: UFortLevelSaveComponent's mnemonic load wasn't found"), *Mnemonic);
        return;
    }
    if (!Natives::UFortLevelSaveComponent_LoadPlotFromMnemonicStripped)
    {
        SetLinkedRiftsPublished(this);
        Natives::UFortLevelSaveComponent_LoadPlotFromMnemonic(this, UserId, Mnemonic);
        return;
    }
    AFortVolume* const Volume = GetVolume();
    AActor* const VolumeActor = reinterpret_cast<AActor*>(Volume);
    const FString Code = Mnemonic;
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: Attempting to load plot from mnemonic %s into %s"), *Code, VolumeActor ? *VolumeActor->GetName() : L"no volume");
    UAsyncTaskQueue* const Queue = Volume && VolumeActor->Role == ROLE_Authority ? Volume->GetTaskQueue() : nullptr;
    // EBackupSaveState::InProgress: a checkpoint is being restored here.
    const bool bBusy = Queue && (!Queue->IsEmpty() || PendingLinkQueries.Contains(this) || (Member_RestoringState.IsAvailable() && RestoringState == 1));
    const wchar_t* const Error = !Queue ? L"not_authorized" : BackendRequest::LinksMnemonicPath(Mnemonic).IsEmpty() ? L"invalid_mnemonic" : bBusy ? L"queue_busy" : nullptr;
    if (Error)
    {
        UE_LOG(LogFortLevelSaveComponent, Warning, TEXT("Creative: Rejecting plot load for mnemonic %s: %s"), *Code, Error);
        BroadcastResult(OnStartPlotLoadForUser, false, Error);
        return;
    }

    // 10.40's intact load (0x161F250) counts the load on the volume manager here, so the match doesn't start
    // (ReadyToStartMatch: AreIslandsLoading) before the hub and featured islands are in; OnPlotLoadComplete undoes it. Core
    // skips a second count while one is open (Epic's sets the flag again), so a load that replaces one can't leak it.
    const ptrdiff_t CountedOffset = Natives::UFortLevelSaveComponent_UserIslandLoadingOffset;
    if (CountedOffset > 0 && !*(reinterpret_cast<uint8_t*>(this) + CountedOffset))
    {
        if (AFortVolumeManager* const VolumeManager = AFortVolumeManager::Get(this))
        {
            *(reinterpret_cast<uint8_t*>(this) + CountedOffset) = 1;
            VolumeManager->IncrementUserIslandLoading();
        }
    }

    // The player's island the volume had is saved and checked in first.
    if (static_cast<UFortCreativeRealEstatePlotItem*>(LoadedPlot))
    {
        CheckInLoadedPlot(this);
    }
    StopPeriodicSaveTimer();
    bIsLoaded = false;
    BroadcastResult(OnStartPlotLoadForUser, true, L"");
    if (SetLinkedRiftsPublished(this) == 0)
    {
        UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: no rift has registered for %s yet; its rift shows the island %s once the island's link is read"),
            *VolumeActor->GetName(), *Code);
    }

    Queue->Add(this, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(this, &UFortLevelSaveComponent::ClearLevelRecordAsync));
    Queue->Add(Volume, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(Volume, &AFortVolume::SetVolumeStateAsync, uint8_t{ EVolumeState::ReadOnly }));
    Queue->Add(Volume, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(Volume, &AFortVolume::ClearVolumeOnServer));
    LoadedPlot = nullptr;
    const FPlotLoad Load = StartPlotLoad(this, true);
    Queue->Add(this, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(this, &UFortLevelSaveComponent::StopVolumeSavingAsync, Load));
    LoadedPlotInstanceId = FString();
    SetLoadedLinkData(this, FString());
    if (UScriptStruct* const NetIdStruct = FUniqueNetIdRepl::StaticStruct())
    {
        // A published island has no owner here: everyone may play it, and nobody's edits are saved.
        FUniqueNetIdRepl& Owner = AccountIdOfOwner;
        NetIdStruct->DestroyStruct(&Owner);
        NetIdStruct->InitializeStruct(&Owner);
    }
    VolumeActor->ForceNetUpdate();
    Queue->Add(this, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(this, &UFortLevelSaveComponent::QueryLinkByMnemonicAsync, FString(Mnemonic), Load));
    Queue->Start(UAsyncTaskQueue::FOnQueueComplete::CreateUObject(this, &UFortLevelSaveComponent::OnUserPlotLoadComplete, Load));
#endif
}

FMulticastScriptDelegate* UFortLevelSaveComponent::ClearLevelRecordAsync()
{
    return Natives::UFortLevelSaveComponent_ClearLevelRecordAsync ? static_cast<FMulticastScriptDelegate*>(Natives::UFortLevelSaveComponent_ClearLevelRecordAsync(this)) : nullptr;
}

FMulticastScriptDelegate* UFortLevelSaveComponent::SetAllowVolumeSavingAsync(bool bAllowSaving)
{
    if (AFortVolume* const Volume = AFortVolume::HasNeverAllowSaving() ? GetVolume() : nullptr)
    {
        Volume->bNeverAllowSaving = !bAllowSaving;
    }
    return nullptr;
}

FMulticastScriptDelegate* UFortLevelSaveComponent::StopVolumeSavingAsync(FPlotLoad Load)
{
#if WITH_SERVER_CODE
    // Not once a player's island took the volume: its load has allowed the saves already.
    return IsCurrentPlotLoad(this, Load) ? SetAllowVolumeSavingAsync(false) : nullptr;
#else
    return nullptr;
#endif
}

FMulticastScriptDelegate* UFortLevelSaveComponent::QueryLinkByMnemonicAsync(FString Mnemonic, FPlotLoad Load)
{
#if WITH_SERVER_CODE
    if (!IsCurrentPlotLoad(this, Load))
    {
        return nullptr;
    }
    // 11.01 asks the online subsystem's links service; Core asks its backend's itself, as for the DSS (SidecarSys.cpp).
    PendingLinkQueries.Add(this);
    const FWeakObjectPtr WeakThis(this);
    const FString Code = Mnemonic;
    BackendRequest::GetJson(FString::Printf(TEXT("link of the island %s"), *Code), BackendRequest::LinksMnemonicPath(Mnemonic), FFortMcpConfig::DedicatedServerClientId,
        FFortMcpConfig::DedicatedServerClientSecret, [WeakThis, Component = this, Code, Load](uint32_t Status, const FString& Body)
    {
        GameThread::Enqueue([WeakThis, Component, Code, Load, Status, Body]()
        {
            PendingLinkQueries.Remove(Component);
            if (UFortLevelSaveComponent* const This = static_cast<UFortLevelSaveComponent*>(WeakThis.Get()))
            {
                This->QueryLinkByMnemonicComplete(Code, Load, Status, Body);
            }
        });
    });
    return &static_cast<FMulticastScriptDelegate&>(OnFinishedReadingMnemonicLink);
#else
    return nullptr;
#endif
}

void UFortLevelSaveComponent::QueryLinkByMnemonicComplete(const FString& Mnemonic, const FPlotLoad& Load, uint32_t Status, const FString& LinkJson)
{
#if WITH_SERVER_CODE
    // Its level and file go behind what is queued, so they would replace an island chosen since.
    if (!IsCurrentPlotLoad(this, Load))
    {
        UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: another island was chosen while the link of %s was read; it isn't loaded"), *Mnemonic);
        BroadcastResult(OnFinishedReadingMnemonicLink, true, L"");
        return;
    }
    AFortVolume* const Volume = GetVolume();
    UAsyncTaskQueue* const Queue = Volume ? Volume->GetTaskQueue() : nullptr;
    const bool bFound = Status == 200 && !LinkJson.IsEmpty();
    const FString IslandType = bFound ? BackendRequest::JsonText(LinkJson, L"islandType") : FString();
    const FString FilePath = bFound ? BackendRequest::JsonText(LinkJson, L"_filePath") : FString();
    UFortCreativeRealEstatePlotItemDefinition* const Definition = IslandType.IsEmpty() ? nullptr : FindPlotDefinition(IslandType);
    const wchar_t* const Error = !Queue ? L"invalid_owner" : !bFound || FilePath.IsEmpty() ? L"invalid_link_entry" : IslandType.IsEmpty() ? L"missing_island_type"
        : !Definition ? L"invalid_plot_definition" : nullptr;
    if (Error)
    {
        UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Creative: QueryLinkByMnemonic failed %s (%s, HTTP %u, islandType \"%s\")"), Error, *Mnemonic, Status, *IslandType);
        // As 11.01: CloudLoadFinished empties the queue and ends the load, then the step itself ends.
        FinishPlotLoad(this, false, Error);
        BroadcastResult(OnFinishedReadingMnemonicLink, false, Error);
        return;
    }
    SetLoadedLinkData(this, LinkJson);
    reinterpret_cast<AActor*>(Volume)->ForceNetUpdate();
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: the island %s is %s on %s"), *Mnemonic, *FilePath, *IslandType);
    // 12.21's hub: the featured spaces with a code of their own (LinkCodeNumberToAutoLoad 0 and 1, BGA_Featured01/02's)
    // start their load in their UFortLevelSaveComponent::BeginPlay, before the hub's rifts have begun play and registered
    // in AllPortals (#1093: FortVolumeActor17/18 at 06:33:27, no rift marked; the later spaces' rifts were). The link is
    // read seconds later, once every rift has registered. 21.40's rift follows its island's load itself (its
    // StartPlotLoadHandle / FinishedReadingCloudFilesHandle bindings, compiled out of 12.21); best guess: the link read.
    // Gated to the builds whose rift needs the flag for its base and code screen (12.21 and on: AllPortals alone, no
    // portal lists); 7.x to 12.10 keep the start's marking only.
    if (!AFortCreativePortalManager::HasPortalLists())
    {
        SetLinkedRiftsPublished(this);
    }
    if (!QueuePlayset(this, Queue, Volume, &static_cast<const TAssetPtr<UObject>&>(Definition->BasePlayset)))
    {
        UE_LOG(LogFortLevelSaveComponent, Warning, TEXT("Creative: %s streams no playset for the island %s"), *reinterpret_cast<AActor*>(Volume)->GetName(), *Mnemonic);
    }
    Queue->Add(this, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(this, &UFortLevelSaveComponent::LoadFromMnemonicLinkAsync, FString(FilePath), Load));
    // 11.01 queues one more step after the apply (0x15755C0 calls 0x15754B0), which OnPlotLoadComplete's Ready state runs too.
    Queue->Add(this, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(this, &UFortLevelSaveComponent::ApplyPlotSaveAsync, Load));
    BroadcastResult(OnFinishedReadingMnemonicLink, true, L"");
#endif
}

FMulticastScriptDelegate* UFortLevelSaveComponent::LoadFromMnemonicLinkAsync(FString FilePath, FPlotLoad Load)
{
#if WITH_SERVER_CODE
    if (!IsCurrentPlotLoad(this, Load))
    {
        return nullptr;
    }
    // USidecarDss::DssDownload's request (11.01 0xC77C10; stripped with it in 11.10): the file as it is, without its lock.
    const FWeakObjectPtr WeakThis(this);
    const FString File = FilePath;
    const FString User = AccountIdOfOwner.ToString();
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: Loading cloud save %s from %s"), *DescribeLoadedIsland(this), *File);
    BackendRequest::GetContent(FString::Printf(TEXT("DSS download of %s"), *File), FString::Printf(TEXT("/api/dss/v1/%s/%s"), CreativeAppName, *File),
        FFortMcpConfig::DedicatedServerClientId, FFortMcpConfig::DedicatedServerClientSecret, [WeakThis, Load, User, File](uint32_t Status, const TArray<uint8_t>& Body)
    {
        GameThread::Enqueue([WeakThis, Load, User, File, Status, Body]()
        {
            UFortLevelSaveComponent* const This = static_cast<UFortLevelSaveComponent*>(WeakThis.Get());
            if (!This || EndIfUnloaded(This, Load, User, File))
            {
                return;
            }
            if (Status != 200)
            {
                UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Creative: Failed to read user file %s with error HTTP %u!"), *File, Status);
                FinishPlotLoad(This, false, L"download_failed");
                return;
            }
            if (Body.Num() == 0)
            {
                This->LoadFromDefault(Status);
                return;
            }
            This->FinalizeDownload(Body);
        });
    });
    return &static_cast<FMulticastScriptDelegate&>(OnFinishedLoadingCloudFiles);
#else
    return nullptr;
#endif
}

// The links service's link into LoadedLinkData (11.01 0x1757780), emptied for no link (0x175A520).
static void SetLoadedLinkData(UFortLevelSaveComponent* Component, const FString& LinkJson)
{
#if WITH_SERVER_CODE
    if (UFortLevelSaveComponent::HasLoadedLinkData())
    {
        static_cast<FCreativeLoadedLinkData&>(Component->LoadedLinkData).SetFromLink(LinkJson);
    }
#endif
}

// A link's top-level descriptionTags, an array of strings beside metadata (15.21's link parser 0x12A3F20). Core-Backend
// keeps no tag with a quote or a backslash, so none has an escape.
static TArray<FString> DescriptionTagsOfLink(const FString& LinkJson)
{
    TArray<FString> Tags;
    const FString Key = TEXT("\"descriptionTags\":[");
    const int32_t Start = LinkJson.Find(*Key, ESearchCase::CaseSensitive);
    for (int32_t At = Start < 0 ? LinkJson.Len() : Start + Key.Len(); At < LinkJson.Len() && LinkJson[At] != L']'; ++At)
    {
        if (LinkJson[At] != L'"')
        {
            continue;
        }
        const int32_t First = ++At;
        while (At < LinkJson.Len() && LinkJson[At] != L'"')
        {
            ++At;
        }
        Tags.Add(LinkJson.Mid(First, At - First));
    }
    return Tags;
}

bool FCreativeLoadedLinkData::SetFromLink(const FString& LinkJson)
{
#if WITH_SERVER_CODE
    if (!HasLocalizedDescription() || !HasCreator() || !FLocalizedStringPair::StaticStruct())
    {
        return false;
    }
    // The members 11.01's fills, from the link and its metadata; the alt_* texts (other locales) are left out, as
    // Core-Backend's links have none.
    FCreativeLoadedLinkData& Link = *this;
    const FString Locale = BackendRequest::JsonText(LinkJson, L"locale");
    const auto SetText = [&Locale](TStructArray<FLocalizedStringPair>& Pairs, const FString& Text)
    {
        Pairs.Empty();
        if (!Locale.IsEmpty() && !Text.IsEmpty())
        {
            FLocalizedStringPair& Pair = Pairs.AddDefaulted();
            Pair.Locale = Locale;
            Pair.TextLiteral = Text;
        }
    };
    SetText(Link.LinkTitle, BackendRequest::JsonText(LinkJson, L"title"));
    SetText(Link.LinkTagline, BackendRequest::JsonText(LinkJson, L"tagline"));
    SetText(Link.IslandIntroduction, BackendRequest::JsonText(LinkJson, L"introduction"));
    const FString Creator = BackendRequest::JsonText(LinkJson, L"creatorName");
    // An empty supportCode is an author without a Support-A-Creator code: the game takes the creator's name only for a link
    // that has no such field (10.40 0x3A2BF10, 12.00 0x48BCFC0).
    const bool bHasSupportCode = LinkJson.Contains(L"\"supportCode\":", ESearchCase::CaseSensitive);
    const FString OriginalAuthor = BackendRequest::JsonText(LinkJson, L"originalAuthor");
    Link.Mnemonic = BackendRequest::JsonText(LinkJson, L"mnemonic");
    Link.Version = LinkJson.IsEmpty() ? -1 : FCString::Atoi(*BackendRequest::JsonField(LinkJson, L"version"));
    Link.CreatorName = Creator;
    Link.SupportCode = bHasSupportCode ? BackendRequest::JsonText(LinkJson, L"supportCode") : Creator;
    Link.LinkYoutubeId = BackendRequest::JsonText(LinkJson, L"youtube_video_id");
    Link.DescriptionTags = DescriptionTagsOfLink(LinkJson);
    Link.ImageUrl = BackendRequest::JsonText(LinkJson, L"image_url");
    Link.IslandType = BackendRequest::JsonText(LinkJson, L"islandType");
    Link.QuestContextTag = BackendRequest::JsonText(LinkJson, L"questContextTag");
    Link.AccountId = OriginalAuthor.IsEmpty() ? BackendRequest::JsonText(LinkJson, L"accountId") : OriginalAuthor;
    // 12.10+: the link's metadata.matchmaking (a published island's has none, which leaves the settings empty). Its
    // JoinInProgressType and JoinInProgressTeam aren't read: nothing in the portal's checks reads them.
    if (Member_MatchmakingSettings.IsAvailable() && FCreativeIslandMatchmakingSettings::IsAvailable())
    {
        const int32_t MatchmakingKey = LinkJson.Find(L"\"matchmaking\"", ESearchCase::CaseSensitive);
        const FString Matchmaking = MatchmakingKey >= 0 ? LinkJson.Mid(MatchmakingKey) : FString();
        const auto Number = [&Matchmaking](const wchar_t* Name)
        {
            return Matchmaking.IsEmpty() ? 0 : FCString::Atoi(*BackendRequest::JsonField(Matchmaking, Name));
        };
        FCreativeIslandMatchmakingSettings& Settings = Link.MatchmakingSettings;
        Settings.MinimumNumberOfPlayers = Number(L"minimumNumberOfPlayers");
        Settings.MaximumNumberOfPlayers = Number(L"maximumNumberOfPlayers");
        Settings.MmsType = Matchmaking.IsEmpty() ? FString() : BackendRequest::JsonText(Matchmaking, L"mmsType");
        Settings.PlayerCount = Number(L"playerCount");
        Settings.NumberOfTeams = Number(L"numberOfTeams");
        Settings.PlayersPerTeam = Number(L"playersPerTeam");
        Settings.bAllowJoinInProgress = !Matchmaking.IsEmpty() && BackendRequest::JsonField(Matchmaking, L"bAllowJoinInProgress") == L"true";
        if (FCreativeIslandMatchmakingSettings::HasOverridePlaylist())
        {
            Settings.Override_Playlist = Matchmaking.IsEmpty() ? FString() : BackendRequest::JsonText(Matchmaking, L"override_Playlist");
        }
    }
    return true;
#else
    return false;
#endif
}

// The loaded island for the log: its owner's file, or the published island's code.
static FString DescribeLoadedIsland(const UFortLevelSaveComponent* Component)
{
    return static_cast<UFortCreativeRealEstatePlotItem*>(Component->LoadedPlot) ? Component->GetCloudSaveFileName() : Component->GetLoadedMnemonic();
}

void UFortLevelSaveComponent::LoadPlotFromMnemonicHK(UFortLevelSaveComponent* This, const FUniqueNetIdRepl& UserId, const FString& Mnemonic)
{
    // 16.00's function doesn't read UserId, so its call (0x46A491D in BeginPlay) leaves rdx as it was.
    This->LoadPlotFromMnemonic(Finder::HasColdPieces() ? static_cast<const FUniqueNetIdRepl&>(This->AccountIdOfOwner) : UserId, Mnemonic);
}

// 12.10 (CL-11883027) inlines the stripped LoadPlotFromMnemonic into UFortLevelSaveComponent::BeginPlay (0x1D67A80, the
// function with "Attempting to load plot from mnemonic %s"): once a code lookup found the island's code it logs and
// broadcasts OnStartPlotLoadForUser with "not_authorized" (lea rcx, [rdi+110h]; lea rdx, [rbp-29h]; call 0x1D68A10 at
// 0x1D67D3A). That broadcast is the stripped body's own (12.00's client LoadPlotFromMnemonic, 0x1CD3080, is that log and
// that broadcast alone): Core's load runs there instead, with the code BeginPlay's
// lookups wrote (each passes &Mnemonic, lea rdx/r9, [rbp-39h], and stores its result, mov [rdi+271h], al: 0x1D67AFE,
// 0x1D67BBD, 0x1D67BEC) and the space's owner (12.00's BeginPlay passes an empty id; AccountIdOfOwner is empty on a
// featured space).
bool UFortLevelSaveComponent::HookInlinedLoadPlotFromMnemonic(uintptr_t BeginPlay)
{
#if WITH_SERVER_CODE
    if (!BeginPlay || !Member_OnStartPlotLoadForUser.IsAvailable())
    {
        return false;
    }
    // lea rdx, [rbp+disp8] (48 8D 55) or lea r9, [rbp+disp8] (4C 8D 4D) up to 16 bytes before a call.
    const auto FrameArgument = [](uintptr_t Site, int32_t& OutDisp)
    {
        for (int32_t Back = 4; Back <= 16; ++Back)
        {
            const uint8_t* const At = reinterpret_cast<const uint8_t*>(Site - Back);
            if ((At[0] == 0x48 && At[1] == 0x8D && At[2] == 0x55) || (At[0] == 0x4C && At[1] == 0x8D && At[2] == 0x4D))
            {
                OutDisp = static_cast<int8_t>(At[3]);
                return true;
            }
        }
        return false;
    };
    const int32_t DelegateOffset = static_cast<int32_t>(Member_OnStartPlotLoadForUser.GetOffsetChecked());
    TMap<int32_t, TArray<uintptr_t>> LookupsByStore;
    uintptr_t BroadcastSite = 0;
    int32_t Broadcasts = 0;
    for (const auto& [Site, Target] : Finder::DecodedDirectCalls(BeginPlay))
    {
        // mov [r64+disp32], al right after the call, or after one mov r32, [rbp+disp8] (0x1D67B03): no SIB, not rbp/rsp.
        const uint8_t* const Next = reinterpret_cast<const uint8_t*>(Site + 5);
        const uint8_t* const After = Next[0] == 0x8B && (Next[1] & 0xC7) == 0x45 ? Next + 3 : Next;
        if (After[0] == 0x88 && (After[1] & 0xF8) == 0x80 && (After[1] & 0x07) != 0x04 && (After[1] & 0x07) != 0x05)
        {
            LookupsByStore.FindOrAdd(*reinterpret_cast<const int32_t*>(After + 2)).Add(Site);
        }
        const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Site);
        for (int32_t Back = 7; Back <= 16; ++Back)
        {
            const uint8_t* const At = Code - Back;
            if ((At[0] == 0x48 || At[0] == 0x49) && At[1] == 0x8D && (At[2] & 0xF8) == 0x88 && (At[2] & 0x07) != 0x04 && *reinterpret_cast<const int32_t*>(At + 3) == DelegateOffset)
            {
                BroadcastSite = Site;
                ++Broadcasts;
                break;
            }
        }
    }
    TArray<uintptr_t> Lookups;
    for (const TPair<int32_t, TArray<uintptr_t>>& Store : LookupsByStore)
    {
        if (Store.Value.Num() == 3)
        {
            Lookups = Lookups.Num() ? TArray<uintptr_t>() : Store.Value;
        }
    }
    // Every lookup writes the same frame FString; the broadcast's result is another frame local.
    int32_t MnemonicDisp = 0;
    bool bSameMnemonic = Lookups.Num() == 3;
    for (int32_t Index = 0; bSameMnemonic && Index < Lookups.Num(); ++Index)
    {
        int32_t Disp = 0;
        bSameMnemonic = FrameArgument(Lookups[Index], Disp) && (Index == 0 || Disp == MnemonicDisp);
        MnemonicDisp = Disp;
    }
    int32_t ResultDisp = 0;
    if (!bSameMnemonic || Broadcasts != 1 || !FrameArgument(BroadcastSite, ResultDisp) || ResultDisp == MnemonicDisp)
    {
        UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Finder: UFortLevelSaveComponent::BeginPlay (0x%llX) has the stripped LoadPlotFromMnemonic inlined, but not 12.10's shape (%d code lookups, %d broadcasts of ")
            TEXT("OnStartPlotLoadForUser, mnemonic in the frame %s), so featured rifts don't load"), BeginPlay - Finder::ImageBase(), Lookups.Num(), Broadcasts, bSameMnemonic ? TEXT("true") : TEXT("false"));
        return false;
    }
    Natives::UFortLevelSaveComponent_BeginPlayMnemonicFromResult = MnemonicDisp - ResultDisp;
    if (!Hooks::RedirectCall(L"UFortLevelSaveComponent::BeginPlay's inlined LoadPlotFromMnemonic", reinterpret_cast<uint8_t*>(BroadcastSite),
        reinterpret_cast<void*>(&InlinedLoadPlotFromMnemonicHK)))
    {
        return false;
    }
    const uintptr_t Base = Finder::ImageBase();
    const int64_t MnemonicFromResult = Natives::UFortLevelSaveComponent_BeginPlayMnemonicFromResult;
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Finder: UFortLevelSaveComponent::BeginPlay (0x%llX) inlines the stripped LoadPlotFromMnemonic, restored at its broadcast 0x%llX (code lookups at 0x%llX, 0x%llX, 0x%llX; ")
        TEXT("the mnemonic %s0x%llx from the result)"), BeginPlay - Base, BroadcastSite - Base, Lookups[0] - Base, Lookups[1] - Base, Lookups[2] - Base,
        MnemonicFromResult < 0 ? TEXT("-") : TEXT("+"), MnemonicFromResult < 0 ? -MnemonicFromResult : MnemonicFromResult);
    return true;
#else
    return false;
#endif
}

void UFortLevelSaveComponent::InlinedLoadPlotFromMnemonicHK(FMulticastScriptDelegate* OnStartPlotLoad, void* Result)
{
#if WITH_SERVER_CODE
    UFortLevelSaveComponent* const This = reinterpret_cast<UFortLevelSaveComponent*>(reinterpret_cast<uint8_t*>(OnStartPlotLoad) - Member_OnStartPlotLoadForUser.GetOffsetChecked());
    const FString& Mnemonic = *reinterpret_cast<const FString*>(reinterpret_cast<const uint8_t*>(Result) + Natives::UFortLevelSaveComponent_BeginPlayMnemonicFromResult);
    This->LoadPlotFromMnemonic(This->AccountIdOfOwner, Mnemonic);
#endif
}

void UFortLevelSaveComponent::HookLoadPlotFromMnemonic()
{
#if WITH_SERVER_CODE
    // The load with its body refuses a bad code ("invalid_mnemonic") and reads the link ("Starting
    // QueryLinkByMnemonicComplete"); 11.10's and 11.11's exes have neither string, and the function only says "not_authorized".
    const uintptr_t Load = reinterpret_cast<uintptr_t>(Natives::UFortLevelSaveComponent_LoadPlotFromMnemonic);
    // std::vector (here and below): the Finder's own returns.
    const std::vector<uintptr_t> Refusals = Load ? Finder::StringRefs(L"not_authorized") : std::vector<uintptr_t>();
    bool bRefusesUnauthorized = false;
    for (const uintptr_t Reference : Refusals)
    {
        bRefusesUnauthorized |= Finder::FunctionStart(Reference) == Load;
    }
    if (!bRefusesUnauthorized || !Finder::StringRefs(L"invalid_mnemonic").empty() || !Finder::StringRefs(L"Starting QueryLinkByMnemonicComplete").empty())
    {
        return;
    }
    const auto FunctionReferencing = [](const wchar_t* Text)
    {
        const std::vector<uintptr_t> Refs = Finder::StringRefs(Text);
        return Refs.empty() ? uintptr_t{ 0 } : Finder::FunctionStart(Refs.front());
    };
    const uintptr_t Clear = FunctionReferencing(L"Clearing level record async.");
    Natives::UFortLevelSaveComponent_ClearLevelRecordAsync = reinterpret_cast<decltype(Natives::UFortLevelSaveComponent_ClearLevelRecordAsync)>(Clear);
    // SetVolumeStateAsync: the step BeginRestrictedPlotLoad binds that writes VolumeState (mov [rcx+VolumeState], dl).
    const uintptr_t RestrictedLoad = FunctionReferencing(L"Attempting to load playset plot for restricted plot");
    const int32_t StateOffset = AFortVolume::VolumeStateOffset();
    for (const auto& [Site, Taken] : RestrictedLoad && StateOffset > 0 ? Finder::DecodedAddressesTaken(RestrictedLoad) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        const uintptr_t End = Finder::FunctionStart(Taken) == Taken ? Finder::FunctionEnd(Taken) : 0;
        for (uintptr_t At = Taken; End && End - Taken < 0x100 && At + 6 <= End && !Natives::AFortVolume_SetVolumeStateAsync; ++At)
        {
            const uint8_t* const Bytes = reinterpret_cast<const uint8_t*>(At);
            if (Bytes[0] == 0x88 && Bytes[1] == 0x91 && *reinterpret_cast<const int32_t*>(Bytes + 2) == StateOffset)
            {
                Natives::AFortVolume_SetVolumeStateAsync = reinterpret_cast<decltype(Natives::AFortVolume_SetVolumeStateAsync)>(Taken);
            }
        }
    }
    // 16.00 (CL 15685441): the step (0x44E9940) checks the role and calls the function that writes it (0x44E98F8).
    for (const auto& [Site, Taken] : Finder::HasColdPieces() && !Natives::AFortVolume_SetVolumeStateAsync && RestrictedLoad && StateOffset > 0
        ? Finder::DecodedAddressesTaken(RestrictedLoad) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        if (Finder::FunctionStart(Taken) != Taken || Finder::FunctionEnd(Taken) - Taken > 0x40)
        {
            continue;
        }
        for (const auto& [CallSite, SetState] : Finder::DecodedDirectCalls(Taken))
        {
            for (uintptr_t At = SetState; At < SetState + 0x20 && Finder::IsReadable(reinterpret_cast<const void*>(At), 6); ++At)
            {
                const uint8_t* const Bytes = reinterpret_cast<const uint8_t*>(At);
                if (Bytes[0] == 0x88 && Bytes[1] == 0x91 && *reinterpret_cast<const int32_t*>(Bytes + 2) == StateOffset)
                {
                    Natives::AFortVolume_SetVolumeStateAsync = reinterpret_cast<decltype(Natives::AFortVolume_SetVolumeStateAsync)>(Taken);
                }
            }
        }
    }
    // UAsyncTaskQueue::IsEmpty: CloudLoadFinished's call of mov rax, [rcx+Tail]; mov rcx, [rax]; test rcx, rcx; sete al; ret.
    const uintptr_t LoadFinished = FunctionReferencing(L"CloudLoad finished loading with result: %s");
    for (const auto& [Site, Target] : LoadFinished ? Finder::DecodedDirectCalls(LoadFinished) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        constexpr uint8_t Rest[] = { 0x48, 0x8B, 0x08, 0x48, 0x85, 0xC9, 0x0F, 0x94, 0xC0, 0xC3 };
        const uint8_t* const Bytes = reinterpret_cast<const uint8_t*>(Target);
        if (Finder::IsReadable(Bytes, 4 + sizeof(Rest)) && Bytes[0] == 0x48 && Bytes[1] == 0x8B && Bytes[2] == 0x41 && FMemory::Memcmp(Bytes + 4, Rest, sizeof(Rest)) == 0)
        {
            Natives::UAsyncTaskQueue_IsEmpty = reinterpret_cast<decltype(Natives::UAsyncTaskQueue_IsEmpty)>(Target);
        }
    }
    const bool bRestored = AppliesSaveAsQueueStep() && Clear && Natives::AFortVolume_SetVolumeStateAsync && UAsyncTaskQueue::HasIsEmpty() && Natives::ULevelSaveRecord_ReadFromBuffer;
    int32_t Calls = 0;
    for (const uintptr_t Site : bRestored ? Finder::CallsTo(Load, false) : std::vector<uintptr_t>())
    {
        Calls += Hooks::RedirectCall(L"UFortLevelSaveComponent::LoadPlotFromMnemonic", reinterpret_cast<uint8_t*>(Site), reinterpret_cast<void*>(&LoadPlotFromMnemonicHK)) ? 1 : 0;
    }
    Natives::UFortLevelSaveComponent_LoadPlotFromMnemonicStripped = bRestored;
    // 12.10: the found function is BeginPlay itself (no direct calls: it's virtual), with the load inlined.
    if (bRestored && !Calls && Finder::CallsTo(Load, false).empty())
    {
        Calls = HookInlinedLoadPlotFromMnemonic(Load) ? 1 : 0;
    }
    UFunction* const Decrement = bRestored ? AFortVolumeManager::FindStaticFunction_DecrementUserIslandLoading() : nullptr;
    if (Decrement && AFortVolumeManager::FindStaticFunction_IncrementUserIslandLoading())
    {
        Natives::UFortLevelSaveComponent_UserIslandLoadingOffset = Finder::UserIslandLoadingFlagOffset(
            reinterpret_cast<uintptr_t>(Natives::UFortLevelSaveComponent_OnPlotLoadComplete), reinterpret_cast<uintptr_t>(Decrement->GetNativeFunc()));
    }
    const auto Address = [](uintptr_t Function) { return Function ? Function - Finder::ImageBase() : 0; };
    const FString Parts = FString::Printf(TEXT("ClearLevelRecordAsync 0x%llX, AFortVolume::SetVolumeStateAsync 0x%llX, UAsyncTaskQueue::IsEmpty 0x%llX%s, island loading flag %s"),
        static_cast<uint64_t>(Address(Clear)), static_cast<uint64_t>(Address(reinterpret_cast<uintptr_t>(Natives::AFortVolume_SetVolumeStateAsync))),
        static_cast<uint64_t>(Address(reinterpret_cast<uintptr_t>(Natives::UAsyncTaskQueue_IsEmpty))), !Natives::UAsyncTaskQueue_IsEmpty && UAsyncTaskQueue::HasIsEmpty() ? TEXT(" (inlined, Core's)") : TEXT(""), Natives::UFortLevelSaveComponent_UserIslandLoadingOffset > 0
            ? *FString::Printf(TEXT("+0x%X"), static_cast<uint32_t>(Natives::UFortLevelSaveComponent_UserIslandLoadingOffset)) : TEXT("not found"));
    if (!Calls)
    {
        UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Finder: UFortLevelSaveComponent::LoadPlotFromMnemonic (0x%llX) is stripped and %s, so featured rifts don't load: %s"), Address(Load),
            bRestored ? L"its call in BeginPlay wasn't found" : L"a part of its restored load is missing", *Parts);
        return;
    }
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Finder: UFortLevelSaveComponent::LoadPlotFromMnemonic (0x%llX) is stripped, restored in its %d call(s): %s"), Address(Load), Calls, *Parts);
#endif
}

// Core's (PongooDev/CoreV2#488): the checkpoint's date from the DSS into LastCheckpointDateUtc, as the island loads,
// so the island menu offers Restore for a backup made in an earlier match.
static void RefreshCheckpointDate(UFortLevelSaveComponent* Component)
{
#if WITH_SERVER_CODE
    // Core-Backend's DSS answers ?info=true with the file's last write (updatedUnixMs), not its bytes; no checkpoint is
    // a 404 (an expected answer, not logged as a failure). No checkpoint is FDateTime::MaxValue, as the game has it (PongooDev/CoreV2#489): 7.10 sets that in the
    // component's constructor (0xF580F0), as a load starts (0xF7DF50), on a reset (0xF88310) and when the island's file
    // has no "checkpoint-at" meta (0xF80920). The island menu (UFortCreativePublishOptions, 0x30A46E0) shows
    // "N Days ago" from UtcNow minus the date and hides the restore row when that is negative; an empty date (0 ticks,
    // 0001-01-01) read as 739,936 days ago.
    if (!UFortLevelSaveComponent::HasLastCheckpointDate() || !UFortLevelSaveComponent::HasBackupSaveState())
    {
        return;
    }
    const FString File = Component->GetCheckpointFileName();
    if (File.IsEmpty())
    {
        return;
    }
    const FWeakObjectPtr WeakThis(Component);
    BackendRequest::GetJson(FString::Printf(TEXT("checkpoint date of %s"), *File), FString::Printf(TEXT("/api/dss/v1/creative/%s?info=true"), *File),
        FFortMcpConfig::DedicatedServerClientId, FFortMcpConfig::DedicatedServerClientSecret, [WeakThis](uint32_t Status, const FString& Body)
    {
        const int64_t UnixMs = Status == 200 ? FCString::Atoi64(*BackendRequest::JsonField(Body, L"updatedUnixMs")) : 0;
        GameThread::Enqueue([WeakThis, UnixMs]()
        {
            UFortLevelSaveComponent* Component = static_cast<UFortLevelSaveComponent*>(WeakThis.Get());
            if (!Component)
            {
                return;
            }
            FDateTime Date = FDateTime::MaxValue();
            if (UnixMs > 0)
            {
                // FDateTime's ticks: 100 ns since 0001-01-01, the Unix epoch at 621355968000000000.
                Date.Ticks = 621355968000000000LL + UnixMs * 10000LL;
            }
            Component->LastCheckpointDateUtc = Date;
            if (AActor* Owner = reinterpret_cast<AActor*>(Component->GetVolume()))
            {
                Owner->ForceNetUpdate();
            }
        });
    }, true);
#endif
}

void UFortLevelSaveComponent::UpdateLoadedLinkDataFromPlot()
{
#if WITH_SERVER_CODE
    UFortCreativeRealEstatePlotItem* Plot = LoadedPlot;
    AActor* Volume = reinterpret_cast<AActor*>(GetVolume());
    const bool bLocalized = FCreativeLoadedLinkData::HasLocalizedDescription() && FLocalizedStringPair::StaticStruct();
    if (!Volume || !Member_LoadedLinkData.IsAvailable() || !UFortCreativeRealEstatePlotItem::HasDescription()
        || (!bLocalized && !FCreativeLoadedLinkData::HasStringDescription()))
    {
        return;
    }
    // No plot (the island unloaded): emptied, so the volume's next island doesn't show this one's description.
    const FString Title = Plot ? Plot->IslandTitle : FString();
    const FString Tagline = Plot ? Plot->IslandTagline : FString();
    const FString Introduction = Plot ? Plot->IslandIntroduction : FString();
    FCreativeLoadedLinkData& Link = LoadedLinkData;
    if (bLocalized)
    {
        const FString Locale = Plot ? Plot->IslandInfoLocale : FString();
        const auto SetText = [&Locale](TStructArray<FLocalizedStringPair>& Pairs, const FString& Text)
        {
            Pairs.Empty();
            if (!Text.IsEmpty())
            {
                FLocalizedStringPair& Pair = Pairs.AddDefaulted();
                Pair.Locale = Locale;
                Pair.TextLiteral = Text;
            }
        };
        SetText(Link.LinkTitle, Title);
        SetText(Link.LinkTagline, Tagline);
        SetText(Link.IslandIntroduction, Introduction);
    }
    else
    {
        Link.LinkTitleString = Title;
        Link.LinkTaglineString = Tagline;
        Link.IslandIntroductionString = Introduction;
    }
    Link.LinkYoutubeId = Plot ? Plot->YoutubeVideoId : FString();
    // As the game's own fill does after a tag change (15.21 0x25762D0).
    Link.DescriptionTags = Plot ? Plot->DescriptionTags : TArray<FString>();
    Volume->ForceNetUpdate();
#endif
}

// Core's (the stripped load's): the loaded plot's PermissionData into PlotPermissions, as the island loads.
static void UpdatePlotPermissionsFromPlot(UFortLevelSaveComponent* Component)
{
#if WITH_SERVER_CODE
    // 7.30 moved an island's permissions onto its plot item (PermissionData) and the component (PlotPermissions); the
    // game's own completion of a change (OnModifyCreativePlotPermissionsComplete) sets PlotPermissions, and nothing left
    // in the build sets it from the plot as the island loads (the load is stripped). Without it a reloaded island kept the
    // last island's permissions, or the default Private (PongooDev/CoreV2#874).
    UFortCreativeRealEstatePlotItem* Plot = Component->LoadedPlot;
    UScriptStruct* Struct = FFortCreativePlotPermissionData::StaticStruct();
    if (!Plot || !Struct || !UFortLevelSaveComponent::HasPlotPermissions() || !UFortCreativeRealEstatePlotItem::HasPermissionData())
    {
        return;
    }
    FFortCreativePlotPermissionData& IslandPermissions = Component->PlotPermissions;
    const FFortCreativePlotPermissionData& PlotPermissionData = Plot->PermissionData;
    Struct->CopyScriptStruct(&IslandPermissions, &PlotPermissionData);
#endif
}

#if WITH_SERVER_CODE
// A published island's load that ends before it is in: its count on the volume manager (LoadPlotFromMnemonic) is undone,
// which its completion would have done.
static void UndoUserIslandLoading(UFortLevelSaveComponent* Component)
{
    const ptrdiff_t CountedOffset = Natives::UFortLevelSaveComponent_UserIslandLoadingOffset;
    uint8_t* const Counted = CountedOffset > 0 ? reinterpret_cast<uint8_t*>(Component) + CountedOffset : nullptr;
    AFortVolumeManager* const VolumeManager = Counted && *Counted ? AFortVolumeManager::Get(Component) : nullptr;
    if (VolumeManager)
    {
        *Counted = 0;
        VolumeManager->DecrementUserIslandLoading();
    }
}
#endif

void UFortLevelSaveComponent::LoadPlotForUser(const FUniqueNetIdRepl& UserId, UFortCreativeRealEstatePlotItem* PlotItem, bool bAsLastSaved)
{
#if WITH_SERVER_CODE
    // What the build keeps of the stripped load, its log lines (7.00 0x3C79350 to 0x3C799B0), in their order: the plot
    // checks, "Attempting to load playset plot for user %s, cloudsave=%s.", CloudLoadFinished bound, and the default
    // record when the DSS has no file. The steps run on the volume's task queue, as the game's own restricted plot load
    // (BeginRestrictedPlotLoad, 0xF363B0) and reset (AFortVolumeManager::ResetVolumeAndLevelRecord, 0xDA0E70) run theirs:
    // CloudLoadFinished (0xF38F80) ends the load only once the queue is empty (bIsLoaded, the volume Ready, the rift told
    // through OnFinishedReadingCloudFiles), so the load's steps go after any a reset left to run.
    AFortVolume* Volume = GetVolume();
    if (!Volume || reinterpret_cast<AActor*>(Volume)->Role != ROLE_Authority || !IsAvailable())
    {
        return;
    }
    const FString User = UserId.ToString();
    if (!UserId.IsValid())
    {
        UE_LOG(LogFortLevelSaveComponent, Warning, TEXT("Creative: Rejecting plot load for user %s: %s"), *User, L"invalid user");
        return;
    }
    if (!PlotItem)
    {
        UE_LOG(LogFortLevelSaveComponent, Warning, TEXT("Creative: Rejecting plot load for user %s. (plot %s not found)"), *User, L"None");
        return;
    }
    if (static_cast<UObject*>(RestrictedPlotDefinition))
    {
        // The hub's featured islands: a plot of their own, no player's.
        UE_LOG(LogFortLevelSaveComponent, Warning, TEXT("Creative: Unable to load plot for user %s, requested plot doesn't match plot restriction."), *User);
        return;
    }
    UAsyncTaskQueue* Queue = UAsyncTaskQueue::IsAvailable() ? Volume->GetTaskQueue() : nullptr;
    if (!Queue || !Natives::AFortVolume_ClearVolumeOnServer || !Natives::UFortLevelSaveComponent_ResetLevelRecord || !Natives::ULevelSaveRecord_NotifyFinishedRead
        || !Natives::UFortLevelSaveComponent_LoadPlaysetAsync || !Natives::UPlaysetLevelStreamComponent_LoadPlaysetAsyncNoCallback
        || (!Natives::UPlaysetLevelStreamComponent_UnloadPlaysetAsyncNoCallback && !Natives::UPlaysetLevelStreamComponent_UnloadPlayset))
    {
        UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Creative: %s's island %s can't load: the volume's task queue or one of the island's steps wasn't found (see the \"Finder: Creative's island load\" line)"),
            *User, *PlotItem->GetItemId());
        return;
    }

    // The island the volume had is saved and checked in first; its actors go with the load's first step. Also when it is
    // PlotItem itself, picked again at the rift: its file is read back (once the save has its answer, WaitForCloudSave),
    // and without the save everything built since the last periodic one was gone.
    if (static_cast<UFortCreativeRealEstatePlotItem*>(LoadedPlot) && !bAsLastSaved)
    {
        CheckInLoadedPlot(this);
    }
    StopPeriodicSaveTimer();
    if (UScriptStruct* NetIdStruct = FUniqueNetIdRepl::StaticStruct())
    {
        NetIdStruct->CopyScriptStruct(&static_cast<FUniqueNetIdRepl&>(AccountIdOfOwner), &UserId);
    }
    LoadedPlot = PlotItem;
    const FPlotLoad Load = StartPlotLoad(this, false);
    // A published island still loading here gives way.
    UndoUserIslandLoading(this);
    LoadedPlotInstanceId = PlotItem->GetItemId();
    UpdateLoadedLinkDataFromPlot();
    UpdatePlotPermissionsFromPlot(this);
    bIsLoaded = false;
    // A published island entered at this rift before left the volume unsavable (LoadPlotFromMnemonic, the build's own too).
    SetAllowVolumeSavingAsync(true);
    reinterpret_cast<AActor*>(Volume)->ForceNetUpdate();

    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: Attempting to load playset plot for user %s, cloudsave=%s."), *User, *GetCloudSaveFileName());
    FAsyncTaskResultStorage Started(true, L"");
    if (Started.IsValid())
    {
        const FMulticastScriptDelegate& OnStart = OnStartPlotLoadForUser;
        OnStart.ProcessMulticastDelegate(&Started.Get());
    }

    // The volume emptied of what the last island (or the template a reset put back) left there, by the volume's own
    // clear: the step the game's reset starts with (0xD83860, ServerClearVolume; OnFinishVolumeClear once the deferred
    // destroys are done).
    Queue->Add(reinterpret_cast<UObject*>(Volume), UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(Volume, &AFortVolume::ClearVolumeOnServer));
    if (!QueuePlayset(this, Queue, Volume, PlotItem->GetBasePlayset()))
    {
        UE_LOG(LogFortLevelSaveComponent, Warning, TEXT("Creative: %s's island streams no playset: the volume %s has %s"), *User, *Volume->GetName(),
            !UPlaysetLevelStreamComponent::GetForActor(reinterpret_cast<AActor*>(Volume)) ? L"no UPlaysetLevelStreamComponent" : L"bLoadPlaysetFromPlot off");
    }
    // Then the island's file: its end (CloudLoadFinished) finds the queue empty and finishes the load.
    Queue->Add(this, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(this, &UFortLevelSaveComponent::LoadPlotFileAsync, Load));
    if (AppliesSaveAsQueueStep())
    {
        // 10.40+ as BeginRestrictedPlotLoad (11.00 CL-9562734 0x1736BA0): the record applied by the last step, which
        // waits for its spawn, and OnPlotLoadComplete once the queue is empty. The step runs inside CloudLoadFinished's
        // broadcast (the queue moves on synchronously), so CloudLoadFinished still finds the queue empty and ends the
        // load; the completion ends it again once the record has spawned, as the game's own load does.
        Queue->Add(this, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(this, &UFortLevelSaveComponent::ApplyPlotSaveAsync, Load));
        Queue->Start(UAsyncTaskQueue::FOnQueueComplete::CreateUObject(this, &UFortLevelSaveComponent::OnUserPlotLoadComplete, Load));
    }
    else
    {
        Queue->Start();
    }
#endif
}

// The volume's playset replaced by Playset, as steps on its queue. False when the volume streams none.
static bool QueuePlayset(UFortLevelSaveComponent* Component, UAsyncTaskQueue* Queue, AFortVolume* Volume, const TAssetPtr<UObject>* Playset)
{
    // The island's own level, as BeginRestrictedPlotLoad queues a featured island's (bLoadPlaysetFromPlot): a playset the
    // stream component already holds is set again (it is loaded), another one replaces the streamed one (the old level
    // out, the plot's playset loaded and the volume's, its level in).
    UPlaysetLevelStreamComponent* const Stream = UPlaysetLevelStreamComponent::GetForActor(reinterpret_cast<AActor*>(Volume));
    if (!Stream || !Component->LoadsPlaysetFromPlot())
    {
        return false;
    }
    // Which level is in is asked as the steps run: the steps of a load before this one may still change it (another island
    // chosen, and the first one again within a second, left the first one's actors on the other's level).
    const FString PlaysetPath = Playset && Playset->ToStringReference().IsValid() ? Playset->ToStringReference().ToString() : FString();
    const FSoftObjectPtr PlaysetToLoad = Playset && Natives::UFortLevelSaveComponent_LoadPlaysetAsyncTakesPlayset ? FSoftObjectPtr(*Playset) : FSoftObjectPtr();
    Queue->Add(Component, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(Component, &UFortLevelSaveComponent::UnloadOtherPlaysetAsync, PlaysetPath));
    Queue->Add(Component, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(Component, &UFortLevelSaveComponent::LoadIslandPlaysetAsync, PlaysetPath, PlaysetToLoad));
    Queue->Add(Component, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(Component, &UFortLevelSaveComponent::StreamIslandPlaysetAsync));
    return true;
}

static UPlaysetLevelStreamComponent* GetLevelStream(const UFortLevelSaveComponent* Component)
{
    AFortVolume* const Volume = Component->GetVolume();
    return Volume ? UPlaysetLevelStreamComponent::GetForActor(reinterpret_cast<AActor*>(Volume)) : nullptr;
}

static bool HoldsPlayset(const UPlaysetLevelStreamComponent* Stream, const FString& PlaysetPath)
{
    UObject* const Current = Stream->CurrentPlayset;
    return Current && !PlaysetPath.IsEmpty() && Current->GetPathName().Equals(PlaysetPath, ESearchCase::IgnoreCase);
}

// The components whose playset was replaced by LoadIslandPlaysetAsync and whose level StreamIslandPlaysetAsync brings in.
static TSet<const UFortLevelSaveComponent*> PlaysetsToStream;

FMulticastScriptDelegate* UFortLevelSaveComponent::UnloadOtherPlaysetAsync(FString PlaysetPath)
{
    UPlaysetLevelStreamComponent* const Stream = GetLevelStream(this);
    return Stream && static_cast<UObject*>(Stream->CurrentPlayset) && !HoldsPlayset(Stream, PlaysetPath) ? Stream->UnloadPlaysetAsyncNoCallback() : nullptr;
}

FMulticastScriptDelegate* UFortLevelSaveComponent::LoadIslandPlaysetAsync(FString PlaysetPath, FSoftObjectPtr PlaysetToLoad)
{
    PlaysetsToStream.Remove(this);
    UPlaysetLevelStreamComponent* const Stream = GetLevelStream(this);
    if (!Stream)
    {
        return nullptr;
    }
    if (HoldsPlayset(Stream, PlaysetPath))
    {
        Stream->SetPlayset(Stream->CurrentPlayset);
        return nullptr;
    }
    PlaysetsToStream.Add(this);
    // 7.10+: the plot's playset is the step's payload, as BeginRestrictedPlotLoad binds it (7.20 0x1068AF0).
    return Natives::UFortLevelSaveComponent_LoadPlaysetAsyncTakesPlayset ? LoadPlaysetAsync(PlaysetToLoad) : LoadPlaysetAsync();
}

FMulticastScriptDelegate* UFortLevelSaveComponent::StreamIslandPlaysetAsync()
{
    UPlaysetLevelStreamComponent* const Stream = PlaysetsToStream.Remove(this) > 0 ? GetLevelStream(this) : nullptr;
    return Stream ? Stream->LoadPlaysetAsyncNoCallback() : nullptr;
}

FMulticastScriptDelegate* UFortLevelSaveComponent::LoadPlaysetAsync()
{
    // 7.00 0xF54660: the plot's BasePlayset, loaded (RequestAsyncLoad) unless it is already, then
    // OnAsyncLoadingOfPlaysetComplete (0xF55180) makes it the stream component's and the volume's and broadcasts
    // OnFinishedPlaysetLoad, which it returns.
    return Natives::UFortLevelSaveComponent_LoadPlaysetAsync
        ? static_cast<FMulticastScriptDelegate*>(Natives::UFortLevelSaveComponent_LoadPlaysetAsync(this, nullptr)) : nullptr;
}

FMulticastScriptDelegate* UFortLevelSaveComponent::LoadPlaysetAsync(FSoftObjectPtr PlaysetToLoad)
{
    // 7.10+ (0xF7EA90; 7.20 0x10646C0): the same with the playset handed in. The argument is by value, which MSVC passes
    // as a pointer to the caller's copy that the callee destroys (7.20 frees its SubPathString on every return), so the
    // native gets a copy of its own that Core doesn't destroy after it.
    if (!Natives::UFortLevelSaveComponent_LoadPlaysetAsync)
    {
        return nullptr;
    }
    alignas(FSoftObjectPtr) uint8_t Argument[sizeof(FSoftObjectPtr)];
    new (Argument) FSoftObjectPtr(PlaysetToLoad);
    return static_cast<FMulticastScriptDelegate*>(Natives::UFortLevelSaveComponent_LoadPlaysetAsync(this, Argument));
}

#if WITH_SERVER_CODE
namespace
{
    // An island's load that waits for a save of the same file (WaitForCloudSave).
    struct FLoadWaitingForSave
    {
        FWeakObjectPtr Component;
        UFortLevelSaveComponent::FPlotLoad PlotLoad;
        FString User;
        FString FileName;
        int32_t Id = 0;
    };

    // A checkin sent while an upload of the same file had no answer (SendLastSave).
    struct FSaveOverUpload
    {
        FWeakObjectPtr Component;
        FString FileName;
    };
}

static TArray<FLoadWaitingForSave> LoadsWaitingForSave;
static TArray<FSaveOverUpload> SavesOverUpload;

static USidecarSys* GetSidecarFor(const UFortLevelSaveComponent* Component)
{
    AActor* const Volume = Component->GetOwner();
    UWorld* const World = Volume ? Volume->GetWorld() : nullptr;
    UFortGameInstance* const GameInstance = World && UFortGameInstance::HasSidecarSys() ? Cast<UFortGameInstance>(reinterpret_cast<UObject*>(static_cast<UGameInstance*>(World->OwningGameInstance))) : nullptr;
    return GameInstance ? static_cast<USidecarSys*>(GameInstance->SidecarSys) : nullptr;
}

static bool IsCloudSavePending(const USidecarSys* Sidecar, const FString& FileName)
{
    const FSidecarFileInfo* const Info = Sidecar->FindFileInfo(FString(CreativeAppName), FileName);
    return Info && Info->bOperationPending;
}

// Ends the load's step when its plot left the volume since the step began: another load took the volume meanwhile (its
// steps wait behind this one) or the player left. The volume isn't touched, and the queue goes on: the step
// ends as succeeded, because a failed one empties the queue (OnAsyncTaskFinished, 13.00 0x1C63A90: "Task completed with
// errors stopping task queue execution."), and the island chosen last never loaded.
static bool EndIfUnloaded(UFortLevelSaveComponent* Component, const UFortLevelSaveComponent::FPlotLoad& PlotLoad, const FString& User, const FString& FileName)
{
    if (IsCurrentPlotLoad(Component, PlotLoad))
    {
        return false;
    }
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: %s's island %s was unloaded while it loaded; its file isn't read"), *User, *FileName);
    FAsyncTaskResultStorage Ended(true, L"");
    if (Ended.IsValid())
    {
        const FMulticastScriptDelegate& OnLoaded = Component->OnFinishedLoadingCloudFiles;
        OnLoaded.ProcessMulticastDelegate(&Ended.Get());
    }
    return true;
}

// Checks the island out and reads it. LoadFromDssAsync calls it before the queue listens to the step's delegate, so the
// step ends only from the answer. With no answer at all it is asked again: a second checkout by the same server only renews
// the first one's lock.
static constexpr int32_t MaxCheckoutAttempts = 3;
static constexpr float CheckoutRetrySeconds = 3.0f;

static void CheckOutPlotFile(UFortLevelSaveComponent* Component, USidecarSys* Sidecar, const UFortLevelSaveComponent::FPlotLoad& PlotLoad, const FString& User, const FString& FileName, int32_t Attempt = 1)
{
    const FWeakObjectPtr WeakThis(Component);
    Sidecar->Checkout(FString(CreativeAppName), FileName, USidecarSys::GetCheckoutPid(), true,
        [WeakThis, PlotLoad, User, File = FileName, Attempt](bool bCheckedOut, uint32_t Status, const TArray<uint8_t>& Contents)
    {
        UFortLevelSaveComponent* This = static_cast<UFortLevelSaveComponent*>(WeakThis.Get());
        if (!This || EndIfUnloaded(This, PlotLoad, User, File))
        {
            return;
        }
        UWorld* const World = This->GetOwner() ? This->GetOwner()->GetWorld() : nullptr;
        if (Status == 0 && Attempt < MaxCheckoutAttempts && World)
        {
            UE_LOG(LogFortLevelSaveComponent, Warning, TEXT("Creative: %s's island %s: no answer to its checkout (%d of %d), asked again in %.0f s"), *User, *File, Attempt, MaxCheckoutAttempts, CheckoutRetrySeconds);
            FTimerHandle Handle;
            World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakThis, PlotLoad, User, File, Attempt]()
            {
                UFortLevelSaveComponent* const Waiting = static_cast<UFortLevelSaveComponent*>(WeakThis.Get());
                if (!Waiting || EndIfUnloaded(Waiting, PlotLoad, User, File))
                {
                    return;
                }
                if (USidecarSys* const WaitingSidecar = GetSidecarFor(Waiting))
                {
                    CheckOutPlotFile(Waiting, WaitingSidecar, PlotLoad, User, File, Attempt + 1);
                }
                else
                {
                    FinishPlotLoad(Waiting, false, L"no_sidecar");
                }
            }), CheckoutRetrySeconds, false);
            return;
        }
        if (!bCheckedOut)
        {
            UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Creative: Failed to read user file %s - %s with error HTTP %u!"), *File, *User, Status);
            FinishPlotLoad(This, false, L"checkout_failed");
            return;
        }
        if (Contents.Num() == 0)
        {
            This->LoadFromDefault(Status);
            return;
        }
        This->FinalizeDownload(Contents);
    });
}

// OnFinishedWritingCloudFiles' handler while a load waits (Core's native): the loads whose file has no save left go on.
static DEFINE_FUNCTION(ExecHandleCloudFilesWritten)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    // The first of a file's two answers cleared bOperationPending, and the other is still to come.
    for (int32_t Index = SavesOverUpload.Num() - 1; Index >= 0; --Index)
    {
        const FSaveOverUpload Save = SavesOverUpload[Index];
        const UFortLevelSaveComponent* const Saver = static_cast<UFortLevelSaveComponent*>(Save.Component.Get());
        USidecarSys* const Sidecar = Saver ? GetSidecarFor(Saver) : nullptr;
        FSidecarFileInfo* const Info = Sidecar ? Sidecar->FindFileInfo(FString(CreativeAppName), Save.FileName) : nullptr;
        if (Info && Info->bOperationPending)
        {
            continue;
        }
        if (Info && reinterpret_cast<const UObject*>(Saver) == Context)
        {
            Info->bOperationPending = true;
        }
        SavesOverUpload.RemoveAt(Index);
    }
    const TArray<FLoadWaitingForSave> Waiting = MoveTemp(LoadsWaitingForSave);
    LoadsWaitingForSave.Empty();
    for (const FLoadWaitingForSave& Load : Waiting)
    {
        UFortLevelSaveComponent* const Component = static_cast<UFortLevelSaveComponent*>(Load.Component.Get());
        USidecarSys* const Sidecar = Component ? GetSidecarFor(Component) : nullptr;
        if (Sidecar && IsCloudSavePending(Sidecar, Load.FileName))
        {
            LoadsWaitingForSave.Add(Load);
        }
        else if (Sidecar && !EndIfUnloaded(Component, Load.PlotLoad, Load.User, Load.FileName))
        {
            CheckOutPlotFile(Component, Sidecar, Load.PlotLoad, Load.User, Load.FileName);
        }
    }
    P_NATIVE_END;
}

// Every island's OnFinishedWritingCloudFiles calls HandleCloudFilesWritten. False when the build can't.
static bool BindCloudFilesWritten()
{
    static UFunction* Handler = nullptr;
    static bool bLooked = false;
    if (!bLooked)
    {
        bLooked = true;
        UClass* const Class = UFortLevelSaveComponent::StaticClass();
        const UFunction* const Signature = Class->FindDelegateSignature(L"OnFinishedWritingCloudFiles");
        Handler = Signature && Finder::ResolveClassFunctionMap() ? Class->AddNativeFunction(L"HandleCloudFilesWritten", &ExecHandleCloudFilesWritten, Signature) : nullptr;
    }
    for (TObjectIterator<UFortLevelSaveComponent> It(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)); Handler && UFortLevelSaveComponent::HasOnFinishedWritingCloudFiles() && It; ++It)
    {
        FMulticastScriptDelegate& Written = It->OnFinishedWritingCloudFiles;
        Written.AddUniqueDynamic(reinterpret_cast<UObject*>(*It), Handler->GetFName());
    }
    return Handler && UFortLevelSaveComponent::HasOnFinishedWritingCloudFiles();
}

// How long a load waits for a save whose end nothing broadcasts (its component is gone).
static constexpr float CloudSaveWaitSeconds = 30.0f;

// A checkout sent while the file's last save or checkin has no answer yet loses work: the DSS may take it first, so the
// player gets the island without what the save held; and the checkin's answer (13.00 0x14B4A60, 7.00 0x2DF3320), which
// finds the file by its name alone, clears the new checkout's bIsCheckedOut when it comes last, so every later save of the
// island is refused. Epic's unload has its save as a step of the volume's queue (11.21 UnloadPlot 0x1855020); Core's
// starts it at once, and the island may load again in another volume, so the load waits for the file. The answer clears
// bOperationPending and then broadcasts OnFinishedWritingCloudFiles on the component that saved (13.00 0x2359240), which
// isn't known here. True when the load waits.
static bool WaitForCloudSave(UFortLevelSaveComponent* Component, USidecarSys* Sidecar, const UFortLevelSaveComponent::FPlotLoad& PlotLoad, const FString& FileName)
{
    UWorld* const World = Component->GetOwner()->GetWorld();
    if (!IsCloudSavePending(Sidecar, FileName) || !World)
    {
        return false;
    }
    BindCloudFilesWritten();
    static int32_t LastId = 0;
    const int32_t Id = ++LastId;
    const FString User = Component->AccountIdOfOwner.ToString();
    LoadsWaitingForSave.Add({ FWeakObjectPtr(Component), PlotLoad, User, FileName, Id });
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: %s's island %s waits for its last save to be answered before it loads"), *User, *FileName);
    FTimerHandle Handle;
    World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([Id]()
    {
        const int32_t Index = LoadsWaitingForSave.IndexOfByPredicate([Id](const FLoadWaitingForSave& Load) { return Load.Id == Id; });
        if (Index < 0)
        {
            return;
        }
        const FLoadWaitingForSave Load = LoadsWaitingForSave[Index];
        LoadsWaitingForSave.RemoveAt(Index);
        SavesOverUpload.RemoveAll([&Load](const FSaveOverUpload& Save) { return Save.FileName.Equals(Load.FileName, ESearchCase::IgnoreCase); });
        UFortLevelSaveComponent* const Waiting = static_cast<UFortLevelSaveComponent*>(Load.Component.Get());
        if (USidecarSys* const WaitingSidecar = Waiting ? GetSidecarFor(Waiting) : nullptr)
        {
            UE_LOG(LogFortLevelSaveComponent, Warning, TEXT("Creative: the last save of %s has had no answer for %.0f seconds; the island loads without it"), *Load.FileName, CloudSaveWaitSeconds);
            if (!EndIfUnloaded(Waiting, Load.PlotLoad, Load.User, Load.FileName))
            {
                CheckOutPlotFile(Waiting, WaitingSidecar, Load.PlotLoad, Load.User, Load.FileName);
            }
        }
    }), CloudSaveWaitSeconds, false);
    return true;
}
#endif

FMulticastScriptDelegate* UFortLevelSaveComponent::LoadFromDssAsync()
{
#if WITH_SERVER_CODE
    const FString FileName = GetCloudSaveFileName();
    USidecarSys* Sidecar = GetSidecarFor(this);
    if (!Sidecar)
    {
        // The step ends on the next tick, once the queue waits for it.
        UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Creative: Unable to get sidecar when loading cloud save %s for user %s"), *FileName, *AccountIdOfOwner.ToString());
        AActor* Volume = GetOwner();
        if (UWorld* World = Volume ? Volume->GetWorld() : nullptr)
        {
            const FWeakObjectPtr WeakThis(this);
            World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis]()
            {
                if (UFortLevelSaveComponent* This = static_cast<UFortLevelSaveComponent*>(WeakThis.Get()))
                {
                    FinishPlotLoad(This, false, L"no_sidecar");
                }
            }));
        }
        return &static_cast<FMulticastScriptDelegate&>(OnFinishedLoadingCloudFiles);
    }

    const FPlotLoad PlotLoad = CurrentPlotLoad(this);
    if (!WaitForCloudSave(this, Sidecar, PlotLoad, FileName))
    {
        CheckOutPlotFile(this, Sidecar, PlotLoad, AccountIdOfOwner.ToString(), FileName);
    }
    return &static_cast<FMulticastScriptDelegate&>(OnFinishedLoadingCloudFiles);
#else
    return nullptr;
#endif
}

#if WITH_SERVER_CODE
// Whether an actor of ActorClass gets through UFortActorOptionsComponent::InitializeComponent on the server. From 12.20 it
// adds OverrideDisplayNameOption to PlayerOptions' Options without checking PlayerOptions (12.21 0x1CBA490: a read at
// 0x38 of null), so an options component template with the first and not the second can't. Epic's devices name their
// PlayerOptions in their own template (BP_CreativeRadio: Device_Radio_UserKnobs); 12.21's Creative_Device_Prop_Parent_C
// names none, and an island with a bare one in it (#1054; likely saved on 12.10 or older, which have no
// OverrideDisplayNameOption) crashed every load. Each
// Blueprint's component templates are its SCS nodes', replaced by a child Blueprint's InheritableComponentHandler
// record of the same variable name, so the class walks up from the actor's own and takes the first template per name.
static bool CanInitializeActorOptions(UClass* ActorClass)
{
    UClass* const BlueprintClass = UBlueprintGeneratedClass::StaticClass();
    UClass* const OptionsClass = UFortActorOptionsComponent::StaticClass();
    if (!ActorClass || !BlueprintClass || !OptionsClass || !UFortActorOptionsComponent::HasOverrideDisplayNameOption())
    {
        return true;
    }
    TSet<FName> Seen;
    const auto CannotInitialize = [&Seen, OptionsClass](FName VariableName, UActorComponent* Template)
    {
        bool bAlreadySeen = false;
        Seen.Add(VariableName, &bAlreadySeen);
        if (bAlreadySeen || !Template || !Template->IsA(OptionsClass))
        {
            return false;
        }
        const UFortActorOptionsComponent* const Options = static_cast<const UFortActorOptionsComponent*>(Template);
        return Options->OverrideDisplayNameOption && !Options->PlayerOptions;
    };
    for (UClass* Class = ActorClass; Class; Class = Class->GetSuperClass())
    {
        if (!Class->IsA(BlueprintClass))
        {
            continue;
        }
        const UBlueprintGeneratedClass* const Blueprint = static_cast<const UBlueprintGeneratedClass*>(Class);
        if (UInheritableComponentHandler* const Handler = Blueprint->InheritableComponentHandler)
        {
            TStructArray<FComponentOverrideRecord>& Records = Handler->Records;
            for (int32_t Index = 0; Index < Records.Num(); ++Index)
            {
                if (CannotInitialize(Records[Index].ComponentKey.SCSVariableName, Records[Index].ComponentTemplate))
                {
                    return false;
                }
            }
        }
        if (USimpleConstructionScript* const Script = Blueprint->SimpleConstructionScript)
        {
            for (USCS_Node* const Node : Script->AllNodes)
            {
                if (Node && CannotInitialize(Node->InternalVariableName, Node->ComponentTemplate))
                {
                    return false;
                }
            }
        }
    }
    return true;
}

// The island's templates whose actors this build can't spawn (CanInitializeActorOptions) lose their class, as a template
// of a class the build doesn't have does: the record spawner (12.21 0x1F5E300) skips them with its own "TemplateRecordPtr's
// ActorClass was null". Epic's servers only ever read islands their own build could spawn, so Epic has no such step;
// Core's DSS read is where the bytes come in, before anything spawns. Returns the classes left out and their count.
static FString ClearTemplatesThatCannotSpawn(ULevelSaveRecord* Record, int32_t& OutNumCleared)
{
    FString Cleared;
    OutNumCleared = 0;
    const UScriptStruct* const TemplateStruct = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.ActorTemplateRecord");
    if (!Record || !UFortActorOptionsComponent::HasOverrideDisplayNameOption() || !ULevelSaveRecord::HasActorInstanceRecords() || !TemplateStruct
        || TemplateStruct->GetStructureSize() != sizeof(FActorTemplateRecord))
    {
        return Cleared;
    }
    for (TPair<int32_t, FActorTemplateRecord>& Pair : reinterpret_cast<TMap<int32_t, FActorTemplateRecord>&>(Record->TemplateRecords))
    {
        FActorTemplateRecord& Template = Pair.Value;
        UClass* const ActorClass = Template.GetActorClass();
        if (CanInitializeActorOptions(ActorClass))
        {
            continue;
        }
        Cleared += (OutNumCleared++ > 0 ? TEXT(", ") : TEXT("")) + ActorClass->GetName();
        Template.ActorClassWeak[0] = -1;
        Template.ActorClassWeak[1] = 0;
        Template.ActorClassTag = 0;
        Template.ActorClassPath = NAME_None;
        Template.ActorClassSubPath = FString();
    }
    return Cleared;
}
#endif

void UFortLevelSaveComponent::FinalizeDownload(const TArray<uint8_t>& Contents)
{
#if WITH_SERVER_CODE
    const FString User = AccountIdOfOwner.ToString();
    const FString File = DescribeLoadedIsland(this);
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: Successfully downloaded %s - %s."), *File, *User);
    // A new record of the volume's for the island (the last one goes with its bindings), read from the file, then the
    // read's own end: the records tidied and OnFinishedRead, which the component answers (OnFinishedRecordRead:
    // bValidRecord, so the island saves; on 7.00 the record applied when bApplySaveAfterLoad).
    ConstructNewLevelRecord(GetOwner());
    ULevelSaveRecord* Record = LevelRecord;
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: Loading level record of size %d"), Contents.Num());
    if (!Record || !Record->ReadFromBuffer(Contents))
    {
        // No OnFinishedRead: the record stays invalid, so nothing overwrites the player's file.
        UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Creative: %s's island %s (%d bytes) couldn't be read into the volume's record (%s)"), *User, *File, Contents.Num(),
            !Record ? L"no record" : Natives::ULevelSaveRecord_ReadFromBuffer ? L"its header doesn't read, or ULevelSaveRecord::ReadFromArchive failed" : L"ULevelSaveRecord::ReadFromBuffer not found");
        FinishPlotLoad(this, false, L"read_failed");
        return;
    }
    int32_t NumCleared = 0;
    const FString Cleared = ClearTemplatesThatCannotSpawn(Record, NumCleared);
    if (NumCleared > 0)
    {
        UE_LOG(LogFortLevelSaveComponent, Warning, TEXT("Creative: %s's island %s has %d actor template(s) this build can't spawn (an options component with OverrideDisplayNameOption and no PlayerOptions), left out: %s"),
            *User, *File, NumCleared, *Cleared);
    }
    // The Battle Royale map doesn't move with its island space: what was saved while the space's floor was elsewhere (build 2448
    // and older: Z -4224) stays where it stood on the map.
    const AFortVolume* const Volume = Cast<AFortVolume>(reinterpret_cast<UObject*>(GetOwner()));
    if (ULevelSaveRecord::HasCenter() && AFortCreativePortalManager::IsBattleRoyaleIsland(Volume))
    {
        const FVector SavedCenter = Record->Center;
        const FVector Offset = SavedCenter - Volume->GetTransform().GetLocation();
        if (SavedCenter.Z != 0.0f && FMath::Abs(Offset.Z) >= 1.0f)
        {
            const int32_t NumMoved = Record->MoveActors(FVector(0.0f, 0.0f, Offset.Z));
            UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: %s's island %s was saved with its space at Z %.0f: its %d actor(s) keep their place on the map"), *User, *File, SavedCenter.Z, NumMoved);
        }
    }
    if (static_cast<UFortCreativeRealEstatePlotItem*>(LoadedPlot))
    {
        BindRecordSpawned(this);
    }
    Record->NotifyFinishedRead(true);
    if (AppliesSaveAsQueueStep())
    {
    }
    else if (!AppliesSaveAfterLoad())
    {
        ApplySaveToWorld();
        PrioritizePlayersRecord();
    }
    FinishPlotLoad(this, true, L"");
#endif
}

void UFortLevelSaveComponent::LoadFromDefault(uint32_t Status)
{
#if WITH_SERVER_CODE
    // A new island: the record of its playset (the game's own reset of the record, which the reset's step of the same name
    // calls: the volume's playset's record, else a new one, valid), applied as the reset applies it.
    // A playset the build's cook left without a record gets it first, its levels loaded in the background. The queue waits for
    // this step's end meanwhile, and the player may be gone by then.
    if (static_cast<UFortCreativeRealEstatePlotItem*>(LoadedPlot))
    {
        const FWeakObjectPtr WeakThis(this);
        const FPlotLoad PlotLoad = CurrentPlotLoad(this);
        const FString User = AccountIdOfOwner.ToString();
        const FString File = GetCloudSaveFileName();
        if (WaitForPlaysetRecord(this, [WeakThis, PlotLoad, User, File, Status]()
        {
            UFortLevelSaveComponent* const This = static_cast<UFortLevelSaveComponent*>(WeakThis.Get());
            if (This && !EndIfUnloaded(This, PlotLoad, User, File))
            {
                This->LoadFromDefault(Status);
            }
        }))
        {
            return;
        }
    }
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: No cloud save found. Loading default record for user %s cloudsave=%s - %u."), *AccountIdOfOwner.ToString(),
        *GetCloudSaveFileName(), Status);
    ResetLevelRecord();
    BindRecordSpawned(this);
    if (AppliesSaveAsQueueStep())
    {
        // 10.40+ as the game's own (11.00 CL-9562734 0x174D590; 10.40 0x161DF50): the record's read ended, then the
        // load's end; the queue's ApplySaveToWorldAsync step applies it. The island settings come back to the defaults
        // through the record's settings machine as it spawns (its volume link fills the mutator list), which needs no
        // SetPropertyOverrides of Core's here.
        if (ULevelSaveRecord* const Record = LevelRecord)
        {
            Record->NotifyFinishedRead(true);
        }
        FinishPlotLoad(this, true, L"");
        return;
    }
    // The island settings live on the volume (its mutator list's PropertyOverrideArray, which the island's settings
    // machine fills through its volume link as its record spawns it) and outlive the island: a new island with no
    // settings of its own kept the last island's (#794, 10.10; a 10.40 default load broadcast no OnSettingsChanged, so
    // the volume kept the last island's time of day override). Back to the defaults before the record is applied, by
    // the list's own writer.
    ResetIslandSettings(this);
    ApplySaveToWorld();
    PrioritizePlayersRecord();
    FinishPlotLoad(this, true, L"");
#endif
}

// The island settings (the volume's mutator list) back to their defaults, by the list's own writer.
static void ResetIslandSettings(UFortLevelSaveComponent* Component)
{
    AActor* const Volume = Component->GetOwner();
    const TArray<UActorComponent*> Lists = Volume && UFortMutatorListComponent::StaticClass() && UFortMutatorListComponent::FindStaticFunction_SetPropertyOverrides()
        ? Volume->GetComponentsByClass(UFortMutatorListComponent::StaticClass()) : TArray<UActorComponent*>();
    if (Lists.Num() > 0)
    {
        static_cast<UFortMutatorListComponent*>(Lists[0])->SetPropertyOverrides(TMap<FString, FString>());
    }
}

// Core's native on UFortLevelSaveComponent with FinishSpawningDelegate's signature.
static UFunction* RecordSpawnedHandler = nullptr;

static DEFINE_FUNCTION(ExecHandleRecordSpawned)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortLevelSaveComponent*>(Context)->HandleRecordSpawned();
    P_NATIVE_END;
}

// Core's (#910, 8.50+): a player's island whose record has no settings machine gets one. Bound to the record's
// FinishSpawningDelegate before it is applied; see RestoreSettingsMachine.
static void BindRecordSpawned(UFortLevelSaveComponent* Component)
{
#if WITH_SERVER_CODE
    // 8.50 and later; before it the record keeps the machine among its other actors (8.20), and Core leaves it alone.
    UClass* const RecordClass = ULevelSaveRecord::StaticClass();
    ULevelSaveRecord* const Record = Component->LevelRecord;
    if (!Record || !RecordClass || !ULevelSaveRecord::HasVolumeInfoActorRecords() || !AFortMinigameSettingsBuilding::StaticClass())
    {
        return;
    }
    if (!RecordSpawnedHandler)
    {
        const UFunction* Signature = RecordClass->FindDelegateSignature(L"FinishSpawningDelegate");
        RecordSpawnedHandler = Signature && Finder::ResolveClassFunctionMap()
            ? UFortLevelSaveComponent::StaticClass()->AddNativeFunction(L"HandleRecordSpawned", &ExecHandleRecordSpawned, Signature) : nullptr;
        if (!RecordSpawnedHandler)
        {
            UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Creative: an island saved without its settings machine stays without one (FinishSpawningDelegate's signature or UClass::FuncMap not found)"));
            return;
        }
    }
    FMulticastScriptDelegate& Spawned = Record->FinishSpawningDelegate;
    Spawned.AddUniqueDynamic(Component, RecordSpawnedHandler->GetFName());
#endif
}

void UFortLevelSaveComponent::HandleRecordSpawned()
{
#if WITH_SERVER_CODE
    // Once per load (a game's rollback spawns from the record too), and on the next tick: the record is still busy inside
    // its broadcast, when RegisterNewActor (11.01 0x1898A30) only puts an actor aside until the next write.
    ULevelSaveRecord* const Record = LevelRecord;
    AActor* const Owner = GetOwner();
    UWorld* const World = Owner ? Owner->GetWorld() : nullptr;
    if (!Record || !World || !RecordSpawnedHandler)
    {
        return;
    }
    FMulticastScriptDelegate& Spawned = Record->FinishSpawningDelegate;
    Spawned.RemoveDynamic(this, RecordSpawnedHandler->GetFName());
    const FWeakObjectPtr WeakThis(this);
    const FWeakObjectPtr WeakRecord(Record);
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis, WeakRecord]()
    {
        UFortLevelSaveComponent* const This = static_cast<UFortLevelSaveComponent*>(WeakThis.Get());
        const UObject* const SpawnedRecord = WeakRecord.Get();
        if (This && SpawnedRecord && static_cast<ULevelSaveRecord*>(This->LevelRecord) == SpawnedRecord)
        {
            This->RestoreSettingsMachine();
        }
    }));
#endif
}

FMulticastScriptDelegate* UFortLevelSaveComponent::RestoreSettingsMachineAsync()
{
    // The game's reset (13.00 0x2094500) clears the volume with its machine and makes the record itself, so nothing was
    // bound to that record's FinishSpawningDelegate. Its spawn is over by this step.
    HandleRecordSpawned();
    return nullptr;
}

// Core's (#910). The island menu's GAME and UI tabs (EUFortMatchmakingKnobsDataSource GameMode and UISettings) both read
// the island's settings machine: UFortMatchmakingKnobsModal::SetListDataSource (11.01 0x3CE7F70) sends both to
// SetInScrimmage (0x3CE7230), which takes UFortMinigameVolumeComponent::CurrentMinigameSettingsMachine's options. An island
// without a machine leaves both with no options of their own, so they show the same list and change nothing.
// The machine only comes from the island's record (VolumeInfoActorRecords): a new island's is its playset's LevelSaveRecord's.
// The client paks strip those records, so a new island on a server without the server assets pak got ResetLevelRecord's
// empty one (11.10 0x18C5020: no playset record, ConstructNewLevelRecord), and every save since has no machine either; the
// saves of 8.50+ islands that 8.20 to 8.40 wrote (#661) lack it the same way. Such an island gets a machine with the default
// settings, which its record takes, so its next save has it. Epic's server had every record and no place for this.
static bool IsMachineRecorded(const ULevelSaveRecord* Record, const AFortMinigameSettingsBuilding* Machine)
{
    // 12.00+: the record's key for the machine, which AddActorToSave (13.00 0x24B9070) gives it as the record takes it.
    if (AFortMinigameSettingsBuilding::HasSavedActorGuid())
    {
        return static_cast<const FGuid&>(Machine->SavedActorGuid).IsValid();
    }
    // Before it the key is the actor's name. A record of another layout can't be read: taken as recorded, since a second
    // record gives the island two machines, while a missing one is made up for on its next load.
    static const UScriptStruct* const InstanceStruct = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.ActorInstanceRecord");
    if (!InstanceStruct || InstanceStruct->GetStructureSize() != sizeof(FActorInstanceRecord))
    {
        return true;
    }
    const FName MachineName = Machine->GetFName();
    for (const TPair<FName, FActorInstanceRecord>& Pair : reinterpret_cast<const TMap<FName, FActorInstanceRecord>&>(Record->VolumeInfoActorRecords))
    {
        if (Pair.Key == MachineName)
        {
            return true;
        }
    }
    return false;
}

void UFortLevelSaveComponent::RestoreSettingsMachine()
{
#if WITH_SERVER_CODE
    AFortVolume* const Volume = GetVolume();
    ULevelSaveRecord* const Record = LevelRecord;
    if (!Volume || !Record || Volume->VolumeState == EVolumeState::ReadOnly || AFortMinigameSettingsBuilding::GetForVolume(Volume))
    {
        return;
    }
    const FScriptMap& VolumeInfo = Record->VolumeInfoActorRecords;
    const int32_t RecordsBefore = VolumeInfo.Num();
    const FString Island = GetCloudSaveFileName();
    // The settings live in the volume's mutator list, where the last island's are left when no machine brings its own.
    ResetIslandSettings(this);
    AFortMinigameSettingsBuilding* const Machine = AFortMinigameSettingsBuilding::SpawnForVolume(Volume);
    if (!Machine)
    {
        UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Creative: the island %s in %s has no settings machine and none could be spawned, so its GAME and UI settings stay empty"), *Island, *Volume->GetName());
        return;
    }
    // As the record's spawner ends an actor's spawn: the options apply and tell the machine (OnPropertiesLoaded).
    if (FPropertyOverrideData::IsRestored())
    {
        for (UActorComponent* Component : Machine->GetComponentsByClass(UFortActorOptionsComponent::StaticClass()))
        {
            static_cast<UFortActorOptionsComponent*>(Component)->PostFinishSpawning_Implementation();
        }
    }
    // The volume manager registers an actor that is in the volume, on the tick after its spawn (13.00 0x2067E00, 0x2067D40);
    // by hand as well, the record has it twice and the island's next load two machines. By hand where it is in no volume
    // or another one, and where the manager still hasn't registered it a second later.
    AFortVolumeManager* const Manager = AFortVolumeManager::Get(Volume);
    const bool bManagerRegisters = Manager && Manager->GetVolumeForActor(Machine) == Volume;
    if (VolumeInfo.Num() <= RecordsBefore && !bManagerRegisters)
    {
        RegisterNewActor(Machine);
    }
    else if (VolumeInfo.Num() <= RecordsBefore)
    {
        const FWeakObjectPtr WeakThis(this);
        const FWeakObjectPtr WeakRecord(Record);
        const FWeakObjectPtr WeakMachine(Machine);
        FTimerHandle Handle;
        Volume->GetWorld()->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakThis, WeakRecord, WeakMachine]()
        {
            UFortLevelSaveComponent* const This = static_cast<UFortLevelSaveComponent*>(WeakThis.Get());
            ULevelSaveRecord* const MachineRecord = static_cast<ULevelSaveRecord*>(WeakRecord.Get());
            AFortMinigameSettingsBuilding* const NewMachine = static_cast<AFortMinigameSettingsBuilding*>(WeakMachine.Get());
            if (This && MachineRecord && NewMachine && static_cast<ULevelSaveRecord*>(This->LevelRecord) == MachineRecord && !IsMachineRecorded(MachineRecord, NewMachine))
            {
                This->RegisterNewActor(NewMachine);
            }
        }), 1.0f, false);
    }
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: the island %s in %s was saved without its settings machine (%d in its record), so it gets one with the default settings: %s (%d in its record now%s, ")
        TEXT("so its next save keeps it)"), *Island, *Volume->GetName(), RecordsBefore, *Machine->GetName(), VolumeInfo.Num(), bManagerRegisters ? TEXT(", the volume manager registers it") : TEXT(""));
#endif
}

// Whether the build ends an island's load as BeginRestrictedPlotLoad does (10.40+): the record applied by the queue's
// ApplySaveToWorldAsync step after the cloud load, OnPlotLoadComplete as the queue's completion.
static bool AppliesSaveAsQueueStep()
{
    return UAsyncTaskQueue::CanStartWithCompletion() && Natives::ULevelSaveBaseComponent_ApplySaveToWorldAsync && Natives::UFortLevelSaveComponent_OnPlotLoadComplete;
}

void UFortLevelSaveComponent::OnPlotLoadComplete(const FAsyncTaskResult& Result)
{
    if (Natives::UFortLevelSaveComponent_OnPlotLoadComplete)
    {
        Natives::UFortLevelSaveComponent_OnPlotLoadComplete(this, &Result);
    }
}

FMulticastScriptDelegate* UFortLevelSaveComponent::LoadPlotFileAsync(FPlotLoad Load)
{
#if WITH_SERVER_CODE
    return IsCurrentPlotLoad(this, Load) ? LoadFromDssAsync() : nullptr;
#else
    return nullptr;
#endif
}

FMulticastScriptDelegate* UFortLevelSaveComponent::ApplyPlotSaveAsync(FPlotLoad Load)
{
#if WITH_SERVER_CODE
    return IsCurrentPlotLoad(this, Load) ? ApplySaveToWorldAsync(false) : nullptr;
#else
    return nullptr;
#endif
}

void UFortLevelSaveComponent::OnUserPlotLoadComplete(const FAsyncTaskResult& Result, FPlotLoad Load)
{
#if WITH_SERVER_CODE
    if (IsCurrentPlotLoad(this, Load))
    {
        OnPlotLoadComplete(Result);
    }
#endif
}

// True while the volume's playset has no record yet: OnReady runs once its levels are in, and asks again.
static bool WaitForPlaysetRecord(UFortLevelSaveComponent* Component, TFunction<void()> OnReady)
{
    AFortVolume* const Volume = AFortVolume::HasCurrentPlayset() ? Component->GetVolume() : nullptr;
    UFortPlaysetItemDefinition* const Playset = Volume ? static_cast<UFortPlaysetItemDefinition*>(Volume->CurrentPlayset) : nullptr;
    return Playset && Playset->RebuildLevelSaveRecordAsync(reinterpret_cast<UObject*>(Volume), MoveTemp(OnReady));
}

void UFortLevelSaveComponent::ResetLevelRecord()
{
    if (Natives::UFortLevelSaveComponent_ResetLevelRecord)
    {
        // The game's reset (13.00 0x24DAEF0) asks the volume's playset whether it has a record, so a missing one is made
        // first. The hub's and the featured islands' own load asks before Core has a say and leaves the record empty; its
        // fallback (LoadRestrictedPlotFromDefault) comes here.
        AFortVolume* const Volume = AFortVolume::HasCurrentPlayset() ? GetVolume() : nullptr;
        if (UFortPlaysetItemDefinition* const Playset = Volume ? static_cast<UFortPlaysetItemDefinition*>(Volume->CurrentPlayset) : nullptr)
        {
            Playset->RebuildLevelSaveRecord();
        }
        Natives::UFortLevelSaveComponent_ResetLevelRecord(this);
    }
}

// Core's native on UFortLevelSaveComponent with OnFinishedReadingCloudFiles' signature (HandleRestrictedPlotLoaded).
static UFunction* RestrictedPlotLoadedHandler = nullptr;
// The featured island spaces with no restricted load to wait for whose fallback is already queued: the playlist's
// levels each tell when they are shown.
// Not by address: a server loads its map again for its next match, whose components can take the last ones' places.
static TSet<FObjectKey> FeaturedFallbacksQueued;

static DEFINE_FUNCTION(ExecHandleRestrictedPlotLoaded)
{
    bool bSucceeded = false;
    FString ErrorCode;
    uint8_t* const Locals = Natives::FFrame_Locals >= 0 ? P_STACK.Locals : nullptr;
    for (const UProperty* Field = Locals && RestrictedPlotLoadedHandler ? RestrictedPlotLoadedHandler->GetChildProperties() : nullptr; Field; Field = Field->Next)
    {
        if (!Field->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty))
        {
            continue;
        }
        const UStructProperty* Property = reinterpret_cast<const UStructProperty*>(Field);
        UScriptStruct* Struct = Property->Struct;
        const UProperty* Succeeded = Struct ? Struct->FindPropertyByName(FName(L"bSucceeded", FNAME_Find)) : nullptr;
        const UProperty* Code = Struct ? Struct->FindPropertyByName(FName(L"ErrorCode", FNAME_Find)) : nullptr;
        const uint8_t* const Result = Locals + Property->GetOffset_ForInternal();
        bSucceeded = Succeeded && *(Result + Succeeded->GetOffset_ForInternal()) != 0;
        if (Code)
        {
            ErrorCode = *reinterpret_cast<const FString*>(Result + Code->GetOffset_ForInternal());
        }
        break;
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortLevelSaveComponent*>(Context)->HandleRestrictedPlotLoaded(bSucceeded, ErrorCode);
    P_NATIVE_END;
}

static const TArray<FString>* FeaturedCodes()
{
    UFortRuntimeOptions* Options = UFortRuntimeOptions::HasCuratedLinkCodes() ? UFortRuntimeOptions::GetMutable() : nullptr;
    if (!Options)
    {
        return nullptr;
    }
    TArray<FString>& Codes = Options->CuratedLinkCodes;
    return &Codes;
}

bool UFortLevelSaveComponent::IsFeaturedIslandSpace() const
{
    return HasLinkCodeNumberToAutoLoad() && LinkCodeNumberToAutoLoad >= 0 && !(HasCuratedHub() && bCuratedHub);
}

bool UFortLevelSaveComponent::HasFeaturedCodes()
{
    const TArray<FString>* const Codes = FeaturedCodes();
    return Codes && Codes->Num() > 0;
}

// Whether this is a curated hub that loads its plot definition with no title file.
static bool UsesCuratedHubDefault(const UFortLevelSaveComponent* Component)
{
    UObject* const Definition = Component->RestrictedPlotDefinition;
    UClass* const DefinitionClass = UFortCreativeRealEstatePlotItemDefinition::StaticClass();
    return Component->bCuratedHub && Component->bAutoLoadFromRestrictedPlotDefinition && Definition && DefinitionClass && Definition->IsA(DefinitionClass)
        && reinterpret_cast<UFortCreativeRealEstatePlotItemDefinition*>(Definition)->InitialSaveFileName.IsEmpty();
}

// Whether this is a featured island space whose BeginPlay found no code for its index.
static bool LacksFeaturedCode(const UFortLevelSaveComponent* Component)
{
    const TArray<FString>* Codes = FeaturedCodes();
    if (!Codes || !UFortLevelSaveComponent::HasLinkCodeNumberToAutoLoad() || Component->bCuratedHub)
    {
        return false;
    }
    const int32_t Index = Component->LinkCodeNumberToAutoLoad;
    return Index >= 0 && Index >= Codes->Num();
}

void UFortLevelSaveComponent::BindRestrictedPlotDefaults(UObject* WorldContextObject)
{
#if WITH_SERVER_CODE
    // 10.40 and 11.00 reflect bCuratedHub; 10.40's hub (FortVolumeActor_Hub_2) has no restricted plot to load.
    UClass* const Class = StaticClass();
    UClass* const VolumeClass = AFortVolume::StaticClass();
    UWorld* const World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!World || !Class || !VolumeClass || !HasCuratedHub() || !HasOnFinishedReadingCloudFiles() || !AppliesSaveAsQueueStep()
        || !Natives::UFortLevelSaveComponent_ResetLevelRecord || !Natives::ULevelSaveRecord_NotifyFinishedRead)
    {
        return;
    }
    for (AActor* Volume : UGameplayStatics::GetAllActorsOfClass(WorldContextObject, VolumeClass))
    {
        UFortLevelSaveComponent* const Component = GetForVolume(Volume);
        if (!Component || Volume->Role != ROLE_Authority || Component->bIsLoaded)
        {
            continue;
        }
        const bool bHub = UsesCuratedHubDefault(Component);
        const bool bFeatured = !bHub && LacksFeaturedCode(Component);
        if (!bHub && !bFeatured)
        {
            continue;
        }
        UObject* const Definition = Component->RestrictedPlotDefinition;
        const FString VolumeName = Volume->GetName();
        // The BeginPlay's restricted load (the hub, FortVolumeActor17-20) fails at its title file: wait for it.
        if (bHub || (Definition && Component->bAutoLoadFromRestrictedPlotDefinition))
        {
            if (!RestrictedPlotLoadedHandler)
            {
                const UFunction* Signature = Class->FindDelegateSignature(L"OnFinishedReadingCloudFiles");
                RestrictedPlotLoadedHandler = Signature && Finder::ResolveClassFunctionMap()
                    ? Class->AddNativeFunction(L"HandleRestrictedPlotLoaded", &ExecHandleRestrictedPlotLoaded, Signature) : nullptr;
                if (!RestrictedPlotLoadedHandler)
                {
                    UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Creative: the hub's island spaces' default loads can't be bound (OnFinishedReadingCloudFiles' signature or UClass::FuncMap not found)"));
                    return;
                }
            }
            FMulticastScriptDelegate& Reading = Component->OnFinishedReadingCloudFiles;
            if (Reading.IsAlreadyBound(Component, RestrictedPlotLoadedHandler->GetFName()))
            {
                continue;
            }
            Reading.AddUniqueDynamic(Component, RestrictedPlotLoadedHandler->GetFName());
            if (bHub)
            {
                UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: %s is the curated hub, its plot %s has no title file; the hub loads its playset's record if no featured hub loads"),
                    *VolumeName, *Definition->GetName());
            }
            else
            {
                UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: the featured island space %s has no code (index %d of %d); if its plot %s's title file doesn't load, %s"),
                    *VolumeName, static_cast<int32_t>(Component->LinkCodeNumberToAutoLoad), FeaturedCodes()->Num(), *Definition->GetName(),
                    HasFeaturedCodes() ? L"its rift stays shut" : L"it loads the plot's own record");
            }
            continue;
        }
        // FortVolumeActor21-22: a code only, so their BeginPlay queued nothing.
        if (FeaturedFallbacksQueued.Contains(FObjectKey(Component)))
        {
            continue;
        }
        FeaturedFallbacksQueued.Add(FObjectKey(Component));
        const FWeakObjectPtr WeakComponent(Component);
        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakComponent]()
        {
            if (UFortLevelSaveComponent* This = static_cast<UFortLevelSaveComponent*>(WeakComponent.Get()))
            {
                LoadFeaturedIslandFallback(This);
            }
        }));
    }
#endif
}

void UFortLevelSaveComponent::HandleRestrictedPlotLoaded(bool bSucceeded, const FString& ErrorCode)
{
#if WITH_SERVER_CODE
    // The restricted load's title file step: OnPlotLoadComplete runs twice on its failure (CloudLoadFinished's call, then
    // the queue's completion, after which the queue empties itself), so the handler unbinds and the load starts on the
    // next tick, with the queue idle. The step (15.00 0x26DC4A0, its answer 0x26EC5F0) has three codes, none with a file:
    // enumerate_title_file_not_found, _failed (the title file interface is one for all the level's components, and its
    // answer to another one's request can be a failure) and _start_failed.
    if (bSucceeded || !ErrorCode.StartsWith(TEXT("enumerate_title_file_")) || !RestrictedPlotLoadedHandler)
    {
        return;
    }
    FMulticastScriptDelegate& Reading = OnFinishedReadingCloudFiles;
    Reading.RemoveDynamic(this, RestrictedPlotLoadedHandler->GetFName());
    AActor* const Volume = GetOwner();
    UWorld* const World = Volume ? Volume->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    const FWeakObjectPtr WeakThis(this);
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis]()
    {
        UFortLevelSaveComponent* This = static_cast<UFortLevelSaveComponent*>(WeakThis.Get());
        if (!This)
        {
            return;
        }
        if (This->bCuratedHub)
        {
            LoadRestrictedPlotFromDefault(This);
        }
        else
        {
            LoadFeaturedIslandFallback(This);
        }
    }));
#endif
}

// A featured island space that had no code as it began play: its code if it has one by now, none while other spaces have
// one, else its plot's own record.
static void LoadFeaturedIslandFallback(UFortLevelSaveComponent* Component)
{
#if WITH_SERVER_CODE
    AActor* const Volume = Component->GetOwner();
    const FString VolumeName = Volume ? Volume->GetName() : FString(L"?");
    const TArray<FString>* Codes = FeaturedCodes();
    if (Component->bIsLoaded || !Codes || !UFortLevelSaveComponent::HasLinkCodeNumberToAutoLoad())
    {
        return;
    }
    const int32_t Index = Component->LinkCodeNumberToAutoLoad;
    if (Codes->Num() > 0)
    {
        if (Codes->IsValidIndex(Index))
        {
            // The codes came after the component's BeginPlay, so its load of its own code runs now.
            Component->LoadPlotFromMnemonic(Component->AccountIdOfOwner, (*Codes)[Index]);
            return;
        }
        // The game gives a code to one space only. The ones past the last code ask for their plot's title file
        // (FeaturedIsland1-4.island), which no backend has, or for nothing, and a rift without an island is shut (#1255).
        UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: the featured island space %s (index %d) has no featured island (%d featured), so its rift stays shut"),
            *VolumeName, Index, Codes->Num());
        return;
    }
    // Its rift is a published island's with the build's own island too: BGA_IslandPortal shows the console a player enters a
    // code at only on such a rift, or an owned one (PortalUsesCodeScreen), and no player is given it as theirs.
    if (!AFortCreativePortalManager::HasPortalLists() && Component->IsFeaturedIslandSpace())
    {
        SetLinkedRiftsPublished(Component);
    }
    if (Component->RestrictedPlotDefinition)
    {
        LoadRestrictedPlotFromDefault(Component);
        return;
    }
    UE_LOG(LogFortLevelSaveComponent, Warning, TEXT("Creative: the featured island space %s (index %d) has no code and no plot of its own, so its rift stays shut: publish an island for it"), *VolumeName, Index);
#endif
}

// The hub's rift spots in its island's record, in the world: the props Epic left in it where the rifts stand
// (CP_Prop_Island_Portal; they destroy themselves in the curated hub, so only the record still has them).
static TArray<FTransform> GetHubRiftSpots(const ULevelSaveRecord* Record, const FTransform& VolumeTransform)
{
    TArray<FTransform> Spots;
#if WITH_SERVER_CODE
    const UScriptStruct* const InstanceStruct = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.ActorInstanceRecord");
    const UScriptStruct* const TemplateStruct = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.ActorTemplateRecord");
    const int32_t InstanceSize = InstanceStruct ? InstanceStruct->GetStructureSize() : 0;
    if (!ULevelSaveRecord::HasActorInstanceRecords() || (InstanceSize != sizeof(FActorInstanceRecord) && InstanceSize != sizeof(FActorInstanceRecordGuid))
        || !TemplateStruct || TemplateStruct->GetStructureSize() != sizeof(FActorTemplateRecord))
    {
        return Spots;
    }
    const TMap<int32_t, FActorTemplateRecord>& Templates = reinterpret_cast<const TMap<int32_t, FActorTemplateRecord>&>(Record->TemplateRecords);
    const auto AddSpot = [&](int32_t TemplateRecordID, const FTransform& RelativeTransform)
    {
        const FActorTemplateRecord* const Template = Templates.Find(TemplateRecordID);
        if (Template && Template->ActorClassPath.ToString().EndsWith(TEXT("CP_Prop_Island_Portal_C")))
        {
            Spots.Add(RelativeTransform * VolumeTransform);
        }
    };
    if (InstanceSize == sizeof(FActorInstanceRecordGuid))
    {
        for (const TPair<FGuid, FActorInstanceRecordGuid>& Pair : reinterpret_cast<const TMap<FGuid, FActorInstanceRecordGuid>&>(Record->ActorInstanceRecords))
        {
            AddSpot(Pair.Value.TemplateRecordID, Pair.Value.RelativeTransform);
        }
    }
    else
    {
        for (const TPair<FName, FActorInstanceRecord>& Pair : reinterpret_cast<const TMap<FName, FActorInstanceRecord>&>(Record->ActorInstanceRecords))
        {
            AddSpot(Pair.Value.TemplateRecordID, Pair.Value.RelativeTransform);
        }
    }
#endif
    return Spots;
}

// Core's: puts the featured rifts where the build's own hub island has their spots (#1255). From 14.60 on
// CP_Island_GroupMaster has them in a slanted row past the bridge's end (15.20: 512 further), most likely for a
// hub island Epic served; the build's own hub, which loads here instead, is still 14.50's, where the same rifts stood on
// the spots: 01, 02, 05, 03 and 04 along the bridge, 06 on the slope. Epic has no such step. Rifts that already stand on
// a spot stay (all of them on 14.40 and 14.50), and nothing moves where no player's rift stands on one (the spots aren't
// this hub's).
static void PlaceFeaturedRiftsOnHub(UFortLevelSaveComponent* Component, const ULevelSaveRecord* Record)
{
#if WITH_SERVER_CODE
    AActor* const Volume = Component->GetOwner();
    AFortCreativePortalManager* const Manager = Volume ? AFortCreativePortalManager::Get(Volume) : nullptr;
    TArray<FTransform> Spots = Manager ? GetHubRiftSpots(Record, Volume->GetTransform()) : TArray<FTransform>();
    if (Spots.Num() == 0)
    {
        return;
    }
    struct FFeaturedRift
    {
        AFortAthenaCreativePortal* Portal;
        int32_t Number;
        bool bHasPlot;
    };
    TArray<FFeaturedRift> Rifts;
    bool bPlayersFit = false;
    const TArray<AFortAthenaCreativePortal*>& All = Manager->AllPortals;
    for (AFortAthenaCreativePortal* Portal : All)
    {
        AFortVolume* const Island = Portal && !Portal->bReturnToCreativeHub ? static_cast<AFortVolume*>(Portal->LinkedVolume) : nullptr;
        UFortLevelSaveComponent* const Space = Island ? UFortLevelSaveComponent::GetForVolume(reinterpret_cast<AActor*>(Island)) : nullptr;
        if (!Space)
        {
            continue;
        }
        const bool bFeatured = Space->IsFeaturedIslandSpace();
        bool bOnSpot = false;
        const FVector Location = Portal->GetTransform().Translation;
        for (int32_t Index = Spots.Num() - 1; Index >= 0; --Index)
        {
            if (FVector::DistSquared(Spots[Index].Translation, Location) < 100.0f * 100.0f)
            {
                bOnSpot = true;
                bPlayersFit |= !bFeatured;
                Spots.RemoveAt(Index);
            }
        }
        if (bFeatured && !bOnSpot)
        {
            Rifts.Add(FFeaturedRift{ Portal, static_cast<int32_t>(Space->LinkCodeNumberToAutoLoad), static_cast<UObject*>(Space->RestrictedPlotDefinition) != nullptr });
        }
    }
    if (!bPlayersFit || Rifts.Num() == 0 || Spots.Num() == 0)
    {
        return;
    }
    Algo::Sort(Rifts, [](const FFeaturedRift& A, const FFeaturedRift& B) { return A.Number < B.Number; });
    const auto TakeNearest = [&Spots](const FVector& Location)
    {
        int32_t Nearest = 0;
        for (int32_t Index = 1; Index < Spots.Num(); ++Index)
        {
            if (FVector::DistSquared(Spots[Index].Translation, Location) < FVector::DistSquared(Spots[Nearest].Translation, Location))
            {
                Nearest = Index;
            }
        }
        const FTransform Spot = Spots[Nearest];
        Spots.RemoveAt(Nearest);
        return Spot;
    };
    // The bridge's row: the free spots level with the nearest one that face the same way, left to right for a player
    // who faces them.
    TArray<FTransform> Row;
    Row.Add(TakeNearest(Rifts[0].Portal->GetTransform().Translation));
    const FVector Forward = Row[0].Rotation.RotateVector(FVector(1.0f, 0.0f, 0.0f));
    const FVector Right = Row[0].Rotation.RotateVector(FVector(0.0f, 1.0f, 0.0f));
    for (int32_t Index = Spots.Num() - 1; Index >= 0; --Index)
    {
        const FVector Offset = Spots[Index].Translation - Row[0].Translation;
        if (FMath::Abs(Offset | Forward) < 100.0f && FMath::Abs(Offset.Z) < 100.0f && (Spots[Index].Rotation.RotateVector(FVector(1.0f, 0.0f, 0.0f)) | Forward) > 0.99f)
        {
            Row.Add(Spots[Index]);
            Spots.RemoveAt(Index);
        }
    }
    Algo::Sort(Row, [&Right](const FTransform& A, const FTransform& B) { return (A.Translation | Right) > (B.Translation | Right); });
    // As in 14.50's level: the first rift without a plot in the row's middle, the ones with a plot on the row's other
    // spots by their numbers, any rift left on the spot nearest to the row.
    const int32_t MiddleIndex = Row.Num() / 2;
    const FVector Middle = Row[MiddleIndex].Translation;
    TArray<FFeaturedRift> Order;
    TArray<FFeaturedRift> Others;
    for (const FFeaturedRift& Rift : Rifts)
    {
        (Rift.bHasPlot ? Order : Others).Add(Rift);
    }
    if (Others.Num() > 0 && Order.Num() >= MiddleIndex)
    {
        Order.Insert(Others[0], MiddleIndex);
        Others.RemoveAt(0);
    }
    for (const FFeaturedRift& Rift : Others)
    {
        Order.Add(Rift);
    }
    for (int32_t Index = 0; Index < Order.Num(); ++Index)
    {
        if (Index >= Row.Num() && Spots.Num() == 0)
        {
            break;
        }
        const FTransform Spot = Index < Row.Num() ? Row[Index] : TakeNearest(Middle);
        AFortAthenaCreativePortal* const Portal = Order[Index].Portal;
        const FVector From = Portal->GetTransform().Translation;
        const bool bMoved = Portal->SetActorLocationAndRotation(Spot.Translation, Spot.Rotation.Rotator(), false, true);
        UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: the featured rift %s (index %d) %s its spot on the build's own hub, from (%.0f %.0f %.0f) to (%.0f %.0f %.0f)"),
            *Portal->GetName(), Order[Index].Number, bMoved ? L"moves to" : L"can't move to", From.X, From.Y, From.Z, Spot.Translation.X, Spot.Translation.Y, Spot.Translation.Z);
    }
#endif
}

// ResetLevelRecord, the record's NotifyFinishedRead(true), then BeginRestrictedPlotLoad's last steps: the queue's
// ApplySaveToWorldAsync(false) with OnPlotLoadComplete as completion. No save timer: the space has no owner.
static void LoadRestrictedPlotFromDefault(UFortLevelSaveComponent* Component)
{
#if WITH_SERVER_CODE
    AFortVolume* const Volume = Component->GetVolume();
    UAsyncTaskQueue* const Queue = Volume && UAsyncTaskQueue::IsAvailable() ? Volume->GetTaskQueue() : nullptr;
    if (!Queue || Component->bIsLoaded)
    {
        return;
    }
    // An island put into the space meanwhile keeps it.
    const FWeakObjectPtr WeakComponent(Component);
    const FWeakObjectPtr WeakPlot(reinterpret_cast<UObject*>(static_cast<UFortCreativeRealEstatePlotItem*>(Component->LoadedPlot)));
    if (WaitForPlaysetRecord(Component, [WeakComponent, WeakPlot]()
    {
        UFortLevelSaveComponent* const This = static_cast<UFortLevelSaveComponent*>(WeakComponent.Get());
        if (This && reinterpret_cast<UObject*>(static_cast<UFortCreativeRealEstatePlotItem*>(This->LoadedPlot)) == WeakPlot.Get())
        {
            LoadRestrictedPlotFromDefault(This);
        }
    }))
    {
        return;
    }
    const FString VolumeName = reinterpret_cast<AActor*>(Volume)->GetName();
    Component->ResetLevelRecord();
    ULevelSaveRecord* const Record = Component->LevelRecord;
    if (!Record)
    {
        UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Creative: %s's playset gave no record, so it keeps only its level"), *VolumeName);
        return;
    }
    Record->NotifyFinishedRead(true);
    if (Component->bCuratedHub)
    {
        PlaceFeaturedRiftsOnHub(Component, Record);
    }
    Queue->Add(Component, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(Component, &ULevelSaveBaseComponent::ApplySaveToWorldAsync, false));
    Queue->Start(UAsyncTaskQueue::FOnQueueComplete::CreateUObject(Component, &UFortLevelSaveComponent::OnPlotLoadComplete));
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: %s has no title file for its plot, so it loads its playset's own record (%s)"), *VolumeName, *Record->GetName());
#endif
}

static void FinishPlotLoad(UFortLevelSaveComponent* Component, bool bSucceeded, const FString& ErrorCode)
{
#if WITH_SERVER_CODE
    // The game's own end of a load: CloudLoadFinished(Result) broadcasts OnFinishedLoadingCloudFiles (the queue's step
    // ends) and, the queue empty, finishes it (bIsLoaded, the volume Ready, the rift told). The island is then saved on
    // the component's timer, by the game's own SaveOutLevelRecord (0xF5B8F0: the DSS upload).
    UFortCreativeRealEstatePlotItem* const Plot = Component->LoadedPlot;
    // Named first: CloudLoadFinished empties the link of a load that failed.
    const FString Island = DescribeLoadedIsland(Component);
    FAsyncTaskResultStorage Result(bSucceeded, ErrorCode);
    Reflection::FParams Params(UFortLevelSaveComponent::FindStaticFunction_CloudLoadFinished(), true);
    if (Result.IsValid() && Params.CopyStruct(L"Result", &Result.Get()))
    {
        Params.Call(Component);
    }
    // A published island isn't saved.
    if (bSucceeded && Plot)
    {
        if (const int32_t* const Number = PlotLoadNumbers.Find(Component))
        {
            SucceededPlotLoads.Add(Component, *Number);
        }
        Component->StartPeriodicSaveTimer();
        // 7.10's island menu offers Restore by the checkpoint's date (PongooDev/CoreV2#488).
        RefreshCheckpointDate(Component);
    }
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: %s's island %s %s"), *Component->AccountIdOfOwner.ToString(), *Island,
        bSucceeded ? (Component->bIsLoaded && !Plot ? L"is loaded" : Component->bIsLoaded ? L"is loaded; it saves to the DSS on the volume's timer and as the volume goes read-only for a game"
            : L"is read, but the volume's queue has steps left, so the load isn't finished") : *(FString(L"didn't load: ") + ErrorCode));
#endif
}

#if WITH_SERVER_CODE
// The island's save with its checkin, and whether its request went out: the cloud save says so for a refused one too
// (it returns bIsAutoSaving, which the refusal clears a tick later). The sidecar refuses a checkin while the file's
// periodic upload has no answer ("DssCheckin failed: file %s/%s has an operation pending already", 13.00 0x14B3CF0): the
// edits since that upload were lost, and the file stayed checked out. The volume is cleared right after this, so the
// checkin can't wait for the answer; it goes out now, with bOperationPending off for the call. The upload is older: the
// DSS takes it first, or refuses it once the file is checked in.
static bool SendLastSave(UFortLevelSaveComponent* Component, uint32_t Operation, const FString& FileName)
{
    const USidecarSys* const Sidecar = GetSidecarFor(Component);
    const bool bUploading = Sidecar && IsCloudSavePending(Sidecar, FileName);
    if (bUploading)
    {
        if (!BindCloudFilesWritten())
        {
            UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Creative: %s's last upload has no answer yet, so the build refuses its checkin; what was built since is lost"), *FileName);
            return false;
        }
        Sidecar->FindFileInfo(FString(CreativeAppName), FileName)->bOperationPending = false;
    }
    const bool bCalled = Component->SaveToCloudStorage(Operation);
    // Looked up again: the save's meta may have moved the map.
    FSidecarFileInfo* const Info = Sidecar ? Sidecar->FindFileInfo(FString(CreativeAppName), FileName) : nullptr;
    const bool bSent = bCalled && (!Info || Info->bOperationPending);
    if (bCalled && !bSent)
    {
        UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Creative: the build refused %s's checkin (checked out %s)"), *FileName, Info->bIsCheckedOut ? L"yes" : L"no");
    }
    if (bUploading && bSent)
    {
        SavesOverUpload.Add({ FWeakObjectPtr(Component), FileName });
        UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: %s's last upload has no answer yet; its checkin goes out behind it"), *FileName);
    }
    else if (bUploading && Info)
    {
        Info->bOperationPending = true;
    }
    return bSent;
}
#endif

// The loaded island's last save, with its checkin (the game's own cloud save, as the component's EndPlay calls it).
static void CheckInLoadedPlot(UFortLevelSaveComponent* Component)
{
#if WITH_SERVER_CODE
    UFortCreativeRealEstatePlotItem* Plot = Component->LoadedPlot;
    if (!Plot)
    {
        return;
    }
    const FUniqueNetIdRepl& Owner = Component->AccountIdOfOwner;
    const FString File = Component->GetCloudSaveFileName();
    Component->StopPeriodicSaveTimer();
    // The last save, with the checkin: the game's own cloud save as its EndPlay calls it (7.00 0xF41600, bCheckin true;
    // 8.20 0x11D4F40: CheckIn alone while the volume is in a game, else SaveAndCheckIn; from 11.21 always SaveAndCheckIn).
    AFortVolume* Volume = Component->GetVolume();
    const uint32_t Operation = Natives::UFortLevelSaveComponent_CloudSaveKnowsCheckIn && Volume && Volume->VolumeState == EVolumeState::ReadOnly ? Natives::ESaveOperation::CheckIn : Natives::ESaveOperation::SaveAndCheckIn;
    // Only a whole island goes over its file: not one whose load failed, had no answer, or still clears and reads. The
    // writer writes the record as it is (13.00 0x24DAFC0), so one that is read but still spawning is whole.
    // Nor over a checkpoint that is just being copied back.
    const bool bWhole = IsPlotRecordWhole(Component) && !IsRestoringFile(File);
    const bool bSent = bWhole && SendLastSave(Component, Operation, File);
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: %s's island %s unloads%s"), *Owner.ToString(), *File,
        !bWhole ? L" before it loaded or while it is restored: nothing to save" : !bSent ? L" unsaved (see the line above)"
        : Operation == Natives::ESaveOperation::CheckIn ? L": its checkin is sent, unsaved (its volume is in a game)" : L": its save and checkin are sent");
#endif
}

bool UFortLevelSaveComponent::SaveToCloudStorage(uint32_t Operation)
{
#if WITH_SERVER_CODE
    if (!Natives::UFortLevelSaveComponent_CloudSave)
    {
        UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Creative: %s isn't saved, its last save stays: the build's cloud save wasn't found"), *GetCloudSaveFileName());
        return false;
    }
    if (Natives::UFortLevelSaveComponent_CloudSaveTakesData)
    {
        TArray<uint8_t> Data;
        FString Problem;
        if (!Natives::ULevelSaveBaseComponent_SaveLevelRecordToBuffer)
        {
            Problem = L"the record's writer wasn't found";
        }
        else if (!Natives::ULevelSaveBaseComponent_SaveLevelRecordToBuffer(this, Data))
        {
            Problem = L"the game has no valid record to write";
        }
        else if (Operation != Natives::ESaveOperation::CheckIn)
        {
            // The check a downloaded island has to pass: what couldn't be loaded again mustn't replace the last save. CheckIn
            // uploads nothing (10.40 0x162C00E: a branch of its own, "Unlocking level record").
            Problem = Data.Num() == 0 ? FString(L"the written record is empty") : DescribeLevelRecordHeaderProblem(Data, 0);
        }
        if (!Problem.IsEmpty())
        {
            UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Creative: %s isn't saved, its last save stays: %s (%d bytes)"), *GetCloudSaveFileName(), *Problem, Data.Num());
            return false;
        }
        // It returns bIsSaving: false when it refused or couldn't start.
        const bool bStarted = reinterpret_cast<bool (*)(UObject*, TArray<uint8_t>*, uint32_t)>(Natives::UFortLevelSaveComponent_CloudSave)(this, &Data, Operation);
        if (!bStarted)
        {
            UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Creative: %s isn't saved, its last save stays: the game's cloud save didn't start (%d bytes, operation %u)"), *GetCloudSaveFileName(), Data.Num(), Operation);
        }
        return bStarted;
    }
    if (Natives::UFortLevelSaveComponent_CloudSaveTakesOperation)
    {
        reinterpret_cast<bool (*)(UObject*, uint32_t)>(Natives::UFortLevelSaveComponent_CloudSave)(this, Operation);
        return true;
    }
    const bool bCheckin = Operation != Natives::ESaveOperation::Save;
    if (Natives::UFortLevelSaveComponent_CloudSaveTakesCheckinOnly)
    {
        // 7.10/7.20: the plot and its owner are the component's own (LoadedPlot, AccountIdOfOwner).
        reinterpret_cast<bool (*)(UObject*, bool)>(Natives::UFortLevelSaveComponent_CloudSave)(this, bCheckin);
        return true;
    }
    const FUniqueNetIdRepl& Owner = AccountIdOfOwner;
    Natives::UFortLevelSaveComponent_CloudSave(this, LoadedPlot, Owner, bCheckin);
    return true;
#else
    return false;
#endif
}

void UFortLevelSaveComponent::ReloadPlot()
{
#if WITH_SERVER_CODE
    UFortCreativeRealEstatePlotItem* Plot = LoadedPlot;
    if (!Plot || !GetVolume())
    {
        return;
    }
    // The island as last saved: the same plot loaded again (the volume cleared, the file read again). The owner stays in
    // AccountIdOfOwner, which the load copies onto itself.
    const FUniqueNetIdRepl& Owner = AccountIdOfOwner;
    LoadPlotForUser(Owner, Plot, true);
#endif
}

void UFortLevelSaveComponent::UnloadPlotForUser()
{
#if WITH_SERVER_CODE
    UFortCreativeRealEstatePlotItem* Plot = LoadedPlot;
    AFortVolume* Volume = GetVolume();
    if (!Volume)
    {
        return;
    }
    if (Plot)
    {
        CheckInLoadedPlot(this);
        // The volume back to its template for the next player: the game's own reset, on the volume's queue.
        if (AFortVolumeManager* Manager = AFortVolumeManager::Get(Volume))
        {
            Manager->ResetVolumeAndLevelRecord(Volume);
        }
        LoadedPlot = nullptr;
        LoadedPlotInstanceId = FString();
        UpdateLoadedLinkDataFromPlot();
        bIsLoaded = false;
        reinterpret_cast<AActor*>(Volume)->ForceNetUpdate();
    }
    else
    {
        // The island of a code the player entered may still be loading. Its steps stop here (IsCurrentPlotLoad): the link's
        // answer would mark the rift, nobody's by then, as a published one, which no player is given any more.
        StartPlotLoad(this, false);
        UndoUserIslandLoading(this);
    }
    // The unload's end, as the game's own has it: UnloadPlot (11.21 CL-10481509 0x1855020, intact; its one caller left
    // is OnDestroyCreativePlotComplete) queues the save, the volume's and the record's clear and the playset's unload,
    // with or without a plot, and its completion (0x184B240) broadcasts OnPlotUnloaded with the queue's result. From
    // 7.40 that is the only thing that clears the rift's owner (AFortAthenaCreativePortal::OnUnloadPlotComplete,
    // 0x1347C50), and Core's unload never broadcast it, so a rift a player gave back stayed theirs. The game's completion
    // also clears AccountIdOfOwner; Core leaves it, the save started above still runs.
    if (HasOnPlotUnloaded())
    {
        BroadcastResult(OnPlotUnloaded, true, FString());
    }
#endif
}

void UFortPlaysetItemDefinition::LoadPlaysetProps() const
{
    const TArray<TAssetPtr<UObject>>& Props = AssociatedPlaysetProps;
    for (int32_t Index = 0; Index < Props.Num(); ++Index)
    {
        SoftElementAt(Props, Index).LoadSynchronous();
    }
}

// 13.00 (CL-13649278) and 13.20 (CL-13777676) have no server assets pak, and the client's cook strips every playset's
// record: LevelSaveRecord, PlaysetPropLevelSaveRecordCollection and the props' ActorSaveRecord are null, so prefabs and
// galleries spawned empty. This stands in for Epic's cooked record. It isn't Epic's way (the editor saved the record
// into the playset): the level the prefab was made from is still in the paks (PID_019_PG_Farmstead_S_Shack_a:
// PG_Farmstead_S_Shack_a.umap; the hub's: Hub_S11_01_Meshing.umap), so its actors go through the build's own
// ULevelSaveRecord::AddActorToSave. 12.61's records have the same places as those levels (157 of 201 compared are
// identical).
// The game asks the playset for a record as the volume gets its level save component (AFortVolumeManager 13.00 0x20884A0)
// and as an island's record is reset (0x24DAEF0), both intact, so the record is made earlier, by what Core restores: as
// the prefab's item is equipped (AFortPlayerController::ServerExecuteInventoryItem), as the phone takes it
// (AFortCreativeMoveTool::ServerAddItemToMoveTool), and in UFortLevelSaveComponent::ResetLevelRecord.

// A playset's or level's name to compare: "PID_019_PG_X" and "PG_X" are "pg_x".
static FString PlaysetLevelKey(const FString& Name)
{
    FString Key = Name.ToLower();
    if (Key.Left(4) == L"pid_")
    {
        Key = Key.Mid(4);
        int32_t Digits = 0;
        while (Digits < Key.Len() && FChar::IsDigit(Key[Digits]))
        {
            ++Digits;
        }
        if (Digits > 0 && Digits < Key.Len() && Key[Digits] == L'_')
        {
            Key = Key.Mid(Digits + 1);
        }
    }
    return Key;
}

// How many letters differ (Levenshtein): some playsets spell their level differently (LuckyLanding_M_Commerical_a).
static int32_t NameDistance(const FString& A, const FString& B)
{
    TArray<int32_t> Row;
    for (int32_t Column = 0; Column <= B.Len(); ++Column)
    {
        Row.Add(Column);
    }
    for (int32_t Line = 1; Line <= A.Len(); ++Line)
    {
        int32_t Diagonal = Row[0];
        Row[0] = Line;
        for (int32_t Column = 1; Column <= B.Len(); ++Column)
        {
            const int32_t Above = Row[Column];
            Row[Column] = FMath::Min(FMath::Min(Above, Row[Column - 1]) + 1, Diagonal + (A[Line - 1] != B[Column - 1] ? 1 : 0));
            Diagonal = Above;
        }
    }
    return Row[B.Len()];
}

// How many of Words' words (split at '_') Name has, each counted once.
static int32_t NumSharedWords(const FString& Words, const FString& Name)
{
    const FString Whole = FString(L"_") + Name + L"_";
    TArray<FString> Counted;
    int32_t Begin = 0;
    for (int32_t Index = 0; Index <= Words.Len(); ++Index)
    {
        if (Index < Words.Len() && Words[Index] != L'_')
        {
            continue;
        }
        const FString Word = FString(L"_") + Words.Mid(Begin, Index - Begin) + L"_";
        Begin = Index + 1;
        if (Word.Len() > 2 && !Counted.Contains(Word) && Whole.Contains(Word))
        {
            Counted.Add(Word);
        }
    }
    return Counted.Num();
}

struct FPlaysetLevel
{
    FString Key;
    FString ObjectPath;
    // Its name's distinctive words, for a prefab ([0]) and for an island ([1]).
    TArray<FString> Words[2];
};

// The words many levels have in their name ("props", "gallery"), found as the levels are listed.
static TSet<FName> CommonLevelWords;

// The words that tell a level from the others: no size letters or variants, none that many levels have; for an island neither
// its size nor what every island is called.
static TArray<FString> DistinctiveWords(const FString& Key, bool bIsland)
{
    TArray<FString> Words;
    int32_t Begin = 0;
    for (int32_t Index = 0; Index <= Key.Len(); ++Index)
    {
        if (Index < Key.Len() && Key[Index] != L'_')
        {
            continue;
        }
        const FString Word = Key.Mid(Begin, Index - Begin);
        Begin = Index + 1;
        if (Word.Len() > 2 && !CommonLevelWords.Contains(FName(*Word)) && !(bIsland && (FChar::IsDigit(Word[0]) || Word == L"island" || Word == L"playset" || Word == L"composed")))
        {
            Words.Add(Word);
        }
    }
    return Words;
}

// Whether two names have a distinctive word in common, or four letters in a row of them (WVillage and Winter_Village,
// JungleTemple and Jungle_Temple, Factories and Factory).
static bool SharesDistinctiveName(const TArray<FString>& A, const TArray<FString>& B)
{
    FString WholeA;
    FString WholeB;
    for (const FString& Word : A)
    {
        if (B.Contains(Word))
        {
            return true;
        }
        WholeA += Word;
    }
    for (const FString& Word : B)
    {
        WholeB += Word;
    }
    constexpr int32_t NumLetters = 4;
    for (int32_t Index = 0; Index + NumLetters <= WholeA.Len(); ++Index)
    {
        if (WholeB.Contains(WholeA.Mid(Index, NumLetters)))
        {
            return true;
        }
    }
    return false;
}

// The folders Epic made playsets in. Fixed: nothing left in a playset names its level. Devices: CP_Device_Radio alone is
// beside its Blueprint.
static const wchar_t* const PlaysetLevelFolders[] = { L"/Game/Playgrounds/Maps", L"/Game/Creative/Maps", L"/Game/Creative/Devices" };

static void AddPlaysetLevel(TArray<FPlaysetLevel>& Levels, const FString& Name, const FString& ObjectPath)
{
    FPlaysetLevel& Level = Levels[Levels.Emplace()];
    Level.Key = PlaysetLevelKey(Name);
    Level.ObjectPath = ObjectPath;
}

// Where the paks' indexes can't be listed: the asset registry, which only knows what was scanned in a cooked game. The scan
// opens every package in the folders, 7 to over 30 s of the game thread on 13.30, so the hang detector (30 s) waits for it.
static void ScanPlaysetLevels(TArray<FPlaysetLevel>& Levels)
{
    UClass* const HelpersClass = FindObject<UClass>(nullptr, L"/Script/AssetRegistry.AssetRegistryHelpers");
    Reflection::FParams RegistryParams(HelpersClass ? HelpersClass->FindFunctionByName(FName(L"GetAssetRegistry", FNAME_Find)) : nullptr, true);
    UObject* const Registry = HelpersClass && RegistryParams.Call(HelpersClass->GetDefaultObject()) ? RegistryParams.Take<FScriptInterface>(L"ReturnValue").GetObject() : nullptr;
    UFunction* const ScanPathsSynchronous = Registry ? FindObject<UFunction>(nullptr, L"/Script/AssetRegistry.AssetRegistry:ScanPathsSynchronous") : nullptr;
    UFunction* const GetAssetsByPath = Registry ? FindObject<UFunction>(nullptr, L"/Script/AssetRegistry.AssetRegistry:GetAssetsByPath") : nullptr;
    if (!ScanPathsSynchronous || !GetAssetsByPath)
    {
        UE_LOG(LogFortLevelSaveComponent, Warning, TEXT("Creative: no asset registry to find the prefabs' levels with, so prefabs without a record stay empty"));
        return;
    }
    const FSlowHeartBeatScope SuspendHeartBeat;
    TArray<FString> Paths;
    for (const wchar_t* const Folder : PlaysetLevelFolders)
    {
        Paths.Add(FString(Folder));
    }
    Reflection::FParams ScanParams(ScanPathsSynchronous, true);
    ScanParams.Set(L"InPaths", Paths);
    ScanParams.Call(Registry);
    for (const wchar_t* const Folder : PlaysetLevelFolders)
    {
        Reflection::FParams Params(GetAssetsByPath, true);
        Params.Set(L"PackagePath", FName(Folder));
        Params.Set(L"bRecursive", true);
        Params.Set(L"bIncludeOnlyOnDiskAssets", true);
        const TArray<FAssetData>* const Assets = Params.Call(Registry) ? static_cast<const TArray<FAssetData>*>(Params.GetAddress(L"OutAssetData")) : nullptr;
        for (int32_t Index = 0; Assets && Index < Assets->Num(); ++Index)
        {
            const FAssetData& Asset = (*Assets)[Index];
            if (static_cast<FName>(Asset.AssetClass) == FName(L"World"))
            {
                AddPlaysetLevel(Levels, static_cast<FName>(Asset.AssetName).ToString(), Asset.ObjectPath.ToString());
            }
        }
    }
}

// The levels in those folders, listed once, by the paks' indexes: 762 on 13.00 and 528 on 13.30, the ones the scan finds.
static const TArray<FPlaysetLevel>& GetPlaysetLevels()
{
    static TArray<FPlaysetLevel> Levels;
    static bool bListed = false;
    if (bListed)
    {
        return Levels;
    }
    bListed = true;
    const double Started = FPlatformTime::Seconds();
    FPakPlatformFile* const PakFile = Finder::ResolvePakPlatformFileMount()
        ? reinterpret_cast<FPakPlatformFile*>(FPlatformFileManager::Get().FindPlatformFile(FPakPlatformFile::GetTypeName())) : nullptr;
    // /Game/ is the project's content folder, as FPackageName maps it.
    const FString ContentDir = L"../../../FortniteGame/Content/";
    TArray<FString> Files;
    for (const wchar_t* const Folder : PlaysetLevelFolders)
    {
        if (!PakFile || !PakFile->FindFilesRecursively(Files, *(ContentDir + FString(Folder).Mid(6)), L".umap"))
        {
            break;
        }
    }
    // In one order whatever the paks', which decides between two levels as near.
    Algo::Sort(Files, [](const FString& A, const FString& B) { return _wcsicmp(*A, *B) < 0; });
    for (const FString& File : Files)
    {
        if (File.StartsWith(*ContentDir, ESearchCase::IgnoreCase))
        {
            const FString Package = File.Mid(ContentDir.Len(), File.Len() - ContentDir.Len() - 5);
            const FString Name = Package.Mid(Package.Find(L"/", ESearchCase::CaseSensitive, ESearchDir::FromEnd) + 1);
            AddPlaysetLevel(Levels, Name, L"/Game/" + Package + L"." + Name);
        }
    }
    const bool bFromPaks = Levels.Num() > 0;
    // 15.20: prefabs in GameFeatures plugins (CRG_LazyLinks, CRP_LazyLinks). The Lazy Links gallery's only level is there, as
    // /CRG_LazyLinks/SetupAssets/CP_LazyLinks_Gallery_aa.
    const FString PluginDir = L"../../../FortniteGame/Plugins/GameFeatures/Creative/";
    TArray<FString> PluginFiles;
    if (bFromPaks && PakFile->FindFilesRecursively(PluginFiles, *PluginDir, L".umap"))
    {
        Algo::Sort(PluginFiles, [](const FString& A, const FString& B) { return _wcsicmp(*A, *B) < 0; });
        for (const FString& File : PluginFiles)
        {
            const FString Relative = File.StartsWith(*PluginDir, ESearchCase::IgnoreCase) ? File.Mid(PluginDir.Len(), File.Len() - PluginDir.Len() - 5) : FString();
            const int32_t Content = Relative.Find(L"/Content/", ESearchCase::IgnoreCase);
            if (Content > 0)
            {
                const FString Name = Relative.Mid(Relative.Find(L"/", ESearchCase::CaseSensitive, ESearchDir::FromEnd) + 1);
                AddPlaysetLevel(Levels, Name, L"/" + Relative.Left(Content) + L"/" + Relative.Mid(Content + 9) + L"." + Name);
            }
        }
    }
    if (!bFromPaks)
    {
        ScanPlaysetLevels(Levels);
    }
    TMap<FName, int32_t> NumLevelsOfWord;
    for (const FPlaysetLevel& Level : Levels)
    {
        TSet<FName> Words;
        for (const FString& Word : DistinctiveWords(Level.Key, false))
        {
            Words.Add(FName(*Word));
        }
        for (const FName& Word : Words)
        {
            // In a tenth of the levels: "props" and "gallery" are in a fifth, the next one ("obstacle") in a fifteenth.
            if (++NumLevelsOfWord.FindOrAdd(Word) * 10 >= Levels.Num())
            {
                CommonLevelWords.Add(Word);
            }
        }
    }
    for (FPlaysetLevel& Level : Levels)
    {
        Level.Words[0] = DistinctiveWords(Level.Key, false);
        Level.Words[1] = DistinctiveWords(Level.Key, true);
    }
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: %d level(s) to make prefabs' records from, listed %s in %.0f ms of the game thread"), Levels.Num(),
        bFromPaks ? TEXT("from the paks' indexes") : TEXT("by the asset registry's scan"), (FPlatformTime::Seconds() - Started) * 1000.0);
    return Levels;
}

// The playsets no level fits: asked for on every throw, they aren't searched for again.
static TSet<FName> UnmatchedPlaysets;

// Whether a playset is a gallery ("CP_HeroVillain_Lair_Gallery_a", "PG_Obstacle_L_Course_A_G", "PG_RetailRow_L_Noms_GP"):
// pieces to pick from, which needn't stand together.
static bool IsGalleryKey(const FString& Key)
{
    return Key.Contains(L"gallery") || Key.Contains(L"_g_") || Key.EndsWith(L"_g") || Key.EndsWith(L"_gp");
}

// Pieces of a level that has more of them than a playset wants.
struct FPlaysetPieces
{
    TArray<AActor*> Actors;
    // The box their places take, and how far from its middle they are (the squares' sum).
    FVector Min;
    FVector Max;
    float Spread = 0.0f;

    // Whether each stands within a tile and a half of the next.
    bool AreJoined() const;
};

static FVector GetPieceLocation(const AActor* Actor)
{
    return Actor->GetRootComponent()->RelativeLocation;
}

static void GetPlacesBox(const TArray<AActor*>& Actors, FVector& OutMin, FVector& OutMax)
{
    OutMin = OutMax = GetPieceLocation(Actors[0]);
    for (const AActor* const Actor : Actors)
    {
        const FVector Location = GetPieceLocation(Actor);
        OutMin = FVector(FMath::Min(OutMin.X, Location.X), FMath::Min(OutMin.Y, Location.Y), FMath::Min(OutMin.Z, Location.Z));
        OutMax = FVector(FMath::Max(OutMax.X, Location.X), FMath::Max(OutMax.Y, Location.Y), FMath::Max(OutMax.Z, Location.Z));
    }
}

bool FPlaysetPieces::AreJoined() const
{
    constexpr float MaxGap = 768.0f;
    TArray<AActor*> Left = Actors;
    TArray<AActor*> Reached;
    Reached.Add(Left[0]);
    Left.RemoveAt(0);
    for (int32_t Index = 0; Index < Reached.Num(); ++Index)
    {
        for (int32_t Other = Left.Num() - 1; Other >= 0; --Other)
        {
            if (FVector::DistSquared(GetPieceLocation(Reached[Index]), GetPieceLocation(Left[Other])) <= MaxGap * MaxGap)
            {
                Reached.Add(Left[Other]);
                Left.RemoveAt(Other);
            }
        }
    }
    return Left.Num() == 0;
}

// The tightest pieces with as many of each class as wanted: around every actor of the rarest class the nearest of each, and
// again around the middle of those.
static FPlaysetPieces FindTightestPieces(const ULevel* Level, const TMap<FName, int32_t>& Wanted)
{
    struct FClassActors
    {
        int32_t NumWanted = 0;
        TArray<AActor*> Actors;
    };
    TArray<FClassActors> Classes;
    TMap<FName, int32_t> IndexOfClass;
    for (AActor* const Actor : Level->GetActors())
    {
        const FName ClassName = Actor ? Actor->GetClass()->GetFName() : FName();
        const int32_t NumWanted = Actor && Actor->GetRootComponent() ? Wanted.FindRef(ClassName) : 0;
        if (NumWanted <= 0)
        {
            continue;
        }
        const int32_t* const Known = IndexOfClass.Find(ClassName);
        const int32_t Index = Known ? *Known : Classes.Emplace();
        if (!Known)
        {
            IndexOfClass.Add(ClassName, Index);
        }
        Classes[Index].NumWanted = NumWanted;
        Classes[Index].Actors.Add(Actor);
    }

    FPlaysetPieces Best;
    int32_t Rarest = 0;
    for (int32_t Index = 1; Index < Classes.Num(); ++Index)
    {
        // The fewest for each one wanted, then the fewest.
        const int32_t This = Classes[Index].Actors.Num() * Classes[Rarest].NumWanted;
        const int32_t Other = Classes[Rarest].Actors.Num() * Classes[Index].NumWanted;
        if (This < Other || (This == Other && Classes[Index].Actors.Num() < Classes[Rarest].Actors.Num()))
        {
            Rarest = Index;
        }
    }
    for (int32_t Seed = 0; Classes.Num() > 0 && Seed < Classes[Rarest].Actors.Num(); ++Seed)
    {
        FVector Middle = GetPieceLocation(Classes[Rarest].Actors[Seed]);
        for (int32_t Pass = 0; Pass < 4; ++Pass)
        {
            FPlaysetPieces Pieces;
            for (const FClassActors& Class : Classes)
            {
                TArray<AActor*> Left = Class.Actors;
                for (int32_t Count = 0; Count < Class.NumWanted && Left.Num() > 0; ++Count)
                {
                    int32_t Nearest = 0;
                    for (int32_t Index = 1; Index < Left.Num(); ++Index)
                    {
                        if (FVector::DistSquared(GetPieceLocation(Left[Index]), Middle) < FVector::DistSquared(GetPieceLocation(Left[Nearest]), Middle))
                        {
                            Nearest = Index;
                        }
                    }
                    Pieces.Actors.Add(Left[Nearest]);
                    Left.RemoveAt(Nearest);
                }
            }
            GetPlacesBox(Pieces.Actors, Pieces.Min, Pieces.Max);
            Middle = (Pieces.Min + Pieces.Max) * 0.5f;
            for (const AActor* const Actor : Pieces.Actors)
            {
                Pieces.Spread += FVector::DistSquared(GetPieceLocation(Actor), Middle);
            }
            if (Best.Actors.Num() == 0 || Pieces.Spread < Best.Spread)
            {
                Best = MoveTemp(Pieces);
            }
        }
    }
    return Best;
}

// The search for the level a playset was made from: the candidates by name (the constructor), each one's contents once it is
// loaded (AddLevel), and the record out of the best (MakeRecord).
class FPlaysetLevelSearch
{
public:
    explicit FPlaysetLevelSearch(UFortPlaysetItemDefinition* InPlayset);
    ~FPlaysetLevelSearch();
    FPlaysetLevelSearch(const FPlaysetLevelSearch&) = delete;
    FPlaysetLevelSearch& operator=(const FPlaysetLevelSearch&) = delete;

    bool IsDone() const { return bDone || Try >= Nearest.Num(); }
    const FString& GetNextPath() const { return GetPlaysetLevels()[Nearest[Try]].ObjectPath; }
    // The next candidate's world, null when it didn't load.
    void AddLevel(UWorld* CandidateWorld);
    bool MakeRecord();
    void LogCost(bool bAsync) const;

    // 15.10: the devices in GameFeatures plugins (Player Spawn Pad, Player Reference) name a level in their plugin, which no
    // other device does, and the spawn pad's was left out of the build. A device's level holds the device alone, as its class
    // makes it (CP_Devices_PlayerReference), so the record is made from the class.
    bool MakeRecordFromClass();

    UFortPlaysetItemDefinition* const Playset;
    // The game thread's part of the search, and when it began.
    double GameThreadSeconds = 0.0;
    const double Started = FPlatformTime::Seconds();

private:
    TMap<FName, int32_t> Wanted;
    int32_t NumWanted = 0;
    bool bIsland = false;
    // The class of a playset that is one actor and no island, none for the others: its record can be made without a level.
    FString DeviceClassPath;
    // One device in a plugin: no level is looked for.
    bool bPluginDevice = false;
    // The candidates (into GetPlaysetLevels), the best first, and how far each is.
    TArray<int32_t> Nearest;
    TArray<int32_t> Distances;
    int32_t Try = 0;
    bool bDone = false;
    // Kept from the garbage collector while the others load.
    ULevel* Source = nullptr;
    FString SourcePath;
    int32_t BestFound = 0;
    int32_t BestOthers = 0;
    // How well the source fits: a level with just what is wanted (2), one with more of it that has the pieces standing
    // together (1), one whose pieces can't be told apart (0), which is placed as a whole.
    int32_t BestRank = 0;
    bool bGallery = false;
    // The source's pieces to take, empty for all.
    FPlaysetPieces Pieces;

    void SetSource(ULevel* Level);
};

FPlaysetLevelSearch::FPlaysetLevelSearch(UFortPlaysetItemDefinition* InPlayset) : Playset(InPlayset)
{
    // An island's volume streams PlaysetToSpawn, which is its ground alone (13.00 Hub_S11_01_P: the landscape and the player
    // starts, none of the playset's 218 actors). What stands on it is the record's, made from a second level beside it
    // (Hub_S11_01_Meshing: all 218, the 17 rift pads right under the hub's rifts). 13.20's paks lack most of those levels.
    const FSoftObjectPtr& GroundLevel = Playset->PlaysetToSpawn;
    const FString GroundPath = GroundLevel.ObjectID.AssetPathName != FName() ? GroundLevel.ObjectID.AssetPathName.ToString() : FString();
    const FScriptMap& Counts = Playset->ActorClassCount;
    const FScriptMapLayout Layout = FScriptMap::GetScriptLayout(sizeof(FSoftObjectPtr), alignof(FSoftObjectPtr), sizeof(int32_t), alignof(int32_t));
    for (int32_t Index = 0; Index < Counts.GetMaxIndex(); ++Index)
    {
        if (Counts.IsValidIndex(Index))
        {
            const uint8_t* const Pair = Counts.GetData(Index, Layout);
            const FString Path = reinterpret_cast<const FSoftObjectPtr*>(Pair)->ObjectID.AssetPathName.ToString();
            const int32_t Count = *reinterpret_cast<const int32_t*>(Pair + Layout.ValueOffset);
            Wanted.FindOrAdd(FName(*Path.Mid(Path.Find(L".", ESearchCase::CaseSensitive, ESearchDir::FromEnd) + 1))) += Count;
            NumWanted += Count;
            DeviceClassPath = Path;
        }
    }
    // Every island's level is in /Game/.
    bIsland = !GroundPath.IsEmpty() && (NumWanted != 1 || GroundPath.StartsWith(L"/Game/", ESearchCase::IgnoreCase));
    if (NumWanted != 1 || bIsland)
    {
        DeviceClassPath = FString();
    }
    bPluginDevice = !DeviceClassPath.IsEmpty() && !GroundPath.IsEmpty();
    if (bPluginDevice)
    {
        return;
    }

    // The levels with the nearest names, the contents decide: nearly every actor there, and the fewest others. An island's
    // level is named after the island or its ground in no fixed way (PID_Playset_105x105_Composed_Kevin's:
    // Kevin_Floating_Island_105x105_Mesh), so there the shared words count first. An island of one actor (the settings
    // machine: FlatGrid) can't be told from the others, so it gets none.
    const FString Key = PlaysetLevelKey(Playset->GetName());
    bGallery = IsGalleryKey(Key);
    const FString GroundKey = PlaysetLevelKey(GroundPath.Mid(GroundPath.Find(L".", ESearchCase::CaseSensitive, ESearchDir::FromEnd) + 1));
    const TArray<FString> Words = DistinctiveWords(Key, bIsland);
    const TArray<FString> GroundWords = DistinctiveWords(GroundKey, true);
    const FString IslandWords = Key + L"_" + GroundKey;
    const TArray<FPlaysetLevel>& Levels = GetPlaysetLevels();
    const int32_t NumTried = !bIsland ? 6 : NumWanted > 1 ? 4 : 0;
    // Each one tried is a level loaded. No playset's level is further from its name on 13.00 or 13.20
    // (Military_S_Gallery_SkyBlue_a: 12); 112 of 13.20's 237 playsets without a level have none this near.
    constexpr int32_t MaxDistance = 12;
    for (int32_t Index = 0; NumWanted > 0 && Index < Levels.Num(); ++Index)
    {
        if (bIsland && Levels[Index].ObjectPath == GroundPath)
        {
            continue;
        }
        const int32_t Distance = bIsland ? NameDistance(GroundKey, Levels[Index].Key) - 1000 * NumSharedWords(IslandWords, Levels[Index].Key)
            : NameDistance(Key, Levels[Index].Key);
        if (!bIsland && Distance > MaxDistance)
        {
            continue;
        }
        // A near name alone says little ("PG_Arctic_Gallery_a", "CP_Ocean_Gallery_a").
        if ((bIsland || Distance != 0) && !SharesDistinctiveName(Words, Levels[Index].Words[bIsland]) && !(bIsland && SharesDistinctiveName(GroundWords, Levels[Index].Words[1])))
        {
            continue;
        }
        int32_t At = Nearest.Num();
        while (At > 0 && Distances[At - 1] > Distance)
        {
            --At;
        }
        if (At < NumTried)
        {
            Nearest.Insert(Index, At);
            Distances.Insert(Distance, At);
            if (Nearest.Num() > NumTried)
            {
                Nearest.RemoveAt(NumTried);
                Distances.RemoveAt(NumTried);
            }
        }
    }
    GameThreadSeconds = FPlatformTime::Seconds() - Started;
}

FPlaysetLevelSearch::~FPlaysetLevelSearch()
{
    SetSource(nullptr);
}

namespace
{
    struct FSourceLevelUse
    {
        int32_t Searches = 0;
        // False for a level somebody else had rooted: it stays as it was.
        bool bRooted = false;
    };
}

// The searches' source levels: small playsets are found inside the same larger level, and the root flag doesn't count, so
// the first search to end must not take it from the others.
static TMap<ULevel*, FSourceLevelUse> SourceLevels;

void FPlaysetLevelSearch::SetSource(ULevel* Level)
{
    if (Level)
    {
        FSourceLevelUse& Use = SourceLevels.FindOrAdd(Level);
        if (++Use.Searches == 1 && !Level->IsRooted())
        {
            Use.bRooted = true;
            Level->AddToRoot();
        }
    }
    if (Source)
    {
        FSourceLevelUse& Use = SourceLevels.FindOrAdd(Source);
        if (--Use.Searches == 0)
        {
            if (Use.bRooted)
            {
                Source->RemoveFromRoot();
            }
            SourceLevels.Remove(Source);
        }
    }
    Source = Level;
}

void FPlaysetLevelSearch::AddLevel(UWorld* CandidateWorld)
{
    const FString& CandidatePath = GetNextPath();
    const int32_t Distance = Distances[Try++];
    ULevel* const Level = CandidateWorld ? static_cast<ULevel*>(CandidateWorld->PersistentLevel) : nullptr;
    if (!Level)
    {
        return;
    }
    TMap<FName, int32_t> Found;
    int32_t NumFound = 0;
    int32_t NumOthers = 0;
    bool bOnlyWanted = true;
    for (AActor* const Actor : Level->GetActors())
    {
        if (!Actor)
        {
            continue;
        }
        const FName ClassName = Actor->GetClass()->GetFName();
        const int32_t NumWantedOfClass = Wanted.FindRef(ClassName);
        if (++Found.FindOrAdd(ClassName) <= NumWantedOfClass)
        {
            ++NumFound;
        }
        else
        {
            ++NumOthers;
            bOnlyWanted &= NumWantedOfClass == 0;
        }
    }
    // A level of the playset's own name may have changed a little since the record was saved.
    // Another island's level may hold all of a small island's classes and much more (the Military island's, the Tropical's).
    const bool bFits = !bIsland && Distance == 0 ? NumFound * 2 >= NumWanted
        : NumFound * 100 >= NumWanted * 95 && (!bIsland || NumOthers <= NumFound);
    if (bFits)
    {
        // A small playset may only be found inside a larger one's level (14.50: PG_Obstacle_S_2_Ramp_A's 10 pieces among the
        // 152 of their classes in PG_Obstacle_L_Course_A).
        FPlaysetPieces Tightest;
        int32_t Rank = 2;
        if (!bIsland && Distance != 0 && !bOnlyWanted)
        {
            Tightest = FindTightestPieces(Level, Wanted);
            Rank = Tightest.Actors.Num() > 0 && (bGallery || Tightest.AreJoined()) ? 1 : 0;
        }
        const bool bNearer = Rank == 1 ? Tightest.Spread < Pieces.Spread : NumOthers < BestOthers;
        if (!Source || Rank > BestRank || (Rank == BestRank && (NumFound > BestFound || (NumFound == BestFound && bNearer))))
        {
            SetSource(Level);
            SourcePath = CandidatePath;
            BestFound = NumFound;
            BestOthers = NumOthers;
            BestRank = Rank;
            Pieces = Rank == 1 ? MoveTemp(Tightest) : FPlaysetPieces();
        }
    }
    // Every actor there and none of them too often (the rest is the level's own: its settings, brush and lights): it is
    // the one, without loading the others.
    const bool bExact = NumFound == NumWanted && bOnlyWanted;
    bDone = (bIsland || Distance == 0 || bExact) && Source == Level;
}

void FPlaysetLevelSearch::LogCost(bool bAsync) const
{
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: the search for %s's level took %.1f ms of the game thread and %.0f ms in all: %d of %d near level(s) loaded %s"), *Playset->GetName(),
        GameThreadSeconds * 1000.0, (FPlatformTime::Seconds() - Started) * 1000.0, Try, Nearest.Num(), bAsync ? TEXT("in the background") : TEXT("at once"));
}

bool FPlaysetLevelSearch::MakeRecordFromClass()
{
    UWorld* const World = GWorld;
    ULevel* const Level = World ? static_cast<ULevel*>(World->PersistentLevel) : nullptr;
    UClass* const DeviceClass = Level ? LoadObject<UClass>(nullptr, *DeviceClassPath, nullptr, LOAD_NoWarn | LOAD_Quiet) : nullptr;
    // Only made, not spawned: the level doesn't list it, so it neither begins play nor reaches a player, and the garbage
    // collector takes it. Its outer gives it the world AddActorToSave's CanBeSavedToCreativeVolume needs.
    AActor* const Device = DeviceClass && DeviceClass->IsChildOf(AActor::StaticClass())
        ? NewObject<AActor>(reinterpret_cast<UObject*>(Level), DeviceClass, FName(), RF_Transient) : nullptr;
    USceneComponent* const Root = Device ? Device->GetRootComponent() : nullptr;
    if (Root && Playset->GetName() == L"PID_019_PC_Device_Radio")
    {
        // No level of 13.00 to 15.00 has the Radio, so nothing in the build tells its size: this is its place in Epic's record
        // (the Xbox build of 15.10). Twice, as in MakeRecord.
        FTransform Place;
        Place.Rotation = FRotator(0.0f, -90.0f, 0.0f).Quaternion();
        Place.Translation = FVector(0.0f, 0.0f, 96.0f);
        Place.Scale3D = FVector(1.5f, 1.5f, 1.5f);
        Root->SetRelativeTransform(Place);
        Root->SetRelativeTransform(Place);
    }
    ULevelSaveRecord* const Record = Device ? NewObject<ULevelSaveRecord>(Playset, ULevelSaveRecord::StaticClass()) : nullptr;
    if (!Record || !Natives::ULevelSaveRecord_AddActorToSave(Record, Device, FVector(0.0f, 0.0f, 0.0f)))
    {
        UnmatchedPlaysets.Add(Playset->GetFName());
        UE_LOG(LogFortLevelSaveComponent, Warning, TEXT("Creative: %s places nothing: its device %s %s"), *Playset->GetName(), *DeviceClassPath,
            !Device ? L"isn't in this build" : L"isn't taken into a record");
        return false;
    }
    // As MakeRecord leaves the playset.
    Playset->LevelSaveRecord = Record;
    Playset->bUsePlaysetProps = false;
    Playset->AddToRoot();
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: %s's record made from its device's class, %s"), *Playset->GetName(), *DeviceClass->GetName());
    return true;
}

bool FPlaysetLevelSearch::MakeRecord()
{
    if (bPluginDevice || (!Source && !DeviceClassPath.IsEmpty()))
    {
        return MakeRecordFromClass();
    }
    UWorld* const World = GWorld;
    if (!Source || !World || (Source->OwningWorld && Source->OwningWorld != Source->GetOuter()))
    {
        if (!Source)
        {
            UnmatchedPlaysets.Add(Playset->GetFName());
        }
        UE_LOG(LogFortLevelSaveComponent, Warning, TEXT("Creative: %s has no record in this build and %s, so it places nothing (%d actors, %d levels known)"), *Playset->GetName(),
            Source ? L"its level is in use" : L"no level fits it", NumWanted, GetPlaysetLevels().Num());
        return false;
    }

    // AddActorToSave asks CanBeSavedToCreativeVolume, which AActor::ProcessEvent drops without a world whose actors are
    // initialized: the level gets the live world, as ULevelStreaming gives a level it has loaded, for the call only.
    UWorld* const PreviousWorld = Source->OwningWorld;
    Source->OwningWorld = World;
    ULevelSaveRecord* const Record = NewObject<ULevelSaveRecord>(Playset, ULevelSaveRecord::StaticClass());
    int32_t NumSaved = 0;
    int32_t NumRead = 0;
    int32_t NumMisplaced = 0;
    FString Refused;
    // Pieces out of a larger level are moved, by whole tiles, to the corner that level itself begins at: levels stand on the
    // ground beside their origin. AddActorToSave adds the offset.
    FVector Offset(0.0f, 0.0f, 0.0f);
    if (Pieces.Actors.Num() > 0)
    {
        TArray<AActor*> All;
        for (AActor* const Actor : Source->GetActors())
        {
            if (Actor && Actor->GetRootComponent() && Wanted.Contains(Actor->GetClass()->GetFName()))
            {
                All.Add(Actor);
            }
        }
        FVector Min;
        FVector Max;
        GetPlacesBox(All, Min, Max);
        const auto WholeTiles = [](float Distance, float Tile) { return static_cast<float>(FMath::RoundToInt(Distance / Tile)) * Tile; };
        Offset = FVector(WholeTiles(Max.X - Pieces.Max.X, 512.0f), WholeTiles(Min.Y - Pieces.Min.Y, 512.0f), WholeTiles(Min.Z - Pieces.Min.Z, 384.0f));
    }
    // The settings machine's root is its Blueprint's default one, made by a construction script the loaded level never ran (15.00
    // Hub_S11_01_Meshing: RootComponent null), and AddActorToSave takes an actor without one at the origin. The template's own
    // rules are in it (the hub: no building, no damage), as in Epic's record. Only an island's: a prefab has none to bring.
    UClass* const MachineClass = bIsland ? AFortMinigameSettingsBuilding::StaticClass() : nullptr;
    for (AActor* const Actor : Source->GetActors())
    {
        USceneComponent* const Root = Actor ? Actor->GetRootComponent() : nullptr;
        if (Record && Actor && !Root && MachineClass && Actor->IsA(MachineClass) && Wanted.Contains(Actor->GetClass()->GetFName()))
        {
            ++NumRead;
            NumSaved += Natives::ULevelSaveRecord_AddActorToSave(Record, Actor, Offset) ? 1 : 0;
            continue;
        }
        if (!Record || !Root || !Wanted.Contains(Actor->GetClass()->GetFName()) || (Pieces.Actors.Num() > 0 && !Pieces.Actors.Contains(Actor)))
        {
            continue;
        }
        ++NumRead;
        // The record takes the root's ComponentToWorld, which a component that was only loaded hasn't worked out yet.
        const FVector Location = Root->RelativeLocation;
        FTransform Relative;
        Relative.Rotation = static_cast<FRotator>(Root->RelativeRotation).Quaternion();
        Relative.Translation = Location;
        Relative.Scale3D = Root->RelativeScale3D;
        const auto SetPlace = [&]
        {
            return Root->SetRelativeTransform(Relative) && (Root->AttachParent || (Actor->GetTransform().Translation - Location).SizeSquared() <= 1.0f);
        };
        // The first move of a component that never had its place worked out may start from the origin, the second can't.
        if (!SetPlace() && !SetPlace())
        {
            ++NumMisplaced;
            continue;
        }
        if (Natives::ULevelSaveRecord_AddActorToSave(Record, Actor, Offset))
        {
            ++NumSaved;
        }
        else if (Refused.IsEmpty())
        {
            Refused = L", refused first: " + Actor->GetClass()->GetName();
        }
    }
    Source->OwningWorld = PreviousWorld;
    if (NumSaved == 0 || NumMisplaced > 0)
    {
        UnmatchedPlaysets.Add(Playset->GetFName());
        UE_LOG(LogFortLevelSaveComponent, Warning, TEXT("Creative: %s places nothing: of its %d actors %s has %d, %d without their place, %d saved%s"), *Playset->GetName(), NumWanted, *SourcePath, NumRead, NumMisplaced, NumSaved, *Refused);
        return false;
    }
    // The build's own body (ProvideLevelSaveRecord) copies LevelSaveRecord when the playset doesn't use props.
    Playset->LevelSaveRecord = Record;
    Playset->bUsePlaysetProps = false;
    // Only a soft pointer leads from the prefab's item to the playset: a garbage collection between the equip and the throw
    // would load it again without the record.
    Playset->AddToRoot();
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: %s's record made from %s: %d of its %d actors (%d there%s)"), *Playset->GetName(), *SourcePath, NumSaved, NumWanted, NumRead, *Refused);
    if (Pieces.Actors.Num() > 0)
    {
        const FVector Size = Pieces.Max - Pieces.Min;
        UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: %s is part of that level: its tightest pieces, %.0f x %.0f x %.0f, moved by %.0f %.0f %.0f"), *Playset->GetName(), Size.X, Size.Y, Size.Z, Offset.X, Offset.Y, Offset.Z);
    }
    else if (BestRank == 0)
    {
        UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Creative: %s is part of that level, but its pieces can't be told from the others, so all of them are placed"), *Playset->GetName());
    }
    return true;
}

bool UFortPlaysetItemDefinition::NeedsLevelSaveRecord() const
{
    // Only a build with the class counts can tell the right level.
    return Natives::ULevelSaveRecord_AddActorToSave && Member_LevelSaveRecord.IsAvailable() && Member_bUsePlaysetProps.IsAvailable() && Member_ActorClassCount.IsAvailable()
        && Member_PlaysetPropLevelSaveRecordCollection.IsAvailable() && Member_PlaysetToSpawn.IsAvailable() && ULevelSaveRecord::HasActorInstanceRecords()
        && !LevelSaveRecord && !(bUsePlaysetProps && PlaysetPropLevelSaveRecordCollection) && !UnmatchedPlaysets.Contains(GetFName());
}

bool UFortPlaysetItemDefinition::RebuildLevelSaveRecord()
{
#if WITH_SERVER_CODE
    if (!NeedsLevelSaveRecord())
    {
        return false;
    }
    FPlaysetLevelSearch Search(this);
    while (!Search.IsDone())
    {
        Search.AddLevel(LoadObject<UWorld>(nullptr, *Search.GetNextPath(), nullptr, LOAD_NoWarn | LOAD_Quiet));
    }
    const bool bMade = Search.MakeRecord();
    Search.GameThreadSeconds = FPlatformTime::Seconds() - Search.Started;
    Search.LogCost(false);
    return bMade;
#else
    return false;
#endif
}

#if WITH_SERVER_CODE
namespace
{
    struct FPlaysetSearchWaiter
    {
        TFunction<void()> OnReady;
        TFunction<bool()> IsWanted;
    };

    struct FPendingPlaysetSearch
    {
        int32_t Id = 0;
        TSharedPtr<FPlaysetLevelSearch> Search;
        // The world whose latent actions resume the search.
        FWeakObjectPtr World;
        bool bRootedPlayset = false;
        // No level of its own is loading: its record is left to make, or nobody wanted it when its last one came in.
        bool bLevelsReady = false;
        TArray<FPlaysetSearchWaiter> Waiters;

        bool IsWanted() const
        {
            return Waiters.ContainsByPredicate([](const FPlaysetSearchWaiter& Waiter) { return !Waiter.IsWanted || Waiter.IsWanted(); });
        }
    };

    struct FPendingAssetLoad
    {
        int32_t Id = 0;
        FWeakObjectPtr World;
        TFunction<void()> OnReady;
    };
}

// Never destroyed: at the process's exit a search still running would unroot objects the engine has already purged.
static TArray<FPendingPlaysetSearch>& PendingPlaysetSearches = *new TArray<FPendingPlaysetSearch>();
static TArray<FPendingAssetLoad>& PendingAssetLoads = *new TArray<FPendingAssetLoad>();
// Both lists' last Id: the latent action manager tells the actions of one target apart by it.
static int32_t LastPendingId = 0;
static UFunction* PlaysetLevelLoadedFunction = nullptr;

static DEFINE_FUNCTION(ExecHandlePlaysetLevelLoaded);

// Whether LoadAsset can answer here: Core's native on the playset, made at the first need.
static bool CanLoadInBackground()
{
    static bool bLooked = false;
    if (!bLooked)
    {
        bLooked = true;
        UFunction* const Signature = UKismetSystemLibrary::HasLoadAsset() ? UObject::StaticClass()->FindFunctionByName(FName(L"ExecuteUbergraph", FNAME_Find)) : nullptr;
        if (Signature && Signature->ParmsSize == sizeof(int32_t) && Finder::ResolveClassFunctionMap())
        {
            PlaysetLevelLoadedFunction = UFortPlaysetItemDefinition::StaticClass()->AddNativeFunction(L"HandlePlaysetLevelLoaded", &ExecHandlePlaysetLevelLoaded, Signature);
        }
    }
    return PlaysetLevelLoadedFunction != nullptr;
}

// The playset whose waiters are being answered: it is as ready as it gets, also when its level was in use.
static const UFortPlaysetItemDefinition* AnsweredPlayset = nullptr;

static bool RequestNextLevel(const FPendingPlaysetSearch& Pending)
{
    UObject* const World = Pending.World.Get();
    UObject* const Playset = reinterpret_cast<UObject*>(Pending.Search->Playset);
    return World && UKismetSystemLibrary::LoadAsset(World, Pending.Search->GetNextPath(), FLatentActionInfo{ Pending.Id, Pending.Id, PlaysetLevelLoadedFunction->GetFName(), Playset });
}

// Asks for the levels a search still needs. False when none is loading now: they are all in, or nobody wants the record.
static bool WaitForNextLevel(const FPendingPlaysetSearch& Pending)
{
    FPlaysetLevelSearch& Search = *Pending.Search;
    while (!Search.IsDone() && Search.Playset->NeedsLevelSaveRecord() && Pending.IsWanted())
    {
        if (RequestNextLevel(Pending))
        {
            return true;
        }
        Search.AddLevel(LoadObject<UWorld>(nullptr, *Search.GetNextPath(), nullptr, LOAD_NoWarn | LOAD_Quiet));
    }
    return false;
}

// A pending search's end, taken off the list: the record made (unless a synchronous call made it meanwhile, or nobody wants
// it any more), the waiters told. True when it took the time of a record.
static bool FinishPlaysetSearch(int32_t Index)
{
    const bool bMakes = PendingPlaysetSearches[Index].Search->Playset->NeedsLevelSaveRecord() && PendingPlaysetSearches[Index].IsWanted();
    FPendingPlaysetSearch Pending = MoveTemp(PendingPlaysetSearches[Index]);
    PendingPlaysetSearches.RemoveAt(Index);
    UFortPlaysetItemDefinition* const Playset = Pending.Search->Playset;
    if (bMakes)
    {
        const double Began = FPlatformTime::Seconds();
        Pending.Search->MakeRecord();
        Pending.Search->GameThreadSeconds += FPlatformTime::Seconds() - Began;
        Pending.Search->LogCost(true);
    }
    Pending.Search = nullptr;
    const UFortPlaysetItemDefinition* const Previous = AnsweredPlayset;
    AnsweredPlayset = Playset;
    for (const FPlaysetSearchWaiter& Waiter : Pending.Waiters)
    {
        Waiter.OnReady();
    }
    AnsweredPlayset = Previous;
    // A record made has rooted it for good.
    if (Pending.bRootedPlayset && !static_cast<ULevelSaveRecord*>(Playset->LevelSaveRecord))
    {
        Playset->RemoveFromRoot();
    }
    return bMakes;
}

// The world whose next tick makes the next record.
static FWeakObjectPtr NextRecordWorld;

// One record a frame: a prop's playsets (up to 68) have their levels answered together, and a record takes about 0.02 ms
// for each of its actors. The timer is set again only while records are left.
static void FinishNextPlaysetSearch(UWorld* World)
{
    UObject* const WorldObject = reinterpret_cast<UObject*>(World);
    NextRecordWorld = FWeakObjectPtr(WorldObject);
    bool bMade = false;
    int32_t Index = 0;
    while (!bMade && (Index = PendingPlaysetSearches.IndexOfByPredicate([WorldObject](const FPendingPlaysetSearch& Pending) { return Pending.bLevelsReady && Pending.World.Get() == WorldObject; })) >= 0)
    {
        // One that nobody wanted as its last level came in may be wanted again by now, with levels still to try.
        FPendingPlaysetSearch& Pending = PendingPlaysetSearches[Index];
        Pending.bLevelsReady = !WaitForNextLevel(Pending);
        bMade = Pending.bLevelsReady && FinishPlaysetSearch(Index);
    }
    if (!bMade)
    {
        NextRecordWorld = FWeakObjectPtr();
        return;
    }
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakWorld = NextRecordWorld]()
    {
        if (UObject* const TimerWorld = WeakWorld.Get())
        {
            FinishNextPlaysetSearch(reinterpret_cast<UWorld*>(TimerWorld));
        }
    }));
}

// The latent action manager's answer to a LoadAsset (Core's native, with UObject::ExecuteUbergraph's parameter: the Linkage).
static DEFINE_FUNCTION(ExecHandlePlaysetLevelLoaded)
{
    P_GET_PROPERTY(UIntProperty, Linkage);
    P_FINISH;
    P_NATIVE_BEGIN;
    const int32_t AssetIndex = PendingAssetLoads.IndexOfByPredicate([Linkage](const FPendingAssetLoad& Pending) { return Pending.Id == Linkage; });
    if (AssetIndex >= 0)
    {
        const TFunction<void()> OnReady = MoveTemp(PendingAssetLoads[AssetIndex].OnReady);
        PendingAssetLoads.RemoveAt(AssetIndex);
        OnReady();
    }
    const int32_t Index = PendingPlaysetSearches.IndexOfByPredicate([Linkage](const FPendingPlaysetSearch& Pending) { return Pending.Id == Linkage; });
    if (Index >= 0)
    {
        FPlaysetLevelSearch& Search = *PendingPlaysetSearches[Index].Search;
        const double Began = FPlatformTime::Seconds();
        Search.AddLevel(FindObject<UWorld>(nullptr, *Search.GetNextPath()));
        const bool bWaits = WaitForNextLevel(PendingPlaysetSearches[Index]);
        Search.GameThreadSeconds += FPlatformTime::Seconds() - Began;
        if (!bWaits)
        {
            PendingPlaysetSearches[Index].bLevelsReady = true;
            UObject* const World = PendingPlaysetSearches[Index].World.Get();
            if (World && NextRecordWorld.Get() != World)
            {
                FinishNextPlaysetSearch(reinterpret_cast<UWorld*>(World));
            }
        }
    }
    P_NATIVE_END;
}
#endif

bool UFortPlaysetItemDefinition::RebuildLevelSaveRecordAsync(UObject* WorldContextObject, TFunction<void()> OnReady, TFunction<bool()> IsWanted)
{
#if WITH_SERVER_CODE
    if (AnsweredPlayset == this || !NeedsLevelSaveRecord())
    {
        return false;
    }
    UWorld* const World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!World || !CanLoadInBackground())
    {
        RebuildLevelSaveRecord();
        return false;
    }
    // A search of the last match's world may never be resumed; its playset starts again.
    PendingPlaysetSearches.RemoveAll([World](const FPendingPlaysetSearch& Pending) { return Pending.World.Get() != reinterpret_cast<UObject*>(World); });
    if (FPendingPlaysetSearch* const Running = PendingPlaysetSearches.FindByPredicate([this](const FPendingPlaysetSearch& Pending) { return Pending.Search->Playset == this; }))
    {
        Running->Waiters.Add(FPlaysetSearchWaiter{ MoveTemp(OnReady), MoveTemp(IsWanted) });
        return true;
    }
    FPendingPlaysetSearch Pending;
    Pending.Id = ++LastPendingId;
    Pending.Search = MakeShared<FPlaysetLevelSearch>(this);
    Pending.World = FWeakObjectPtr(reinterpret_cast<UObject*>(World));
    if (Pending.Search->IsDone() || !RequestNextLevel(Pending))
    {
        // No level has a near name (which MakeRecord remembers), or it can't be loaded in the background.
        Pending.Search = nullptr;
        RebuildLevelSaveRecord();
        return false;
    }
    // Only soft pointers lead to it.
    Pending.bRootedPlayset = !IsRooted();
    if (Pending.bRootedPlayset)
    {
        AddToRoot();
    }
    Pending.Waiters.Add(FPlaysetSearchWaiter{ MoveTemp(OnReady), MoveTemp(IsWanted) });
    PendingPlaysetSearches.Add(MoveTemp(Pending));
    return true;
#else
    return false;
#endif
}

bool UFortPlaysetItemDefinition::LoadAssetAsync(UObject* WorldContextObject, const FString& AssetPath, TFunction<void()> OnReady)
{
#if WITH_SERVER_CODE
    UWorld* const World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!World || !CanLoadInBackground())
    {
        return false;
    }
    PendingAssetLoads.RemoveAll([World](const FPendingAssetLoad& Pending) { return Pending.World.Get() != reinterpret_cast<UObject*>(World); });
    FPendingAssetLoad Pending;
    Pending.Id = ++LastPendingId;
    Pending.World = FWeakObjectPtr(reinterpret_cast<UObject*>(World));
    Pending.OnReady = MoveTemp(OnReady);
    // The class's default object is told: it is never collected.
    if (!UKismetSystemLibrary::LoadAsset(reinterpret_cast<UObject*>(World), AssetPath, FLatentActionInfo{ Pending.Id, Pending.Id, PlaysetLevelLoadedFunction->GetFName(), StaticClass()->GetDefaultObject() }))
    {
        return false;
    }
    PendingAssetLoads.Add(MoveTemp(Pending));
    return true;
#else
    return false;
#endif
}

UFortPlaysetItemDefinition* UFortPlaysetGrenadeItemDefinition::GetPlaysetToSpawn() const
{
    UObject* const Playset = Member_PlaysetToSpawn.IsAvailable() ? PlaysetToSpawn.LoadSynchronous() : nullptr;
    return Playset && Playset->IsA(UFortPlaysetItemDefinition::StaticClass()) ? static_cast<UFortPlaysetItemDefinition*>(Playset) : nullptr;
}

// The playset's ILevelSaveRecordProvider vtable slot 3 (21.40 order), which the volume's level save component calls as
// it takes the record for a prefab or gallery it spawned (12.30 0x1FB3C20, ULevelSaveBaseComponent vtable slot 128). For
// a bUsePlaysetProps playset the build's body (12.30 0x1BCBED0) builds the record with
// ULevelSaveRecordCollection::CreateLevelSaveRecord (0x1F8BAF0), which only finds its props' records
// ("PPID_X:PlaysetPropActorSaveRecord") through FSoftObjectPath::ResolveObject (0x2DD3650), never a load. Nothing on the
// server loads the props: the build has no UFortPlaysetItemDefinition::LoadPlaysetProps (21.40 has it, and lambdas in
// its ProvideLevelSaveRecord), so the volume spawned empty (#1123). Best guess at Epic's place: the props loaded here,
// then the build's own body. The load is synchronous, so no GC runs before the records are read.
static ULevelSaveRecord* (*ProvideLevelSaveRecordOriginal)(void*, UObject*) = nullptr;
static int32_t LevelSaveRecordProviderOffset = 0;

ULevelSaveRecord* UFortPlaysetItemDefinition::ProvideLevelSaveRecordHK(void* LevelSaveRecordProvider, UObject* Outer)
{
    const UFortPlaysetItemDefinition* const Playset = reinterpret_cast<const UFortPlaysetItemDefinition*>(static_cast<uint8_t*>(LevelSaveRecordProvider) - LevelSaveRecordProviderOffset);
    if (Playset->bUsePlaysetProps)
    {
        Playset->LoadPlaysetProps();
    }
    return ProvideLevelSaveRecordOriginal(LevelSaveRecordProvider, Outer);
}

// The two steps of ULevelSaveRecord::Serialize: the version and the header (its bool is false there), then the actors.
static bool (*SerializeLevelSaveRecordVersion)(ULevelSaveRecord*, void* Ar, bool) = nullptr;
static void (*SerializeLevelSaveRecordActors)(ULevelSaveRecord*, void* Ar) = nullptr;

// From 15.30 (CL-15341163) the client's Serialize ends with if (Ar.IsLoading() && Ar.IsPersistent()), and there empties the
// record it has just read from a package (15.30's test at 0x296578E, 15.50 0x2B5B780, 16.00 0x47BE184). 15.21 and older don't.
// Best guess: Epic's server is compiled without that part, so it isn't here.
void ULevelSaveRecord::Serialize(void* Ar)
{
    SerializeLevelSaveRecordVersion(this, Ar, false);
    SerializeLevelSaveRecordActors(this, Ar);
}

void ULevelSaveRecord::SerializeHK(ULevelSaveRecord* This, void* Ar)
{
    This->Serialize(Ar);
}

void ULevelSaveRecord::HookVTables()
{
#if WITH_SERVER_CODE
    UObject* const Default = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    // Slot 0x14 on 15.30 to 16.00.
    for (int32_t Slot = 1; VTable && Slot < 0x20 && Finder::IsReadable(VTable + Slot, sizeof(void*)); ++Slot)
    {
        const uintptr_t Begin = reinterpret_cast<uintptr_t>(VTable[Slot]);
        const uintptr_t End = Begin >= Finder::TextBegin() && Begin < Finder::TextEnd() ? Finder::FunctionEnd(Begin) : 0;
        // test al, 1 (ArIsLoading); jz; test al, al (ArIsPersistent, the sign); jns; mov rcx, this; call the emptying.
        uintptr_t Empties = 0;
        for (uintptr_t At = Begin; End && End - Begin < 0x100 && At + 16 <= End && !Empties; ++At)
        {
            const uint8_t* const Code = reinterpret_cast<const uint8_t*>(At);
            Empties = Code[0] == 0xA8 && Code[1] == 0x01 && Code[2] == 0x74 && Code[4] == 0x84 && Code[5] == 0xC0 && Code[6] == 0x79 && Code[8] == 0x48 && Code[9] == 0x8B && Code[11] == 0xE8 ? At + 11 : 0;
        }
        if (!Empties)
        {
            continue;
        }
        const std::vector<std::pair<uintptr_t, uintptr_t>> Calls = Finder::DecodedDirectCalls(Begin);
        if (Calls.size() < 3 || Calls[2].first != Empties)
        {
            UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Finder: ULevelSaveRecord::Serialize (slot 0x%X, 0x%llX) not understood, so the records in the paks stay empty"), Slot, Begin - Finder::ImageBase());
            return;
        }
        SerializeLevelSaveRecordVersion = reinterpret_cast<decltype(SerializeLevelSaveRecordVersion)>(Calls[0].second);
        SerializeLevelSaveRecordActors = reinterpret_cast<decltype(SerializeLevelSaveRecordActors)>(Calls[1].second);
        Hooks::SwapVTable(L"ULevelSaveRecord::Serialize", VTable, Slot, reinterpret_cast<void*>(&SerializeHK));
        UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Finder: ULevelSaveRecord::Serialize (slot 0x%X, 0x%llX) empties a record loaded from a package as the client's does, now it stays (steps 0x%llX and 0x%llX)"),
            Slot, Begin - Finder::ImageBase(), Calls[0].second - Finder::ImageBase(), Calls[1].second - Finder::ImageBase());
        return;
    }
#endif
}

// From 15.30 (CL-15341163) the client's paks keep the record of every prop and of the playsets that aren't made of props, but
// both classes' PostLoad drops it: MarkPendingKill on the record, then the member null (15.30 0x2494720 and 0x29175F0, 15.50
// 0x267D320 and 0x2B0CC90, 16.00 0x44F81E4 and 0x478E84C). 15.21 (CL-15083856) and older have no such code, and their cook
// left the records out. A server needs them, so here the rest of PostLoad runs without seeing the record. Best guess: Epic's
// server is compiled without that part.
static void (*PlaysetPostLoadOriginal)(UFortPlaysetItemDefinition*) = nullptr;
static void (*PlaysetPropPostLoadOriginal)(UFortPlaysetPropItemDefinition*) = nullptr;

void UFortPlaysetItemDefinition::PostLoad()
{
    ULevelSaveRecord* const Record = LevelSaveRecord;
    LevelSaveRecord = nullptr;
    PlaysetPostLoadOriginal(this);
    LevelSaveRecord = Record;
}

void UFortPlaysetItemDefinition::PostLoadHK(UFortPlaysetItemDefinition* This)
{
    This->PostLoad();
}

void UFortPlaysetPropItemDefinition::PostLoad()
{
    ULevelSaveRecord* const Record = ActorSaveRecord;
    ActorSaveRecord = nullptr;
    PlaysetPropPostLoadOriginal(this);
    ActorSaveRecord = Record;
}

void UFortPlaysetPropItemDefinition::PostLoadHK(UFortPlaysetPropItemDefinition* This)
{
    This->PostLoad();
}

#if WITH_SERVER_CODE
// The slot of the class's PostLoad if it drops the member at RecordOffset, -1 for any other: it is in the class's vtable only
// where the class has its own, takes the member (mov rax, [rbx+Offset]) and writes null to it (mov qword [rbx+Offset], 0; 16.00
// and qword [rbx+Offset], 0). No other virtual of the object's own does both through rbx.
static int32_t FindRecordDroppingPostLoad(void** VTable, int32_t RecordOffset)
{
    int32_t Found = -1;
    // UObject::PostLoad is slot 0xE on 15.30 to 16.00, before BeginDestroy.
    for (int32_t Slot = 1; VTable && Slot < 0x18 && Finder::IsReadable(VTable + Slot, sizeof(void*)); ++Slot)
    {
        const uintptr_t Begin = reinterpret_cast<uintptr_t>(VTable[Slot]);
        const uintptr_t End = Begin >= Finder::TextBegin() && Begin < Finder::TextEnd() ? Finder::FunctionEnd(Begin) : 0;
        bool bTakes = false;
        bool bDrops = false;
        for (uintptr_t At = Begin; End && End - Begin < 0x100 && At + 11 <= End; ++At)
        {
            const uint8_t* const Code = reinterpret_cast<const uint8_t*>(At);
            if (Code[0] != 0x48 || *reinterpret_cast<const int32_t*>(Code + 3) != RecordOffset)
            {
                continue;
            }
            bTakes = bTakes || (Code[1] == 0x8B && Code[2] == 0x83);
            bDrops = bDrops || (Code[1] == 0xC7 && Code[2] == 0x83 && *reinterpret_cast<const int32_t*>(Code + 7) == 0) || (Code[1] == 0x83 && Code[2] == 0xA3 && Code[7] == 0);
        }
        if (bTakes && bDrops)
        {
            if (Found >= 0)
            {
                return -1;
            }
            Found = Slot;
        }
    }
    return Found;
}

template <typename T>
static void KeepRecordAtPostLoad(UClass* Class, const wchar_t* Name, int32_t RecordOffset, void (*Replacement)(T*), void (*&Original)(T*))
{
    UObject* const Default = Class ? Class->GetDefaultObject(false) : nullptr;
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const int32_t Slot = FindRecordDroppingPostLoad(VTable, RecordOffset);
    if (Slot < 0)
    {
        return;
    }
    const uintptr_t Body = reinterpret_cast<uintptr_t>(VTable[Slot]);
    Hooks::SwapVTable(Name, VTable, Slot, reinterpret_cast<void*>(Replacement), reinterpret_cast<void**>(&Original));
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Finder: %s (slot 0x%X, 0x%llX) drops the record at +0x%X as the client's does, now it stays"), Name, Slot, Body - Finder::ImageBase(), RecordOffset);
}
#endif

void UFortPlaysetPropItemDefinition::HookVTables()
{
#if WITH_SERVER_CODE
    if (SerializeLevelSaveRecordActors && Member_ActorSaveRecord.IsAvailable())
    {
        KeepRecordAtPostLoad(StaticClass(), L"UFortPlaysetPropItemDefinition::PostLoad", Member_ActorSaveRecord.GetOffsetChecked(), &PostLoadHK, PlaysetPropPostLoadOriginal);
    }
#endif
}

void UFortPlaysetItemDefinition::HookVTables()
{
#if WITH_SERVER_CODE
    // An emptied record would only hide that the playset has none (NeedsLevelSaveRecord).
    if (SerializeLevelSaveRecordActors && Member_LevelSaveRecord.IsAvailable())
    {
        KeepRecordAtPostLoad(StaticClass(), L"UFortPlaysetItemDefinition::PostLoad", Member_LevelSaveRecord.GetOffsetChecked(), &PostLoadHK, PlaysetPostLoadOriginal);
    }
    UClass* const Class = StaticClass();
    if (!Class || !Member_bUsePlaysetProps.IsAvailable() || !Member_AssociatedPlaysetProps.IsAvailable() || !Class->GetSuperClass())
    {
        return;
    }
    // ILevelSaveRecordProvider is the playset's first interface, right after UFortAccountItemDefinition's members (12.30
    // +0x388, vtable 0x5DA4CE0). Its slot 0 is the destructor's this-adjusting thunk (sub rcx, <offset>; jmp).
    UObject* const Default = Class->GetDefaultObject(false);
    const int32_t Offset = (Class->GetSuperClass()->GetPropertiesSize() + 7) & ~7;
    void** const* VTableAddress = Default ? reinterpret_cast<void** const*>(reinterpret_cast<uint8_t*>(Default) + Offset) : nullptr;
    void** const VTable = VTableAddress && Finder::IsReadable(VTableAddress, sizeof(void*)) ? *VTableAddress : nullptr;
    const auto IsCode = [](const void* Address)
    {
        return reinterpret_cast<uintptr_t>(Address) >= Finder::TextBegin() && reinterpret_cast<uintptr_t>(Address) < Finder::TextEnd();
    };
    bool bShape = VTable && Finder::IsReadable(VTable, 4 * sizeof(void*));
    for (int32_t Index = 0; bShape && Index < 4; ++Index)
    {
        bShape = IsCode(VTable[Index]);
    }
    const uint8_t* const Destructor = bShape ? static_cast<const uint8_t*>(VTable[0]) : nullptr;
    if (!Destructor || Destructor[0] != 0x48 || Destructor[1] != 0x81 || Destructor[2] != 0xE9 || *reinterpret_cast<const int32_t*>(Destructor + 3) != Offset)
    {
        UE_LOG(LogFortLevelSaveComponent, Error, TEXT("Finder: UFortPlaysetItemDefinition's ILevelSaveRecordProvider vtable not found at +0x%X, so prop prefabs and galleries spawn empty"), Offset);
        return;
    }
    LevelSaveRecordProviderOffset = Offset;
    Hooks::SwapVTable(L"UFortPlaysetItemDefinition::ProvideLevelSaveRecord", VTable, 3, reinterpret_cast<void*>(&ProvideLevelSaveRecordHK),
        reinterpret_cast<void**>(&ProvideLevelSaveRecordOriginal));
    UE_LOG(LogFortLevelSaveComponent, Log, TEXT("Finder: UFortPlaysetItemDefinition::ProvideLevelSaveRecord (ILevelSaveRecordProvider +0x%X, vtable +0x%llX, game's +0x%llX) loads the playset's props first"),
        Offset, reinterpret_cast<uintptr_t>(VTable) - Finder::ImageBase(), reinterpret_cast<uintptr_t>(ProvideLevelSaveRecordOriginal) - Finder::ImageBase());
#endif
}
