#include "pch.h"
#include "Creative/FortLevelSaveComponent.h"
#include "AsyncTaskQueue.h"
#include "Athena/Mutators/FortMutatorListComponent.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "BackendRequest.h"
#include "Creative/FortActorOptionsComponent.h"
#include "Creative/FortMinigameSettingsBuilding.h"
#include "Creative/FortVolume.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortGameInstance.h"
#include "FortRuntimeOptions.h"
#include "GameFramework/Actor.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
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
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/PrimaryAssetId.h"
#include "UObject/Stack.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <format>
#include <string>
#include <vector>

#include <Windows.h>

namespace
{
    // The DSS app the islands are kept in: the game's own (7.00's app_name global, 0x512EDE0, set to "creative").
    constexpr const wchar_t* CreativeAppName = L"creative";

    // Core's check for #866/#857 (11.00: a new island's settings machine and later prefabs' contents never spawned after a
    // default-record load): the island's record and the volume manager's spawn queue as the record is handed over, right
    // after, and on a 5 s FTimerManager timer. A record still first in the queue then never finished spawning.
    void LogIslandApply(UFortLevelSaveComponent* Component, const wchar_t* Moment)
    {
        AActor* const Owner = Component ? Component->GetOwner() : nullptr;
        AFortVolume* const Volume = Cast<AFortVolume>(reinterpret_cast<UObject*>(Owner));
        AFortVolumeManager* const Manager = Owner ? AFortVolumeManager::Get(Owner) : nullptr;
        if (!Manager || Natives::AFortVolumeManager_LevelRecordQueueTail < 0)
        {
            return;
        }
        const UObject* Record = Component->LevelRecord;
        Log::Info(L"Creative: {}'s island {} {}: record {}, volume {} (VolumeState {}); the volume manager's record queue: {}",
            Component->AccountIdOfOwner.ToString().ToStdString(), Component->DescribeLoadedIsland(), Moment,
            Record ? Record->GetName().ToStdString() : L"none", Owner->GetName().ToStdString(), Volume ? static_cast<int32_t>(Volume->VolumeState) : -1,
            Manager->DescribeLevelRecordQueue().ToStdString());
    }

    void LogIslandApplyLater(UFortLevelSaveComponent* Component)
    {
        AActor* const Owner = Component ? Component->GetOwner() : nullptr;
        UWorld* const World = Owner ? Owner->GetWorld() : nullptr;
        if (!World || Natives::AFortVolumeManager_LevelRecordQueueTail < 0)
        {
            return;
        }
        const FWeakObjectPtr WeakComponent(Component);
        FTimerHandle Handle;
        World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakComponent]()
        {
            LogIslandApply(static_cast<UFortLevelSaveComponent*>(WeakComponent.Get()), L"5 s after its record was applied");
        }), 5.0f, false);
    }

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

    void CallNoParams(UObject* Object, UFunction* Function)
    {
        Reflection::FParams Params(Function, true);
        if (Object && Function)
        {
            Params.Call(Object);
        }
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

namespace
{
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
    std::wstring DescribeLevelRecordHeaderProblem(const std::string& Bytes, int16_t BuildSaveVersion)
    {
        const size_t Size = Bytes.size();
        size_t At = 0;
        const auto ReadInt32 = [&Bytes, Size, &At](int32_t& Out)
        {
            if (Size - At < sizeof(int32_t))
            {
                return false;
            }
            FMemory::Memcpy(&Out, Bytes.data() + At, sizeof(int32_t));
            At += sizeof(int32_t);
            return true;
        };

        int32_t NameLength = 0;
        if (!ReadInt32(NameLength))
        {
            return L"too short for a record header";
        }
        // An FString: ANSI with its terminator when positive, UTF-16 when negative.
        const auto SkipString = [&Bytes, Size, &At](int32_t Length, const wchar_t* What) -> std::wstring
        {
            constexpr int32_t MaxLength = 1024;
            if (Length < -MaxLength || Length > MaxLength)
            {
                return std::format(L"its {}'s length {} isn't a string's", What, Length);
            }
            const size_t StringBytes = Length < 0 ? static_cast<size_t>(-Length) * sizeof(char16_t) : static_cast<size_t>(Length);
            if (Size - At < StringBytes)
            {
                return std::format(L"its {} ({} bytes) runs past the file", What, StringBytes);
            }
            if (StringBytes > 0 && (Bytes[At + StringBytes - 1] != 0 || (Length < 0 && Bytes[At + StringBytes - 2] != 0)))
            {
                return std::format(L"its {} has no terminator", What);
            }
            At += StringBytes;
            return std::wstring();
        };
        if (std::wstring Problem = SkipString(NameLength, L"record name"); !Problem.empty())
        {
            return Problem;
        }

        if (Size - At < sizeof(int16_t))
        {
            return L"it ends before its SaveVersion";
        }
        int16_t SaveVersion = 0;
        FMemory::Memcpy(&SaveVersion, Bytes.data() + At, sizeof(int16_t));
        At += sizeof(int16_t);
        if (BuildSaveVersion > 0 && SaveVersion > BuildSaveVersion)
        {
            return std::format(L"it was saved by a newer build, SaveVersion {}; this build reads up to {}", SaveVersion, BuildSaveVersion);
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
            if (std::wstring Problem = SkipString(StringLength, L"header string"); !Problem.empty())
            {
                return Problem;
            }
        }
        int32_t DataSize = 0;
        if (!ReadInt32(DataSize))
        {
            return L"it ends before its record's data";
        }
        if (DataSize < 0 || static_cast<size_t>(DataSize) > Size - At)
        {
            return std::format(L"its record's data size {} doesn't fit the {} bytes after the header", DataSize, Size - At);
        }
        constexpr uint8_t PackageFileTag[] = { 0xC1, 0x83, 0x2A, 0x9E };
        if (bCompressed != 0 && (DataSize < 8 || FMemory::Memcmp(Bytes.data() + At, PackageFileTag, sizeof(PackageFileTag)) != 0))
        {
            return std::format(L"its compressed record ({} bytes) doesn't start with a compressed block", DataSize);
        }
        return std::wstring();
    }
}

bool ULevelSaveRecord::ReadFromBuffer(const std::string& Bytes)
{
    if (!Natives::ULevelSaveRecord_ReadFromBuffer || Bytes.empty())
    {
        return false;
    }
    const ULevelSaveRecord* Default = Member_SaveVersion.IsAvailable() ? GetDefault<ULevelSaveRecord>() : nullptr;
    if (const std::wstring Problem = DescribeLevelRecordHeaderProblem(Bytes, Default ? Default->SaveVersion : 0); !Problem.empty())
    {
        Log::Error(L"Creative: {} bytes aren't a level record the game can read ({}), so the build's ULevelSaveRecord::ReadFromBuffer isn't given them",
            Bytes.size(), Problem);
        return false;
    }
    TArray<uint8_t> Buffer;
    Buffer.Reserve(static_cast<int32_t>(Bytes.size()));
    for (const char Byte : Bytes)
    {
        Buffer.Add(static_cast<uint8_t>(Byte));
    }
    // ReadFromArchive's answer (7.00 0x10898F0: false on data it can't decompress).
    return Natives::ULevelSaveRecord_ReadFromBuffer(this, Buffer);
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
    return UserId.IsValid() && Owner.IsValid() && Owner.ToString().ToStdString() == UserId.ToString().ToStdString();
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

std::wstring UFortLevelSaveComponent::DescribePlotPermissions() const
{
    // An account id as the player with it is named in the match ("Marvelco"), else the id itself.
    const auto NameOf = [this](const std::wstring& AccountId)
    {
        UWorld* World = GetWorld();
        AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
        if (GameState && !AccountId.empty())
        {
            const TArray<APlayerState*>& Players = GameState->PlayerArray;
            for (int32_t Index = 0; Index < Players.Num(); ++Index)
            {
                APlayerState* Player = Players[Index];
                const FUniqueNetIdRepl* PlayerId = Player ? &static_cast<const FUniqueNetIdRepl&>(Player->UniqueId) : nullptr;
                if (PlayerId && PlayerId->IsValid() && _wcsicmp(PlayerId->ToString().ToStdString().c_str(), AccountId.c_str()) == 0)
                {
                    return Player->GetPlayerName().ToStdString();
                }
            }
        }
        return AccountId;
    };
    const FUniqueNetIdRepl& Owner = AccountIdOfOwner;
    const std::wstring OwnerName = Owner.IsValid() ? NameOf(Owner.ToString().ToStdString()) : std::wstring(L"no one");
    if (!HasPlotPermissions())
    {
        return std::format(L"owner {}", OwnerName);
    }
    const FFortCreativePlotPermissionData& Permissions = PlotPermissions;
    std::wstring WhiteList;
    const TArray<FString>& Ids = Permissions.WhiteList;
    for (int32_t Index = 0; Index < Ids.Num(); ++Index)
    {
        WhiteList += (WhiteList.empty() ? L"" : L", ") + NameOf(Ids[Index].ToStdString());
    }
    // EFortCreativePlotPermission: Private 0, Public 1.
    return std::format(L"owner {}, {}", OwnerName, static_cast<uint8_t>(Permissions.Permission) == 1 ? std::wstring(L"Public (everyone may edit)")
        : std::format(L"Private (whitelist: {})", WhiteList.empty() ? std::wstring(L"empty") : WhiteList));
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
    std::wstring Told;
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
        Told += std::format(L"{}{} ({})", Told.empty() ? L"" : L", ", State ? State->GetPlayerName().ToStdString() : std::wstring(L"a player"),
            bMayEdit ? L"may edit" : L"may not edit");
        ++Count;
    }
    Log::Info(L"Creative: the island {}'s edit permissions {}: {}; {} player(s) on it told (OnCreativePermissionsChanged){}{}",
        Island ? Island->GetName().ToStdString() : std::wstring(L"(none)"), bSucceeded ? L"changed" : L"didn't change (the MCP refused ModifyCreativePlotPermissions)",
        DescribePlotPermissions(), Count, Told.empty() ? L"" : L": ", Told);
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
    const std::vector<uintptr_t> Refs = Finder::StringRefs(L"Error changing perms %s");
    const uintptr_t Complete = Refs.empty() ? 0 : Finder::FunctionStart(Refs.front());
    const std::vector<uintptr_t> Binds = Complete ? Finder::AddressRefs(Complete) : std::vector<uintptr_t>();
    if (Binds.size() != 1 || !AFortVolumeManager::FindStaticFunction_GetAllPlayersInVolume() || !FindStaticFunction_DoesPlayerHavePermissionToEdit())
    {
        Log::Error(L"Finder: UFortLevelSaveComponent::OnModifyCreativePlotPermissionsComplete 0x{:X} ({} binding(s), AFortVolumeManager::GetAllPlayersInVolume {}), "
            L"so an island's players aren't told when its owner changes who may edit it (no Creative phone until they enter it again)",
            Complete ? Complete - Finder::ImageBase() : 0, Binds.size(), AFortVolumeManager::FindStaticFunction_GetAllPlayersInVolume() ? L"found" : L"missing");
        return;
    }
    Natives::UFortLevelSaveComponent_OnModifyCreativePlotPermissionsComplete = reinterpret_cast<decltype(Natives::UFortLevelSaveComponent_OnModifyCreativePlotPermissionsComplete)>(Complete);
    const bool bBound = Hooks::RedirectAddress(L"UFortLevelSaveComponent::OnModifyCreativePlotPermissionsComplete", reinterpret_cast<uint8_t*>(Binds.front()),
        reinterpret_cast<void*>(&OnModifyCreativePlotPermissionsCompleteHK));
    Log::Info(L"Finder: UFortLevelSaveComponent::OnModifyCreativePlotPermissionsComplete 0x{:X}, bound at 0x{:X}: {}", Complete - Finder::ImageBase(),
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
    return FString(std::format(L"islands/personal/{}/{}.island", Owner.ToString().ToStdString(), Plot->GetItemId().ToStdString()).c_str());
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
    return FString(std::format(L"islands/personal/{}/{}.checkpoint.island", Owner.ToString().ToStdString(), Plot->GetItemId().ToStdString()).c_str());
}

namespace
{
    // The components whose link is being asked for (the restored load): the queue is empty while its last step runs.
    TSet<const UFortLevelSaveComponent*> PendingLinkQueries;

    void BroadcastResult(const FMulticastScriptDelegate& Delegate, bool bSucceeded, const FString& ErrorCode)
    {
        FAsyncTaskResultStorage Result(bSucceeded, ErrorCode);
        if (Result.IsValid())
        {
            Delegate.ProcessMulticastDelegate(&Result.Get());
        }
    }

    // The first "Name": "..." of a JSON object, unescaped (BackendRequest::JsonField leaves a string's escapes in and ends
    // it at an escaped quote).
    FString LinkText(const std::string& Json, const char* Name)
    {
        size_t At = Json.find("\"" + std::string(Name) + "\":");
        At = At == std::string::npos ? At : Json.find_first_not_of(" \t\r\n", At + std::strlen(Name) + 3);
        if (At == std::string::npos || Json[At] != '"')
        {
            return FString();
        }
        FString Text;
        std::string Utf8;
        const auto Flush = [&Utf8, &Text]()
        {
            const int32_t Length = Utf8.empty() ? 0 : MultiByteToWideChar(CP_UTF8, 0, Utf8.data(), static_cast<int32_t>(Utf8.size()), nullptr, 0);
            if (Length > 0)
            {
                std::wstring Wide(Length, L'\0');
                MultiByteToWideChar(CP_UTF8, 0, Utf8.data(), static_cast<int32_t>(Utf8.size()), Wide.data(), Length);
                Text += Wide.c_str();
            }
            Utf8.clear();
        };
        for (++At; At < Json.size() && Json[At] != '"'; ++At)
        {
            if (Json[At] != '\\' || At + 1 >= Json.size())
            {
                Utf8.push_back(Json[At]);
                continue;
            }
            const char Escape = Json[++At];
            if (Escape == 'u' && At + 4 < Json.size())
            {
                Flush();
                Text += static_cast<wchar_t>(std::strtoul(Json.substr(At + 1, 4).c_str(), nullptr, 16));
                At += 4;
            }
            else
            {
                Utf8.push_back(Escape == 'n' ? '\n' : Escape == 't' ? '\t' : Escape == 'r' ? '\r' : Escape);
            }
        }
        Flush();
        return Text;
    }

    // The links service's path of a code, which may name a version ("1234-5678-9012?v=3", 11.01 0x1758AE0); empty for
    // anything else a client sent.
    FString LinkPath(const FString& Mnemonic)
    {
        FString Code = Mnemonic;
        FString Version;
        Mnemonic.Split(L"?v=", &Code, &Version);
        bool bValid = !Code.IsEmpty() && Code.Len() <= 64 && Version.Len() <= 9;
        for (int32_t Index = 0; bValid && Index < Code.Len(); ++Index)
        {
            const wchar_t Character = (*Code)[Index];
            bValid = Character < 0x80 && (FChar::IsAlnum(Character) || Character == L'-' || Character == L'_');
        }
        for (int32_t Index = 0; bValid && Index < Version.Len(); ++Index)
        {
            bValid = (*Version)[Index] >= L'0' && (*Version)[Index] <= L'9';
        }
        return !bValid ? FString() : Version.IsEmpty() ? FString::Printf(L"/links/api/fn/mnemonic/%s", *Code)
            : FString::Printf(L"/links/api/fn/mnemonic/%s?v=%s", *Code, *Version);
    }

    // The plot template a link's islandType names ("CreativePlot:temperate_medium"), from the asset manager.
    UFortCreativeRealEstatePlotItemDefinition* FindPlotDefinition(const FString& IslandType)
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
}

void UFortLevelSaveComponent::LoadPlotFromMnemonic(const FUniqueNetIdRepl& UserId, const FString& Mnemonic)
{
#if WITH_SERVER_CODE
    if (!Natives::UFortLevelSaveComponent_LoadPlotFromMnemonic)
    {
        Log::Error(L"Creative: the island {} can't load: UFortLevelSaveComponent's mnemonic load wasn't found", Mnemonic.ToStdString());
        return;
    }
    if (!Natives::UFortLevelSaveComponent_LoadPlotFromMnemonicStripped)
    {
        Natives::UFortLevelSaveComponent_LoadPlotFromMnemonic(this, UserId, Mnemonic);
        return;
    }
    AFortVolume* const Volume = GetVolume();
    AActor* const VolumeActor = reinterpret_cast<AActor*>(Volume);
    const std::wstring Code = Mnemonic.ToStdString();
    Log::Info(L"Creative: Attempting to load plot from mnemonic {} into {}", Code, VolumeActor ? VolumeActor->GetName().ToStdString() : std::wstring(L"no volume"));
    UAsyncTaskQueue* const Queue = Volume && VolumeActor->Role == ROLE_Authority ? Volume->GetTaskQueue() : nullptr;
    // EBackupSaveState::InProgress: a checkpoint is being restored here.
    const bool bBusy = Queue && (!Queue->IsEmpty() || PendingLinkQueries.Contains(this) || (Member_RestoringState.IsAvailable() && RestoringState == 1));
    const wchar_t* const Error = !Queue ? L"not_authorized" : LinkPath(Mnemonic).IsEmpty() ? L"invalid_mnemonic" : bBusy ? L"queue_busy" : nullptr;
    if (Error)
    {
        Log::Warning(L"Creative: Rejecting plot load for mnemonic {}: {}", Code, Error);
        BroadcastResult(OnStartPlotLoadForUser, false, Error);
        return;
    }

    // 10.40's intact load (0x1FDF250) counts the load on the volume manager here, so the match doesn't start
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
        CheckInLoadedPlot();
    }
    StopPeriodicSaveTimer();
    bIsLoaded = false;
    BroadcastResult(OnStartPlotLoadForUser, true, L"");

    Queue->Add(this, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(this, &UFortLevelSaveComponent::ClearLevelRecordAsync));
    Queue->Add(Volume, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(Volume, &AFortVolume::SetVolumeStateAsync, uint8_t{ EVolumeState::ReadOnly }));
    Queue->Add(Volume, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(Volume, &AFortVolume::ClearVolumeOnServer));
    Queue->Add(this, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(this, &UFortLevelSaveComponent::SetAllowVolumeSavingAsync, false));
    LoadedPlot = nullptr;
    LoadedPlotInstanceId = FString();
    SetLoadedLinkData(std::string());
    if (UScriptStruct* const NetIdStruct = FUniqueNetIdRepl::StaticStruct())
    {
        // A published island has no owner here: everyone may play it, and nobody's edits are saved.
        FUniqueNetIdRepl& Owner = AccountIdOfOwner;
        NetIdStruct->DestroyStruct(&Owner);
        NetIdStruct->InitializeStruct(&Owner);
    }
    VolumeActor->ForceNetUpdate();
    Queue->Add(this, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(this, &UFortLevelSaveComponent::QueryLinkByMnemonicAsync, FString(Mnemonic)));
    Queue->Start(UAsyncTaskQueue::FOnQueueComplete::CreateUObject(this, &UFortLevelSaveComponent::OnPlotLoadComplete));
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

FMulticastScriptDelegate* UFortLevelSaveComponent::QueryLinkByMnemonicAsync(FString Mnemonic)
{
#if WITH_SERVER_CODE
    // 11.01 asks the online subsystem's links service; Core asks its backend's itself, as for the DSS (SidecarSys.cpp).
    PendingLinkQueries.Add(this);
    const FWeakObjectPtr WeakThis(this);
    const std::wstring Code = Mnemonic.ToStdString();
    BackendRequest::GetJson(std::format(L"link of the island {}", Code), LinkPath(Mnemonic).ToStdString(), FFortMcpConfig::DedicatedServerClientId,
        FFortMcpConfig::DedicatedServerClientSecret, [WeakThis, Component = this, Code](uint32_t Status, const std::string& Body)
    {
        GameThread::Enqueue([WeakThis, Component, Code, Status, Body]()
        {
            PendingLinkQueries.Remove(Component);
            if (UFortLevelSaveComponent* const This = static_cast<UFortLevelSaveComponent*>(WeakThis.Get()))
            {
                This->QueryLinkByMnemonicComplete(Code, Status, Body);
            }
        });
    });
    return &static_cast<FMulticastScriptDelegate&>(OnFinishedReadingMnemonicLink);
#else
    return nullptr;
#endif
}

void UFortLevelSaveComponent::QueryLinkByMnemonicComplete(const std::wstring& Mnemonic, uint32_t Status, const std::string& LinkJson)
{
#if WITH_SERVER_CODE
    AFortVolume* const Volume = GetVolume();
    UAsyncTaskQueue* const Queue = Volume ? Volume->GetTaskQueue() : nullptr;
    const bool bFound = Status == 200 && !LinkJson.empty();
    const FString IslandType = bFound ? LinkText(LinkJson, "islandType") : FString();
    const FString FilePath = bFound ? LinkText(LinkJson, "_filePath") : FString();
    UFortCreativeRealEstatePlotItemDefinition* const Definition = IslandType.IsEmpty() ? nullptr : FindPlotDefinition(IslandType);
    const wchar_t* const Error = !Queue ? L"invalid_owner" : !bFound || FilePath.IsEmpty() ? L"invalid_link_entry" : IslandType.IsEmpty() ? L"missing_island_type"
        : !Definition ? L"invalid_plot_definition" : nullptr;
    if (Error)
    {
        Log::Error(L"Creative: QueryLinkByMnemonic failed {} ({}, HTTP {}, islandType \"{}\")", Error, Mnemonic, Status, IslandType.ToStdString());
        // As 11.01: CloudLoadFinished empties the queue and ends the load, then the step itself ends.
        FinishPlotLoad(false, Error);
        BroadcastResult(OnFinishedReadingMnemonicLink, false, Error);
        return;
    }
    SetLoadedLinkData(LinkJson);
    reinterpret_cast<AActor*>(Volume)->ForceNetUpdate();
    Log::Info(L"Creative: the island {} is {} on {}", Mnemonic, FilePath.ToStdString(), IslandType.ToStdString());
    if (!QueuePlayset(Queue, Volume, &static_cast<const TAssetPtr<UObject>&>(Definition->BasePlayset)))
    {
        Log::Warning(L"Creative: {} streams no playset for the island {}", reinterpret_cast<AActor*>(Volume)->GetName().ToStdString(), Mnemonic);
    }
    Queue->Add(this, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(this, &UFortLevelSaveComponent::LoadFromMnemonicLinkAsync, FString(FilePath)));
    // 11.01 queues one more step after the apply (0x15755C0 calls 0x15754B0), which OnPlotLoadComplete's Ready state runs too.
    Queue->Add(this, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(this, &ULevelSaveBaseComponent::ApplySaveToWorldAsync, false));
    BroadcastResult(OnFinishedReadingMnemonicLink, true, L"");
#endif
}

FMulticastScriptDelegate* UFortLevelSaveComponent::LoadFromMnemonicLinkAsync(FString FilePath)
{
#if WITH_SERVER_CODE
    // USidecarDss::DssDownload's request (11.01 0xC77C10; stripped with it in 11.10): the file as it is, without its lock.
    const FWeakObjectPtr WeakThis(this);
    const std::wstring File = FilePath.ToStdString();
    Log::Info(L"Creative: Loading cloud save {} from {}", DescribeLoadedIsland(), File);
    BackendRequest::GetJson(std::format(L"DSS download of {}", File), std::format(L"/api/dss/v1/{}/{}", CreativeAppName, File), FFortMcpConfig::DedicatedServerClientId,
        FFortMcpConfig::DedicatedServerClientSecret, [WeakThis, File](uint32_t Status, const std::string& Body)
    {
        GameThread::Enqueue([WeakThis, File, Status, Body]()
        {
            UFortLevelSaveComponent* const This = static_cast<UFortLevelSaveComponent*>(WeakThis.Get());
            if (!This)
            {
                return;
            }
            if (Status != 200)
            {
                Log::Error(L"Creative: Failed to read user file {} with error HTTP {}!", File, Status);
                This->FinishPlotLoad(false, L"download_failed");
                return;
            }
            if (Body.empty())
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

void UFortLevelSaveComponent::SetLoadedLinkData(const std::string& LinkJson)
{
#if WITH_SERVER_CODE
    if (!Member_LoadedLinkData.IsAvailable() || !FCreativeLoadedLinkData::HasLocalizedDescription() || !FCreativeLoadedLinkData::HasCreator() || !FLocalizedStringPair::StaticStruct())
    {
        return;
    }
    // The members 11.01's fills, from the link and its metadata; the alt_* texts (other locales) and the video are left
    // out, as Core-Backend's links have none.
    FCreativeLoadedLinkData& Link = LoadedLinkData;
    const FString Locale = LinkText(LinkJson, "locale");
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
    SetText(Link.LinkTitle, LinkText(LinkJson, "title"));
    SetText(Link.LinkTagline, LinkText(LinkJson, "tagline"));
    SetText(Link.IslandIntroduction, LinkText(LinkJson, "introduction"));
    const FString Creator = LinkText(LinkJson, "creatorName");
    const FString SupportCode = LinkText(LinkJson, "supportCode");
    const FString OriginalAuthor = LinkText(LinkJson, "originalAuthor");
    Link.Mnemonic = LinkText(LinkJson, "mnemonic");
    Link.Version = LinkJson.empty() ? -1 : std::atoi(BackendRequest::JsonField(LinkJson, "version").c_str());
    Link.CreatorName = Creator;
    Link.SupportCode = SupportCode.IsEmpty() ? Creator : SupportCode;
    Link.LinkYoutubeId = FString();
    Link.ImageUrl = LinkText(LinkJson, "image_url");
    Link.IslandType = LinkText(LinkJson, "islandType");
    Link.QuestContextTag = LinkText(LinkJson, "questContextTag");
    Link.AccountId = OriginalAuthor.IsEmpty() ? LinkText(LinkJson, "accountId") : OriginalAuthor;
#endif
}

std::wstring UFortLevelSaveComponent::DescribeLoadedIsland() const
{
    return (static_cast<UFortCreativeRealEstatePlotItem*>(LoadedPlot) ? GetCloudSaveFileName() : GetLoadedMnemonic()).ToStdString();
}

void UFortLevelSaveComponent::LoadPlotFromMnemonicHK(UFortLevelSaveComponent* This, const FUniqueNetIdRepl& UserId, const FString& Mnemonic)
{
    This->LoadPlotFromMnemonic(UserId, Mnemonic);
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
        Log::Error(L"Finder: UFortLevelSaveComponent::BeginPlay (0x{:X}) has the stripped LoadPlotFromMnemonic inlined, but not 12.10's shape ({} code lookups, {} broadcasts of "
            L"OnStartPlotLoadForUser, mnemonic in the frame {}), so featured rifts don't load", BeginPlay - Finder::ImageBase(), Lookups.Num(), Broadcasts, bSameMnemonic);
        return false;
    }
    Natives::UFortLevelSaveComponent_BeginPlayMnemonicFromResult = MnemonicDisp - ResultDisp;
    if (!Hooks::RedirectCall(L"UFortLevelSaveComponent::BeginPlay's inlined LoadPlotFromMnemonic", reinterpret_cast<uint8_t*>(BroadcastSite),
        reinterpret_cast<void*>(&InlinedLoadPlotFromMnemonicHK)))
    {
        return false;
    }
    const uintptr_t Base = Finder::ImageBase();
    Log::Info(L"Finder: UFortLevelSaveComponent::BeginPlay (0x{:X}) inlines the stripped LoadPlotFromMnemonic, restored at its broadcast 0x{:X} (code lookups at 0x{:X}, 0x{:X}, 0x{:X}; "
        L"the mnemonic {:+#x} from the result)", BeginPlay - Base, BroadcastSite - Base, Lookups[0] - Base, Lookups[1] - Base, Lookups[2] - Base,
        Natives::UFortLevelSaveComponent_BeginPlayMnemonicFromResult);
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
    const std::vector<uintptr_t> Refusals = Load ? Finder::StringRefs(L"not_authorized") : std::vector<uintptr_t>();
    if (std::none_of(Refusals.begin(), Refusals.end(), [Load](uintptr_t Reference) { return Finder::FunctionStart(Reference) == Load; })
        || !Finder::StringRefs(L"invalid_mnemonic").empty() || !Finder::StringRefs(L"Starting QueryLinkByMnemonicComplete").empty())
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
    const bool bRestored = AppliesSaveAsQueueStep() && Clear && Natives::AFortVolume_SetVolumeStateAsync && Natives::UAsyncTaskQueue_IsEmpty && Natives::ULevelSaveRecord_ReadFromBuffer;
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
    const std::wstring Parts = std::format(L"ClearLevelRecordAsync 0x{:X}, AFortVolume::SetVolumeStateAsync 0x{:X}, UAsyncTaskQueue::IsEmpty 0x{:X}, island loading flag {}", Address(Clear),
        Address(reinterpret_cast<uintptr_t>(Natives::AFortVolume_SetVolumeStateAsync)), Address(reinterpret_cast<uintptr_t>(Natives::UAsyncTaskQueue_IsEmpty)),
        Natives::UFortLevelSaveComponent_UserIslandLoadingOffset > 0 ? std::format(L"+0x{:X}", Natives::UFortLevelSaveComponent_UserIslandLoadingOffset) : std::wstring(L"not found"));
    if (!Calls)
    {
        Log::Error(L"Finder: UFortLevelSaveComponent::LoadPlotFromMnemonic (0x{:X}) is stripped and {}, so featured rifts don't load: {}", Address(Load),
            bRestored ? L"its call in BeginPlay wasn't found" : L"a part of its restored load is missing", Parts);
        return;
    }
    Log::Info(L"Finder: UFortLevelSaveComponent::LoadPlotFromMnemonic (0x{:X}) is stripped, restored in its {} call(s): {}", Address(Load), Calls, Parts);
#endif
}

void UFortLevelSaveComponent::RefreshCheckpointDate()
{
#if WITH_SERVER_CODE
    // Core-Backend's DSS answers ?info=true with the file's last write (updatedUnixMs), not its bytes; no checkpoint is
    // a 404 (an expected answer, not logged as a failure). No checkpoint is FDateTime::MaxValue, as the game has it (PongooDev/CoreV2#489): 7.10 sets that in the
    // component's constructor (0xF580F0), as a load starts (0xF7DF50), on a reset (0xF88310) and when the island's file
    // has no "checkpoint-at" meta (0xF80920). The island menu (UFortCreativePublishOptions, 0x30A46E0) shows
    // "N Days ago" from UtcNow minus the date and hides the restore row when that is negative; an empty date (0 ticks,
    // 0001-01-01) read as 739,936 days ago.
    if (!Member_LastCheckpointDateUtc.IsAvailable() || !Member_BackupSaveState.IsAvailable())
    {
        return;
    }
    const std::wstring File = GetCheckpointFileName().ToStdString();
    if (File.empty())
    {
        return;
    }
    const FWeakObjectPtr WeakThis(this);
    BackendRequest::GetJson(std::format(L"checkpoint date of {}", File), std::format(L"/api/dss/v1/creative/{}?info=true", File),
        FFortMcpConfig::DedicatedServerClientId, FFortMcpConfig::DedicatedServerClientSecret, [WeakThis](uint32_t Status, const std::string& Body)
    {
        const long long UnixMs = Status == 200 ? std::atoll(BackendRequest::JsonField(Body, "updatedUnixMs").c_str()) : 0;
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
    Volume->ForceNetUpdate();
#endif
}

void UFortLevelSaveComponent::UpdatePlotPermissionsFromPlot()
{
#if WITH_SERVER_CODE
    // 7.30 moved an island's permissions onto its plot item (PermissionData) and the component (PlotPermissions); the
    // game's own completion of a change (OnModifyCreativePlotPermissionsComplete) sets PlotPermissions, and nothing left
    // in the build sets it from the plot as the island loads (the load is stripped). Without it a reloaded island kept the
    // last island's permissions, or the default Private (PongooDev/CoreV2#874).
    UFortCreativeRealEstatePlotItem* Plot = LoadedPlot;
    UScriptStruct* Struct = FFortCreativePlotPermissionData::StaticStruct();
    if (!Plot || !Struct || !HasPlotPermissions() || !UFortCreativeRealEstatePlotItem::HasPermissionData())
    {
        return;
    }
    FFortCreativePlotPermissionData& IslandPermissions = PlotPermissions;
    const FFortCreativePlotPermissionData& PlotPermissionData = Plot->PermissionData;
    Struct->CopyScriptStruct(&IslandPermissions, &PlotPermissionData);
#endif
}

void UFortLevelSaveComponent::LoadPlotForUser(const FUniqueNetIdRepl& UserId, UFortCreativeRealEstatePlotItem* PlotItem)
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
    const std::wstring User = UserId.ToString().ToStdString();
    if (!UserId.IsValid())
    {
        Log::Warning(L"Creative: Rejecting plot load for user {}: {}", User, L"invalid user");
        return;
    }
    if (!PlotItem)
    {
        Log::Warning(L"Creative: Rejecting plot load for user {}. (plot {} not found)", User, L"None");
        return;
    }
    if (static_cast<UObject*>(RestrictedPlotDefinition))
    {
        // The hub's featured islands: a plot of their own, no player's.
        Log::Warning(L"Creative: Unable to load plot for user {}, requested plot doesn't match plot restriction.", User);
        return;
    }
    UAsyncTaskQueue* Queue = UAsyncTaskQueue::IsAvailable() ? Volume->GetTaskQueue() : nullptr;
    if (!Queue || !Natives::AFortVolume_ClearVolumeOnServer || !Natives::UFortLevelSaveComponent_ResetLevelRecord || !Natives::ULevelSaveRecord_NotifyFinishedRead
        || !Natives::UFortLevelSaveComponent_LoadPlaysetAsync || !Natives::UPlaysetLevelStreamComponent_LoadPlaysetAsyncNoCallback
        || (!Natives::UPlaysetLevelStreamComponent_UnloadPlaysetAsyncNoCallback && !Natives::UPlaysetLevelStreamComponent_UnloadPlayset))
    {
        Log::Error(L"Creative: {}'s island {} can't load: the volume's task queue or one of the island's steps wasn't found (see the \"Finder: Creative's island load\" line)",
            User, PlotItem->GetItemId().ToStdString());
        return;
    }

    // The island the volume had is saved and checked in first; its actors go with the load's first step.
    if (UFortCreativeRealEstatePlotItem* Previous = LoadedPlot; Previous && Previous != PlotItem)
    {
        CheckInLoadedPlot();
    }
    StopPeriodicSaveTimer();
    if (UScriptStruct* NetIdStruct = FUniqueNetIdRepl::StaticStruct())
    {
        NetIdStruct->CopyScriptStruct(&static_cast<FUniqueNetIdRepl&>(AccountIdOfOwner), &UserId);
    }
    LoadedPlot = PlotItem;
    LoadedPlotInstanceId = PlotItem->GetItemId();
    UpdateLoadedLinkDataFromPlot();
    UpdatePlotPermissionsFromPlot();
    bIsLoaded = false;
    // A published island entered at this rift before left the volume unsavable (LoadPlotFromMnemonic, the build's own too).
    SetAllowVolumeSavingAsync(true);
    reinterpret_cast<AActor*>(Volume)->ForceNetUpdate();

    Log::Info(L"Creative: Attempting to load playset plot for user {}, cloudsave={}.", User, GetCloudSaveFileName().ToStdString());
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
    if (!QueuePlayset(Queue, Volume, PlotItem->GetBasePlayset()))
    {
        Log::Warning(L"Creative: {}'s island streams no playset: the volume {} has {}", User, Volume->GetName().ToStdString(),
            !UPlaysetLevelStreamComponent::GetForActor(reinterpret_cast<AActor*>(Volume)) ? L"no UPlaysetLevelStreamComponent" : L"bLoadPlaysetFromPlot off");
    }
    // Then the island's file: its end (CloudLoadFinished) finds the queue empty and finishes the load.
    Queue->Add(this, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(this, &UFortLevelSaveComponent::LoadFromDssAsync));
    if (AppliesSaveAsQueueStep())
    {
        // 10.40+ as BeginRestrictedPlotLoad (11.00 CL-9562734 0x1736BA0): the record applied by the last step, which
        // waits for its spawn, and OnPlotLoadComplete once the queue is empty. The step runs inside CloudLoadFinished's
        // broadcast (the queue moves on synchronously), so CloudLoadFinished still finds the queue empty and ends the
        // load; the completion ends it again once the record has spawned, as the game's own load does.
        Queue->Add(this, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(this, &ULevelSaveBaseComponent::ApplySaveToWorldAsync, false));
        Queue->Start(UAsyncTaskQueue::FOnQueueComplete::CreateUObject(this, &UFortLevelSaveComponent::OnPlotLoadComplete));
    }
    else
    {
        Queue->Start();
    }
#endif
}

bool UFortLevelSaveComponent::QueuePlayset(UAsyncTaskQueue* Queue, AFortVolume* Volume, const TAssetPtr<UObject>* Playset)
{
    // The island's own level, as BeginRestrictedPlotLoad queues a featured island's (bLoadPlaysetFromPlot): a playset the
    // stream component already holds is set again (it is loaded), another one replaces the streamed one (the old level
    // out, the plot's playset loaded and the volume's, its level in).
    UPlaysetLevelStreamComponent* const Stream = UPlaysetLevelStreamComponent::GetForActor(reinterpret_cast<AActor*>(Volume));
    if (!Stream || !LoadsPlaysetFromPlot())
    {
        return false;
    }
    const FString PlaysetPath = Playset && Playset->ToStringReference().IsValid() ? Playset->ToStringReference().ToString() : FString();
    UObject* const Current = Stream->CurrentPlayset;
    if (Current && !PlaysetPath.IsEmpty() && Current->GetPathName().Equals(PlaysetPath, ESearchCase::IgnoreCase))
    {
        Stream->SetPlayset(Current);
        return true;
    }
    if (Current)
    {
        Queue->Add(reinterpret_cast<UObject*>(Stream),
            UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(Stream, &UPlaysetLevelStreamComponent::UnloadPlaysetAsyncNoCallback));
    }
    if (Natives::UFortLevelSaveComponent_LoadPlaysetAsyncTakesPlayset)
    {
        // 7.10+: the plot's playset is the step's payload, as BeginRestrictedPlotLoad binds it (7.20 0x1068AF0).
        const FSoftObjectPtr PlaysetToLoad = Playset ? FSoftObjectPtr(*Playset) : FSoftObjectPtr();
        Queue->Add(this, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(this, &UFortLevelSaveComponent::LoadPlaysetAsync, PlaysetToLoad));
    }
    else
    {
        Queue->Add(this, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(this, &UFortLevelSaveComponent::LoadPlaysetAsync));
    }
    Queue->Add(reinterpret_cast<UObject*>(Stream),
        UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(Stream, &UPlaysetLevelStreamComponent::LoadPlaysetAsyncNoCallback));
    return true;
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

FMulticastScriptDelegate* UFortLevelSaveComponent::LoadFromDssAsync()
{
#if WITH_SERVER_CODE
    const std::wstring User = AccountIdOfOwner.ToString().ToStdString();
    const FString FileName = GetCloudSaveFileName();
    AActor* Volume = GetOwner();
    UWorld* World = Volume ? Volume->GetWorld() : nullptr;
    UFortGameInstance* GameInstance = World && UFortGameInstance::HasSidecarSys() ? Cast<UFortGameInstance>(reinterpret_cast<UObject*>(static_cast<UGameInstance*>(World->OwningGameInstance))) : nullptr;
    USidecarSys* Sidecar = GameInstance ? static_cast<USidecarSys*>(GameInstance->SidecarSys) : nullptr;
    if (!Sidecar)
    {
        // The step ends on the next tick, once the queue waits for it.
        Log::Error(L"Creative: Unable to get sidecar when loading cloud save {} for user {}", FileName.ToStdString(), User);
        if (World)
        {
            const FWeakObjectPtr WeakThis(this);
            World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis]()
            {
                if (UFortLevelSaveComponent* This = static_cast<UFortLevelSaveComponent*>(WeakThis.Get()))
                {
                    This->FinishPlotLoad(false, L"no_sidecar");
                }
            }));
        }
        return &static_cast<FMulticastScriptDelegate&>(OnFinishedLoadingCloudFiles);
    }

    const FWeakObjectPtr WeakThis(this);
    const FWeakObjectPtr WeakPlot(reinterpret_cast<UObject*>(static_cast<UFortCreativeRealEstatePlotItem*>(LoadedPlot)));
    Sidecar->Checkout(FString(CreativeAppName), FileName, USidecarSys::GetCheckoutPid(), true,
        [WeakThis, WeakPlot, User, File = FileName.ToStdString()](bool bCheckedOut, uint32_t Status, const std::string& Contents)
    {
        UFortLevelSaveComponent* This = static_cast<UFortLevelSaveComponent*>(WeakThis.Get());
        if (!This)
        {
            return;
        }
        UObject* Plot = WeakPlot.Get();
        if (!Plot || reinterpret_cast<UObject*>(static_cast<UFortCreativeRealEstatePlotItem*>(This->LoadedPlot)) != Plot)
        {
            // Another island took the volume meanwhile (its steps wait behind this one) or the player left: the step
            // ends without touching the volume, and the queue goes on.
            Log::Info(L"Creative: {}'s island {} was unloaded while it loaded; its file isn't read", User, File);
            FAsyncTaskResultStorage Ended(false, L"plot_unloaded");
            if (Ended.IsValid())
            {
                const FMulticastScriptDelegate& OnLoaded = This->OnFinishedLoadingCloudFiles;
                OnLoaded.ProcessMulticastDelegate(&Ended.Get());
            }
            return;
        }
        if (!bCheckedOut)
        {
            Log::Error(L"Creative: Failed to read user file {} - {} with error HTTP {}!", File, User, Status);
            This->FinishPlotLoad(false, L"checkout_failed");
            return;
        }
        if (Contents.empty())
        {
            This->LoadFromDefault(Status);
            return;
        }
        This->FinalizeDownload(Contents);
    });
    return &static_cast<FMulticastScriptDelegate&>(OnFinishedLoadingCloudFiles);
#else
    return nullptr;
#endif
}

void UFortLevelSaveComponent::FinalizeDownload(const std::string& Contents)
{
#if WITH_SERVER_CODE
    const std::wstring User = AccountIdOfOwner.ToString().ToStdString();
    const std::wstring File = DescribeLoadedIsland();
    Log::Info(L"Creative: Successfully downloaded {} - {}.", File, User);
    // A new record of the volume's for the island (the last one goes with its bindings), read from the file, then the
    // read's own end: the records tidied and OnFinishedRead, which the component answers (OnFinishedRecordRead:
    // bValidRecord, so the island saves; on 7.00 the record applied when bApplySaveAfterLoad).
    ConstructNewLevelRecord(GetOwner());
    ULevelSaveRecord* Record = LevelRecord;
    Log::Info(L"Creative: Loading level record of size {}", Contents.size());
    if (!Record || !Record->ReadFromBuffer(Contents))
    {
        // No OnFinishedRead: the record stays invalid, so nothing overwrites the player's file.
        Log::Error(L"Creative: {}'s island {} ({} bytes) couldn't be read into the volume's record ({})", User, File, Contents.size(),
            !Record ? L"no record" : Natives::ULevelSaveRecord_ReadFromBuffer ? L"its header doesn't read, or ULevelSaveRecord::ReadFromArchive failed" : L"ULevelSaveRecord::ReadFromBuffer not found");
        FinishPlotLoad(false, L"read_failed");
        return;
    }
    if (static_cast<UFortCreativeRealEstatePlotItem*>(LoadedPlot))
    {
        BindRecordSpawned();
    }
    Record->NotifyFinishedRead(true);
    if (AppliesSaveAsQueueStep())
    {
        LogIslandApply(this, L"is read, its record goes to the world as the load's next step");
        LogIslandApplyLater(this);
    }
    else if (!AppliesSaveAfterLoad())
    {
        LogIslandApply(this, L"is read, its record goes to the world");
        ApplySaveToWorld();
        PrioritizePlayersRecord();
        LogIslandApply(this, L"was handed to the volume manager");
        LogIslandApplyLater(this);
    }
    FinishPlotLoad(true, L"");
#endif
}

void UFortLevelSaveComponent::LoadFromDefault(uint32_t Status)
{
#if WITH_SERVER_CODE
    // A new island: the record of its playset (the game's own reset of the record, which the reset's step of the same name
    // calls: the volume's playset's record, else a new one, valid), applied as the reset applies it.
    Log::Info(L"Creative: No cloud save found. Loading default record for user {} cloudsave={} - {}.", AccountIdOfOwner.ToString().ToStdString(),
        GetCloudSaveFileName().ToStdString(), Status);
    ResetLevelRecord();
    BindRecordSpawned();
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
        LogIslandApply(this, L"is new, its playset's record goes to the world as the load's next step");
        LogIslandApplyLater(this);
        FinishPlotLoad(true, L"");
        return;
    }
    // The island settings live on the volume (its mutator list's PropertyOverrideArray, which the island's settings
    // machine fills through its volume link as its record spawns it) and outlive the island: a new island with no
    // settings of its own kept the last island's (#794, 10.10; a 10.40 default load broadcast no OnSettingsChanged, so
    // the volume kept the last island's time of day override). Back to the defaults before the record is applied, by
    // the list's own writer.
    ResetIslandSettings();
    LogIslandApply(this, L"is new, its playset's record goes to the world");
    ApplySaveToWorld();
    PrioritizePlayersRecord();
    LogIslandApply(this, L"was handed to the volume manager");
    LogIslandApplyLater(this);
    FinishPlotLoad(true, L"");
#endif
}

void UFortLevelSaveComponent::ResetIslandSettings()
{
    AActor* const Volume = GetOwner();
    const TArray<UActorComponent*> Lists = Volume && UFortMutatorListComponent::StaticClass() && UFortMutatorListComponent::FindStaticFunction_SetPropertyOverrides()
        ? Volume->GetComponentsByClass(UFortMutatorListComponent::StaticClass()) : TArray<UActorComponent*>();
    if (Lists.Num() > 0)
    {
        static_cast<UFortMutatorListComponent*>(Lists[0])->SetPropertyOverrides(TMap<FString, FString>());
    }
}

namespace
{
    // Core's native on UFortLevelSaveComponent with FinishSpawningDelegate's signature.
    UFunction* RecordSpawnedHandler = nullptr;

    DEFINE_FUNCTION(ExecHandleRecordSpawned)
    {
        P_FINISH;
        P_NATIVE_BEGIN;
        static_cast<UFortLevelSaveComponent*>(Context)->HandleRecordSpawned();
        P_NATIVE_END;
    }
}

void UFortLevelSaveComponent::BindRecordSpawned()
{
#if WITH_SERVER_CODE
    // 8.50 and later; before it the record keeps the machine among its other actors (8.20), and Core leaves it alone.
    UClass* const RecordClass = ULevelSaveRecord::StaticClass();
    ULevelSaveRecord* const Record = LevelRecord;
    if (!Record || !RecordClass || !ULevelSaveRecord::HasVolumeInfoActorRecords() || !AFortMinigameSettingsBuilding::StaticClass())
    {
        return;
    }
    if (!RecordSpawnedHandler)
    {
        const UProperty* Spawning = RecordClass->FindPropertyByName(FName(L"FinishSpawningDelegate", FNAME_Find));
        const UFunction* Signature = Spawning && Spawning->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty)
            ? static_cast<UFunction*>(static_cast<const UMulticastDelegateProperty*>(Spawning)->SignatureFunction) : nullptr;
        RecordSpawnedHandler = Signature && Finder::ResolveClassFunctionMap()
            ? StaticClass()->AddNativeFunction(L"HandleRecordSpawned", &ExecHandleRecordSpawned, Signature) : nullptr;
        if (!RecordSpawnedHandler)
        {
            Log::Error(L"Creative: an island saved without its settings machine stays without one (FinishSpawningDelegate's signature or UClass::FuncMap not found)");
            return;
        }
    }
    FMulticastScriptDelegate& Spawned = Record->FinishSpawningDelegate;
    Spawned.AddUniqueDynamic(this, RecordSpawnedHandler->GetFName());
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

// Core's (#910). The island menu's GAME and UI tabs (EUFortMatchmakingKnobsDataSource GameMode and UISettings) both read
// the island's settings machine: UFortMatchmakingKnobsModal::SetListDataSource (11.01 0x3CE7F70) sends both to
// SetInScrimmage (0x3CE7230), which takes UFortMinigameVolumeComponent::CurrentMinigameSettingsMachine's options. An island
// without a machine leaves both with no options of their own, so they show the same list and change nothing.
// The machine only comes from the island's record (VolumeInfoActorRecords): a new island's is its playset's LevelSaveRecord's.
// The client paks strip those records, so a new island on a server without the server assets pak got ResetLevelRecord's
// empty one (11.10 0x18C5020: no playset record, ConstructNewLevelRecord), and every save since has no machine either; the
// saves of 8.50+ islands that 8.20 to 8.40 wrote (#661) lack it the same way. Such an island gets a machine with the default
// settings, which its record takes, so its next save has it. Epic's server had every record and no place for this.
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
    const std::wstring Island = GetCloudSaveFileName().ToStdString();
    // The settings live in the volume's mutator list, where the last island's are left when no machine brings its own.
    ResetIslandSettings();
    AFortMinigameSettingsBuilding* const Machine = AFortMinigameSettingsBuilding::SpawnForVolume(Volume);
    if (!Machine)
    {
        Log::Error(L"Creative: the island {} in {} has no settings machine and none could be spawned, so its GAME and UI settings stay empty", Island, Volume->GetName().ToStdString());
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
    // The volume manager registers the actors that enter the volume; this one by hand where it didn't.
    if (VolumeInfo.Num() <= RecordsBefore)
    {
        RegisterNewActor(Machine);
    }
    Log::Info(L"Creative: the island {} in {} was saved without its settings machine ({} in its record), so it gets one with the default settings: {} ({} in its record now, "
        L"so its next save keeps it)", Island, Volume->GetName().ToStdString(), RecordsBefore, Machine->GetName().ToStdString(), VolumeInfo.Num());
#endif
}

bool UFortLevelSaveComponent::AppliesSaveAsQueueStep()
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

void UFortLevelSaveComponent::ResetLevelRecord()
{
    if (Natives::UFortLevelSaveComponent_ResetLevelRecord)
    {
        Natives::UFortLevelSaveComponent_ResetLevelRecord(this);
    }
}

namespace
{
    // Core's native on UFortLevelSaveComponent with OnFinishedReadingCloudFiles' signature (HandleRestrictedPlotLoaded).
    UFunction* RestrictedPlotLoadedHandler = nullptr;
    // The featured island spaces with no restricted load to wait for whose fallback is already queued: the playlist's
    // levels each tell when they are shown.
    TSet<const UFortLevelSaveComponent*> FeaturedFallbacksQueued;

    DEFINE_FUNCTION(ExecHandleRestrictedPlotLoaded)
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

    const TArray<FString>* FeaturedCodes()
    {
        UFortRuntimeOptions* Options = UFortRuntimeOptions::HasCuratedLinkCodes() ? UFortRuntimeOptions::GetMutable() : nullptr;
        if (!Options)
        {
            return nullptr;
        }
        TArray<FString>& Codes = Options->CuratedLinkCodes;
        return &Codes;
    }
}

bool UFortLevelSaveComponent::UsesCuratedHubDefault() const
{
    UObject* const Definition = RestrictedPlotDefinition;
    UClass* const DefinitionClass = UFortCreativeRealEstatePlotItemDefinition::StaticClass();
    return bCuratedHub && bAutoLoadFromRestrictedPlotDefinition && Definition && DefinitionClass && Definition->IsA(DefinitionClass)
        && reinterpret_cast<UFortCreativeRealEstatePlotItemDefinition*>(Definition)->InitialSaveFileName.IsEmpty();
}

bool UFortLevelSaveComponent::LacksFeaturedCode() const
{
    const TArray<FString>* Codes = FeaturedCodes();
    if (!Codes || !Member_LinkCodeNumberToAutoLoad.IsAvailable() || bCuratedHub)
    {
        return false;
    }
    const int32_t Index = LinkCodeNumberToAutoLoad;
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
        const bool bHub = Component->UsesCuratedHubDefault();
        const bool bFeatured = !bHub && Component->LacksFeaturedCode();
        if (!bHub && !bFeatured)
        {
            continue;
        }
        UObject* const Definition = Component->RestrictedPlotDefinition;
        const std::wstring VolumeName = Volume->GetName().ToStdString();
        // The BeginPlay's restricted load (the hub, FortVolumeActor17-20) fails at its title file: wait for it.
        if (bHub || (Definition && Component->bAutoLoadFromRestrictedPlotDefinition))
        {
            if (!RestrictedPlotLoadedHandler)
            {
                const UProperty* Reading = Class->FindPropertyByName(FName(L"OnFinishedReadingCloudFiles", FNAME_Find));
                const UFunction* Signature = Reading && Reading->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty)
                    ? static_cast<UFunction*>(static_cast<const UMulticastDelegateProperty*>(Reading)->SignatureFunction) : nullptr;
                RestrictedPlotLoadedHandler = Signature && Finder::ResolveClassFunctionMap()
                    ? Class->AddNativeFunction(L"HandleRestrictedPlotLoaded", &ExecHandleRestrictedPlotLoaded, Signature) : nullptr;
                if (!RestrictedPlotLoadedHandler)
                {
                    Log::Error(L"Creative: the hub's island spaces' default loads can't be bound (OnFinishedReadingCloudFiles' signature or UClass::FuncMap not found)");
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
                Log::Info(L"Creative: {} is the curated hub, its plot {} has no title file; the hub loads its playset's record if no featured hub loads",
                    VolumeName, Definition->GetName().ToStdString());
            }
            else
            {
                Log::Info(L"Creative: the featured island space {} has no code (index {} of {}); if its plot {}'s title file doesn't load, it loads a featured code or the plot's own record",
                    VolumeName, static_cast<int32_t>(Component->LinkCodeNumberToAutoLoad), FeaturedCodes()->Num(), Definition->GetName().ToStdString());
            }
            continue;
        }
        // FortVolumeActor21-22: a code only, so their BeginPlay queued nothing.
        if (FeaturedFallbacksQueued.Contains(Component))
        {
            continue;
        }
        FeaturedFallbacksQueued.Add(Component);
        const FWeakObjectPtr WeakComponent(Component);
        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakComponent]()
        {
            if (UFortLevelSaveComponent* This = static_cast<UFortLevelSaveComponent*>(WeakComponent.Get()))
            {
                This->LoadFeaturedIslandFallback();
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
    // next tick, with the queue idle.
    if (bSucceeded || ErrorCode.ToStdString() != L"enumerate_title_file_not_found" || !RestrictedPlotLoadedHandler)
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
            This->LoadRestrictedPlotFromDefault();
        }
        else
        {
            This->LoadFeaturedIslandFallback();
        }
    }));
#endif
}

void UFortLevelSaveComponent::LoadFeaturedIslandFallback()
{
#if WITH_SERVER_CODE
    AActor* const Volume = GetOwner();
    const std::wstring VolumeName = Volume ? Volume->GetName().ToStdString() : std::wstring(L"?");
    const TArray<FString>* Codes = FeaturedCodes();
    if (bIsLoaded || !Codes || !Member_LinkCodeNumberToAutoLoad.IsAvailable())
    {
        return;
    }
    // A featured code again, by the space's index: what the component's BeginPlay does with its own (the mnemonic load
    // with the space's owner, none). A player can still put another island in through the rift's Enter Code.
    const int32_t Index = LinkCodeNumberToAutoLoad;
    if (Codes->Num() > 0 && Index >= 0 && Natives::UFortLevelSaveComponent_LoadPlotFromMnemonic)
    {
        const FString Code = (*Codes)[Index % Codes->Num()];
        Log::Info(L"Creative: the featured island space {} (index {}) has no code of its own, so it loads the featured island {} ({} featured)",
            VolumeName, Index, Code.ToStdString(), Codes->Num());
        LoadPlotFromMnemonic(AccountIdOfOwner, Code);
        return;
    }
    if (RestrictedPlotDefinition)
    {
        LoadRestrictedPlotFromDefault();
        return;
    }
    Log::Warning(L"Creative: the featured island space {} (index {}) has no code and no plot of its own, so its rift stays shut: publish an island for it", VolumeName, Index);
#endif
}

void UFortLevelSaveComponent::LoadRestrictedPlotFromDefault()
{
#if WITH_SERVER_CODE
    AFortVolume* const Volume = GetVolume();
    UAsyncTaskQueue* const Queue = Volume && UAsyncTaskQueue::IsAvailable() ? Volume->GetTaskQueue() : nullptr;
    if (!Queue || bIsLoaded)
    {
        return;
    }
    const std::wstring VolumeName = reinterpret_cast<AActor*>(Volume)->GetName().ToStdString();
    ResetLevelRecord();
    ULevelSaveRecord* const Record = LevelRecord;
    if (!Record)
    {
        Log::Error(L"Creative: {}'s playset gave no record, so it keeps only its level", VolumeName);
        return;
    }
    Record->NotifyFinishedRead(true);
    LogIslandApply(this, bCuratedHub ? L"is the curated hub with no featured hub, its playset's record goes to the world"
        : L"is a featured island space with no featured island, its playset's record goes to the world");
    LogIslandApplyLater(this);
    Queue->Add(this, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(this, &ULevelSaveBaseComponent::ApplySaveToWorldAsync, false));
    Queue->Start(UAsyncTaskQueue::FOnQueueComplete::CreateUObject(this, &UFortLevelSaveComponent::OnPlotLoadComplete));
    Log::Info(L"Creative: {} has no title file for its plot, so it loads its playset's own record ({})", VolumeName, Record->GetName().ToStdString());
#endif
}

void UFortLevelSaveComponent::FinishPlotLoad(bool bSucceeded, const FString& ErrorCode)
{
#if WITH_SERVER_CODE
    // The game's own end of a load: CloudLoadFinished(Result) broadcasts OnFinishedLoadingCloudFiles (the queue's step
    // ends) and, the queue empty, finishes it (bIsLoaded, the volume Ready, the rift told). The island is then saved on
    // the component's timer, by the game's own SaveOutLevelRecord (0xF5B8F0: the DSS upload).
    UFortCreativeRealEstatePlotItem* const Plot = LoadedPlot;
    // Named first: CloudLoadFinished empties the link of a load that failed.
    const std::wstring Island = DescribeLoadedIsland();
    FAsyncTaskResultStorage Result(bSucceeded, ErrorCode);
    Reflection::FParams Params(FindStaticFunction_CloudLoadFinished(), true);
    if (Result.IsValid() && Params.CopyStruct(L"Result", &Result.Get()))
    {
        Params.Call(this);
    }
    // A published island isn't saved.
    if (bSucceeded && Plot)
    {
        StartPeriodicSaveTimer();
        // 7.10's island menu offers Restore by the checkpoint's date (PongooDev/CoreV2#488).
        RefreshCheckpointDate();
    }
    Log::Info(L"Creative: {}'s island {} {}", AccountIdOfOwner.ToString().ToStdString(), Island,
        bSucceeded ? (bIsLoaded && !Plot ? L"is loaded" : bIsLoaded ? L"is loaded; it saves to the DSS on the volume's timer and as the volume goes read-only for a game"
            : L"is read, but the volume's queue has steps left, so the load isn't finished") : *(FString(L"didn't load: ") + ErrorCode));
#endif
}

void UFortLevelSaveComponent::CheckInLoadedPlot()
{
#if WITH_SERVER_CODE
    UFortCreativeRealEstatePlotItem* Plot = LoadedPlot;
    if (!Plot)
    {
        return;
    }
    const FUniqueNetIdRepl& Owner = AccountIdOfOwner;
    const std::wstring File = GetCloudSaveFileName().ToStdString();
    StopPeriodicSaveTimer();
    // The last save, with the checkin: the game's own cloud save as its EndPlay calls it (7.00 0xF41600, bCheckin true;
    // 8.20 0x11D4F40: CheckIn alone while the volume is in a game, else SaveAndCheckIn).
    AFortVolume* Volume = GetVolume();
    const uint32_t Operation = Volume && Volume->VolumeState == EVolumeState::ReadOnly ? Natives::ESaveOperation::CheckIn : Natives::ESaveOperation::SaveAndCheckIn;
    const bool bSaved = bIsLoaded && SaveToCloudStorage(Operation);
    Log::Info(L"Creative: {}'s island {} unloads{}", Owner.ToString().ToStdString(), File,
        !bIsLoaded ? L" before it loaded: nothing to save" : !bSaved ? L" unsaved: the cloud save or the record's writer wasn't found, or the record isn't valid"
        : Operation == Natives::ESaveOperation::CheckIn ? L": checked in unsaved (its volume is in a game)" : L": saved and checked in");
#endif
}

bool UFortLevelSaveComponent::SaveToCloudStorage(uint32_t Operation)
{
#if WITH_SERVER_CODE
    if (!Natives::UFortLevelSaveComponent_CloudSave)
    {
        return false;
    }
    if (Natives::UFortLevelSaveComponent_CloudSaveTakesData)
    {
        TArray<uint8_t> Data;
        if (!Natives::ULevelSaveBaseComponent_SaveLevelRecordToBuffer || !Natives::ULevelSaveBaseComponent_SaveLevelRecordToBuffer(this, Data))
        {
            return false;
        }
        reinterpret_cast<bool (*)(UObject*, TArray<uint8_t>*, uint32_t)>(Natives::UFortLevelSaveComponent_CloudSave)(this, &Data, Operation);
        return true;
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
    LoadPlotForUser(Owner, Plot);
#endif
}

void UFortLevelSaveComponent::UnloadPlotForUser()
{
#if WITH_SERVER_CODE
    UFortCreativeRealEstatePlotItem* Plot = LoadedPlot;
    AFortVolume* Volume = GetVolume();
    if (!Plot || !Volume)
    {
        return;
    }
    CheckInLoadedPlot();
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
#endif
}
