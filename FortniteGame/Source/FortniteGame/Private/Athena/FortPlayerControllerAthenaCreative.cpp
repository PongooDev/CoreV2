#include "pch.h"
#include "AbilitySystemComponent.h"
#include "AsyncTaskQueue.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/Mutators/FortAthenaMutator.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/PhysicsObject.h"
#include "Creative/FortAthenaCreativePortal.h"
#include "Creative/CreativeQuickbarComponent.h"
#include "Creative/CreativeUserContentManager.h"
#include "Creative/FortCreativeMoveTool.h"
#include "Creative/FortCreativePortalManager.h"
#include "Creative/FortLevelSaveComponent.h"
#include "Creative/FortPropertyOverrideReplComponent.h"
#include "Creative/FortVolume.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Finder.h"
#include "FortGameInstance.h"
#include "FortGameModeZone.h"
#include "FortGlobals.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "FortKismetLibrary.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/NumericLimits.h"
#include "McpProfile.h"
#include "Minigame/FortMinigame.h"
#include "Natives.h"
#include "Online/FortMcpProfileCreative.h"
#include "Packed.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortPlayerState.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "Templates/Sorting.h"
#include "Templates/UnrealTemplate.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "Weapons/FortWeapon.h"

// Finder's results (std::vector of addresses and call pairs) and the std::any_of/none_of scans over them, kept by rule.
#include <algorithm>
#include <utility>
#include <vector>

DEFINE_LOG_CATEGORY_STATIC(LogFortCreative, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortCreative)

DEFINE_LOG_CATEGORY_STATIC(LogFortCreativeInventory, Log, All);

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

// Whether Core restored ServerLoadPlotForPortal_Implementation (7.20), which LoadPlotForPortal then calls. Core's hook
// state, not Epic's: at file scope.
static bool bServerLoadPlotForPortalRestored = false;

// Core's HandleClientExitVolume, added to the class by HookCreativeVTables (null where the build has no
// ClientAlertLeaveIsland or no OnClientExitVolume).
static UFunction* ClientExitVolumeHandler = nullptr;

static void LoadLastUsedPlotIntoPortal(AFortPlayerControllerAthena* PlayerController);
static int32_t RemoveDroppableInventory(AFortPlayerControllerAthena* PlayerController, bool bKeepResources);
static bool StopCreativeFlight(AFortPlayerControllerAthena* PlayerController);

// Swaps Stub at slot Index for Replacement in the controller's class and every class of its with the stub there.
static void SwapStubInSubclasses(int32_t Index, void* Stub, void* Replacement, const FString& HookName)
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

// Swaps the stub at Function's _Implementation slot for Replacement in the controller's class and every class of its
// with the stub there.
static void RestoreImplementation(UFunction* Function, void* Replacement, const wchar_t* Name)
{
    UClass* AthenaClass = AFortPlayerControllerAthena::StaticClass();
    const int32_t Index = Function ? Finder::ImplementationIndex(Function) : -1;
    UObject* Default = AthenaClass && Index >= 0 ? AthenaClass->GetDefaultObject(false) : nullptr;
    void** DefaultVTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    if (!DefaultVTable)
    {
        UE_LOG(LogFortCreative, Error, TEXT("Finder: AFortPlayerControllerAthena::%s_Implementation slot not found"), Name);
        return;
    }
    void* const Stub = DefaultVTable[Index];
    if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(Stub)))
    {
        UE_LOG(LogFortCreative, Log, TEXT("Finder: AFortPlayerControllerAthena::%s_Implementation (slot 0x%X) is native in this build"), Name, Index);
        return;
    }
    SwapStubInSubclasses(Index, Stub, Replacement, FString::Printf(L"AFortPlayerControllerAthena::%s_Implementation", Name));
}

// The creative profile's plot item by its id: UMcpProfile::FindItem (7.10 0x961C10: the profile's item map, whose
// FString keys compare case-insensitively), reached through the items themselves, which the profile makes with
// itself as their outer (as LoadCreativePlots finds them).
static UFortCreativeRealEstatePlotItem* FindPlotItem(UMcpProfile* Profile, const FString& PlotItemId)
{
    if (!Profile || !UFortCreativeRealEstatePlotItem::StaticClass())
    {
        return nullptr;
    }
    for (TObjectIterator<UFortCreativeRealEstatePlotItem> It; It; ++It)
    {
        if (It->GetOuter() == Profile && _wcsicmp(*It->GetItemId(), *PlotItemId) == 0)
        {
            return *It;
        }
    }
    return nullptr;
}

// The function that contains the code reference to Text (its first), or 0.
static uintptr_t FunctionReferencing(const wchar_t* Text)
{
    const std::vector<uintptr_t> Refs = Finder::StringRefs(Text);
    return Refs.empty() ? 0 : Finder::FunctionStart(Refs.front());
}

// Every function with a code reference to Text.
static TArray<uintptr_t> FunctionsReferencing(const wchar_t* Text)
{
    TArray<uintptr_t> Functions;
    for (const uintptr_t Ref : Finder::StringRefs(Text))
    {
        if (const uintptr_t Function = Finder::FunctionStart(Ref))
        {
            Functions.AddUnique(Function);
        }
    }
    return Functions;
}

static bool IsExecutable(uintptr_t Address)
{
    for (const auto& [Begin, End] : Finder::ExecutableSections())
    {
        if (Address >= Begin && Address < End)
        {
            return true;
        }
    }
    return false;
}

// The queue step that calls Function and returns a member of the object it was called on (lea rax, [rbx+disp32]
// right after the call): UPlaysetLevelStreamComponent's LoadPlaysetAsyncNoCallback and UnloadPlaysetAsyncNoCallback
// (7.00 0x1325850, 0x1338210; 7.10 0x1364750, 0x13775D0, both returning +0x148 / +0x168).
static uintptr_t StepCalling(uintptr_t Function)
{
    for (const uintptr_t Site : Function ? Finder::CallsTo(Function, false) : std::vector<uintptr_t>())
    {
        const auto* Next = reinterpret_cast<const uint8_t*>(Site + 5);
        const uintptr_t Start = Finder::FunctionStart(Site);
        if (Start && Site - Start < 0x30 && Finder::IsReadable(Next, 3) && Next[0] == 0x48 && Next[1] == 0x8D && (Next[2] & 0xF8) == 0x80 && (Next[2] & 7) != 4)
        {
            return Start;
        }
    }
    // 7.20: the step tail-calls Function, which returns the member itself (0x144B740: jmp LoadPlayset; 0x145B140:
    // cmp qword ptr [rcx+158h], 0; jz; mov dl, 1; jmp UnloadPlayset). Such a stub has no unwind entry, so its start is
    // the nearest 16-aligned address at or before the jmp, within 0x30, whose address a delegate binding takes
    // (lea r64, [rip+X]: the game's own BeginRestrictedPlotLoad and reset bind it). Functions that end in a jmp to it
    // after work of their own (7.20 0x142D6A0, a BeginPlay) are in vtables, not bound.
    for (const uintptr_t Site : Function ? Finder::CallsTo(Function, true) : std::vector<uintptr_t>())
    {
        if (*reinterpret_cast<const uint8_t*>(Site) != 0xE9)
        {
            continue;
        }
        for (uintptr_t Start = Site & ~static_cast<uintptr_t>(0xF); Site - Start < 0x30; Start -= 0x10)
        {
            if (!Finder::AddressRefs(Start).empty())
            {
                return Start;
            }
        }
    }
    return 0;
}

// From 7.00: what an island's load runs on and with (Natives::AFortVolume_GetTaskQueue and the rest), off the game's
// own reset of an island (AFortVolumeManager::ResetVolumeAndLevelRecord, 0xDA0E70; 7.10 0xDC4320, the function that
// logs "... Task Queue was not valid and empty") and the steps' own log lines.
static uintptr_t ResolveInlinedTaskQueue(const std::vector<std::pair<uintptr_t, uintptr_t>>& ResetCalls, const TMap<uintptr_t, int32_t>& Counts, const TArray<uintptr_t>& NextTask);
static void ResolveIslandLoad()
{
    const uintptr_t Reset = FunctionReferencing(L"AFortVolumeManager::ResetVolumeAndLevelRecord Task Queue was not valid and empty");
    const std::vector<std::pair<uintptr_t, uintptr_t>> ResetCalls = Reset ? Finder::DecodedDirectCalls(Reset) : std::vector<std::pair<uintptr_t, uintptr_t>>();
    // AFortVolume::GetTaskQueue: the reset's first call, the getter that reads TaskQueue (made on first use).
    const int32_t TaskQueueOffset = AFortVolume::TaskQueueOffset();
    if (!ResetCalls.empty() && TaskQueueOffset > 0 && Finder::ReadsMemberAt(ResetCalls.front().second, TaskQueueOffset))
    {
        Natives::AFortVolume_GetTaskQueue = reinterpret_cast<decltype(Natives::AFortVolume_GetTaskQueue)>(ResetCalls.front().second);
    }
    // UAsyncTaskQueue::Add: the call the reset makes once per step (7 on 7.00), the one of them that makes an object
    // (the step's UAsyncTask). The reset's other repeated calls are the delegate's allocations and the weak pointers.
    TMap<uintptr_t, int32_t> Counts;
    for (const auto& [Site, Target] : ResetCalls)
    {
        ++Counts.FindOrAdd(Target);
    }
    Counts.KeySort([](uintptr_t A, uintptr_t B) { return A < B; });
    const uintptr_t ConstructObject = reinterpret_cast<uintptr_t>(Natives::StaticConstructObject_Internal);
    const int32_t CurrentTaskOffset = UAsyncTaskQueue::CurrentTaskOffset();
    for (const auto& Pair : Counts)
    {
        const uintptr_t Target = Pair.Key;
        if (Pair.Value < 3 || !ConstructObject || Target == reinterpret_cast<uintptr_t>(Natives::AFortVolume_GetTaskQueue))
        {
            continue;
        }
        const std::vector<std::pair<uintptr_t, uintptr_t>> Inner = Finder::DecodedDirectCalls(Target);
        if (std::any_of(Inner.begin(), Inner.end(), [ConstructObject](const auto& Call) { return Call.second == ConstructObject; }))
        {
            Natives::UAsyncTaskQueue_Add = reinterpret_cast<decltype(Natives::UAsyncTaskQueue_Add)>(Target);
            break;
        }
    }
    // 10.00 (CL-7704164; no CurrentTask) makes no object: Add (0x10FC210) asks the delegate's IsSafeToExecute (call
    // qword ptr [rax+28h]), copies it into a new node and links that at the TQueue's tail behind an sfence.
    const TMap<uintptr_t, int32_t> NoCounts;
    for (const auto& Pair : !Natives::UAsyncTaskQueue_Add && CurrentTaskOffset < 0 ? Counts : NoCounts)
    {
        const uintptr_t Target = Pair.Key;
        const uintptr_t TargetEnd = Pair.Value >= 3 && Finder::FunctionStart(Target) == Target ? Finder::FunctionEnd(Target) : 0;
        if (!TargetEnd || TargetEnd > Target + 0x100 || Target == reinterpret_cast<uintptr_t>(Natives::AFortVolume_GetTaskQueue))
        {
            continue;
        }
        const std::vector<int32_t> Virtuals = Finder::DecodedVirtualCallDisplacements(Target);
        bool bFences = false;
        for (uintptr_t Site = Target; Site + 3 <= TargetEnd && !bFences; ++Site)
        {
            const auto* Bytes = reinterpret_cast<const uint8_t*>(Site);
            bFences = Bytes[0] == 0x0F && Bytes[1] == 0xAE && Bytes[2] == 0xF8;
        }
        if (bFences && !Virtuals.empty() && Virtuals.front() == 0x28)
        {
            Natives::UAsyncTaskQueue_Add = reinterpret_cast<decltype(Natives::UAsyncTaskQueue_Add)>(Target);
            Natives::UAsyncTaskQueue_AddTakesOwner = false;
            break;
        }
    }
    // The volume's clear: the step the reset binds (lea) that returns OnFinishVolumeClear.
    const int32_t ClearOffset = AFortVolume::OnFinishVolumeClearOffset();
    for (const auto& [Site, Taken] : Reset && ClearOffset > 0 ? Finder::DecodedAddressesTaken(Reset) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        if (IsExecutable(Taken) && Finder::FunctionStart(Taken) == Taken && Finder::ReadsMemberAt(Taken, ClearOffset))
        {
            Natives::AFortVolume_ClearVolumeOnServer = reinterpret_cast<decltype(Natives::AFortVolume_ClearVolumeOnServer)>(Taken);
            break;
        }
    }
    // The queue's start: cmp qword ptr [rcx+CurrentTask], 0; je ExecuteNextTask, where ExecuteNextTask is one of the
    // two functions that bind "&UAsyncTaskQueue::OnAsyncTaskFinished" (the other is OnAsyncTaskFinished itself).
    const TArray<uintptr_t> NextTask = FunctionsReferencing(L"&UAsyncTaskQueue::OnAsyncTaskFinished");
    uintptr_t ExecuteNextTask = 0;
    for (const auto& [Begin, End] : NextTask.Num() > 0 && CurrentTaskOffset > 0 && CurrentTaskOffset < 0x80 ? Finder::ExecutableSections() : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        const auto* Bytes = reinterpret_cast<const uint8_t*>(Begin);
        for (size_t Index = 0; Index + 11 <= End - Begin && !Natives::UAsyncTaskQueue_Start; ++Index)
        {
            if (Bytes[Index] != 0x48 || Bytes[Index + 1] != 0x83 || Bytes[Index + 2] != 0x79 || Bytes[Index + 3] != CurrentTaskOffset || Bytes[Index + 4] != 0
                || Bytes[Index + 5] != 0x0F || Bytes[Index + 6] != 0x84)
            {
                continue;
            }
            const uintptr_t Site = Begin + Index;
            const uintptr_t Target = Finder::RelativeTarget(Site + 5, 2, 6);
            if (NextTask.Contains(Target))
            {
                ExecuteNextTask = Target;
                Natives::UAsyncTaskQueue_Start = reinterpret_cast<decltype(Natives::UAsyncTaskQueue_Start)>(Site);
            }
        }
    }
    // 10.00's start (0x1100690), on its unreflected bIsExecuting: cmp byte ptr [rcx+28h], 0; jnz short;
    // mov byte ptr [rcx+28h], 1; jmp ExecuteNextTask.
    for (const auto& [Begin, End] : NextTask.Num() > 0 && CurrentTaskOffset < 0 && Natives::UAsyncTaskQueue_Add ? Finder::ExecutableSections() : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        const auto* Bytes = reinterpret_cast<const uint8_t*>(Begin);
        for (size_t Index = 0; Index + 15 <= End - Begin && !Natives::UAsyncTaskQueue_Start; ++Index)
        {
            if (Bytes[Index] != 0x80 || Bytes[Index + 1] != 0x79 || Bytes[Index + 2] >= 0x80 || Bytes[Index + 3] != 0 || Bytes[Index + 4] != 0x75
                || Bytes[Index + 6] != 0xC6 || Bytes[Index + 7] != 0x41 || Bytes[Index + 8] != Bytes[Index + 2] || Bytes[Index + 9] != 1 || Bytes[Index + 10] != 0xE9)
            {
                continue;
            }
            const uintptr_t Site = Begin + Index;
            const uintptr_t Target = Finder::RelativeTarget(Site + 10, 1, 5);
            if (NextTask.Contains(Target))
            {
                ExecuteNextTask = Target;
                Natives::UAsyncTaskQueue_Start = reinterpret_cast<decltype(Natives::UAsyncTaskQueue_Start)>(Site);
            }
        }
    }
    if (Finder::HasColdPieces() && !Natives::UAsyncTaskQueue_Start)
    {
        ExecuteNextTask = ResolveInlinedTaskQueue(ResetCalls, Counts, NextTask);
    }
    // The steps of the island's own: the plot's playset loaded, and the stream component's level in and out.
    Natives::UFortLevelSaveComponent_LoadPlaysetAsync = reinterpret_cast<decltype(Natives::UFortLevelSaveComponent_LoadPlaysetAsync)>(
        FunctionReferencing(L"Start playset async load for user %s, cloudsave=%s."));
    Natives::UFortLevelSaveComponent_LoadPlaysetAsyncTakesPlayset = Natives::UFortLevelSaveComponent_LoadPlaysetAsync
        && Finder::KeepsSecondArgument(reinterpret_cast<uintptr_t>(Natives::UFortLevelSaveComponent_LoadPlaysetAsync));
    const uintptr_t LoadPlayset = FunctionReferencing(L"UPlaysetLevelStreamComponent::LoadPlayset Error: no owner for %s");
    const uintptr_t UnloadPlayset = FunctionReferencing(L"UPlaysetLevelStreamComponent::UnloadPlayset %s");
    Natives::UPlaysetLevelStreamComponent_LoadPlaysetAsyncNoCallback = reinterpret_cast<decltype(Natives::UPlaysetLevelStreamComponent_LoadPlaysetAsyncNoCallback)>(
        StepCalling(LoadPlayset));
    Natives::UPlaysetLevelStreamComponent_UnloadPlaysetAsyncNoCallback = reinterpret_cast<decltype(Natives::UPlaysetLevelStreamComponent_UnloadPlaysetAsyncNoCallback)>(
        StepCalling(UnloadPlayset));
    // 7.30 (CL-4834550) has no NoCallback steps: the island's own steps (BeginRestrictedPlotLoad 0x106A880, the reset
    // 0x108F660) bind LoadPlayset (lea rax, 0x148A5A0) and UnloadPlayset (lea rax, 0x149A330) themselves, the unload
    // with a true payload (mov byte ptr [rbx+20h], 1 at 0x106ACEC). LoadPlayset is the load step; the unload step is
    // UnloadPlayset(true), which returns null without a playset (+0x158) as 7.20's step did (0x145B140).
    if (!Natives::UPlaysetLevelStreamComponent_LoadPlaysetAsyncNoCallback && LoadPlayset && !Finder::AddressRefs(LoadPlayset).empty())
    {
        Natives::UPlaysetLevelStreamComponent_LoadPlaysetAsyncNoCallback = reinterpret_cast<decltype(Natives::UPlaysetLevelStreamComponent_LoadPlaysetAsyncNoCallback)>(LoadPlayset);
    }
    if (!Natives::UPlaysetLevelStreamComponent_UnloadPlaysetAsyncNoCallback && UnloadPlayset && !Finder::AddressRefs(UnloadPlayset).empty())
    {
        Natives::UPlaysetLevelStreamComponent_UnloadPlayset = reinterpret_cast<decltype(Natives::UPlaysetLevelStreamComponent_UnloadPlayset)>(UnloadPlayset);
    }
    // UFortLevelSaveComponent::ResetLevelRecord: the function that sets the island file's "last-reset" meta, one of
    // the component's virtuals.
    const uintptr_t ResetRecord = FunctionReferencing(L"last-reset");
    UObject* SaveDefault = UFortLevelSaveComponent::StaticClass() ? UFortLevelSaveComponent::StaticClass()->GetDefaultObject(false) : nullptr;
    const int32_t ResetSlot = ResetRecord && SaveDefault ? Finder::VTableIndex(*reinterpret_cast<void***>(SaveDefault), reinterpret_cast<void*>(ResetRecord), 0x200) : -1;
    if (ResetSlot >= 0)
    {
        Natives::UFortLevelSaveComponent_ResetLevelRecord = reinterpret_cast<decltype(Natives::UFortLevelSaveComponent_ResetLevelRecord)>(ResetRecord);
    }
    // ULevelSaveRecord's end of a read: the function that logs "read_failed" and isn't ReadFromDisk (which logs
    // "ULevelSaveRecord::ReadFromDisk Invalid File" and calls ReadFromBuffer itself).
    const uintptr_t ReadFromDisk = FunctionReferencing(L"ULevelSaveRecord::ReadFromDisk Invalid File");
    for (const uintptr_t Function : FunctionsReferencing(L"read_failed"))
    {
        const std::vector<std::pair<uintptr_t, uintptr_t>> Inner = Finder::DecodedDirectCalls(Function);
        const uintptr_t ReadFromBuffer = reinterpret_cast<uintptr_t>(Natives::ULevelSaveRecord_ReadFromBuffer);
        if (Function != ReadFromDisk && std::none_of(Inner.begin(), Inner.end(), [ReadFromBuffer](const auto& Call) { return Call.second == ReadFromBuffer; }))
        {
            Natives::ULevelSaveRecord_NotifyFinishedRead = reinterpret_cast<decltype(Natives::ULevelSaveRecord_NotifyFinishedRead)>(Function);
            break;
        }
    }
    // 10.40+ (10.00's queue): the island load's last step and end as the game's own BeginRestrictedPlotLoad binds them
    // (10.40 0x15FFD50, 11.00 CL-9562734 0x1736BA0, CL-9603448 0x17373C0): ApplySaveToWorldAsync queued after the
    // cloud load, OnPlotLoadComplete as the queue's completion, and the start that takes it (its call that calls
    // ExecuteNextTask). All three or none, so builds without them keep applying the record as it is read. 10.00
    // (CL-7704164, 0x1611D80) queues OnPlotLoadComplete as a step and calls the plain start, so it has none.
    const uintptr_t RestrictedLoad = !Natives::UAsyncTaskQueue_AddTakesOwner && ExecuteNextTask
        ? FunctionReferencing(L"Attempting to load playset plot for restricted plot") : 0;
    if (RestrictedLoad)
    {
        const TArray<uintptr_t> Applies = FunctionsReferencing(L"ULevelSaveBaseComponent--Ignoring ApplySaveToWorld");
        const uintptr_t PlotLoadComplete = FunctionReferencing(L"OnPlotLoadComplete with status: %s. user[%s] UIDisplayname[%s] Object[%s]");
        uintptr_t ApplyAsync = 0;
        bool bBindsPlotLoadComplete = false;
        for (const auto& [Site, Taken] : Finder::DecodedAddressesTaken(RestrictedLoad))
        {
            ApplyAsync = Applies.Contains(Taken) ? Taken : ApplyAsync;
            // 16.00: ApplySaveToWorldAsync (0x4784518) calls ApplySaveToWorld (0x478446C), which has the log.
            if (Finder::HasColdPieces() && Finder::FunctionStart(Taken) == Taken && Finder::FunctionEnd(Taken) - Taken < 0x80)
            {
                const std::vector<std::pair<uintptr_t, uintptr_t>> Inner = Finder::DecodedDirectCalls(Taken);
                ApplyAsync = std::any_of(Inner.begin(), Inner.end(), [&Applies](const auto& Call) { return Applies.Contains(Call.second); }) ? Taken : ApplyAsync;
            }
            bBindsPlotLoadComplete = bBindsPlotLoadComplete || (PlotLoadComplete && Taken == PlotLoadComplete);
        }
        uintptr_t StartWithCompletion = 0;
        for (const auto& [Site, Target] : Finder::DecodedDirectCalls(RestrictedLoad))
        {
            const std::vector<std::pair<uintptr_t, uintptr_t>> Inner = Target != ExecuteNextTask ? Finder::DecodedDirectCalls(Target) : std::vector<std::pair<uintptr_t, uintptr_t>>();
            if (std::any_of(Inner.begin(), Inner.end(), [ExecuteNextTask](const auto& Call) { return Call.second == ExecuteNextTask; }))
            {
                StartWithCompletion = Target;
            }
        }
        if (ApplyAsync && bBindsPlotLoadComplete && StartWithCompletion)
        {
            Natives::ULevelSaveBaseComponent_ApplySaveToWorldAsync = reinterpret_cast<decltype(Natives::ULevelSaveBaseComponent_ApplySaveToWorldAsync)>(ApplyAsync);
            Natives::UFortLevelSaveComponent_OnPlotLoadComplete = reinterpret_cast<decltype(Natives::UFortLevelSaveComponent_OnPlotLoadComplete)>(PlotLoadComplete);
            Natives::UAsyncTaskQueue_StartWithCompletion = reinterpret_cast<decltype(Natives::UAsyncTaskQueue_StartWithCompletion)>(StartWithCompletion);
        }
    }

    const auto Address = [](const void* Function) { return Function ? reinterpret_cast<uintptr_t>(Function) - Finder::ImageBase() : 0; };
    UE_LOG(LogFortCreative, Log, TEXT("Finder: Creative's island load: AFortVolume::GetTaskQueue 0x%llX, UAsyncTaskQueue::Add 0x%llX%s, its start 0x%llX (ExecuteNextTask 0x%llX), the volume's clear 0x%llX, ")
        TEXT("UFortLevelSaveComponent::LoadPlaysetAsync 0x%llX%s, UPlaysetLevelStreamComponent::LoadPlaysetAsyncNoCallback 0x%llX and UnloadPlaysetAsyncNoCallback 0x%llX, ")
        TEXT("UFortLevelSaveComponent::ResetLevelRecord 0x%llX (slot 0x%X), ULevelSaveRecord's end of a read 0x%llX; ")
        TEXT("the load's apply step ApplySaveToWorldAsync 0x%llX, OnPlotLoadComplete 0x%llX and the start with completion 0x%llX%s"),
        Address(reinterpret_cast<const void*>(Natives::AFortVolume_GetTaskQueue)), Address(reinterpret_cast<const void*>(Natives::UAsyncTaskQueue_Add)),
        Natives::UAsyncTaskQueue_AddTakesOwner ? L"" : L" (the step's delegate alone)",
        Address(reinterpret_cast<const void*>(Natives::UAsyncTaskQueue_Start)), ExecuteNextTask ? ExecuteNextTask - Finder::ImageBase() : 0,
        Address(reinterpret_cast<const void*>(Natives::AFortVolume_ClearVolumeOnServer)), Address(reinterpret_cast<const void*>(Natives::UFortLevelSaveComponent_LoadPlaysetAsync)),
        Natives::UFortLevelSaveComponent_LoadPlaysetAsyncTakesPlayset ? L" (takes the playset)" : L"",
        Address(reinterpret_cast<const void*>(Natives::UPlaysetLevelStreamComponent_LoadPlaysetAsyncNoCallback)),
        Address(Natives::UPlaysetLevelStreamComponent_UnloadPlaysetAsyncNoCallback ? reinterpret_cast<const void*>(Natives::UPlaysetLevelStreamComponent_UnloadPlaysetAsyncNoCallback)
            : reinterpret_cast<const void*>(Natives::UPlaysetLevelStreamComponent_UnloadPlayset)),
        Address(reinterpret_cast<const void*>(Natives::UFortLevelSaveComponent_ResetLevelRecord)), ResetSlot, Address(reinterpret_cast<const void*>(Natives::ULevelSaveRecord_NotifyFinishedRead)),
        Address(reinterpret_cast<const void*>(Natives::ULevelSaveBaseComponent_ApplySaveToWorldAsync)), Address(reinterpret_cast<const void*>(Natives::UFortLevelSaveComponent_OnPlotLoadComplete)),
        Address(reinterpret_cast<const void*>(Natives::UAsyncTaskQueue_StartWithCompletion)),
        Natives::UAsyncTaskQueue_StartWithCompletion ? L"" : L" (none: the record is applied as it is read)");
    if (!Natives::AFortVolume_GetTaskQueue || !UAsyncTaskQueue::IsAvailable() || !Natives::AFortVolume_ClearVolumeOnServer
        || !Natives::UFortLevelSaveComponent_LoadPlaysetAsync || !Natives::UPlaysetLevelStreamComponent_LoadPlaysetAsyncNoCallback
        || (!Natives::UPlaysetLevelStreamComponent_UnloadPlaysetAsyncNoCallback && !Natives::UPlaysetLevelStreamComponent_UnloadPlayset)
        || !Natives::UFortLevelSaveComponent_ResetLevelRecord || !Natives::ULevelSaveRecord_NotifyFinishedRead)
    {
        UE_LOG(LogFortCreative, Error, TEXT("Finder: Creative's island load is missing a part, so players' islands don't load (see the line above)"));
    }

    // For the island load's log (#866, #857): the volume manager's record spawn queue, read by the first
    // mov r64, [rcx+disp32] of the functions that bind "&AFortVolumeManager::FinishedSpawningCurrentLevelRecord".
    // Both (ApplyLevelSaveToWorld and FinishedSpawningCurrentLevelRecord) must read the same member, else nothing is used.
    const TArray<uintptr_t> QueueFunctions = FunctionsReferencing(L"&AFortVolumeManager::FinishedSpawningCurrentLevelRecord");
    int32_t QueueTail = -1;
    bool bQueueAgrees = QueueFunctions.Num() >= 2;
    for (const uintptr_t Function : bQueueAgrees ? QueueFunctions : TArray<uintptr_t>())
    {
        const auto* Bytes = reinterpret_cast<const uint8_t*>(Function);
        int32_t Found = -1;
        for (size_t Index = 0; Index + 7 <= 0x30 && Found < 0; ++Index)
        {
            if (Bytes[Index] == 0x48 && Bytes[Index + 1] == 0x8B && (Bytes[Index + 2] & 0xC7) == 0x81)
            {
                const int32_t Displacement = *reinterpret_cast<const int32_t*>(Bytes + Index + 3);
                Found = Displacement >= 0x200 && Displacement < 0x2000 && Displacement % 8 == 0 ? Displacement : -1;
            }
        }
        bQueueAgrees = bQueueAgrees && Found >= 0 && (QueueTail < 0 || QueueTail == Found);
        QueueTail = Found;
    }
    Natives::AFortVolumeManager_LevelRecordQueueTail = bQueueAgrees ? QueueTail : -1;
    UE_LOG(LogFortCreative, Log, TEXT("Finder: AFortVolumeManager's record spawn queue: %s"), Natives::AFortVolumeManager_LevelRecordQueueTail >= 0
        ? *FString::Printf(L"Tail +0x%X", Natives::AFortVolumeManager_LevelRecordQueueTail) : L"not found (the island load logs no queue state)");
}

// 16.00 (CL 15685441): the queue's start and IsEmpty are inlined and Add (0x41D2E84) hands the node to TQueue::Enqueue
// (0x41D7770), so the queue is read off the reset and BeginRestrictedPlotLoad. Returns ExecuteNextTask, or 0.
static uintptr_t ResolveInlinedTaskQueue(const std::vector<std::pair<uintptr_t, uintptr_t>>& ResetCalls, const TMap<uintptr_t, int32_t>& Counts, const TArray<uintptr_t>& NextTask)
{
    // The reset is inlined into its exec (0x4EC2564), whose first calls step the parameters.
    const int32_t TaskQueueOffset = AFortVolume::TaskQueueOffset();
    for (const auto& [Site, Target] : TaskQueueOffset > 0 ? ResetCalls : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        if (!Natives::AFortVolume_GetTaskQueue && Finder::ReadsMemberAt(Target, TaskQueueOffset))
        {
            Natives::AFortVolume_GetTaskQueue = reinterpret_cast<decltype(Natives::AFortVolume_GetTaskQueue)>(Target);
        }
    }
    const int32_t SafeToExecute = DelegateInstance::Slot(EDelegateInstanceSlot::IsSafeToExecute) * static_cast<int32_t>(sizeof(void*));
    for (const auto& Pair : Counts)
    {
        const uintptr_t Target = Pair.Key;
        const uintptr_t End = !Natives::UAsyncTaskQueue_Add && Pair.Value >= 3 && Finder::FunctionStart(Target) == Target ? Finder::FunctionEnd(Target) : 0;
        const std::vector<int32_t> Virtuals = End && End - Target < 0x100 ? Finder::DecodedVirtualCallDisplacements(Target) : std::vector<int32_t>();
        if (Virtuals.empty() || Virtuals.front() != SafeToExecute)
        {
            continue;
        }
        for (const auto& [Site, Enqueue] : Finder::DecodedDirectCalls(Target))
        {
            const uintptr_t EnqueueEnd = Finder::FunctionStart(Enqueue) == Enqueue ? Finder::FunctionEnd(Enqueue) : 0;
            for (uintptr_t At = Enqueue; At + 3 <= EnqueueEnd && EnqueueEnd - Enqueue < 0x100 && !Natives::UAsyncTaskQueue_Add; ++At)
            {
                // sfence
                const auto* Bytes = reinterpret_cast<const uint8_t*>(At);
                if (Bytes[0] == 0x0F && Bytes[1] == 0xAE && Bytes[2] == 0xF8)
                {
                    Natives::UAsyncTaskQueue_Add = reinterpret_cast<decltype(Natives::UAsyncTaskQueue_Add)>(Target);
                    Natives::UAsyncTaskQueue_AddTakesOwner = false;
                }
            }
        }
    }
    // The start, inlined in the start with a completion (0x41D7CE4): cmp byte ptr [rdi+28h], 0; jne; mov rcx, rdi;
    // mov byte ptr [rdi+28h], 1; call ExecuteNextTask.
    uintptr_t ExecuteNextTask = 0;
    const uintptr_t RestrictedLoad = Natives::UAsyncTaskQueue_Add ? FunctionReferencing(L"Attempting to load playset plot for restricted plot") : 0;
    for (const auto& [LoadSite, Start] : RestrictedLoad ? Finder::DecodedDirectCalls(RestrictedLoad) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        for (const auto& [Site, Target] : Finder::DecodedDirectCalls(Start))
        {
            const auto* Set = reinterpret_cast<const uint8_t*>(Site - 4);
            if (!ExecuteNextTask && NextTask.Contains(Target) && Finder::IsReadable(Set, 4) && Set[0] == 0xC6 && (Set[1] & 0xF8) == 0x40 && (Set[1] & 7) != 4 && Set[2] < 0x80 && Set[3] == 1)
            {
                ExecuteNextTask = Target;
                Natives::UAsyncTaskQueue_ExecutingOffset = Set[2];
            }
        }
    }
    // The queue's tail, which ExecuteNextTask reads first: mov rax, [rcx+38h]; ...; mov rdx, [rax].
    for (uintptr_t At = ExecuteNextTask; ExecuteNextTask && At < ExecuteNextTask + 0x30 && Natives::UAsyncTaskQueue_TailOffset < 0; ++At)
    {
        const auto* Bytes = reinterpret_cast<const uint8_t*>(At);
        for (int32_t Next = 4; Bytes[0] == 0x48 && Bytes[1] == 0x8B && Bytes[2] == 0x41 && Bytes[3] < 0x80 && Next < 0x10; ++Next)
        {
            if (Bytes[Next] == 0x48 && Bytes[Next + 1] == 0x8B && (Bytes[Next + 2] & 0xC7) == 0)
            {
                Natives::UAsyncTaskQueue_TailOffset = Bytes[3];
                break;
            }
        }
    }
    Natives::UAsyncTaskQueue_ExecuteNextTask = reinterpret_cast<decltype(Natives::UAsyncTaskQueue_ExecuteNextTask)>(ExecuteNextTask);
    UE_LOG(LogFortCreative, Log, TEXT("Finder: UAsyncTaskQueue's start and IsEmpty are inlined: bIsExecuting +0x%X, the tail +0x%X"), Natives::UAsyncTaskQueue_ExecutingOffset, Natives::UAsyncTaskQueue_TailOffset);
    return ExecuteNextTask;
}

bool AFortPlayerControllerAthena::IsCreativeMatch(const UObject* WorldContextObject)
{
    if (!AFortAthenaCreativePortal::StaticClass() || !UFortPlaylistAthena::HasEnableCreativeMode() || !WorldContextObject)
    {
        return false;
    }
    UWorld* World = WorldContextObject->GetWorld();
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    UFortPlaylistAthena* Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    return Playlist && Playlist->bEnableCreativeMode;
}

void AFortPlayerControllerAthena::SetOwnedPortal(AFortAthenaCreativePortal* Portal)
{
    if (!HasOwnedPortal())
    {
        return;
    }
    // The player's rift, which replicates to them. Their island link (CreativePlotLinkedVolume) isn't the rift's: it is
    // the island they are on, set as the rift teleports them onto it (#485: with it set here, the rift counted its owner
    // as on the island while they stood in the hub, "1/1", and the HUD's island fallback,
    // GetCurrentVolumeOrCreativePlotLinkedVolume as 21.40 names it, 7.00 0xCBFCD0, showed the island's memory bar in the
    // hub).
    OwnedPortal = Portal;
    ForceNetUpdate();
}

// The player's own island: their rift's (null without a rift).
static AFortVolume* GetOwnedIsland(const AFortPlayerControllerAthena* PlayerController)
{
    AFortAthenaCreativePortal* Portal = PlayerController->GetOwnedPortal();
    return Portal ? static_cast<AFortVolume*>(Portal->LinkedVolume) : nullptr;
}

void AFortPlayerControllerAthena::SetCreativePlotLinkedVolume(AFortVolume* Volume)
{
#if WITH_SERVER_CODE
    if (!HasOwnedPortal() || Role != ROLE_Authority)
    {
        return;
    }
    AFortVolume* const Previous = CreativePlotLinkedVolume;
    // Only a change of island goes to the setter (#485). The setter binds the controller to the new island's
    // OnVolumeStateChanged and then unbinds it from the old island's, without checking that they differ (7.00 0xC67A90,
    // 7.10 0xC866B0, 7.20 0xD63370). Given the island the player is already linked to, it took back the binding it had
    // just made. A rift's teleport onto the island runs twice, so the player stayed linked to the island with nothing
    // bound: a game's start (AFortMinigame::StartMinigame -> AFortVolumeManager::EnterReadOnlyForVolume) never reached
    // their OnMinigameVolumeStateChanged and OnCreativePermissionsChanged, and Athena_PlayerController's
    // PermissionsChanged -> HandlePermissions never ran RevokeItem(CreativeTool): the phone stayed.
    if (Volume == Previous)
    {
        return;
    }
    if (Natives::AFortPlayerControllerAthena_SetCreativePlotLinkedVolume)
    {
        Natives::AFortPlayerControllerAthena_SetCreativePlotLinkedVolume(this, Volume);
    }
    else
    {
        CreativePlotLinkedVolume = Volume;
    }
    if (Volume)
    {
        RecordCreativeIslandHistory(Volume);
    }
    // The setter refreshes the old island's rifts (its LinkedPortals, 7.20 0xD63370); the new island's count the player
    // once they are refreshed too. A rift's CurrentPopulation is the controllers linked to the rift's LinkedVolume
    // (AFortAthenaCreativePortal's refresh, 7.20 0xCB8CC0). The hub's rift of an island is linked to it from the map
    // (its LinkedVolume), but it isn't always in the island's LinkedPortals (transient, filled at run time), and a rift
    // left out kept its old count: a player on their own island showed 0 on their hub rift (#485, 7.20). So every rift
    // of the portal manager whose island is the old or the new one is refreshed, and replicated with its new count.
    TArray<AFortAthenaCreativePortal*> Rifts;
    const auto AddRift = [&Rifts](AFortAthenaCreativePortal* Portal)
    {
        if (Portal)
        {
            Rifts.AddUnique(Portal);
        }
    };
    if (Volume && AFortVolume::HasLinkedPortals())
    {
        for (AFortAthenaCreativePortal* Portal : static_cast<const TArray<AFortAthenaCreativePortal*>&>(Volume->LinkedPortals))
        {
            AddRift(Portal);
        }
    }
    // Every rift of the old or the new island, the featured ones too (#802): those aren't among the portal manager's
    // AllPortals (the hub's 12 player rifts), so a published island's rift kept counting a player back in the hub.
    UClass* const PortalClass = (Volume || Previous) ? AFortAthenaCreativePortal::StaticClass() : nullptr;
    for (AActor* Actor : PortalClass ? UGameplayStatics::GetAllActorsOfClass(this, PortalClass) : TArray<AActor*>())
    {
        AFortAthenaCreativePortal* Portal = static_cast<AFortAthenaCreativePortal*>(Actor);
        AFortVolume* const Island = Portal ? static_cast<AFortVolume*>(Portal->LinkedVolume) : nullptr;
        if (Island && (Island == Volume || Island == Previous))
        {
            AddRift(Portal);
        }
    }
    for (AFortAthenaCreativePortal* Portal : Rifts)
    {
        Portal->RefreshPortal();
        reinterpret_cast<AActor*>(Portal)->ForceNetUpdate();
    }
    ForceNetUpdate();
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s is %s"), *PlayerNameOf(this), Volume ? *FString::Printf(L"on the island %s", *Volume->GetName()) : L"in the hub");
#endif
}

// The game's own ServerLoadPlotForPortal_Implementation (7.00 0xC65E80): finds PlotItemId in the player's creative
// profile, loads it into Portal's island (through the call Core restores) and makes it their last used plot. 7.20
// strips it, and this is Core's restored one.
static void LoadPlotForPortal(AFortPlayerControllerAthena* PlayerController, AFortAthenaCreativePortal* Portal, const FString& PlotItemId)
{
    if (Portal && Natives::AFortPlayerControllerAthena_ServerLoadPlotForPortal)
    {
        Natives::AFortPlayerControllerAthena_ServerLoadPlotForPortal(PlayerController, Portal, PlotItemId);
    }
    else if (Portal && bServerLoadPlotForPortalRestored)
    {
        PlayerController->ServerLoadPlotForPortal_Implementation(Portal, PlotItemId);
    }
}

// The plot the player last used. LastUsedCreativeIsland holds it up to 10.40; the controller of 11.31 and later has none, so
// there it is the creative profile's last_used_plot, which SetLastUsedCreativePlot's answer brings up to date (#1246).
static FString GetLastUsedCreativePlot(const AFortPlayerControllerAthena* PlayerController)
{
    if (AFortPlayerControllerAthena::HasLastUsedCreativeIsland())
    {
        return PlayerController->LastUsedCreativeIsland;
    }
    FString LastUsed;
    UMcpProfile* const Profile = PlayerController->GetCreativeProfile();
    const TSharedPtr<FJsonValue, ESPMode::Fast> LastUsedStat = Profile ? Profile->GetStat(FString(L"last_used_plot")) : nullptr;
    if (LastUsedStat.IsValid())
    {
        LastUsedStat->TryGetString(LastUsed);
    }
    return LastUsed;
}

bool AFortPlayerControllerAthena::ServerLoadPlotForPortal_Validate(AFortAthenaCreativePortal* Portal, const FString& PlotItemId)
{
#if WITH_SERVER_CODE
    // 7.10's (0xC84F20): a rift with an island space (its LinkedVolume, 0xBCA0C0), an item id, and a rift that is no
    // player's building or the player's own (ABuildingActor::GetOwningPlayerState, 0xD11970, against their player
    // state). False rejects the RPC (RPC_ValidateFailed), which disconnects the client.
    if (!Portal || !static_cast<AFortVolume*>(Portal->LinkedVolume) || PlotItemId.IsEmpty())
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

void AFortPlayerControllerAthena::ServerLoadPlotForPortal_Implementation(AFortAthenaCreativePortal* Portal, const FString& PlotItemId)
{
#if WITH_SERVER_CODE
    // 7.10's (0xC84FC0): the rift's owner checked again, the plot item found in the player's creative profile, its
    // island loaded into the rift for the player, then the plot made their last used one.
    if (!Portal || PlotItemId.IsEmpty())
    {
        return;
    }
    AFortPlayerState* RiftOwner = Portal->GetOwningPlayerState();
    APlayerState* PlayerState = static_cast<APlayerState*>(reinterpret_cast<AController*>(this)->PlayerState);
    if (RiftOwner && reinterpret_cast<UObject*>(RiftOwner) != reinterpret_cast<UObject*>(PlayerState))
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s can't load an island into %s: it is another player's"), *PlayerNameOf(this), *Portal->GetName());
        return;
    }
    // The profile's item by that id (UMcpProfile::FindItem, 0x961C10), when it is a plot with a template
    // (UFortAccountItem::GetItemDefinition, slot 0x73).
    UMcpProfile* Profile = GetCreativeProfile();
    UFortCreativeRealEstatePlotItem* PlotItem = FindPlotItem(Profile, PlotItemId);
    if (!PlotItem || !static_cast<UObject*>(PlotItem->ItemDefinition))
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s picked the island %s, which %s"), *PlayerNameOf(this), *PlotItemId,
            !Profile ? L"the server can't look up: it has no creative profile for them" : !PlotItem ? L"isn't a CreativePlot item of their creative profile" : L"has no item definition");
        return;
    }
    // The player's id (0x12C45F0: their player state's UniqueId on a server), which the rift and its island's save keep.
    const FUniqueNetIdRepl* UserId = UniqueIdOf(this);
    if (!UserId)
    {
        return;
    }
    Portal->LoadPlotForUser(*UserId, PlotItem);
    // The plot becomes the player's last used one, here and in their profile's last_used_plot (SetLastUsedCreativePlot,
    // 0x1608550), unless it already is (FString's case-insensitive compare); the plot item's id is its GetInstanceId
    // (slot 0x83).
    const FString ItemId = PlotItem->GetItemId();
    if (!GetLastUsedCreativePlot(this).Equals(ItemId, ESearchCase::IgnoreCase))
    {
        UFortMcpProfileCreative* CreativeProfile = Cast<UFortMcpProfileCreative>(static_cast<UObject*>(Profile));
        if (!CreativeProfile || !CreativeProfile->SetLastUsedCreativePlot(ItemId))
        {
            UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s's last used island isn't saved to their profile: UFortMcpProfileCreative::SetLastUsedCreativePlot wasn't found"), *PlayerNameOf(this));
        }
        if (Member_LastUsedCreativeIsland.IsAvailable())
        {
            LastUsedCreativeIsland = ItemId;
        }
    }
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s loads their island %s into %s"), *PlayerNameOf(this), *ItemId, *Portal->GetName());
#endif
}

void AFortPlayerControllerAthena::ClaimCreativePortal()
{
#if WITH_SERVER_CODE
    // A player comes into a Creative match: the hub's rift for them, which their last used island loads into (the
    // plot the game keeps as LastUsedCreativeIsland, from the creative profile's last_used_plot; their first island
    // when they have none yet) once LoadCreativePlots has their islands. They can pick another at the rift ("Set Rift
    // Destination", ServerLoadPlotForPortal), from the CreativeIslands it fills.
    if (Role != ROLE_Authority || !IsCreativeMatch(this) || GetOwnedPortal())
    {
        return;
    }
    // Asked at InitializeMcpProfile already; again only when that answer didn't allow it (the backend was unreachable, or
    // the admin has since allowed the player).
    if (Member_bIsAllowedToPublish.IsAvailable() && !bIsAllowedToPublish)
    {
        QueryPublishingPermission();
    }
    AFortCreativePortalManager* Manager = AFortCreativePortalManager::Get(this);
    AFortAthenaCreativePortal* Portal = Manager ? Manager->ClaimPortal(this) : nullptr;
    if (!Portal)
    {
        if (!Manager)
        {
            UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s has no rift: the world has no AFortCreativePortalManager"), *PlayerNameOf(this));
        }
        return;
    }
    UMcpProfile* Profile = GetCreativeProfile();
    if (!Profile)
    {
        UWorld* World = GetWorld();
        UFortGameInstance* GameInstance = World ? Cast<UFortGameInstance>(reinterpret_cast<UObject*>(static_cast<UGameInstance*>(World->OwningGameInstance))) : nullptr;
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: the server has no creative profile for %s (the registration gives one when UFortGameInstance::bCreativeModeProfileEnabled is set: %s), so the ")
            TEXT("game can't find their islands' plot items"), *PlayerNameOf(this),
            GameInstance && UFortGameInstance::HasCreativeModeProfileEnabled() ? (GameInstance->bCreativeModeProfileEnabled ? L"set" : L"not set") : L"unknown");
        return;
    }
    // The profile was queried as the player registered (QueryProfile?profileId=creative); its answer may come before or
    // after this. Its items arriving (and any later change to them) broadcast its ItemsUpdatedDelegate, which loads the
    // islands and the last used one into the rift; an answer that is already in is read now.
    if (UMcpProfile::FOnItemsUpdated* ItemsUpdated = Profile->GetItemsUpdatedDelegate())
    {
        ItemsUpdated->AddUObject(this, &AFortPlayerControllerAthena::OnCreativeProfileItemsUpdated);
    }
    // From 8.20 that is the changed stats' delegate: a command that only adds, deletes or restores an island (10.10's
    // CreateNewIsland, DeleteIsland, RestoreDeletedIsland) changes items alone, which the profile's own delegate tells.
    if (UMcpProfile::FOnItemsUpdated* ItemsChanged = Profile->GetItemsChangedDelegate())
    {
        ItemsChanged->AddUObject(this, &AFortPlayerControllerAthena::OnCreativeProfileItemsUpdated);
    }
    else
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: UMcpProfile's changed items' delegate wasn't found, so %s's islands are only read now, as they come in"), *PlayerNameOf(this));
    }
    if (Profile->ProfileRevision < 0)
    {
        UE_LOG(LogFortCreative, Log, TEXT("Creative: %s's creative profile hasn't come in yet; their islands load into their rift when it does"), *PlayerNameOf(this));
        return;
    }
    LoadCreativePlots();
    LoadLastUsedPlotIntoPortal(this);
#endif
}

UMcpProfile* AFortPlayerControllerAthena::GetCreativeProfile() const
{
    UObject* Profile = AFortPlayerController::HasCreativeModeProfile() ? static_cast<UObject*>(CreativeModeProfile) : nullptr;
    return Profile && UMcpProfile::StaticClass() && Profile->IsA(UMcpProfile::StaticClass()) ? static_cast<UMcpProfile*>(Profile) : nullptr;
}

void AFortPlayerControllerAthena::LoadCreativePlots()
{
#if WITH_SERVER_CODE
    // 7.00's client has no code that writes CreativeIslands (only the controller's constructor and destructor touch it)
    // or reads the profile's last_used_plot (its name has no reference): the server's half, which 21.40 still has as
    // AFortPlayerControllerAthena::LoadCreativePlots. The plots are the creative profile's CreativePlot items, which the
    // profile makes with itself as their outer; their order is their number (islandIndex, "Island 1" first).
    // 10.10 (CL-7955722) has the Island Select: each island also carries its code, version, last load and deleted state
    // (its Deleted Islands tab lists the deleted ones), and MaxPlotCount its limit (GetMaxNumberOfPlots, the game's, reads
    // the profile's max_island_plots on the server). Builds without it never list a deleted island (one deleted on 10.10).
    UMcpProfile* Profile = GetCreativeProfile();
    if (!Profile || !Member_CreativeIslands.IsAvailable() || !UFortCreativeRealEstatePlotItem::StaticClass())
    {
        return;
    }
    TArray<UFortCreativeRealEstatePlotItem*> Plots;
    for (TObjectIterator<UFortCreativeRealEstatePlotItem> It; It; ++It)
    {
        if (It->GetOuter() == Profile)
        {
            Plots.Add(*It);
        }
    }
    StableSort(Plots.GetData(), Plots.Num(), [](UFortCreativeRealEstatePlotItem& A, UFortCreativeRealEstatePlotItem& B) { return A.IslandIndex < B.IslandIndex; });
    // 10.10's Island Select loads the list's first island into the rift after a create (IslandSelect_UI_V2_Modal's
    // Initialize with ShouldLoadFirstIslandOnInit, which IslandGeneration_UI_Modal sets on OnMakeNewCreativePlotFinished,
    // run again on OnIslandEntriesChanged), so the newest island comes first: by last use, newest first (Core-Backend
    // gives a new island its last_used_date).
    if (HasIslandSelect())
    {
        StableSort(Plots.GetData(), Plots.Num(), [](UFortCreativeRealEstatePlotItem& A, UFortCreativeRealEstatePlotItem& B)
        {
            return A.LastUsedDate.Ticks > B.LastUsedDate.Ticks;
        });
    }

    TStructArray<FCreativeIslandData>& Islands = CreativeIslands;
    Islands.Empty();
    TArray<FString> Ids;
    TArray<FString> ActiveIds;
    const bool bIslandSelect = HasIslandSelect();
    for (UFortCreativeRealEstatePlotItem* Plot : Plots)
    {
        // An item a later whole-profile answer replaced lingers until the next garbage collection: one island per id.
        const FString Id = Plot->GetItemId();
        if (Id.IsEmpty() || Ids.Contains(Id) || (!bIslandSelect && Plot->IsDeleted()))
        {
            continue;
        }
        FText Name = Plot->GetIslandDisplayName();
        FCreativeIslandData& Island = Islands.AddDefaulted();
        if (Name.HasTextData())
        {
            Island.IslandName = MoveTemp(Name);
        }
        Island.McpId = Id;
        Island.PublishedIslandCode = Plot->IslandCode;
        Island.PublishedIslandVersion = Plot->LastPublishedVersion;
        Island.LastLoadedDate = Plot->LastUsedDate;
        Island.DeletedAt = Plot->IsDeleted() ? Plot->DeletedAt : FDateTime::MaxValue();
        Island.bIsDeleted = Plot->IsDeleted();
        if (!Plot->IsDeleted())
        {
            ActiveIds.Add(Id);
        }
        Ids.Add(Id);
    }
    if (bIslandSelect)
    {
        Reflection::FParams MaxPlots(FindStaticFunction_GetMaxNumberOfPlots(), true);
        MaxPlots.Call(this);
    }

    // The profile's last_used_plot stat (the server's SetLastUsedCreativePlot sets it as the player picks an island at
    // their rift), when it is one of their islands.
    FString LastUsed;
    const TSharedPtr<FJsonValue, ESPMode::Fast> LastUsedStat = Profile->GetStat(FString(L"last_used_plot"));
    if (LastUsedStat.IsValid())
    {
        LastUsedStat->TryGetString(LastUsed);
    }
        const bool bLastUsedIsIsland = ActiveIds.Contains(LastUsed);
    if (bLastUsedIsIsland && Member_LastUsedCreativeIsland.IsAvailable())
    {
        LastUsedCreativeIsland = LastUsed;
    }
    ForceNetUpdate();
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s has %d island(s) in their creative profile (%d deleted, limit %s; revision %lld), last used %s"), *PlayerNameOf(this), ActiveIds.Num(),
        Ids.Num() - ActiveIds.Num(), bIslandSelect ? *FString::Printf(L"%d", static_cast<int32_t>(MaxPlotCount)) : L"the build's", static_cast<int64_t>(Profile->ProfileRevision),
        bLastUsedIsIsland ? *LastUsed : LastUsed.IsEmpty() ? L"none yet" : *FString::Printf(L"%s (not one of them)", *LastUsed));
    if (ActiveIds.Num() == 0)
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s's creative profile has no CreativePlot items, so they have no island to load (the backend gives them once the account may play Creative)"),
            *PlayerNameOf(this));
    }
#endif
}

// The player's last used island (else their first) into their rift, unless the rift's island space has one loaded.
static void LoadLastUsedPlotIntoPortal(AFortPlayerControllerAthena* PlayerController)
{
#if WITH_SERVER_CODE
    AFortAthenaCreativePortal* Portal = PlayerController->GetOwnedPortal();
    AFortVolume* Volume = Portal ? static_cast<AFortVolume*>(Portal->LinkedVolume) : nullptr;
    UFortLevelSaveComponent* SaveComponent = UFortLevelSaveComponent::GetForVolume(reinterpret_cast<AActor*>(Volume));
    // A code's island has no plot, but it is what its owner picked: a change to their islands meanwhile leaves it.
    if (!Portal || Portal->HasIslandFromMnemonic() || (SaveComponent && static_cast<UFortCreativeRealEstatePlotItem*>(SaveComponent->LoadedPlot)))
    {
        return;
    }
    const FString LastUsed = GetLastUsedCreativePlot(PlayerController);
    FString PlotItemId = LastUsed;
    if (AFortPlayerControllerAthena::HasCreativeIslands())
    {
        // The last used one may have been deleted since, or be gone.
        TStructArray<FCreativeIslandData>& Islands = PlayerController->CreativeIslands;
        FString First;
        bool bLastUsedIsIsland = false;
        UMcpProfile* const Profile = PlayerController->GetCreativeProfile();
        for (int32_t Index = 0; Index < Islands.Num(); ++Index)
        {
            const FString Id = Islands[Index].McpId;
            // The Battle Royale map's plot loads on its own server alone, and nothing else does there.
            const UFortCreativeRealEstatePlotItem* const Plot = Islands[Index].bIsDeleted ? nullptr : FindPlotItem(Profile, Id);
            if (!Islands[Index].bIsDeleted && AFortCreativePortalManager::CanLoadPlot(Volume, Plot ? static_cast<UObject*>(Plot->ItemDefinition) : nullptr))
            {
                First = First.IsEmpty() ? Id : First;
                bLastUsedIsIsland |= Id.Equals(LastUsed, ESearchCase::IgnoreCase);
            }
        }
        PlotItemId = bLastUsedIsIsland ? LastUsed : First;
    }
    if (PlotItemId.IsEmpty())
    {
        UE_LOG(LogFortCreative, Log, TEXT("Creative: %s's rift waits for them to pick an island (they have none)"), *PlayerNameOf(PlayerController));
        return;
    }
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s's %s island %s loads into their rift"), *PlayerNameOf(PlayerController),
        !LastUsed.IsEmpty() && PlotItemId == LastUsed ? L"last used" : L"first", *PlotItemId);
    LoadPlotForPortal(PlayerController, Portal, PlotItemId);
#endif
}

void AFortPlayerControllerAthena::OnCreativeProfileItemsUpdated(int64_t UpdateArgument)
{
#if WITH_SERVER_CODE
    LoadCreativePlots();
    LoadLastUsedPlotIntoPortal(this);
#endif
}

void AFortPlayerControllerAthena::ReleaseCreativePortal(AFortPlayerState* PlayerState)
{
#if WITH_SERVER_CODE
    AActor* StateActor = reinterpret_cast<AActor*>(PlayerState);
    if (!StateActor || !IsCreativeMatch(StateActor))
    {
        return;
    }
    if (AFortCreativePortalManager* Manager = AFortCreativePortalManager::Get(StateActor))
    {
        Manager->ReleasePlayerPortal(PlayerState);
    }
#endif
}

AFortVolume* AFortPlayerControllerAthena::GetCreativeVolume()
{
    AFortVolume* Own = GetOwnedIsland(this);
    APawn* Pawn = GetPawn();
    AFortVolumeManager* Manager = Pawn ? AFortVolumeManager::Get(this) : nullptr;
    AFortVolume* Here = Manager ? Manager->GetVolumeForActor(reinterpret_cast<AActor*>(Pawn)) : nullptr;
    return Here ? Here : Own;
}

static bool TeleportPawnTo(AFortPlayerControllerAthena* PlayerController, const FVector& Location, const FRotator& Rotation, const wchar_t* Where)
{
    AActor* Pawn = reinterpret_cast<AActor*>(PlayerController->GetPawn());
    // On foot: TeleportTo leaves the pawn in its seat, still the vehicle's driver (see LeaveVehicle, FortMinigame.cpp).
    AFortPlayerPawn* const PlayerPawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Pawn));
    if (PlayerPawn && PlayerPawn->GetVehicleActor())
    {
        PlayerPawn->ServerOnExitVehicle();
    }
    const bool bMoved = Pawn && Pawn->TeleportTo(Location, Rotation);
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s %s %s (%.0f, %.0f, %.0f)"), *PlayerNameOf(PlayerController), bMoved ? L"goes to" : L"couldn't go to", Where, Location.X, Location.Y, Location.Z);
    return bMoved;
}

bool AFortPlayerControllerAthena::HasDelayedTeleport()
{
    // 7.00 has all of it but the HUD's text (6.02+ have the respawn preparation; bDelayedTeleporting is Creative's).
    return Member_bDelayedTeleporting.IsAvailable() && AFortPlayerStateAthena::HasRespawnData() && FindStaticFunction_ClientStartRespawnPreparation();
}

void AFortPlayerControllerAthena::ClientStartRespawnPreparation(const FVector& RespawnLoc, const FRotator& RespawnRot, float RespawnCameraDist, FName InRespawnCameraBehavior, const FText& HUDReasonText)
{
    Reflection::FParams Params(FindStaticFunction_ClientStartRespawnPreparation(), true);
    if (!Params.Set(L"RespawnLoc", RespawnLoc) || !Params.Set(L"RespawnRot", RespawnRot) || !Params.Set(L"RespawnCameraDist", RespawnCameraDist)
        || !Params.Set(L"InRespawnCameraBehavior", InRespawnCameraBehavior))
    {
        return;
    }
    if (HUDReasonText.HasTextData() && Params.Has(L"HUDReasonText"))
    {
        Params.Set(L"HUDReasonText", HUDReasonText);
    }
    Params.Call(this);
}

bool AFortPlayerControllerAthena::UpdateRespawnPlace(const FVector& Location, const FRotator& Rotation)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<AController*>(this)->PlayerState)));
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    if (!AthenaState || !GameMode || !AFortPlayerStateAthena::HasRespawnData() || !FindStaticFunction_ServerSetRespawnData() || !FindStaticFunction_ClientStartRespawnPreparation())
    {
        return false;
    }
    if (AFortPlayerStateAthena::HasSetDeathInfo() && FDeathInfo::HasInitialized() && !AthenaState->DeathInfo.bInitialized)
    {
        return false;
    }
    FFortRespawnData& RespawnData = AthenaState->RespawnData;
    if (!RespawnData.bRespawnDataAvailable || (RespawnData.bClientIsReady && RespawnData.bServerIsReady) || !GameMode->IsRespawningAllowed(AthenaState))
    {
        return false;
    }
    const float CameraDistance = FFortRespawnData::HasRespawnCameraDistance() ? static_cast<float>(RespawnData.RespawnCameraDistance) : 0.0f;
    Reflection::FParams SetData(FindStaticFunction_ServerSetRespawnData(), true);
    if (!SetData.Set(L"RespawnLoc", Location) || !SetData.Set(L"RespawnRot", Rotation) || !SetData.Set(L"RespawnCameraDist", CameraDistance))
    {
        return false;
    }
    SetData.Call(this);
    ClientStartRespawnPreparation(Location, Rotation, CameraDistance, FName(), HasClientRespawnText() ? static_cast<const FText&>(ClientRespawnText) : FText());
    return true;
#else
    return false;
#endif
}

bool AFortPlayerControllerAthena::StartDelayedTeleport(const FVector& Location, const FRotator& Rotation, const wchar_t* CameraBehavior, const FText* HUDReasonText)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<AController*>(this)->PlayerState)));
    if (!HasDelayedTeleport() || !AthenaState || !GetWorld())
    {
        return false;
    }
    // TeleportVehicle's order for each of the vehicle's players: ServerSetRespawnData_Implementation (7.20 0xD61FB0, the
    // destination into the player state's RespawnData, camera distance 0), then ClientStartRespawnPreparation. The
    // server RPC runs here, on the server, as the build's own _Implementation; its fields are written directly where it
    // didn't store them.
    Reflection::FParams SetData(FindStaticFunction_ServerSetRespawnData(), true);
    if (SetData.Set(L"RespawnLoc", Location) && SetData.Set(L"RespawnRot", Rotation) && SetData.Set(L"RespawnCameraDist", 0.0f))
    {
        SetData.Call(this);
    }
    FFortRespawnData& RespawnData = AthenaState->RespawnData;
    const FVector Stored = RespawnData.RespawnLocation;
    if (!RespawnData.bRespawnDataAvailable || Stored.X != Location.X || Stored.Y != Location.Y || Stored.Z != Location.Z)
    {
        RespawnData.bClientIsReady = false;
        RespawnData.bServerIsReady = false;
        RespawnData.RespawnLocation = Location;
        RespawnData.RespawnRotation = Rotation;
        RespawnData.bRespawnDataAvailable = true;
    }
    // Without a camera behaviour the caller sends the preparation itself (PreLobbyIslandTeleport).
    if (CameraBehavior)
    {
        ClientStartRespawnPreparation(Location, Rotation, 0.0f, FName(CameraBehavior), HUDReasonText ? *HUDReasonText : FText());
    }
    bDelayedTeleporting = true;
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s sees the travel screen (%s) for (%.0f, %.0f, %.0f)"), *PlayerNameOf(this), CameraBehavior ? CameraBehavior : L"TeleportToLobbyIsland", Location.X, Location.Y,
        Location.Z);
    return true;
#else
    return false;
#endif
}

void AFortPlayerControllerAthena::FinishDelayedTeleportWhenReady(TFunction<void(AFortPlayerControllerAthena*, const FVector&, const FRotator&)> OnReady, int32_t Checks)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<AController*>(this)->PlayerState)));
    UWorld* World = GetWorld();
    // A respawn after a death meanwhile (RespawnPlayerAfterDeath clears bDelayedTeleporting) has the data now.
    if (!AthenaState || !World || !IsDelayedTeleporting())
    {
        return;
    }
    FFortRespawnData& RespawnData = AthenaState->RespawnData;
    // TeleportVehicle's timer (7.20 0xC9C210): with RespawnData stored, bServerIsReady; until the client is ready too
    // it sets itself again, 0.1 s later. Core's guard, which Epic's loop doesn't have: after 10 s the teleport goes ahead
    // without the client's word (its RespawnCameraData row's SafetyTime, 5 s, turns its camera back on by then), so a
    // client that never answers isn't left behind with bDelayedTeleporting holding every rift off it.
    constexpr float CheckRate = 0.1f;
    constexpr int32_t MaxChecks = 100;
    if (RespawnData.bRespawnDataAvailable)
    {
        RespawnData.bServerIsReady = true;
        if (!(RespawnData.bClientIsReady && RespawnData.bServerIsReady) && Checks < MaxChecks)
        {
            const TWeakObjectPtr<AFortPlayerControllerAthena> WeakThis(this);
            FTimerHandle Handle;
            World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakThis, OnReady, Checks]()
            {
                if (AFortPlayerControllerAthena* Controller = WeakThis.Get())
                {
                    Controller->FinishDelayedTeleportWhenReady(OnReady, Checks + 1);
                }
            }), CheckRate, false);
            return;
        }
        if (Checks >= MaxChecks)
        {
            UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s's client didn't say it was ready to travel; teleporting anyway"), *PlayerNameOf(this));
        }
    }
    // The move, with RespawnData still stored (PostLobbyIslandTeleport reads it), then the data cleared as
    // TeleportVehicle's timer does after its move (0xD7C2F0: bRespawnDataAvailable, bClientIsReady, bServerIsReady),
    // and bDelayedTeleporting as RespawnPlayerAfterDeath does.
    if (RespawnData.bRespawnDataAvailable)
    {
        const FVector Location = RespawnData.RespawnLocation;
        const FRotator Rotation = RespawnData.RespawnRotation;
        OnReady(this, Location, Rotation);
    }
    RespawnData.bRespawnDataAvailable = false;
    RespawnData.bClientIsReady = false;
    RespawnData.bServerIsReady = false;
    bDelayedTeleporting = false;
    // The client's camera back on the pawn (#497). Its preparation (7.20 0xD6A1E0, on the RespawnCameraData row's
    // timer) spawns its own ACameraActor at RespawnData's place and views it (SetViewTargetWithBlend); the camera actor
    // is 16:9-constrained, hence the bars on a 4:3 screen. Once ready (0xD38D80: ServerClientIsReadyToRespawn) it only
    // fades back in when it has a pawn (0xD39210 -> 0xD60320): nothing on the client views the pawn again. A respawn
    // after death gets that from the new pawn's possession (RespawnPlayerAfterDeath 0xD60080 -> ServerRestartPlayer
    // -> RestartPlayer -> Possess -> ClientRestart -> SetViewTarget(Pawn)); a teleported pawn is the one the client
    // already has, so the server sends the engine's ClientSetViewTarget, as its camera manager would for a view
    // target change (the server's view target was the pawn all along, so it sends nothing by itself).
    if (APawn* Pawn = GetPawn())
    {
        ClientSetViewTarget(reinterpret_cast<AActor*>(Pawn));
    }
#endif
}

void AFortPlayerControllerAthena::PreLobbyIslandTeleport()
{
#if WITH_SERVER_CODE
    // The hub start ServerTeleportToPlaygroundLobbyIsland stored: the travel screen with the hub's text, the
    // TeleportToLobbyIsland row of RespawnCameraData, and no rift on arrival.
    AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<AController*>(this)->PlayerState)));
    if (!AthenaState || !AFortPlayerStateAthena::HasRespawnData() || !FindStaticFunction_ClientStartRespawnPreparation())
    {
        return;
    }
    const FFortRespawnData& RespawnData = AthenaState->RespawnData;
    const FText* HubText = GetClientTravelToCreativeHubText();
    ClientStartRespawnPreparation(RespawnData.RespawnLocation, RespawnData.RespawnRotation, 0.0f, FName(L"TeleportToLobbyIsland"), HubText ? *HubText : FText());
    bDelayedTeleporting = true;
#endif
}

void AFortPlayerControllerAthena::PostLobbyIslandTeleport(AFortPlayerPawn* PlayerPawn)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<AController*>(this)->PlayerState)));
    if (!PlayerPawn || !AthenaState || reinterpret_cast<APawn*>(PlayerPawn) != GetPawn())
    {
        return;
    }
    const FFortRespawnData& RespawnData = AthenaState->RespawnData;
    TeleportPawnTo(this, RespawnData.RespawnLocation, RespawnData.RespawnRotation, L"the Creative hub");
    // The player has left their island: the link goes (CreativePlotLinkedVolume), and the setter recounts the island's
    // rifts. After the move (#569): 8.20's count (AFortAthenaCreativePortal::UpdateStatus, 0xE2F970) takes the
    // controller's GetCurrentVolume first (the volume manager's VolumeActivePlayers, which loses the player when the
    // pawn's overlap with the island ends) and the link only without one, so a recount before the move still counted
    // the player and the island's rift kept "1/x" with nobody on it. 7.x count the link alone.
    SetCreativePlotLinkedVolume(nullptr);
    // The published island's start panel (#844, #485) goes with ClientAlertLeaveIsland, at the manager's exit
    // (HandleClientExitVolume): the overlap end comes after this move. A build without the manager's event gets it here.
    if (!ClientExitVolumeHandler)
    {
        ClientAlertLeaveIsland();
    }
    // The same pawn arrives, where Epic's stripped trip would have given a new one: no island speed or flight in the hub.
    ResetCreativeMovementState();
    RemoveMutatorZoneEffects();
    AFortAthenaMutator_CreativeWeaponSettings::UpdatePlayerPickaxe(this);
    // What they picked up or took from the Creative inventory stays on the island (#499): a game's end resets its
    // players (AFortMinigame::ClearPlayerInventory), but a player who leaves for the hub, during a game or outside one,
    // isn't one of its players any more. 7.20 strips both this function and ClearDroppableItems, and nothing in the image
    // calls ClearDroppableItems, so it is called here, where the player arrives in the hub.
    if (FindStaticFunction_ClearDroppableItems())
    {
        if (const int32_t Removed = ClearDroppableItems(); Removed > 0)
        {
            UE_LOG(LogFortCreative, Log, TEXT("Creative: %s leaves %d items behind for the hub"), *PlayerNameOf(this), Removed);
        }
    }
#endif
}

int32_t AFortPlayerControllerAthena::ClearDroppableItems()
{
    return RemoveDroppableInventory(this, false);
}

int32_t AFortPlayerControllerAthena::RemoveDroppableItems()
{
    return RemoveDroppableInventory(this, true);
}

// What ClearDroppableItems and RemoveDroppableItems share.
static int32_t RemoveDroppableInventory(AFortPlayerControllerAthena* PlayerController, bool bKeepResources)
{
#if WITH_SERVER_CODE
    // Core's reconstruction: 7.10 and 7.20 strip ClearDroppableItems' body (the exec is the shared empty one, 7.20 0x83BA30).
    AFortInventory* Inventory = PlayerController->Role == ROLE_Authority ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    if (!Inventory || !AFortPlayerController::HasInventoryRemovalHook())
    {
        return 0;
    }
    // The game mode's StartingItems stay (on Creative's: the building pieces, the edit tool and wood).
    AFortGameModeAthena* GameMode = AFortGameModeAthena::GetCurrent(PlayerController);
    const TStructArray<FItemAndCount>* StartingItems = GameMode ? &static_cast<const TStructArray<FItemAndCount>&>(GameMode->StartingItems) : nullptr;
    const auto IsStartingItem = [StartingItems](const UFortItemDefinition* ItemDefinition)
    {
        for (int32_t Index = 0; StartingItems && Index < StartingItems->Num(); ++Index)
        {
            if (static_cast<UFortItemDefinition*>((*StartingItems)[Index].Item) == ItemDefinition)
            {
                return true;
            }
        }
        return false;
    };

    // The whole stack of each, collected first: a removal changes the inventory's item list.
    TArray<FGuid> Removals;
    TArray<UFortWorldItem*>& Instances = Inventory->Inventory.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        FFortItemEntry* Entry = Instances[Index] ? &static_cast<FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        UFortWorldItemDefinition* ItemDefinition = Entry ? Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition)) : nullptr;
        if (ItemDefinition && ItemDefinition->bCanBeDropped && !IsStartingItem(ItemDefinition)
            && !(bKeepResources && static_cast<EFortItemType>(ItemDefinition->ItemType) == EFortItemType::GetWorldResource()))
        {
            Removals.Add(Entry->ItemGuid);
        }
    }
    for (const FGuid& ItemGuid : Removals)
    {
        if (UFortWorldItem* WorldItem = Inventory->FindWorldItem(ItemGuid))
        {
            PlayerController->RemoveInventoryItem(ItemGuid, static_cast<int32_t>(static_cast<FFortItemEntry&>(WorldItem->ItemEntry).Count), true, true);
        }
    }
    return Removals.Num();
#else
    return 0;
#endif
}

bool AFortPlayerControllerAthena::HasItems(const TArray<EFortItemType>& ExcludedItemTypes) const
{
#if WITH_SERVER_CODE
    AFortInventory* Inventory = WorldInventory;
    if (!Inventory)
    {
        return false;
    }
    TArray<UFortWorldItem*>& Instances = Inventory->Inventory.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        FFortItemEntry* Entry = Instances[Index] ? &static_cast<FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        UFortItemDefinition* ItemDefinition = Entry ? static_cast<UFortItemDefinition*>(Entry->ItemDefinition) : nullptr;
        if (ItemDefinition && Entry->Count > 0 && !ExcludedItemTypes.Contains(ItemDefinition->ItemType))
        {
            UE_LOG(LogFortCreativeInventory, Log, TEXT("HasItems: %s has %d %s"), *GetName(), static_cast<int32_t>(Entry->Count), *ItemDefinition->GetName());
            return true;
        }
    }
    UE_LOG(LogFortCreativeInventory, Log, TEXT("HasItems: %s has none"), *GetName());
#endif
    return false;
}

int32_t AFortPlayerControllerAthena::ReduceDroppableResources(const float ReductionPercentage)
{
    int32_t Removed = 0;
#if WITH_SERVER_CODE
    AFortInventory* Inventory = Role == ROLE_Authority ? static_cast<AFortInventory*>(WorldInventory) : nullptr;
    const float Percentage = FMath::Clamp(ReductionPercentage, 0.0f, 1.0f);
    if (!Inventory || Percentage <= 0.0f)
    {
        return 0;
    }
    // Collected first: a removal changes the inventory's item list.
    TArray<TPair<FGuid, int32_t>> Removals;
    TArray<UFortWorldItem*>& Instances = Inventory->Inventory.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        FFortItemEntry* Entry = Instances[Index] ? &static_cast<FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        UFortWorldItemDefinition* ItemDefinition = Entry ? Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition)) : nullptr;
        if (ItemDefinition && ItemDefinition->bCanBeDropped && static_cast<EFortItemType>(ItemDefinition->ItemType) == EFortItemType::GetWorldResource())
        {
            const int32_t Count = -FMath::FloorToInt(static_cast<float>(static_cast<int32_t>(Entry->Count)) * -Percentage);
            if (Count > 0)
            {
                Removals.Add(TPair<FGuid, int32_t>{ Entry->ItemGuid, Count });
            }
        }
    }
    for (const TPair<FGuid, int32_t>& Removal : Removals)
    {
        RemoveInventoryItem(Removal.Key, Removal.Value, true, true);
        Removed += Removal.Value;
    }
#endif
    return Removed;
}

int32_t AFortPlayerControllerAthena::GetInventorySpace() const
{
    AFortInventory* Inventory = WorldInventory;
    return Inventory ? FMath::Max(Inventory->GetBackpackSpace(), 0) : 0;
}

DEFINE_FUNCTION(AFortPlayerControllerAthena::execReduceDroppableResources)
{
    P_GET_PROPERTY(UFloatProperty, Z_Param_ReductionPercentage);
    P_FINISH;
    P_NATIVE_BEGIN;
    AFortPlayerControllerAthena* const This = static_cast<AFortPlayerControllerAthena*>(Context);
    const int32_t Removed = This->ReduceDroppableResources(Z_Param_ReductionPercentage);
    UE_LOG(LogFortCreativeInventory, Log, TEXT("ReduceDroppableResources: %s loses %d building materials (%.0f%%) to a device"), *This->GetName(), Removed, Z_Param_ReductionPercentage * 100.0f);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortPlayerControllerAthena::execGetInventorySpace)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    AFortPlayerControllerAthena* const This = static_cast<AFortPlayerControllerAthena*>(Context);
    const int32_t Space = This->GetInventorySpace();
    UE_LOG(LogFortCreativeInventory, Log, TEXT("GetInventorySpace: %s has room for %d items"), *This->GetName(), Space);
    *static_cast<int32_t*>(RESULT_PARAM) = Space;
    P_NATIVE_END;
}

bool AFortPlayerControllerAthena::HasItemsCall(AFortPlayerControllerAthena* This, const TArray<EFortItemType>& ExcludedItemTypes)
{
    return This->HasItems(ExcludedItemTypes);
}

DEFINE_FUNCTION(AFortPlayerControllerAthena::execHasItems)
{
    TArray<EFortItemType> Z_Param_ExcludedItemTypes;
    P_STACK.StepCompiledIn<UArrayProperty>(&Z_Param_ExcludedItemTypes);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<bool*>(RESULT_PARAM) = static_cast<AFortPlayerControllerAthena*>(Context)->HasItems(Z_Param_ExcludedItemTypes);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortPlayerControllerAthena::execClearDroppableItems)
{
    // 15.50 gave it bAllowShouldDropItemOverride, which has to be stepped; its body is gone, and so what it changed.
    static const bool bHasOverrideParam = FindStaticFunction_ClearDroppableItems()->FindPropertyByName(FName(L"bAllowShouldDropItemOverride")) != nullptr;
    if (bHasOverrideParam)
    {
        P_GET_UBOOL(bAllowShouldDropItemOverride);
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    AFortPlayerControllerAthena* const This = static_cast<AFortPlayerControllerAthena*>(Context);
    const int32_t Removed = This->ClearDroppableItems();
    UE_LOG(LogFortCreativeInventory, Log, TEXT("ClearDroppableItems: %s loses %d items to a device"), *This->GetName(), Removed);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortPlayerControllerAthena::execRemoveDroppableItems)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    AFortPlayerControllerAthena* const This = static_cast<AFortPlayerControllerAthena*>(Context);
    const int32_t Removed = This->RemoveDroppableItems();
    UE_LOG(LogFortCreativeInventory, Log, TEXT("RemoveDroppableItems: %s loses %d items to a device and keeps the building materials"), *This->GetName(), Removed);
    P_NATIVE_END;
}

void AFortPlayerControllerAthena::HookDroppableItemNatives()
{
#if WITH_SERVER_CODE
    // 10.20 on, as the other Creative devices (10.31: Clear/RemoveDroppableItems run the shared empty exec 0xB33200, HasItems
    // calls the stub "xor al, al"). 10.10 and older are stripped too but keep the build's (owner's rule for this widening,
    // 2026-12-12: builds before 10.20 unchanged). No ClearInventorySpaces (stripped too, 11.01 exec 0x1E934E0): neither the
    // image nor a package of 11.00 or 11.01 calls it.
    UFunction* const Clear = FindStaticFunction_ClearDroppableItems();
    UFunction* const Remove = FindStaticFunction_RemoveDroppableItems();
    UFunction* const Has = FindStaticFunction_HasItems();
    if (Packed::Changelist() < 8456527 || !Clear || !Remove || !Has)
    {
        return;
    }
    if (!AFortPlayerController::HasInventoryRemovalHook())
    {
        UE_LOG(LogFortCreative, Error, TEXT("Finder: AFortPlayerControllerAthena::ClearDroppableItems and RemoveDroppableItems need the inventory removal hook, not restored"));
    }
    else if (!Finder::ExecRunsStub(Clear) || !Finder::ExecRunsStub(Remove))
    {
        UE_LOG(LogFortCreative, Log, TEXT("Finder: AFortPlayerControllerAthena::ClearDroppableItems and RemoveDroppableItems aren't both stripped in this build, left alone"));
    }
    else
    {
        Clear->SetNativeFunc(&execClearDroppableItems);
        Remove->SetNativeFunc(&execRemoveDroppableItems);
        UE_LOG(LogFortCreative, Log, TEXT("Hook AFortPlayerControllerAthena::ClearDroppableItems and RemoveDroppableItems: native"));
    }
    // Its exec (11.01 0x1E465E0) steps the array and frees it after the call, so only the call changes.
    if (uint8_t* const Call = Finder::StrippedBodyCall(Has, &Finder::IsStubFunction))
    {
        Hooks::RedirectCall(L"AFortPlayerControllerAthena::HasItems", Call, reinterpret_cast<void*>(&HasItemsCall));
        UE_LOG(LogFortCreative, Log, TEXT("Finder: AFortPlayerControllerAthena::HasItems's body (call at 0x%llX) is stripped, restored"), reinterpret_cast<uintptr_t>(Call) - Finder::ImageBase());
    }
    else if (Finder::ExecHasNoBody(Has) && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        Has->SetNativeFunc(&execHasItems);
        UE_LOG(LogFortCreative, Log, TEXT("Hook AFortPlayerControllerAthena::HasItems: native"));
    }
    else
    {
        UE_LOG(LogFortCreative, Log, TEXT("Finder: AFortPlayerControllerAthena::HasItems has no stripped body in this build, left alone"));
    }
    // The Item Granter's, from 11.10 (CL-9901083: execs 0x1F66C40 and 0x20F59E0 call the shared empty function 0x3CB610
    // and the shared "return 0" 0x3CB620). RemoveDroppableTaggedItems, new beside them, is stripped too, but neither the
    // image nor a package calls it. The UFunctions get Core's natives; the execs' calls stay: the linker folded
    // ReduceDroppableResources' with those of 30 other functions on 11.11 (CL-10082788 0x1F6ACB0) and 36 on 11.20
    // (CL-10297577 0x1F81560), UCaptureComponent's setters, AFortPlayerPawn::UpdateGameStateModifiedGravity and
    // AFortPlayerControllerZone::SetVehicleFuel among them.
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        UE_LOG(LogFortCreative, Error, TEXT("Finder: FFrame::Step not found, AFortPlayerControllerAthena::ReduceDroppableResources and GetInventorySpace aren't restored"));
        return;
    }
    const auto RestoreNative = [](const wchar_t* Name, UFunction* Function, FNativeFuncPtr Native)
    {
        if (!Function)
        {
            return;
        }
        if (Finder::HasStrippedBody(Function))
        {
            Function->SetNativeFunc(Native);
            UE_LOG(LogFortCreative, Log, TEXT("Hook %s: native"), Name);
        }
        else
        {
            UE_LOG(LogFortCreative, Log, TEXT("Finder: %s has no stripped body in this build, left alone"), Name);
        }
    };
    if (AFortPlayerController::HasInventoryRemovalHook())
    {
        RestoreNative(L"AFortPlayerControllerAthena::ReduceDroppableResources", FindStaticFunction_ReduceDroppableResources(), &execReduceDroppableResources);
    }
    RestoreNative(L"AFortPlayerControllerAthena::GetInventorySpace", FindStaticFunction_GetInventorySpace(), &execGetInventorySpace);
#endif
}

void AFortPlayerControllerAthena::ResetCreativeMovementState()
{
#if WITH_SERVER_CODE
    // Epic's 7.10-7.30 respawn a game's players for its warmup (AFortMinigame::RespawnMinigamePlayers) and take a player
    // back to the hub (ServerTeleportToPlaygroundLobbyIsland) in server code the builds strip (7.30: exec 0x84BD00, slot
    // 0x442); Core moves the same pawn there instead, so what the old pawn was doing goes with it.
    if (Role != ROLE_Authority)
    {
        return;
    }
    // The Movement Modulator (Toy_Floor_SpeedIncrease): GA_Toy_SpeedAdjust applies GE_Toy_SpeedAdjust (HasDuration, the
    // device's DurationValue, 3 to 120 s; Run/Sprint/Crouched speeds and TopSpeedScale) to the pawn's ability system,
    // which for a player is the player state's (7.30 0x13B8C40 sets the pawn's from it), so the effect outlives a pawn.
    // Loaded only once a device's ability set loaded it: nobody can have it otherwise, and older builds don't have it.
    UClass* const Effect = FindObject<UClass>(nullptr, L"/Game/Abilities/Toys/SpeedBoost/GE_Toy_SpeedAdjust.GE_Toy_SpeedAdjust_C");
    AFortPlayerState* FortPlayerState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<AController*>(this)->PlayerState)));
    UAbilitySystemComponent* AbilitySystem = Effect && FortPlayerState
        ? static_cast<UAbilitySystemComponent*>(FortPlayerState->AbilitySystemComponent) : nullptr;
    if (Effect && AbilitySystem && AbilitySystem->GetGameplayEffectCount(Effect, nullptr, false) > 0
        && AbilitySystem->RemoveActiveGameplayEffectBySourceEffect(Effect, nullptr, -1))
    {
        UE_LOG(LogFortCreative, Log, TEXT("Creative: %s loses the Movement Modulator's speed (GE_Toy_SpeedAdjust)"), *PlayerNameOf(this));
    }

    // The revoked phone (#727): a held item that left the inventory is left to the server when its weapon is an ability
    // or vehicle weapon. 9.30's client quickbar removal (0x11EB0D0 -> next tick 0x11D7270), for the focused slot of a
    // bar other than the building one, activates no replacement when the pawn's CurrentlyAttachedWeapon's WeaponData
    // has AbilityWeapon or VehicleWeapon (FFortGameplayTags +0x8B0/+0x8B8, 0x14F50E0), and WID_CreativeTool is
    // AbilityWeapon.Ranged. Epic's trip ends on a new pawn, which the client equips; the same pawn keeps the phone, so
    // the server has the client equip the pickaxe, as for a new pawn (GiveLoadoutPickaxe). Client quickbars only (7.40+).
    AFortPawn* HeldPawn = MyFortPawn;
    AFortWeapon* Held = HeldPawn && AFortPawn::HasCurrentWeapon() ? static_cast<AFortWeapon*>(HeldPawn->CurrentWeapon) : nullptr;
    AFortInventory* Inventory = WorldInventory;
    UFortWorldItemDefinition* Pickaxe = Held && Inventory && !HasQuickBars() && FindStaticFunction_ClientEquipItem()
        && !Inventory->FindWorldItem(static_cast<FGuid&>(Held->ItemEntryGuid)) ? GetLoadoutPickaxe() : nullptr;
    if (Pickaxe)
    {
        TArray<UFortWorldItem*>& Instances = Inventory->Inventory.ItemInstances;
        for (int32_t Index = 0; Index < Instances.Num(); ++Index)
        {
            FFortItemEntry& Entry = Instances[Index]->ItemEntry;
            if (static_cast<UFortItemDefinition*>(Entry.ItemDefinition) == Pickaxe)
            {
                ClientEquipItem(Entry.ItemGuid, true);
                UE_LOG(LogFortCreative, Log, TEXT("Creative: %s held %s, whose item is gone: the client equips %s"), *PlayerNameOf(this), *Held->GetName(), *Pickaxe->GetName());
                break;
            }
        }
    }

    // Creative flight (#512): a new pawn wouldn't be flying.
    if (StopCreativeFlight(this))
    {
        UE_LOG(LogFortCreative, Log, TEXT("Creative: %s stops flying (ServerCreativeStopFly, ClientCreativeStopFly)"), *PlayerNameOf(this));
    }
#endif
}

void AFortPlayerControllerAthena::RemoveMutatorZoneEffects()
{
#if WITH_SERVER_CODE
    // The Mutator Zone (Device_Floor_NoWeaponZone and its wall and ceiling) puts GE_Device_MutatorZone_NoWeapon and
    // _NoBuilding (Infinite, stacking) on a player inside. Its end overlap takes one stack off, and only from a player its
    // team and class options still take (14.20: Affects Target, then the use restriction's State Checks): one who has their
    // team from before the game back, or has left the game, keeps both. A new pawn doesn't lose them either: they are on
    // the player state's ability system. So is the game setting Player Collision's (15.10: GE_DisablePawnCollisions,
    // infinite), which goes with the game.
    AFortPlayerState* FortPlayerState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<AController*>(this)->PlayerState)));
    UAbilitySystemComponent* AbilitySystem = Role == ROLE_Authority && FortPlayerState && UAbilitySystemComponent::FindStaticFunction_RemoveActiveEffectsWithTags()
        ? static_cast<UAbilitySystemComponent*>(FortPlayerState->AbilitySystemComponent) : nullptr;
    const FName ZoneTag(L"GameplayEffect.Trap.MutatorZone", FNAME_Find);
    const FName NoCollisionTag(AFortAthenaMutator_GameplayEffect::StaticClass() ? L"Gameplay.Collision.Pawn.Ignore" : L"None", FNAME_Find);
    FGameplayTagContainer Tags;
    if (!ZoneTag.IsNone())
    {
        Tags.AddTag(FGameplayTag(ZoneTag));
    }
    // Only granted by its effect, which has no tag of its own.
    FGameplayTagContainer GrantedTags;
    if (!NoCollisionTag.IsNone())
    {
        GrantedTags.AddTag(FGameplayTag(NoCollisionTag));
    }
    if (!AbilitySystem || (ZoneTag.IsNone() && NoCollisionTag.IsNone()))
    {
        return;
    }
    if (const int32_t Removed = (ZoneTag.IsNone() ? 0 : AbilitySystem->RemoveActiveEffectsWithTags(Tags))
        + (NoCollisionTag.IsNone() ? 0 : AbilitySystem->RemoveActiveEffectsWithGrantedTags(GrantedTags)))
    {
        UE_LOG(LogFortCreative, Log, TEXT("Creative: %s loses %d effects of a Mutator Zone or of the game's settings"), *PlayerNameOf(this), Removed);
    }
#endif
}

// Whether the pawn is in MOVE_Flying, as Creative flight (StartFly) puts it.
static bool IsCreativeFlying(AFortPlayerControllerAthena* PlayerController)
{
    APawn* const Pawn = PlayerController->GetPawn();
    ACharacter* const Character = Pawn ? Cast<ACharacter>(reinterpret_cast<UObject*>(Pawn)) : nullptr;
    UCharacterMovementComponent* const Movement = Character ? static_cast<UCharacterMovementComponent*>(Character->CharacterMovement) : nullptr;
    constexpr uint8_t MOVE_Flying = 5;
    return Movement && Movement->MovementMode == MOVE_Flying;
}

// Core's: a flying player stops through the game's own ServerCreativeStopFly and ClientCreativeStopFly (#512). False
// where the pawn isn't flying or the build has neither.
static bool StopCreativeFlight(AFortPlayerControllerAthena* PlayerController)
{
#if WITH_SERVER_CODE
    // AFortPlayerControllerGameplay's StartFly (7.30 0x14384F0) puts the pawn in MOVE_Flying. The game's own
    // ServerCreativeStopFly_Implementation (7.30 0x1436500: a Creative game's StopFly 0x14389C0, MOVE_Falling, the fly
    // tags off, OnCreativeFlyChangedDelegate, the timer cleared) runs here, and ClientCreativeStopFly (the same body) on
    // the player's client, whose movement leads its pawn's.
    UObject* const Self = reinterpret_cast<UObject*>(PlayerController);
    UFunction* const ServerStopFly = Self->FindFunction(FName(L"ServerCreativeStopFly", FNAME_Find));
    UFunction* const ClientStopFly = ServerStopFly ? Self->FindFunction(FName(L"ClientCreativeStopFly", FNAME_Find)) : nullptr;
    if (!ClientStopFly || !IsCreativeFlying(PlayerController))
    {
        return false;
    }
    Reflection::FParams ServerParams(ServerStopFly, true);
    ServerParams.Call(PlayerController);
    Reflection::FParams ClientParams(ClientStopFly, true);
    ClientParams.Call(PlayerController);
    return true;
#else
    return false;
#endif
}

void AFortPlayerControllerAthena::OnVerifyAllowedToFly()
{
#if WITH_SERVER_CODE
    // StartFly (10.40 0x943A75A0) sets VerifyAllowedToFlyTimerHandle once, UFortGlobals::FlyVerificationInterval on
    // (10.40 GameSingleton +0xA4), on authority only; this method is what it binds. 7.30, 10.40 and 11.00 (checked) all
    // compiles it out (its exec and the bound method are the shared empty function), so no body survives. Core's, from
    // 10.40's own pieces: the owning client's check (10.40 0x943B7B10: a Creative game, !IsAllowedToFly and the pawn in
    // MOVE_Flying -> StopFly and ServerCreativeStopFly) runs here on the server, and the timer is set again while the
    // player may still fly. IsAllowedToFly (10.40 0x943AFE60) is the game's: false once the volume manager has the
    // player in no volume they can create in, no fly item and no mutator allowing it.
    if (Role != ROLE_Authority || !IsCreativeFlying(this))
    {
        return;
    }
    Reflection::FParams Allowed(FindStaticFunction_IsAllowedToFly(), true);
    if (!Allowed.Call(this))
    {
        return;
    }
    if (!Allowed.Take<bool>(L"ReturnValue"))
    {
        if (StopCreativeFlight(this))
        {
            UE_LOG(LogFortCreative, Log, TEXT("Creative: %s may no longer fly here and stops flying (OnVerifyAllowedToFly)"), *PlayerNameOf(this));
        }
        return;
    }
    const UFortGlobals* const Globals = UFortGlobals::Get();
    const float Interval = Globals ? Globals->FlyVerificationInterval : 0.0f;
    UWorld* const World = Interval > 0.0f ? GetWorld() : nullptr;
    if (World)
    {
        World->GetTimerManager().SetTimer(GetMember_VerifyAllowedToFlyTimerHandle(), FTimerDelegate::CreateUObject(this, &AFortPlayerControllerAthena::OnVerifyAllowedToFly),
            Interval, false);
    }
#endif
}

void AFortPlayerControllerAthena::OnVerifyAllowedToFlyHK(AFortPlayerControllerAthena* This)
{
    This->OnVerifyAllowedToFly();
}

void AFortPlayerControllerAthena::MoveToolRemoved()
{
#if WITH_SERVER_CODE
    // 7.40 (CL-5046157) keeps the quickbars on the client, which moves off a held item only when the server queues it a
    // quickbar change (DelayedQuickBarActions). A weapon whose item leaves the inventory is marked pending destroy (on
    // authority, AFortWeapon's inventory handler 0x15BB1F0 sets the flag at 0x15BB2B7 once its item guid is gone), but
    // the queue and the destroy wait for an ability to end on the pawn (AFortPawn's handler 0x13D35F0 -> 0x15A3FF0).
    // Holding the phone runs no ability, so the revoked phone stayed in the player's hands in the hub (#554). The same
    // handler runs here, as the tool is taken; it sends the client the Replace that moves its quickbar off the phone.
    AFortPawn* Pawn = Role == ROLE_Authority ? static_cast<AFortPawn*>(MyFortPawn) : nullptr;
    AFortWeapon* Weapon = Pawn ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
    AFortInventory* Inventory = WorldInventory;
    if (!Weapon || !Inventory || Inventory->FindWorldItem(static_cast<FGuid&>(Weapon->ItemEntryGuid)))
    {
        return;
    }
    Weapon->SetPendingDestroyDueToDurability();
    if (Weapon->HandlePendingDestroy())
    {
        UE_LOG(LogFortCreative, Log, TEXT("Creative: %s loses the Creative phone from their hands (%s: its quickbar slot replaced, the weapon destroyed)"), *PlayerNameOf(this),
            *Weapon->GetName());
    }
#endif
}

DEFINE_FUNCTION(AFortPlayerControllerAthena::execMoveToolRemoved)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerControllerAthena*>(Context)->MoveToolRemoved();
    P_NATIVE_END;
}

static UFunction* CreativeModeEnabledChangedHandler = nullptr;
// 12.00: Core's HandlePermissions triggers (NeedsNativeHandlePermissions).
static UFunction* CreativePermissionsChangedHandler = nullptr;
static UFunction* ClientVolumeChangedHandler = nullptr;

// TSoftObjectPtr::Get as Epic's: the weak pointer, else the object the path names if it is in memory. Core's
// TAssetPtr::Get reads only the weak pointer, which nothing in 9.00 fills for CreativeMoveToolItemDefinition (#683:
// the grant and the removal found no phone and did nothing).
static UFortWorldItemDefinition* GetCreativeMoveToolItemDefinition(const TAssetPtr<UFortWorldItemDefinition>& Reference)
{
    if (UFortWorldItemDefinition* Loaded = Reference.Get())
    {
        return Loaded;
    }
    const FStringAssetReference& Path = Reference.ToStringReference();
    return Path.IsValid() ? FindObject<UFortWorldItemDefinition>(nullptr, *Path.ToString()) : nullptr;
}

static bool HasCreativePhone(AFortInventory* Inventory, UFortWorldItemDefinition* Phone)
{
    if (Inventory)
    {
        TArray<UFortWorldItem*>& Instances = Inventory->Inventory.ItemInstances;
        for (int32_t Index = 0; Index < Instances.Num(); ++Index)
        {
            if (Instances[Index] && static_cast<UFortItemDefinition*>(Instances[Index]->ItemEntry.ItemDefinition) == Phone)
            {
                return true;
            }
        }
    }
    return false;
}

void AFortPlayerControllerAthena::GrantCreativePhoneItemDefLoadedCallback()
{
#if WITH_SERVER_CODE
    // Core's (no build has the body): the phone once its definition is in, given as 8.51's Athena_PlayerController's
    // GrantItem gives it (GiveItemToInventoryOwner, one, notified, level -1), unless the player has it already, then put
    // in its slot by the owning client.
    UFortWorldItemDefinition* Phone = GetCreativeMoveToolItemDefinition(CreativeMoveToolItemDefinition);
    Reflection::FParams Enabled(FindStaticFunction_IsCreativeModeEnabled(), true);
    if (Role != ROLE_Authority || !Phone || !Enabled.Call(this) || !Enabled.Take<bool>(L"ReturnValue"))
    {
        return;
    }
    AFortInventory* Inventory = WorldInventory;
    const bool bHasPhone = HasCreativePhone(Inventory, Phone);
    if (!bHasPhone)
    {
        UFortKismetLibrary::K2_GiveItemToPlayer(this, Phone, 1, true, -1);
    }
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s may edit their island: %s the Creative phone (%s)"), *PlayerNameOf(this), bHasPhone ? L"keeps" : L"gets", *Phone->GetName());
    // 9.40 renamed the client's slot call ClientCreativePhoneCreated (its server caller is compiled out with the grant).
    UFunction* const SlotFunction = FindStaticFunction_ClientEnsureCreativePhoneIsInProperSlot() ? FindStaticFunction_ClientEnsureCreativePhoneIsInProperSlot()
        : FindStaticFunction_ClientCreativePhoneCreated();
    Reflection::FParams Slot(SlotFunction, true);
    Slot.Call(this);
#endif
}

DEFINE_FUNCTION(AFortPlayerControllerAthena::execGrantCreativePhoneItemDefLoadedCallback)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerControllerAthena*>(Context)->GrantCreativePhoneItemDefLoadedCallback();
    P_NATIVE_END;
}

void AFortPlayerControllerAthena::CreateCreativeQuickbarComponent()
{
#if WITH_SERVER_CODE
    // Restored (Epic's function name isn't known): 11.01 and 11.10 never read CreativeQuickbarClass, so nothing makes the component
    // the server replicates (11.10 CL-9901083 keeps its load handle at +0x2088 and its destruction in EndPlay, 0x1B8A230).
    // A client without it has no Creative quickbar, though the phone has its slot there. 11.10 is the first build whose
    // quickbar is on by default (IsCreativeQuickbarEnabled: the cvar the controller's constructor reads, 0x61A2038, is 1; 11.01's
    // 0x67265D4 is 0, which leaves it to the account's "fortnite:creative:CreativeQuickbar" token).
    if (Role != ROLE_Authority || !Member_CreativeQuickbarClass.IsAvailable() || !Member_CreativeQuickbarComponent.IsAvailable() || CreativeQuickbarComponent)
    {
        return;
    }
    Reflection::FParams Enabled(FindStaticFunction_IsCreativeQuickbarEnabled(), true);
    if (!Enabled.Call(this) || !Enabled.Take<bool>(L"ReturnValue"))
    {
        return;
    }
    // Core's: loaded at once where Epic's waits for the streamable manager, as the phone below.
    const TAssetSubclassOf<UClass>& QuickbarClass = CreativeQuickbarClass;
    UObject* const Quickbar = UCreativeQuickbarComponent::CreateFor(this, QuickbarClass.LoadSynchronous());
    CreativeQuickbarComponent = Quickbar;
    // The content manager's creation is stripped the same way (11.10: the controller's EndPlay, 0x1373AC0, destroys it). The
    // client needs its own before the first slot fills, for the thumbnail.
    UClass* const ManagerClass = UCreativeUserContentManager::StaticClass();
    if (ManagerClass && Member_CreativeUserContentManager.IsAvailable() && !CreativeUserContentManager)
    {
        CreativeUserContentManager = UCreativeQuickbarComponent::CreateFor(this, ManagerClass);
    }
    ForceNetUpdate();
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s gets the Creative quickbar (%s, its content manager %s)"), *PlayerNameOf(this), Quickbar ? *Quickbar->GetName() : L"not made",
        GetCreativeUserContentManager() ? L"made" : L"not made");
#endif
}

static UCreativeQuickbarComponent* GetCreativeQuickbarComponent(const AFortPlayerControllerAthena* PlayerController)
{
    return AFortPlayerControllerAthena::HasCreativeQuickbarComponent() ? Cast<UCreativeQuickbarComponent>(static_cast<UObject*>(PlayerController->CreativeQuickbarComponent)) : nullptr;
}

UCreativeUserContentManager* AFortPlayerControllerAthena::GetCreativeUserContentManager() const
{
    return Member_CreativeUserContentManager.IsAvailable() ? Cast<UCreativeUserContentManager>(static_cast<UObject*>(CreativeUserContentManager)) : nullptr;
}

bool AFortPlayerControllerAthena::IsCreativeModeEnabledOnServer()
{
    Reflection::FParams Params(FindStaticFunction_IsCreativeModeEnabled(), true);
    return Params.Call(this) && Params.Take<bool>(L"ReturnValue");
}

bool AFortPlayerControllerAthena::CanPlayerCreateInCurrentVolume()
{
    UFunction* const Function = FindStaticFunction_CanPlayerCreateInCurrentVolume();
    if (!Function)
    {
        return true;
    }
    Reflection::FParams Params(Function, true);
    return Params.Call(this) && Params.Take<bool>(L"ReturnValue");
}

void AFortPlayerControllerAthena::HandleCreativeModeEnabledChanged(bool bIsEnabled)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return;
    }
    const TAssetPtr<UFortWorldItemDefinition>& PhoneReference = CreativeMoveToolItemDefinition;
    const auto UpdateSlotItems = [this](bool bGive)
    {
        if (UCreativeQuickbarComponent* const Quickbar = GetCreativeQuickbarComponent(this))
        {
            Quickbar->UpdateSlotItems(bGive);
        }
    };
    if (!bIsEnabled)
    {
        UpdateSlotItems(false);
        // As 8.51's RevokeItem (K2_RemoveItemFromPlayer, all of them, forced).
        if (UFortWorldItemDefinition* Phone = GetCreativeMoveToolItemDefinition(PhoneReference))
        {
            UFortKismetLibrary::K2_RemoveItemFromPlayer(this, Phone, -1, true);
        }
        else
        {
            UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s may no longer edit here: the Creative phone definition could not be resolved for removal"), *PlayerNameOf(this));
        }
        return;
    }
    CreateCreativeQuickbarComponent();
    UpdateSlotItems(true);
    // Core's: the definition loads at once on the game thread where Epic's waits for the streamable manager; the grant is
    // the game's own callback either way.
    if (PhoneReference.LoadSynchronous())
    {
        Reflection::FParams Grant(FindStaticFunction_GrantCreativePhoneItemDefLoadedCallback(), true);
        Grant.Call(this);
    }
#endif
}

DEFINE_FUNCTION(AFortPlayerControllerAthena::execHandleCreativeModeEnabledChanged)
{
    P_GET_UBOOL(bIsEnabled);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerControllerAthena*>(Context)->HandleCreativeModeEnabledChanged(bIsEnabled);
    P_NATIVE_END;
}

void AFortPlayerControllerAthena::BindCreativeModeEnabledChanged(AFortPlayerControllerAthena* Controller)
{
#if WITH_SERVER_CODE
    if (Controller && CreativeModeEnabledChangedHandler)
    {
        FMulticastScriptDelegate& Changed = Controller->OnCreativeModeEnabledChangedDelegate;
        Changed.AddUniqueDynamic(Controller, CreativeModeEnabledChangedHandler->GetFName());
    }
    if (AFortVolumeManager* Manager = Controller && ClientExitVolumeHandler ? AFortVolumeManager::Get(Controller) : nullptr)
    {
        FMulticastScriptDelegate& Exited = Manager->OnClientExitVolume;
        Exited.AddUniqueDynamic(Controller, ClientExitVolumeHandler->GetFName());
    }
    // 12.00: what Athena_PlayerController's BeginPlay bound to PermissionsChanged up to 11.50, and its volume events.
    if (Controller && CreativePermissionsChangedHandler && ClientVolumeChangedHandler)
    {
        FMulticastScriptDelegate& PermissionsChanged = Controller->OnCreativePermissionsChanged;
        PermissionsChanged.AddUniqueDynamic(Controller, CreativePermissionsChangedHandler->GetFName());
        if (AFortVolumeManager* Manager = AFortVolumeManager::Get(Controller))
        {
            FMulticastScriptDelegate& Entered = Manager->OnClientEnterVolume;
            FMulticastScriptDelegate& Exited = Manager->OnClientExitVolume;
            Entered.AddUniqueDynamic(Controller, ClientVolumeChangedHandler->GetFName());
            Exited.AddUniqueDynamic(Controller, ClientVolumeChangedHandler->GetFName());
        }
    }
#endif
}

void AFortPlayerControllerAthena::SetIsCreativeModeEnabled(bool bIsEnabled)
{
#if WITH_SERVER_CODE
    if (UFunction* Setter = FindStaticFunction_SetIsCreativeModeEnabled())
    {
        Reflection::FParams Params(Setter, true);
        if (Params.Set(L"bIsEnabled", bIsEnabled))
        {
            Params.Call(this);
        }
        return;
    }
    if (Role != ROLE_Authority || !Member_bIsCreativeModeEnabled.IsAvailable() || bIsCreativeModeEnabled == bIsEnabled)
    {
        return;
    }
    bIsCreativeModeEnabled = bIsEnabled;
    ForceNetUpdate();
    // What the client's OnRep_IsCreativeModeEnabled (12.00 0x...90D02BF0) ends with, on the server.
    bool bParam = bIsEnabled;
    const FMulticastScriptDelegate& Changed = OnCreativeModeEnabledChangedDelegate;
    Changed.ProcessMulticastDelegate(&bParam);
#endif
}

// Whether the build needs Core's HandlePermissions (12.00: no SetIsCreativeModeEnabled UFunction).
static bool NeedsNativeHandlePermissions()
{
    return !AFortPlayerControllerAthena::FindStaticFunction_SetIsCreativeModeEnabled() && AFortPlayerControllerAthena::HasIsCreativeModeEnabled()
        && AFortPlayerControllerAthena::HasCreativePermissionsChanged()
        && AFortVolumeManager::HasClientVolumeEvents() && UFortLevelSaveComponent::FindStaticFunction_DoesPlayerHavePermissionToEdit()
        && AFortVolumeManager::FindStaticFunction_GetVolumeForPlayerState();
}

void AFortPlayerControllerAthena::HandlePermissions(AFortVolume* Volume)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return;
    }
    UFortLevelSaveComponent* Component = Volume ? UFortLevelSaveComponent::GetForVolume(reinterpret_cast<AActor*>(Volume)) : nullptr;
    const FUniqueNetIdRepl* UserId = UniqueIdOf(this);
    const bool bReadOnly = Volume && static_cast<uint8_t>(Volume->VolumeState) == 1;
    // Battle Lab (bEnableCreativeMode, its island a BP_FortVolume_BattleLab with a level save) gives no Creative tools:
    // its owner has the Battle Lab device picker (UFortControllerComponent_BattleLabDeviceManager), and the build's own
    // IsAllowedToFly (12.30 0x22ED330) asks for a Creative playlist that isn't Battle Lab before the island's edit
    // permission. Best guess that Epic's server half gated creative mode the same way (it is compiled out, CoreV2 #1107).
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld() ? GetWorld()->GetGameState() : nullptr));
    const bool bBattleLab = GameState && GameState->IsBattleLabModePlaylist();
    const bool bMayEdit = !bBattleLab && Component && !bReadOnly && UserId && Component->DoesPlayerHavePermissionToEdit(*UserId);
    if (bMayEdit != IsCreativeModeEnabledOnServer())
    {
        UE_LOG(LogFortCreative, Log, TEXT("Creative: %s %s (HandlePermissions, %s)"), *PlayerNameOf(this), bMayEdit ? L"may edit here: creative mode on" : L"may not edit here: creative mode off",
            Volume ? *FString::Printf(L"the island %s%s%s", *Volume->GetName(), bReadOnly ? L", read-only" : L"", bBattleLab ? L", Battle Lab" : L"") : L"no island");
    }
    SetIsCreativeModeEnabled(bMayEdit);
    // For a client that took its pawn (ServerAcknowledgePossession) before it had the island's volume.
    UFortPropertyOverrideReplComponent::ResendHoldersAfterVolumes(this);
#endif
}

DEFINE_FUNCTION(AFortPlayerControllerAthena::execHandleCreativePermissionsChanged)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    AFortPlayerControllerAthena* const Controller = static_cast<AFortPlayerControllerAthena*>(Context);
    APlayerState* State = static_cast<APlayerState*>(reinterpret_cast<AController*>(Controller)->PlayerState);
    AFortVolumeManager* Manager = State ? AFortVolumeManager::Get(Controller) : nullptr;
    Controller->HandlePermissions(Manager ? Manager->GetVolumeForPlayerState(State) : nullptr);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortPlayerControllerAthena::execHandleClientVolumeChanged)
{
    P_GET_OBJECT(APlayerState, Z_Param_Client);
    P_GET_OBJECT(AFortVolume, Z_Param_Volume);
    P_FINISH;
    P_NATIVE_BEGIN;
    AFortPlayerControllerAthena* const Controller = static_cast<AFortPlayerControllerAthena*>(Context);
    APlayerState* State = static_cast<APlayerState*>(reinterpret_cast<AController*>(Controller)->PlayerState);
    // The manager broadcasts every player's moves; the exit comes after the removal, so the island is read back.
    AFortVolumeManager* Manager = State && Z_Param_Client == State ? AFortVolumeManager::Get(Controller) : nullptr;
    if (Manager)
    {
        Controller->HandlePermissions(Manager->GetVolumeForPlayerState(State));
    }
    P_NATIVE_END;
}

void AFortPlayerControllerAthena::ClientAlertLeaveIsland()
{
    if (UFunction* Function = FindStaticFunction_ClientAlertLeaveIsland())
    {
        Reflection::FParams Params(Function);
        Params.Call(this);
    }
}

void AFortPlayerControllerAthena::HandleClientExitVolume(APlayerState* Client, AFortVolume* Volume)
{
#if WITH_SERVER_CODE
    // The published island's start panel (CreativeMiniGameMessage: the island's name, Support a Creator, START GAME) stayed
    // up in the hub (#844, #485). Its blueprint shows it for an island in its pre-game and takes it down only for the
    // controller's OnClientLeaveIsland: the hub's own OnClientEnterVolume and InGameLoadScreenChanged find no game and
    // change nothing. ClientAlertLeaveIsland_Implementation (10.40 0x1231BB0) broadcasts it; the RPC's sender is compiled
    // out (10.40: only the static initialiser reads its FName). Best guess at Epic's place: the manager taking the player
    // off the island. Not with the move: the client still counts the player on the island as its travel screen goes, and
    // InGameLoadScreenChanged would show the panel again.
    // The manager broadcasts every player's exits. A player linked to another volume is on their way onto that island
    // (FinishTeleportToLinkedVolume), whose panel must stay.
    AFortVolume* const Linked = CreativePlotLinkedVolume;
    if (Role != ROLE_Authority || !Client || Client != static_cast<APlayerState*>(reinterpret_cast<AController*>(this)->PlayerState) || (Linked && Linked != Volume))
    {
        return;
    }
    // Still linked to this island: the move to the hub unlinks after its overlap end, but an elimination can also end the
    // overlap (WillPlayerRemainInVolume, 10.40 0x143C0C0, only holds the player with RespawnData or the minigame's word),
    // and that player comes back on the island.
    if (Linked)
    {
        AFortPawn* const Pawn = MyFortPawn;
        AFortVolumeManager* const Manager = AFortVolumeManager::Get(reinterpret_cast<UObject*>(this));
        if (!Pawn || Pawn->bIsDying || (Manager && Manager->GetVolumeForLocation(reinterpret_cast<AActor*>(Pawn)->GetTransform().Translation) == Volume))
        {
            return;
        }
    }
    ClientAlertLeaveIsland();
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s has left %s (ClientAlertLeaveIsland)"), *PlayerNameOf(this), Volume ? *Volume->GetName() : L"their island");
#endif
}

DEFINE_FUNCTION(AFortPlayerControllerAthena::execHandleClientExitVolume)
{
    P_GET_OBJECT(APlayerState, Z_Param_Client);
    P_GET_OBJECT(AFortVolume, Z_Param_Volume);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerControllerAthena*>(Context)->HandleClientExitVolume(Z_Param_Client, Z_Param_Volume);
    P_NATIVE_END;
}

void AFortPlayerControllerAthena::ClientCycleQuickBarToCreativeItem(const FGuid& CreativeItemGuid, const UFortWorldItemDefinition* CreativeItemDef)
{
    Reflection::FParams Params(FindStaticFunction_ClientCycleQuickBarToCreativeItem(), true);
    if (Params.Set(L"CreativeItemGuid", CreativeItemGuid) && Params.Set(L"CreativeItemDef", CreativeItemDef))
    {
        Params.Call(this);
    }
}

#if WITH_SERVER_CODE
// The hub's volume carries bCuratedHub on its level save (10.40+); before it, a player in the hub has no island link.
static bool IsInCreativeHub(AFortPlayerControllerAthena* PlayerController)
{
    if (!UFortLevelSaveComponent::HasCuratedHub())
    {
        return AFortPlayerControllerAthena::HasOwnedPortal() && !static_cast<AFortVolume*>(PlayerController->CreativePlotLinkedVolume);
    }
    AFortVolumeManager* const VolumeManager = AFortVolumeManager::Get(PlayerController);
    AFortVolume* const Volume = VolumeManager ? VolumeManager->GetVolumeForPlayerState(static_cast<APlayerState*>(PlayerController->PlayerState)) : nullptr;
    const UFortLevelSaveComponent* const LevelSave = Volume ? UFortLevelSaveComponent::GetForVolume(reinterpret_cast<AActor*>(Volume)) : nullptr;
    return LevelSave && LevelSave->bCuratedHub;
}
#endif

void AFortPlayerControllerAthena::ServerGiveCreativeItem_Implementation(const FFortItemEntry& CreativeItem, const FGuid& ItemToRemoveGuid)
{
#if WITH_SERVER_CODE
    // The Creative inventory's pick (UFortCreativeItemListMenu): the item goes into the player's inventory and their
    // quick bar moves to it (ClientCycleQuickBarToCreativeItem). Only in a Creative match.
    // 16.30 (CL-16163563) has no grenades left that place a playset, and the menu's Equip (0x6546F8C) sends the playset itself, which is no
    // world item: what holds one is the Creative quickbar's own item.
    // 🟡 Epic's body for it is stripped; the menu's other request for the quickbar names the slot.
    UFortItemDefinition* const MenuItem = CreativeItem.ItemDefinition;
    UClass* const PlaysetClass = UFortPlaysetItemDefinition::StaticClass();
    UClass* const PropClass = UFortPlaysetPropItemDefinition::StaticClass();
    UObject* const MenuObject = reinterpret_cast<UObject*>(MenuItem);
    if (MenuObject && ((PlaysetClass && MenuObject->IsA(PlaysetClass)) || (PropClass && MenuObject->IsA(PropClass))) && IsCreativeMatch(this))
    {
        if (UCreativeQuickbarComponent* const Quickbar = UCreativeQuickbarComponent::HasItemRequests() ? GetCreativeQuickbarComponent(this) : nullptr)
        {
            Quickbar->GiveItemToFreeSlot(MenuItem);
            return;
        }
    }
    UFortWorldItemDefinition* Definition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(CreativeItem.ItemDefinition));
    AFortInventory* Inventory = WorldInventory;
    if (!Definition || !Inventory || !IsCreativeMatch(this))
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s's ServerGiveCreativeItem refused (%s)"), *PlayerNameOf(this), !Definition ? L"no world item definition" : !Inventory ? L"no inventory" : L"not a Creative match");
        return;
    }
    // Best guess: every build has this body compiled out. ServerSpawnCreativeSupplyDrop_Implementation (14.20 0x20A4470,
    // intact), the same menu's other request, asks this of the sender.
    // Epic's check would refuse in the hub too; Core still gives there, as it isn't known whether a client can open the menu.
    if (!CanPlayerCreateInCurrentVolume() && !IsInCreativeHub(this))
    {
        UE_LOG(LogFortCreative, Log, TEXT("Creative: %s's ServerGiveCreativeItem refused: they may not edit this island"), *PlayerNameOf(this));
        return;
    }
    // 13.40: the item the player swaps for this one, with their inventory full. Removed first, so its slot is free.
    if (ItemToRemoveGuid.IsValid())
    {
        const bool bRemoved = RemoveInventoryItem(ItemToRemoveGuid, -1, true, true);
        UE_LOG(LogFortCreative, Log, TEXT("Creative: %s swaps an item for %s (%s)"), *PlayerNameOf(this), *Definition->GetName(), bRemoved ? L"removed" : L"not in their inventory");
    }
    UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
    TArray<uint8_t> Storage;
    Storage.AddZeroed(static_cast<int32_t>(EntryStruct->GetStructureSize()));
    FFortItemEntry* Entry = reinterpret_cast<FFortItemEntry*>(Storage.GetData());
    EntryStruct->InitializeStruct(Entry);
    EntryStruct->CopyScriptStruct(Entry, &CreativeItem);
    const int32_t Count = FMath::Max<int32_t>(1, Entry->Count);
    // The entry is the client's: a new gadget starts at its own charges, not at any the client names.
    Entry->RemoveStateValue(EFortItemEntryState::GetGenericAttributeValueSet());
    // So does its ammunition: a weapon comes loaded, as Battle Royale's loot does, never with the rounds the client names.
    Entry->LoadedAmmo = 0;
    if (FFortItemEntry::HasPhantomReserveAmmo())
    {
        Entry->PhantomReserveAmmo = 0;
    }
    Entry->LoadFullClip();
    TArray<UFortWorldItem*> NewItems;
    const int32_t Added = Inventory->AddWorldItemCopy(this, *Entry, Count, Count, &NewItems);
    EntryStruct->DestroyStruct(Entry);
    // ClientCycleQuickBarToCreativeItem_Implementation (14.40 0x20E7E90, 15.21 0x215A210, both intact) does nothing for an
    // item without a PreferredQuickbarSlot, as Epic's own Creative items are, and puts any other in that slot over what is
    // there: Iron Man's repulsors (slot 0) took the pickaxe's place (Core-Backend #612). Such an item is left to the quick
    // bar's own add (AFortQuickBars::AddItemInternal, 15.21 0x28C5D00), which takes a free slot, as for a pickup.
    if (Added > 0 && NewItems.Num() > 0 && NewItems[0] && !Definition->HasPreferredQuickbarSlot())
    {
        const FFortItemEntry& NewEntry = NewItems[0]->ItemEntry;
        ClientCycleQuickBarToCreativeItem(NewEntry.ItemGuid, Definition);
    }
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s takes %s x%d from the Creative inventory (%d added)"), *PlayerNameOf(this), *Definition->GetName(), Count, Added);
#endif
}

void AFortPlayerControllerAthena::ServerReloadCreativePlot_Implementation()
{
#if WITH_SERVER_CODE
    // The island menu's reload: the player's island as it was last saved.
    AFortVolume* Volume = GetOwnedIsland(this);
    UFortLevelSaveComponent* SaveComponent = UFortLevelSaveComponent::GetForVolume(reinterpret_cast<AActor*>(Volume));
    const FUniqueNetIdRepl* UserId = UniqueIdOf(this);
    if (!SaveComponent || !UserId || !SaveComponent->IsOwnedBy(*UserId))
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s's ServerReloadCreativePlot: they have no island loaded"), *PlayerNameOf(this));
        return;
    }
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s reloads their island"), *PlayerNameOf(this));
    SaveComponent->ReloadPlot();
#endif
}

void AFortPlayerControllerAthena::ServerStopSavingCreativePlot_Implementation()
{
#if WITH_SERVER_CODE
    // The island stops saving on its timer (ULevelSaveBaseComponent::StopPeriodicSaveTimer).
    AFortVolume* Volume = GetOwnedIsland(this);
    UFortLevelSaveComponent* SaveComponent = UFortLevelSaveComponent::GetForVolume(reinterpret_cast<AActor*>(Volume));
    const FUniqueNetIdRepl* UserId = UniqueIdOf(this);
    if (SaveComponent && UserId && SaveComponent->IsOwnedBy(*UserId))
    {
        SaveComponent->StopPeriodicSaveTimer();
        UE_LOG(LogFortCreative, Log, TEXT("Creative: %s's island stops saving"), *PlayerNameOf(this));
    }
#endif
}

void AFortPlayerControllerAthena::ResetMyCurrentCreativePlot_Implementation()
{
#if WITH_SERVER_CODE
    // The island menu's "Island Tools" reset: the island the player is on, when it is theirs, back to its template
    // (AFortVolumeManager::ResetVolumeAndLevelRecord, the game's own). Its next save uploads the empty record.
    AFortVolume* Volume = GetCreativeVolume();
    UFortLevelSaveComponent* SaveComponent = UFortLevelSaveComponent::GetForVolume(reinterpret_cast<AActor*>(Volume));
    const FUniqueNetIdRepl* UserId = UniqueIdOf(this);
    AFortVolumeManager* Manager = Volume ? AFortVolumeManager::Get(this) : nullptr;
    if (!Manager || !SaveComponent || !UserId || !SaveComponent->IsOwnedBy(*UserId))
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s's ResetMyCurrentCreativePlot refused: %s"), *PlayerNameOf(this), !Volume ? L"not on an island" : L"the island isn't theirs");
        return;
    }
    Manager->ResetVolumeAndLevelRecord(Volume, reinterpret_cast<AFortPlayerController*>(this));
    // After the reset's own steps: its new record has no settings machine when the island's playset has no record, and the
    // GAME and UI tabs then changed nothing until the island was loaded again.
    if (UAsyncTaskQueue* const Queue = UAsyncTaskQueue::IsAvailable() ? Volume->GetTaskQueue() : nullptr)
    {
        Queue->Add(SaveComponent, UAsyncTaskQueue::FAsyncTaskDelegate::CreateUObject(SaveComponent, &UFortLevelSaveComponent::RestoreSettingsMachineAsync));
        Queue->Start();
    }
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s resets their island %s"), *PlayerNameOf(this), *Volume->GetName());
#endif
}

void AFortPlayerControllerAthena::ServerTeleportToPlaygroundIslandDock_Implementation()
{
#if WITH_SERVER_CODE
    // To the dock of the island the player is on (its Playground.IslandDock.Spawn start), else to its own spawn.
    AFortVolume* Volume = GetCreativeVolume();
    APawn* Pawn = GetPawn();
    if (!Volume || !Pawn)
    {
        return;
    }
    const FVector From = reinterpret_cast<AActor*>(Pawn)->GetTransform().GetLocation();
    AFortPlayerStartCreative* Start = Volume->FindPlayerStart(L"Playground.IslandDock.Spawn", From);
    if (!Start)
    {
        Start = Volume->FindPlayerStart(L"Creative.Island.Spawn", From);
    }
    if (!Start)
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: the island %s has no dock for %s"), *Volume->GetName(), *PlayerNameOf(this));
        return;
    }
    const FTransform Transform = Start->GetTransform();
    TeleportPawnTo(this, Transform.GetLocation(), FRotator(0.0f, Transform.Rotation.Rotator().Yaw, 0.0f), L"the island's dock");
#endif
}

void AFortPlayerControllerAthena::ServerTeleportToPlaygroundLobbyIsland_Implementation()
{
#if WITH_SERVER_CODE
    // Back to the hub (an island's own rift, bReturnToCreativeHub, sends its pawns here): the hub's
    // Playground.LobbyIsland.Spawn start by the player's rift (its PortalIndex), else the nearest to it.
    AFortAthenaCreativePortal* Portal = GetOwnedPortal();
    APawn* Pawn = GetPawn();
    if (!Pawn)
    {
        return;
    }
    const FVector Near = Portal ? Portal->GetTransform().GetLocation() : reinterpret_cast<AActor*>(Pawn)->GetTransform().GetLocation();
    const int32_t PortalIndex = Portal ? static_cast<int32_t>(Portal->PortalIndex) : -1;
    AFortPlayerStartCreative* Best = nullptr;
    float BestDistance = TNumericLimits<float>::Max();
    UClass* StartClass = AFortPlayerStartCreative::StaticClass();
    for (AActor* Actor : StartClass ? UGameplayStatics::GetAllActorsOfClass(this, StartClass) : TArray<AActor*>())
    {
        AFortPlayerStartCreative* Start = static_cast<AFortPlayerStartCreative*>(Actor);
        if (!Start || !Start->HasTag(L"Playground.LobbyIsland.Spawn"))
        {
            continue;
        }
        const float Distance = Start->PortalIndex == PortalIndex && PortalIndex >= 0 ? -1.0f : (Start->GetTransform().GetLocation() - Near).SizeSquared();
        if (Distance < BestDistance)
        {
            BestDistance = Distance;
            Best = Start;
        }
    }
    if (Best)
    {
        const FTransform Transform = Best->GetTransform();
        const FVector Location = Transform.GetLocation();
        const FRotator Rotation(0.0f, Transform.Rotation.Rotator().Yaw, 0.0f);
        // The travel screen first (#497): the hub start into RespawnData, PreLobbyIslandTeleport, and the pawn moves in
        // PostLobbyIslandTeleport once the client is ready. A trip already under way is left to finish.
        if (IsDelayedTeleporting())
        {
            return;
        }
        if (StartDelayedTeleport(Location, Rotation, nullptr, nullptr))
        {
            PreLobbyIslandTeleport();
            const TWeakObjectPtr<AFortPlayerPawn> WeakPawn(Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Pawn)));
            FinishDelayedTeleportWhenReady([WeakPawn](AFortPlayerControllerAthena* Controller, const FVector&, const FRotator&)
            {
                Controller->PostLobbyIslandTeleport(WeakPawn.Get());
            });
            return;
        }
        // A build without the respawn preparation: at once (the link after the move, as in PostLobbyIslandTeleport).
        TeleportPawnTo(this, Location, Rotation, L"the Creative hub");
        SetCreativePlotLinkedVolume(nullptr);
        return;
    }
    // A hub without the tagged starts: the rift's own way to the hub (BGA_IslandPortal's TeleportToLobbyIsland: over the
    // rift, at the hub's StarterIslandTeleportHeight). The link goes after the move, as in PostLobbyIslandTeleport.
    UFunction* TeleportToLobby = Portal ? reinterpret_cast<UObject*>(Portal)->FindFunction(FName(L"TeleportToLobbyIsland", FNAME_Find)) : nullptr;
    Reflection::FParams Params(TeleportToLobby, true);
    const bool bTeleportedToLobby = TeleportToLobby && Params.Set(L"RequestingController", static_cast<AFortPlayerController*>(this)) && Params.Call(Portal);
    SetCreativePlotLinkedVolume(nullptr);
    if (bTeleportedToLobby)
    {
        UE_LOG(LogFortCreative, Log, TEXT("Creative: %s goes to the Creative hub through their rift's TeleportToLobbyIsland"), *PlayerNameOf(this));
        return;
    }
    UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s can't go back to the hub: no Playground.LobbyIsland.Spawn start and no rift"), *PlayerNameOf(this));
#endif
}

void AFortPlayerControllerAthena::ServerClaimPortal_Implementation()
{
#if WITH_SERVER_CODE
    // Core's (no build has the body): the hub's portal manager claims a rift for the player, the one they get coming into
    // the match, and their last used island loads into it. Nothing for a player who has one.
    if (GetOwnedPortal())
    {
        UE_LOG(LogFortCreative, Log, TEXT("Creative: %s asks for a rift and has one"), *PlayerNameOf(this));
        return;
    }
    ClaimCreativePortal();
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s asks for a rift: %s"), *PlayerNameOf(this), GetOwnedPortal() ? *GetOwnedPortal()->GetName() : L"none free");
#endif
}

void AFortPlayerControllerAthena::ServerReleasePortal_Implementation()
{
#if WITH_SERVER_CODE
    // Core's (no build has the body): the player's rift goes back to the hub's portal manager, as when they leave.
    AFortAthenaCreativePortal* Portal = GetOwnedPortal();
    ReleaseCreativePortal(reinterpret_cast<AFortPlayerState*>(static_cast<APlayerState*>(reinterpret_cast<AController*>(this)->PlayerState)));
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s gives back their rift %s"), *PlayerNameOf(this), Portal ? *Portal->GetName() : L"(they had none)");
#endif
}

AFortMinigame* AFortPlayerControllerAthena::GetMinigame() const
{
    Reflection::FParams Params(FindStaticFunction_GetMinigame(), true);
    if (!Params.Call(const_cast<AFortPlayerControllerAthena*>(this)))
    {
        return nullptr;
    }
    UObject** Minigame = Params.Get<UObject*>(L"ReturnValue");
    return Minigame && *Minigame ? Cast<AFortMinigame>(*Minigame) : nullptr;
}

void AFortPlayerControllerAthena::ServerToggleAutoRestartMinigame_Implementation()
{
#if WITH_SERVER_CODE
    // Core's reconstruction (no build has the body), in the shape of 7.40's ServerRestartMinigame_Implementation (0xDA7860)
    // and ServerStartMinigame_Implementation (0xDA8720): the island the player is in, when they may run its game, then
    // its minigame's own call. Their check (0xD7E8C0) is the island's edit permission, the component's own
    // DoesPlayerHavePermissionToEdit (0x10A1D80: its owner, anyone on an island without an owner, anyone while its
    // PlotPermissions are Public, else the account ids in its whitelist), with no island or no component allowed, or a
    // ReadOnly island (a published one, VolumeState 1).
    AFortVolume* Volume = GetCreativeVolume();
    UFortLevelSaveComponent* Component = UFortLevelSaveComponent::GetForVolume(reinterpret_cast<AActor*>(Volume));
    const FUniqueNetIdRepl* UserId = UniqueIdOf(this);
    const bool bReadOnly = Volume && static_cast<uint8_t>(Volume->VolumeState) == 1;
    const bool bMayRun = !Volume || bReadOnly || !Component || (UserId && Component->DoesPlayerHavePermissionToEdit(*UserId));
    AFortMinigame* Minigame = bMayRun ? GetMinigame() : nullptr;
    if (!Minigame)
    {
        UE_LOG(LogFortCreative, Log, TEXT("Creative: %s's auto restart toggle refused: %s"), *PlayerNameOf(this), bMayRun ? L"no game on their island" : L"the island isn't theirs to run");
        return;
    }
    Minigame->ToggleAutoRestartMinigame();
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s toggles %s's auto restart"), *PlayerNameOf(this), *Minigame->GetName());
#endif
}

void AFortPlayerControllerAthena::ServerCreativeSetFlightSpeedIndex_Implementation(int32_t Index)
{
#if WITH_SERVER_CODE
    // Core's (no build has the body): the replicated index the client asked for, applied on the server's pawn by the
    // game's own OnRep (its clamp into FlyingModifiers, the movement component's speed), as the owning client's OnRep
    // applies it there. FlightSpeedWhenEnteredSprint is left as the constructor sets it: nothing in 9.00 reads it.
    FlyingModifierIndex = Index;
    Reflection::FParams Params(FindStaticFunction_OnRep_FlyingModifierIndex(), true);
    Params.Call(this);
#endif
}

void AFortPlayerControllerAthena::ServerCreativeSetFlightSprint_Implementation(bool bSprint)
{
#if WITH_SERVER_CODE
    // Core's (no build has the body): as ServerCreativeSetFlightSpeedIndex, with OnRep_IsFlightSprinting.
    bIsFlightSprinting = bSprint;
    Reflection::FParams Params(FindStaticFunction_OnRep_IsFlightSprinting(), true);
    Params.Call(this);
#endif
}

// The Creative ball rolled back to its spot when pushed (#715): nothing moved the server's ball, so its replicated
// CurrentServerPhysicsState pulled the client's prediction back. The server applies the hit the client already applied
// to its own ball (ApplyPredictedImpulseFromPawnHitClient calls ApplyImpulseFromPawnHit with the same velocity and
// normal). Only the sender's own pawn counts: each client also predicts hits by other players' pawns, whose own clients
// send those. ClientPing and ClientBallState are not used: nothing in the build shows how the server rewound with them,
// and SendClientPhysicsBallStateToServer (slot 0x41C, also empty) is left out for the same reason.
void AFortPlayerControllerAthena::SendPhysicsBallHitToServer_Implementation(AFortPhysicsPawnObject* PhysicsObject, const float ClientPing, APawn* HittingPawn, const FVector VelocityOfHitter,
    const FVector HitNormal, const FTimeStampedPhysicsPawnState& ClientBallState)
{
#if WITH_SERVER_CODE
    if (PhysicsObject && PhysicsObject->IsA(AFortPhysicsPawnObject::StaticClass()) && !PhysicsObject->IsPendingKill() && HittingPawn && HittingPawn == GetPawn())
    {
        PhysicsObject->ApplyImpulseFromPawnHit(VelocityOfHitter, HitNormal, HittingPawn);
    }
#endif
}

void AFortPlayerControllerAthena::SendPhysicsBallHitToServer_ImplementationHK(AFortPlayerControllerAthena* This, AFortPhysicsPawnObject* PhysicsObject, float ClientPing, APawn* HittingPawn,
    const FVector& VelocityOfHitter, const FVector& HitNormal, const FTimeStampedPhysicsPawnState& ClientBallState)
{
    This->SendPhysicsBallHitToServer_Implementation(PhysicsObject, ClientPing, HittingPawn, VelocityOfHitter, HitNormal, ClientBallState);
}

void AFortPlayerControllerAthena::ServerCreativeSetFlightSpeedIndex_ImplementationHK(AFortPlayerControllerAthena* This, int32_t Index)
{
    This->ServerCreativeSetFlightSpeedIndex_Implementation(Index);
}

void AFortPlayerControllerAthena::ServerCreativeSetFlightSprint_ImplementationHK(AFortPlayerControllerAthena* This, bool bSprint)
{
    This->ServerCreativeSetFlightSprint_Implementation(bSprint);
}

void AFortPlayerControllerAthena::ServerClaimPortal_ImplementationHK(AFortPlayerControllerAthena* This)
{
    This->ServerClaimPortal_Implementation();
}

void AFortPlayerControllerAthena::ServerReleasePortal_ImplementationHK(AFortPlayerControllerAthena* This)
{
    This->ServerReleasePortal_Implementation();
}

void AFortPlayerControllerAthena::ServerToggleAutoRestartMinigame_ImplementationHK(AFortPlayerControllerAthena* This)
{
    This->ServerToggleAutoRestartMinigame_Implementation();
}

void AFortPlayerControllerAthena::ServerGiveCreativeItem_ImplementationHK(AFortPlayerControllerAthena* This, const FFortItemEntry& CreativeItem, const FGuid& ItemToRemoveGuid)
{
    // Before 13.40 the RPC has the one parameter, and r8 holds whatever the exec left there.
    static const bool bHasItemToRemove = FindStaticFunction_ServerGiveCreativeItem()->FindPropertyByName(FName(L"ItemToRemoveGuid", FNAME_Find)) != nullptr;
    This->ServerGiveCreativeItem_Implementation(CreativeItem, bHasItemToRemove ? ItemToRemoveGuid : FGuid());
}

void AFortPlayerControllerAthena::ServerReloadCreativePlot_ImplementationHK(AFortPlayerControllerAthena* This)
{
    This->ServerReloadCreativePlot_Implementation();
}

void AFortPlayerControllerAthena::ServerStopSavingCreativePlot_ImplementationHK(AFortPlayerControllerAthena* This)
{
    This->ServerStopSavingCreativePlot_Implementation();
}

void AFortPlayerControllerAthena::ResetMyCurrentCreativePlot_ImplementationHK(AFortPlayerControllerAthena* This)
{
    This->ResetMyCurrentCreativePlot_Implementation();
}

void AFortPlayerControllerAthena::ServerTeleportToPlaygroundIslandDock_ImplementationHK(AFortPlayerControllerAthena* This)
{
    This->ServerTeleportToPlaygroundIslandDock_Implementation();
}

void AFortPlayerControllerAthena::ServerTeleportToPlaygroundLobbyIsland_ImplementationHK(AFortPlayerControllerAthena* This)
{
    This->ServerTeleportToPlaygroundLobbyIsland_Implementation();
}

bool AFortPlayerControllerAthena::ServerLoadPlotForPortal_ValidateHK(AFortPlayerControllerAthena* This, AFortAthenaCreativePortal* Portal, const FString& PlotItemId)
{
    return This->ServerLoadPlotForPortal_Validate(Portal, PlotItemId);
}

void AFortPlayerControllerAthena::ServerLoadPlotForPortal_ImplementationHK(AFortPlayerControllerAthena* This, AFortAthenaCreativePortal* Portal, const FString& PlotItemId)
{
    This->ServerLoadPlotForPortal_Implementation(Portal, PlotItemId);
}

// UMcpProfile::GetStat is its stats object's virtual (16.00 0x1470DF4: [profile+0xD8], [vtable+0x40]), and 16.10 (CL-15913292)
// inlines it into its callers (the daily rewards reader, 0x4B5C44D), where the first call after the name is FMemory::Free.
static ptrdiff_t ProfileStatsOffset = 0;
static ptrdiff_t ProfileStatsGetStatSlot = 0;

static void* GetStatInlined(const UMcpProfile* This, void* OutValue, const FString& StatName)
{
    void* const Stats = *reinterpret_cast<void* const*>(reinterpret_cast<uintptr_t>(This) + ProfileStatsOffset);
    if (Stats)
    {
        reinterpret_cast<void* (*)(void*, void*, const FString&)>((*reinterpret_cast<void***>(Stats))[ProfileStatsGetStatSlot / 8])(Stats, OutValue, StatName);
    }
    return OutValue;
}

// mov rcx, [reg + Stats]; mov rax, [rcx]; call [rax + Slot], before any direct call after the name (StringRef) is read.
static bool FindInlinedGetStat(uintptr_t StringRef)
{
    for (const uint8_t* Code = reinterpret_cast<const uint8_t*>(StringRef); Code < reinterpret_cast<const uint8_t*>(StringRef) + 0x40 && Finder::IsReadable(Code, 13); ++Code)
    {
        if ((Code[0] & 0xFE) == 0x48 && Code[1] == 0x8B && (Code[2] & 0xF8) == 0x88 && (Code[2] & 7) != 4 && Code[7] == 0x48 && Code[8] == 0x8B && Code[9] == 0x01 && Code[10] == 0xFF
            && Code[11] == 0x50 && Code[12] % 8 == 0)
        {
            ProfileStatsOffset = *reinterpret_cast<const int32_t*>(Code + 3);
            ProfileStatsGetStatSlot = Code[12];
            return ProfileStatsOffset >= 0x28 && ProfileStatsOffset < 0x1000;
        }
    }
    return false;
}

void AFortPlayerControllerAthena::HookCreativeVTables()
{
#if WITH_SERVER_CODE
    // 7.00's Creative (Playlist_PlaygroundV2): the new RPCs' _Implementations are the shared empty function. Older
    // builds have no Creative rift class, and nothing here runs.
    if (!AFortAthenaCreativePortal::StaticClass() || !FindStaticFunction_ServerGiveCreativeItem())
    {
        return;
    }
    RestoreImplementation(FindStaticFunction_ServerGiveCreativeItem(), reinterpret_cast<void*>(&ServerGiveCreativeItem_ImplementationHK), L"ServerGiveCreativeItem");
    RestoreImplementation(FindStaticFunction_ServerReloadCreativePlot(), reinterpret_cast<void*>(&ServerReloadCreativePlot_ImplementationHK), L"ServerReloadCreativePlot");
    RestoreImplementation(FindStaticFunction_ServerStopSavingCreativePlot(), reinterpret_cast<void*>(&ServerStopSavingCreativePlot_ImplementationHK), L"ServerStopSavingCreativePlot");
    RestoreImplementation(FindStaticFunction_ResetMyCurrentCreativePlot(), reinterpret_cast<void*>(&ResetMyCurrentCreativePlot_ImplementationHK), L"ResetMyCurrentCreativePlot");
    RestoreImplementation(FindStaticFunction_ServerTeleportToPlaygroundIslandDock(), reinterpret_cast<void*>(&ServerTeleportToPlaygroundIslandDock_ImplementationHK),
        L"ServerTeleportToPlaygroundIslandDock");
    RestoreImplementation(FindStaticFunction_ServerTeleportToPlaygroundLobbyIsland(), reinterpret_cast<void*>(&ServerTeleportToPlaygroundLobbyIsland_ImplementationHK),
        L"ServerTeleportToPlaygroundLobbyIsland");
    // 7.40 (CL-5046157): the new rift and auto-restart RPCs (slots 0x430, 0x42E, 0x420 hold the shared empty function
    // 0x2B5120). Earlier builds have none of the three UFunctions.
    if (FindStaticFunction_ServerClaimPortal())
    {
        RestoreImplementation(FindStaticFunction_ServerClaimPortal(), reinterpret_cast<void*>(&ServerClaimPortal_ImplementationHK), L"ServerClaimPortal");
    }
    if (FindStaticFunction_ServerReleasePortal())
    {
        RestoreImplementation(FindStaticFunction_ServerReleasePortal(), reinterpret_cast<void*>(&ServerReleasePortal_ImplementationHK), L"ServerReleasePortal");
    }
    if (FindStaticFunction_ServerToggleAutoRestartMinigame())
    {
        RestoreImplementation(FindStaticFunction_ServerToggleAutoRestartMinigame(), reinterpret_cast<void*>(&ServerToggleAutoRestartMinigame_ImplementationHK),
            L"ServerToggleAutoRestartMinigame");
        if (!FindStaticFunction_GetMinigame() || !AFortMinigame::FindStaticFunction_ToggleAutoRestartMinigame())
        {
            UE_LOG(LogFortCreative, Error, TEXT("Finder: AFortPlayerControllerAthena::ServerToggleAutoRestartMinigame's restoration is missing a part (GetMinigame %s, AFortMinigame::ToggleAutoRestartMinigame %s), so the toggle does nothing"),
                FindStaticFunction_GetMinigame() ? L"found" : L"missing", AFortMinigame::FindStaticFunction_ToggleAutoRestartMinigame() ? L"found" : L"missing");
        }
    }

    // 9.00 (CL-6337466): the Creative flight speed and sprint RPCs. Earlier builds have neither UFunction.
    if (FindStaticFunction_ServerCreativeSetFlightSpeedIndex() && FindStaticFunction_ServerCreativeSetFlightSprint())
    {
        if (FindStaticFunction_OnRep_FlyingModifierIndex() && FindStaticFunction_OnRep_IsFlightSprinting())
        {
            RestoreImplementation(FindStaticFunction_ServerCreativeSetFlightSpeedIndex(), reinterpret_cast<void*>(&ServerCreativeSetFlightSpeedIndex_ImplementationHK),
                L"ServerCreativeSetFlightSpeedIndex");
            RestoreImplementation(FindStaticFunction_ServerCreativeSetFlightSprint(), reinterpret_cast<void*>(&ServerCreativeSetFlightSprint_ImplementationHK),
                L"ServerCreativeSetFlightSprint");
        }
        else
        {
            UE_LOG(LogFortCreative, Error, TEXT("Finder: AFortPlayerControllerAthena's Creative flight OnReps weren't found (OnRep_FlyingModifierIndex %s, OnRep_IsFlightSprinting %s), so flight speed and sprint stay the client's only"),
                FindStaticFunction_OnRep_FlyingModifierIndex() ? L"found" : L"missing", FindStaticFunction_OnRep_IsFlightSprinting() ? L"found" : L"missing");
        }
    }

    // 7.30: Creative flight's check (#889). StartFly binds the stripped OnVerifyAllowedToFly into its timer with a lea;
    // Core's takes its place there. Earlier builds have neither the UFunction nor the handle.
    if (FindStaticFunction_OnVerifyAllowedToFly() && Member_VerifyAllowedToFlyTimerHandle.IsAvailable())
    {
        const std::vector<uint8_t*> Binds = FindStaticFunction_IsAllowedToFly() && FTimerManager::ResolveNatives()
            ? Finder::VerifyAllowedToFlyTimerBinds(Member_VerifyAllowedToFlyTimerHandle.GetOffsetChecked()) : std::vector<uint8_t*>();
        for (uint8_t* Bind : Binds)
        {
            Hooks::RedirectAddress(L"AFortPlayerControllerGameplay::OnVerifyAllowedToFly (VerifyAllowedToFlyTimerHandle)", Bind, reinterpret_cast<void*>(&OnVerifyAllowedToFlyHK));
        }
        if (Binds.empty())
        {
            UE_LOG(LogFortCreative, Error, TEXT("Finder: StartFly's bind of AFortPlayerControllerGameplay::OnVerifyAllowedToFly wasn't found (VerifyAllowedToFlyTimerHandle +0x%X), so flight goes on where the player may no longer fly"),
                Member_VerifyAllowedToFlyTimerHandle.GetOffsetChecked());
        }
        else
        {
            UE_LOG(LogFortCreative, Log, TEXT("Finder: StartFly binds AFortPlayerControllerGameplay::OnVerifyAllowedToFly at %llu place(s) (VerifyAllowedToFlyTimerHandle +0x%X), restored"),
                Binds.size(), Member_VerifyAllowedToFlyTimerHandle.GetOffsetChecked());
        }
    }

    // 9.00: the physics ball's hit (#715). Earlier builds have neither the RPC nor APhysicsObject.
    if (FindStaticFunction_SendPhysicsBallHitToServer())
    {
        if (AFortPhysicsPawnObject::StaticClass() && AFortPhysicsPawnObject::FindStaticFunction_ApplyImpulseFromPawnHit())
        {
            RestoreImplementation(FindStaticFunction_SendPhysicsBallHitToServer(), reinterpret_cast<void*>(&SendPhysicsBallHitToServer_ImplementationHK), L"SendPhysicsBallHitToServer");
        }
        // 9.00-9.10 have no ApplyImpulseFromPawnHit (a UFunction from 9.20, with ApplyPredictedImpulseFromPawnHitClient):
        // 9.00's hit handler (0x11333A0) only fires OnCollisionHitClient/Server, queues a player pawn's FHitData (+0x7B0)
        // on the server and sends this RPC from the client, and its tick (0x115B330) has no impulse queue. What the
        // stripped _Implementation did with the queued hit and ClientBallState isn't left anywhere in the build.
        else if (AFortPhysicsPawnObject::StaticClass() && !AFortPhysicsPawnObject::StaticClass()->FindFunctionByName(FName(L"ApplyPredictedImpulseFromPawnHitClient", FNAME_Find)))
        {
            UE_LOG(LogFortCreative, Log, TEXT("Finder: SendPhysicsBallHitToServer_Implementation not restored: this build's physics objects have no ApplyImpulseFromPawnHit (9.20+), and the stripped body isn't recoverable"));
        }
        else
        {
            UE_LOG(LogFortCreative, Error, TEXT("Finder: AFortPhysicsPawnObject::ApplyImpulseFromPawnHit wasn't found, so pushed Creative balls stay still on the server"));
        }
    }

    // 9.00: the phone's selection and spawning server code (AFortCreativeMoveTool).
    AFortCreativeMoveTool::RestoreStrippedServerFunctions();
    // 9.40: the prefab quickbar's (UCreativeQuickbarComponent).
    UCreativeQuickbarComponent::RestoreStrippedServerFunctions();

    // The island's exit, for ClientAlertLeaveIsland (7.40+; #844).
    if (FindStaticFunction_ClientAlertLeaveIsland())
    {
        UFunction* const ExitSignature = HasOwnedPortal() && AFortVolumeManager::HasClientVolumeEvents() && Finder::ResolveClassFunctionMap()
            ? AFortVolumeManager::StaticClass()->FindDelegateSignature(L"OnClientExitVolume") : nullptr;
        ClientExitVolumeHandler = ExitSignature ? StaticClass()->AddNativeFunction(L"HandleClientExitVolume", &execHandleClientExitVolume, ExitSignature) : nullptr;
        UE_LOG(LogFortCreative, Log, TEXT("Finder: AFortPlayerControllerAthena::ClientAlertLeaveIsland is sent %s"), ClientExitVolumeHandler ? L"at the volume manager's OnClientExitVolume"
            : L"with the trip to the hub (no OnClientExitVolume handler)");
    }

    // 9.00 (#658): the phone's grant, which the blueprint left to SetIsCreativeModeEnabled. Earlier builds have no
    // GrantCreativePhoneItemDefLoadedCallback (their blueprint gives the phone).
    if (UFunction* Grant = FindStaticFunction_GrantCreativePhoneItemDefLoadedCallback())
    {
        const uintptr_t Exec = reinterpret_cast<uintptr_t>(Grant->GetNativeFunc());
        // The exec's first call or tail jump (9.00 0xA1E075: jmp to the shared empty function).
        bool bStripped = Finder::ExecHasNoBody(Grant);
        for (uintptr_t Site = Exec; Exec && !bStripped && Site < Exec + 0x40; ++Site)
        {
            const uint8_t Opcode = *reinterpret_cast<const uint8_t*>(Site);
            if (Opcode == 0xE8 || Opcode == 0xE9)
            {
                const uintptr_t Target = Finder::RelativeTarget(Site, 1, 5);
                if (Finder::FunctionStart(Target) == Target || Finder::IsStubFunction(Target))
                {
                    bStripped = Finder::IsStubFunction(Target);
                    break;
                }
            }
        }
        // 11.10 (CL-9901083) drops AFortPlayerControllerAthena::OnCreativeModeEnabledChanged: the delegate's own signature has
        // the same parameter.
        UFunction* Signature = FindStaticFunction_OnCreativeModeEnabledChanged();
        if (!Signature)
        {
            Signature = StaticClass()->FindDelegateSignature(L"OnCreativeModeEnabledChangedDelegate");
        }
        if (bStripped && Signature && FindStaticFunction_IsCreativeModeEnabled() && Member_CreativeMoveToolItemDefinition.IsAvailable() && Member_OnCreativeModeEnabledChangedDelegate.IsAvailable())
        {
            Grant->SetNativeFunc(&execGrantCreativePhoneItemDefLoadedCallback);
            CreativeModeEnabledChangedHandler = StaticClass()->AddNativeFunction(L"HandleCreativeModeEnabledChanged", &execHandleCreativeModeEnabledChanged, Signature);
            UE_LOG(LogFortCreative, Log, TEXT("Hook AFortPlayerControllerGameplay::GrantCreativePhoneItemDefLoadedCallback: native (the build's exec 0x%llX calls only the shared empty function); OnCreativeModeEnabledChangedDelegate %s"),
                Exec - Finder::ImageBase(), CreativeModeEnabledChangedHandler ? L"handled" : L"not handled (no native added)");
            if (NeedsNativeHandlePermissions())
            {
                UFunction* const PermissionsSignature = StaticClass()->FindDelegateSignature(L"OnCreativePermissionsChanged");
                UFunction* const ExitSignature = AFortVolumeManager::StaticClass()->FindDelegateSignature(L"OnClientExitVolume");
                CreativePermissionsChangedHandler = PermissionsSignature ? StaticClass()->AddNativeFunction(L"HandleCreativePermissionsChanged", &execHandleCreativePermissionsChanged, PermissionsSignature) : nullptr;
                ClientVolumeChangedHandler = ExitSignature ? StaticClass()->AddNativeFunction(L"HandleClientVolumeChanged", &execHandleClientVolumeChanged, ExitSignature) : nullptr;
                UE_LOG(LogFortCreative, Log, TEXT("Hook AFortPlayerControllerAthena::HandlePermissions: native (no SetIsCreativeModeEnabled UFunction); OnCreativePermissionsChanged %s, volume manager's player events %s"),
                    CreativePermissionsChangedHandler ? L"handled" : L"not handled", ClientVolumeChangedHandler ? L"handled" : L"not handled");
            }
        }
        else
        {
            UE_LOG(LogFortCreative, Log, TEXT("Finder: AFortPlayerControllerGameplay::GrantCreativePhoneItemDefLoadedCallback is native in this build or its parts are missing (stripped %s)"), bStripped ? L"yes" : L"no");
        }
    }

    // MoveToolRemoved (#554): only where the quickbars are the client's (7.40), and its exec is the empty one many
    // stripped UFunctions share (7.40 0x866D10). Older builds' server quickbars take the held phone out of the hands.
    if (UFunction* MoveTool = FindStaticFunction_MoveToolRemoved(); MoveTool && !AFortPlayerController::HasQuickBars() && AFortPlayerController::HasDelayedQuickBarActions()
        && Finder::ResolveWeaponPendingDestroyLive(AFortWeapon::PendingDestroyDueToDurabilityOffset(), AFortWeapon::PendingDestroyDueToDurabilityMask()))
    {
        const FNativeFuncPtr Exec = MoveTool->GetNativeFunc();
        int32_t Sharing = 0;
        for (TObjectIterator<UFunction> It; Exec && It && Sharing <= 16; ++It)
        {
            Sharing += (*It)->GetNativeFunc() == Exec;
        }
        if (Sharing > 16)
        {
            MoveTool->SetNativeFunc(&execMoveToolRemoved);
            UE_LOG(LogFortCreative, Log, TEXT("Hook AFortPlayerControllerAthena::MoveToolRemoved: native (the build's exec +0x%llX is the shared empty one)"), reinterpret_cast<uintptr_t>(Exec) - Finder::ImageBase());
        }
        else
        {
            UE_LOG(LogFortCreative, Log, TEXT("Finder: AFortPlayerControllerAthena::MoveToolRemoved is native in this build (exec +0x%llX)"), reinterpret_cast<uintptr_t>(Exec) - Finder::ImageBase());
        }
    }

    HookDroppableItemNatives();

    // ServerLoadPlotForPortal_Implementation (7.00 0xC65E80) is the game's, but for the rift's half of the load: once it
    // has the player's id (0x1285700) it calls the shared empty function with the rift, the id and the plot item
    // (0xC65FEA), then reads the plot item's id through its vtable (call [rax+418h]) to send SetLastUsedCreativePlot.
    UFunction* LoadForPortal = FindStaticFunction_ServerLoadPlotForPortal();
    const int32_t LoadIndex = LoadForPortal ? Finder::ImplementationIndex(LoadForPortal) : -1;
    UObject* Default = LoadIndex >= 0 ? StaticClass()->GetDefaultObject(false) : nullptr;
    const uintptr_t LoadImplementation = Default ? reinterpret_cast<uintptr_t>((*reinterpret_cast<void***>(Default))[LoadIndex]) : 0;
    uint8_t* StrippedCall = nullptr;
    for (const auto& [Site, Target] : LoadImplementation && !Finder::IsStubFunction(LoadImplementation) ? Finder::DecodedDirectCalls(LoadImplementation) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        if (Finder::IsStubFunction(Target))
        {
            StrippedCall = reinterpret_cast<uint8_t*>(Site);
            break;
        }
    }
    if (LoadImplementation && Finder::IsStubFunction(LoadImplementation))
    {
        // 7.20 strips both halves: the exec (0x175C530) calls the return-zero stub as _Validate (slot 0x3FC, call
        // [rax+1FE0h]; test al, al), so every pick at a rift was RPC_ValidateFailed, and the empty one as _Implementation
        // (slot 0x3FD). Both are restored as 7.10 has them (Core's ServerLoadPlotForPortal_Validate/_Implementation).
        void** DefaultVTable = *reinterpret_cast<void***>(Default);
        const int32_t ValidateIndex = Finder::ValidateIndex(LoadForPortal);
        void* const ValidateStub = ValidateIndex >= 0 && ValidateIndex < LoadIndex ? DefaultVTable[ValidateIndex] : nullptr;
        const bool bValidateStripped = ValidateStub && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(ValidateStub));
        if (bValidateStripped)
        {
            SwapStubInSubclasses(ValidateIndex, ValidateStub, reinterpret_cast<void*>(&ServerLoadPlotForPortal_ValidateHK),
                L"AFortPlayerControllerAthena::ServerLoadPlotForPortal_Validate");
        }
        RestoreImplementation(LoadForPortal, reinterpret_cast<void*>(&ServerLoadPlotForPortal_ImplementationHK), L"ServerLoadPlotForPortal");
        bServerLoadPlotForPortalRestored = true;
        UE_LOG(LogFortCreative, Log, TEXT("Finder: AFortPlayerControllerAthena::ServerLoadPlotForPortal is stripped (_Validate slot 0x%X %s, _Implementation slot 0x%X): restored; ")
            TEXT("ABuildingActor::GetOwningPlayerState %s, UFortMcpProfileCreative::SetLastUsedCreativePlot %s, the plot item's id %s"),
            ValidateIndex, !ValidateStub ? L"not found" : bValidateStripped ? L"a stub" : L"native", LoadIndex,
            ABuildingActor::FindStaticFunction_GetOwningPlayerState() ? L"found" : L"missing",
            UFortMcpProfileCreative::FindStaticFunction_SetLastUsedCreativePlot() ? L"found" : L"missing",
            Natives::UMcpItem_GetItemIdIndex >= 0 ? *FString::Printf(L"slot 0x%X", Natives::UMcpItem_GetItemIdIndex) : L"UFortAccountItem::InstanceId");
        if (!ValidateStub || !ABuildingActor::FindStaticFunction_GetOwningPlayerState() || !UFortMcpProfileCreative::FindStaticFunction_SetLastUsedCreativePlot())
        {
            UE_LOG(LogFortCreative, Error, TEXT("Finder: AFortPlayerControllerAthena::ServerLoadPlotForPortal's restoration is missing a part, so a pick at a rift %s (see the line above)"),
                !ValidateStub ? L"is refused and disconnects the player" : L"doesn't check the rift's owner or save the last used island");
        }
    }
    else if (StrippedCall)
    {
        Natives::AFortPlayerControllerAthena_ServerLoadPlotForPortal = reinterpret_cast<decltype(Natives::AFortPlayerControllerAthena_ServerLoadPlotForPortal)>(LoadImplementation);
        // The id getter: the first `call qword ptr [rax+disp32]` after the stripped call.
        for (const uint8_t* Code = StrippedCall + 5; Code < StrippedCall + 0x30 && Finder::IsReadable(Code, 6); ++Code)
        {
            if (Code[0] == 0xFF && Code[1] == 0x90)
            {
                const int32_t Displacement = *reinterpret_cast<const int32_t*>(Code + 2);
                Natives::UMcpItem_GetItemIdIndex = Displacement > 0 && Displacement % 8 == 0 ? Displacement / 8 : -1;
                break;
            }
        }
        Hooks::RedirectCall(L"AFortPlayerControllerAthena::ServerLoadPlotForPortal_Implementation's AFortAthenaCreativePortal::LoadPlotForUser", StrippedCall,
            reinterpret_cast<void*>(&AFortAthenaCreativePortal::LoadPlotForUserHK));
        UE_LOG(LogFortCreative, Log, TEXT("Finder: AFortPlayerControllerAthena::ServerLoadPlotForPortal_Implementation at 0x%llX, its stripped rift call at 0x%llX, the plot item's id getter slot 0x%X"),
            LoadImplementation - Finder::ImageBase(), reinterpret_cast<uintptr_t>(StrippedCall) - Finder::ImageBase(), Natives::UMcpItem_GetItemIdIndex);
    }
    else
    {
        UE_LOG(LogFortCreative, Error, TEXT("Finder: AFortPlayerControllerAthena::ServerLoadPlotForPortal_Implementation's stripped rift call not found, so no island loads"));
    }

    // The island link's setter: the function that binds &AFortPlayerControllerAthena::OnMinigameVolumeStateChanged (one on
    // 7.00, 7.10 and 7.20). Its last loop refreshes the old island's rifts: the one of its calls whose body clears the
    // rift's CurrentPopulation (mov byte ptr [reg+CurrentPopulation], 0) before counting it again.
    const TArray<uintptr_t> LinkSetters = FunctionsReferencing(L"&AFortPlayerControllerAthena::OnMinigameVolumeStateChanged");
    const int32_t PopulationOffset = AFortAthenaCreativePortal::CurrentPopulationOffset();
    if (LinkSetters.Num() == 1 && PopulationOffset > 0)
    {
        const uintptr_t Setter = LinkSetters[0];
        for (const auto& [Site, Target] : Finder::DecodedDirectCalls(Setter))
        {
            // One readability check per callee, not one VirtualQuery per byte: on the packed 9.10 image (CL-6639283) the
            // per-byte queries held the game thread here for 15.7 s (12 ms this way). A game thread with no heartbeat
            // for [Core.System] HangDuration (default 25 s, HangsAreFatal) is ended by FThreadHeartBeat::OnHang through
            // FPlatformMisc::RequestExit(true)'s TerminateProcess (CL-6573057 +0x1D84B60 -> +0x1E6C630), with nothing
            // in Core's log: a slower PC's 9.10 server died here (CoreV2 #690).
            const auto* Code = reinterpret_cast<const uint8_t*>(Target);
            constexpr int32_t ScanBytes = 0x800;
            const int32_t InFirstPage = 0x1000 - static_cast<int32_t>(Target & 0xFFF);
            const int32_t Readable = Finder::IsReadable(Code, ScanBytes) ? ScanBytes : Finder::IsReadable(Code, 1) ? FMath::Min(ScanBytes, InFirstPage) : 0;
            bool bClearsPopulation = false;
            for (int32_t At = 0; At + 7 <= Readable && !bClearsPopulation; ++At)
            {
                bClearsPopulation = Code[At] == 0xC6 && (Code[At + 1] & 0xF8) == 0x80 && (Code[At + 1] & 0x07) != 0x04
                    && *reinterpret_cast<const int32_t*>(Code + At + 2) == PopulationOffset && Code[At + 6] == 0x00;
                // 16.00 (0x4260539 in 0x42600F0) from a zeroed register: mov byte ptr [rdi+0A30h], r15b.
                bClearsPopulation = bClearsPopulation || (Finder::HasColdPieces() && Code[At] == 0x44 && Code[At + 1] == 0x88 && (Code[At + 2] & 0xC0) == 0x80
                    && (Code[At + 2] & 0x07) != 0x04 && *reinterpret_cast<const int32_t*>(Code + At + 3) == PopulationOffset);
            }
            if (bClearsPopulation)
            {
                Natives::AFortPlayerControllerAthena_SetCreativePlotLinkedVolume = reinterpret_cast<decltype(Natives::AFortPlayerControllerAthena_SetCreativePlotLinkedVolume)>(Setter);
                Natives::AFortAthenaCreativePortal_RefreshPortal = reinterpret_cast<decltype(Natives::AFortAthenaCreativePortal_RefreshPortal)>(Target);
                break;
            }
        }
    }
    if (Natives::AFortPlayerControllerAthena_SetCreativePlotLinkedVolume)
    {
        UE_LOG(LogFortCreative, Log, TEXT("Finder: AFortPlayerControllerAthena's CreativePlotLinkedVolume setter 0x%llX, the rift refresh 0x%llX (CurrentPopulation +0x%X)"),
            reinterpret_cast<uintptr_t>(Natives::AFortPlayerControllerAthena_SetCreativePlotLinkedVolume) - Finder::ImageBase(),
            reinterpret_cast<uintptr_t>(Natives::AFortAthenaCreativePortal_RefreshPortal) - Finder::ImageBase(), PopulationOffset);
    }
    else
    {
        UE_LOG(LogFortCreative, Error, TEXT("Finder: AFortPlayerControllerAthena's CreativePlotLinkedVolume setter not found (%d candidate(s), CurrentPopulation +0x%X), so the rifts don't count who is on their island"),
            LinkSetters.Num(), PopulationOffset);
    }

    // The island's record from its file's bytes: ULevelSaveRecord::ReadFromBuffer, the call ReadFromDisk (the function
    // that logs "ULevelSaveRecord::ReadFromDisk Invalid File") makes whose own calls include ReadFromArchive (the one
    // that logs "ULevelSaveRecord::ReadFromArchive Failed to decompress data").
    const uintptr_t ReadFromDisk = FunctionReferencing(L"ULevelSaveRecord::ReadFromDisk Invalid File");
    const uintptr_t ReadFromArchive = FunctionReferencing(L"ULevelSaveRecord::ReadFromArchive Failed to decompress data");
    for (const auto& [Site, Target] : ReadFromDisk && ReadFromArchive ? Finder::DecodedDirectCalls(ReadFromDisk) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        const std::vector<std::pair<uintptr_t, uintptr_t>> Inner = Finder::DecodedDirectCalls(Target);
        if (std::any_of(Inner.begin(), Inner.end(), [ReadFromArchive](const auto& Call) { return Call.second == ReadFromArchive; }))
        {
            Natives::ULevelSaveRecord_ReadFromBuffer = reinterpret_cast<decltype(Natives::ULevelSaveRecord_ReadFromBuffer)>(Target);
            break;
        }
    }
    // 8.20 (CL-5625478) drops ReadFromDisk's log line; ReadFromBuffer (0x1338F70) is still ReadFromArchive's only caller,
    // with 8.00's body (a memory reader over the bytes, then ReadFromArchive).
    const std::vector<uintptr_t> ArchiveCalls = !ReadFromDisk && ReadFromArchive ? Finder::CallsTo(ReadFromArchive, false) : std::vector<uintptr_t>();
    if (!Natives::ULevelSaveRecord_ReadFromBuffer && ArchiveCalls.size() == 1)
    {
        Natives::ULevelSaveRecord_ReadFromBuffer = reinterpret_cast<decltype(Natives::ULevelSaveRecord_ReadFromBuffer)>(Finder::FunctionStart(ArchiveCalls.front()));
    }

    // The island's cloud save (its upload, or with bCheckin its checkin) and the sidecar's meta setter, which the save
    // calls once for each of its four meta keys and which is the one of them that formats the file's "%s/%s" key.
    const uintptr_t CloudSave = FunctionReferencing(L"Unable to start cloud save. Authority=%s, Busy=%s");
    if (CloudSave)
    {
        Natives::UFortLevelSaveComponent_CloudSave = reinterpret_cast<decltype(Natives::UFortLevelSaveComponent_CloudSave)>(CloudSave);
        // 7.00 (0xF5ADB0) takes (Plot, UserId, bCheckin) and keeps bCheckin from r9b (movzx edi, r9b); 7.10 (CL-4667333,
        // 0xF88760) reads the plot and its owner from the component and takes bCheckin second (movzx r13d, dl). The first
        // movzx of an argument byte in its prologue tells which.
        const auto* Code = reinterpret_cast<const uint8_t*>(CloudSave);
        bool bArgumentByteFound = false;
        for (int32_t At = 1; At + 3 <= 0x40; ++At)
        {
            if (Code[At] != 0x0F || Code[At + 1] != 0xB6 || (Code[At + 2] & 0xC0) != 0xC0)
            {
                continue;
            }
            const uint8_t Rex = (Code[At - 1] & 0xF0) == 0x40 ? Code[At - 1] : 0;
            const int32_t Source = (Code[At + 2] & 0x07) | ((Rex & 0x01) << 3);
            if (Source == 2 || Source == 9)
            {
                Natives::UFortLevelSaveComponent_CloudSaveTakesCheckinOnly = Source == 2;
                bArgumentByteFound = true;
                break;
            }
        }
        // Neither: 7.30 keeps its ESaveOperation from edx (mov r13d, edx), 7.40+ from r8d (mov r12d, r8d) with the
        // buffer in rdx. The 32-bit mov (no REX.W) of an argument register into another tells which.
        bool bShapeFound = bArgumentByteFound;
        for (int32_t At = 1; !bArgumentByteFound && At + 2 <= 0x40; ++At)
        {
            const uint8_t Rex = (Code[At - 1] & 0xF0) == 0x40 ? Code[At - 1] : 0;
            if (Code[At] != 0x8B || (Code[At + 1] & 0xC0) != 0xC0 || (Rex & 0x08))
            {
                continue;
            }
            const int32_t Source = (Code[At + 1] & 0x07) | ((Rex & 0x01) << 3);
            if (Source == 2 || Source == 8)
            {
                Natives::UFortLevelSaveComponent_CloudSaveTakesOperation = Source == 2;
                Natives::UFortLevelSaveComponent_CloudSaveTakesData = Source == 8;
                bShapeFound = true;
                // Whether it knows ESaveOperation::CheckIn: 7.40 to 10.40 compare the register with 2 (cmp r12d, 2; 10.40
                // 0x162C00E), 11.21 and later only with 1.
                const int32_t Register = ((Code[At + 1] >> 3) & 0x07) | ((Rex & 0x04) << 1);
                bool bComparesWithTwo = false;
                for (int32_t Compare = At; Source == 8 && !bComparesWithTwo && Compare < 0x400; ++Compare)
                {
                    bComparesWithTwo = Code[Compare] == (Register >= 8 ? 0x41 : 0x40) && Code[Compare + 1] == 0x83 && Code[Compare + 2] == (0xF8 | (Register & 0x07)) && Code[Compare + 3] == 2;
                }
                Natives::UFortLevelSaveComponent_CloudSaveKnowsCheckIn = Source == 2 || bComparesWithTwo;
                break;
            }
        }
        // 7.40+: the record's writer is the call just before the save in its callers (8.20: 0x11EDBAF in the periodic
        // save, 0x11D5001 in EndPlay, both 0x133EC80).
        // From 12.21 (0x1DD15D0; also 12.50 0x1EC97C0, 12.61 0x1EF3250, 13.00 0x2361800, 13.20 0x23E8C10) the prologue puts
        // its arguments in their home space instead (mov [rsp+18h], r8d), so neither move is there. The parameters are
        // still 7.40's, which the same two callers show: they hand it the address of the buffer the writer has just filled.
        if (Natives::UFortLevelSaveComponent_CloudSaveTakesData || !bShapeFound)
        {
            TMap<uintptr_t, int32_t> Writers;
            for (const uintptr_t Site : Finder::CallsTo(CloudSave, false))
            {
                const uintptr_t Caller = Finder::FunctionStart(Site);
                uintptr_t Previous = 0;
                uintptr_t PreviousSite = 0;
                for (const auto& [CallSite, Target] : Caller ? Finder::DecodedDirectCalls(Caller) : std::vector<std::pair<uintptr_t, uintptr_t>>())
                {
                    if (CallSite < Site && CallSite > PreviousSite)
                    {
                        PreviousSite = CallSite;
                        Previous = Target;
                    }
                }
                bool bPassesBuffer = bShapeFound;
                for (uintptr_t At = PreviousSite + 5; Previous && !bPassesBuffer && At + 4 <= Site && Site - PreviousSite <= 0x40; ++At)
                {
                    // lea rdx, [rbp+x] or [rsp+x]
                    const auto* Lea = reinterpret_cast<const uint8_t*>(At);
                    bPassesBuffer = Lea[0] == 0x48 && Lea[1] == 0x8D && (Lea[2] == 0x55 || (Lea[2] == 0x54 && Lea[3] == 0x24));
                }
                if (Previous && bPassesBuffer && Site - PreviousSite <= 0x40)
                {
                    ++Writers.FindOrAdd(Previous);
                }
            }
            for (const auto& Pair : Writers)
            {
                if (Pair.Value >= 2)
                {
                    Natives::ULevelSaveBaseComponent_SaveLevelRecordToBuffer = reinterpret_cast<decltype(Natives::ULevelSaveBaseComponent_SaveLevelRecordToBuffer)>(Pair.Key);
                    Natives::UFortLevelSaveComponent_CloudSaveTakesData = true;
                    bShapeFound = true;
                    break;
                }
            }
        }
        // mov [rsp+18h], r8d as its first instruction: a 32-bit third argument, so 7.40's, though without the writer
        // SaveToCloudStorage refuses.
        constexpr uint8_t ThirdArgumentHome[] = { 0x44, 0x89, 0x44, 0x24, 0x18 };
        if (!bShapeFound && FMemory::Memcmp(Code, ThirdArgumentHome, sizeof(ThirdArgumentHome)) == 0)
        {
            Natives::UFortLevelSaveComponent_CloudSaveTakesData = true;
            bShapeFound = true;
        }
        // An unknown shape isn't called: in another build's it uploads nothing over the island. Before 12.21 (CL-12353830) it
        // is still called as 7.00's, as not every build there was looked at.
        if (!bShapeFound)
        {
            const bool bCalledAnyway = Packed::Changelist() < 12353830;
            if (!bCalledAnyway)
            {
                Natives::UFortLevelSaveComponent_CloudSave = nullptr;
            }
            UE_LOG(LogFortCreative, Error, TEXT("Finder: the parameters of UFortLevelSaveComponent's cloud save 0x%llX aren't known, so %s"), static_cast<uint64_t>(CloudSave - Finder::ImageBase()),
                bCalledAnyway ? L"it is called as 7.00's and islands may not be saved as their player leaves" : L"islands aren't saved as their player leaves");
        }
        const TMap<uintptr_t, int32_t> NoCounts;
        TSet<uintptr_t> KeyFormatters;
        for (const uintptr_t Ref : Finder::StringRefs(L"%s/%s"))
        {
            KeyFormatters.Add(Finder::FunctionStart(Ref));
        }
        TMap<uintptr_t, int32_t> Counts;
        for (const auto& [Site, Target] : Finder::DecodedDirectCalls(CloudSave))
        {
            ++Counts.FindOrAdd(Target);
        }
        Counts.KeySort([](uintptr_t A, uintptr_t B) { return A < B; });
        for (const auto& Pair : Counts)
        {
            if (Pair.Value >= 4 && KeyFormatters.Contains(Pair.Key))
            {
                const uintptr_t Target = Pair.Key;
                Natives::USidecarSys_SetMeta = reinterpret_cast<decltype(Natives::USidecarSys_SetMeta)>(Target);
                break;
            }
        }
        // 7.40 (CL-5046157) sets the four meta keys in a function of their own, which the save calls (0x10BE800 calls
        // 0x10BE030 at 0x10BEABA, which calls the setter 0x2FABCA0 four times): read the save's callees the same way.
        for (const auto& CalleePair : Natives::USidecarSys_SetMeta ? NoCounts : Counts)
        {
            const uintptr_t Callee = CalleePair.Key;
            TMap<uintptr_t, int32_t> InnerCounts;
            for (const auto& [Site, Target] : Finder::FunctionStart(Callee) == Callee ? Finder::DecodedDirectCalls(Callee) : std::vector<std::pair<uintptr_t, uintptr_t>>())
            {
                ++InnerCounts.FindOrAdd(Target);
            }
            InnerCounts.KeySort([](uintptr_t A, uintptr_t B) { return A < B; });
            for (const auto& InnerPair : InnerCounts)
            {
                // 16.00 (CL 15685441): the setter (0x3552864, four times in 0x46BA50C) has the key made by a function of its own
                // (0x354EEA4). It no longer reads AppName: every caller's is the same static ("creative").
                bool bFormatsKey = KeyFormatters.Contains(InnerPair.Key);
                if (InnerPair.Value >= 4 && !bFormatsKey && Finder::HasColdPieces())
                {
                    const std::vector<std::pair<uintptr_t, uintptr_t>> SetterCalls = Finder::DecodedDirectCalls(InnerPair.Key);
                    bFormatsKey = std::any_of(SetterCalls.begin(), SetterCalls.end(), [&KeyFormatters](const auto& Call) { return KeyFormatters.Contains(Call.second); });
                }
                if (InnerPair.Value >= 4 && bFormatsKey && !Natives::USidecarSys_SetMeta)
                {
                    Natives::USidecarSys_SetMeta = reinterpret_cast<decltype(Natives::USidecarSys_SetMeta)>(InnerPair.Key);
                }
            }
            if (Natives::USidecarSys_SetMeta)
            {
                break;
            }
        }
    }
    // The island load's queue and steps (after ReadFromBuffer, which tells ULevelSaveRecord's end of a read from ReadFromDisk).
    ResolveIslandLoad();

    // The creative profile, which LoadCreativePlots reads (McpProfileSys, intact). UMcpProfile::GetStat: the second call
    // after the creative profile's plot permissions getter (0x1132C70) names "creative_plot_permissions" (the first is
    // the name's copy into its FString), the one whose answer's EJson type it checks next (cmp dword ptr [reg+8], 6).
    // 7.30 (CL-4834550) has no "creative_plot_permissions" left; the daily rewards reader asks GetStat the same way
    // (0xFBAAC0: the call at 0xFBAB48 to GetStat 0xA4D4F0, then cmp dword ptr [rcx+8], 6; 7.20 0xF96F60 / 0xA3A7D0), so
    // its "daily_rewards" is tried when the old string is gone.
    std::vector<uintptr_t> StatRefs = Finder::StringRefs(L"creative_plot_permissions");
    if (StatRefs.empty())
    {
        StatRefs = Finder::StringRefs(L"daily_rewards");
    }
    for (const uintptr_t Ref : StatRefs)
    {
        const uintptr_t Function = Finder::FunctionStart(Ref);
        if (Finder::HasColdPieces() && FindInlinedGetStat(Ref))
        {
            Natives::UMcpProfile_GetStat = &GetStatInlined;
            UE_LOG(LogFortCreative, Log, TEXT("Finder: Creative's profile: UMcpProfile::GetStat is inlined, Core's asks the stats at +0x%llX, [vtable+0x%llX]"), ProfileStatsOffset, ProfileStatsGetStatSlot);
            break;
        }
        int32_t CallsAfter = 0;
        for (const auto& [Site, Target] : Function ? Finder::DecodedDirectCalls(Function) : std::vector<std::pair<uintptr_t, uintptr_t>>())
        {
            // 16.00 copies the name inline (movups), so GetStat (0x1470DF4) is the first call after it.
            if (Site <= Ref || ++CallsAfter < (Finder::HasColdPieces() ? 1 : 2))
            {
                continue;
            }
            for (const uint8_t* Code = reinterpret_cast<const uint8_t*>(Site + 5); Code < reinterpret_cast<const uint8_t*>(Site + 0x30) && Finder::IsReadable(Code, 4); ++Code)
            {
                if (Code[0] == 0x83 && (Code[1] & 0xF8) == 0x78 && (Code[1] & 7) != 4 && Code[2] == 0x08 && Code[3] == 0x06)
                {
                    Natives::UMcpProfile_GetStat = reinterpret_cast<decltype(Natives::UMcpProfile_GetStat)>(Target);
                    break;
                }
            }
            break;
        }
        if (Natives::UMcpProfile_GetStat)
        {
            break;
        }
    }
    // UMcpProfile's ItemsUpdatedDelegate: the member HandleProfileUpdate (0x955BE0, the function that logs its lock
    // expiration) broadcasts last, after the changed items' own delegates (lea rcx, [r15+0F8h]; call 0x2E4F40), inside
    // the profile's reflected size.
    const uintptr_t HandleProfileUpdate = FunctionReferencing(L"UMcpProfile::HandleProfileUpdate updated lock expiration on Account %s for ProfileId %s to %s");
    const std::vector<std::pair<ptrdiff_t, uintptr_t>> ProfileMemberCalls = HandleProfileUpdate ? Finder::MemberThisCalls(HandleProfileUpdate) : std::vector<std::pair<ptrdiff_t, uintptr_t>>();
    UClass* ProfileClass = UMcpProfile::StaticClass();
    const ptrdiff_t ProfileSize = ProfileClass ? ProfileClass->GetPropertiesSize() : 0;
    if (!ProfileMemberCalls.empty() && ProfileMemberCalls.back().first >= 0x28 && ProfileMemberCalls.back().first + 0x10 <= ProfileSize)
    {
        Natives::UMcpProfile_ItemsUpdatedDelegate = ProfileMemberCalls.back().first;
    }
    else if (HandleProfileUpdate)
    {
        // 8.20: the last call after mov rcx, [reg+disp32] (0xBC01B4: 48 8B 8B E8 00 00 00, then call 0xBB3030), whose
        // callee ends add rcx, imm32 ... jmp (0xBB32C6: 48 81 C1 08 01 00 00, the broadcast).
        for (const auto& [Site, Target] : Finder::DecodedDirectCalls(HandleProfileUpdate))
        {
            const uint8_t* Load = reinterpret_cast<const uint8_t*>(Site - 7);
            if (!Finder::IsReadable(Load, 7) || Load[0] != 0x48 || Load[1] != 0x8B || (Load[2] & 0xF8) != 0x88 || (Load[2] & 7) == 4)
            {
                continue;
            }
            const ptrdiff_t Holder = *reinterpret_cast<const int32_t*>(Load + 3);
            const uintptr_t End = Finder::FunctionEnd(Target);
            ptrdiff_t Inner = -1;
            for (uintptr_t At = Target; End && At + 12 <= End; ++At)
            {
                const uint8_t* Code = reinterpret_cast<const uint8_t*>(At);
                if (Code[0] != 0x48 || Code[1] != 0x81 || Code[2] != 0xC1)
                {
                    continue;
                }
                for (const uint8_t* Next = Code + 7; Next < Code + 0x30 && reinterpret_cast<uintptr_t>(Next) < End; ++Next)
                {
                    if (*Next == 0xE9)
                    {
                        Inner = *reinterpret_cast<const int32_t*>(Code + 3);
                        break;
                    }
                }
            }
            if (Holder >= 0x28 && Holder + 8 <= ProfileSize && Inner > 0 && Inner < 0x1000)
            {
                Natives::UMcpProfile_ItemsUpdatedDelegateHolder = Holder;
                Natives::UMcpProfile_ItemsUpdatedDelegate = Inner;
            }
        }
        // That holder's delegate is the changed stats' (10.10: broadcast only when a statModified came in). The changed
        // items go to the profile's own virtual, HandleProfileUpdate's last call through its vtable (10.10 0xBDE1A6:
        // call qword ptr [rax+2A8h]), whose body begins lea rsi, [rcx+disp32] (0xBD0E1B: the delegate at +0xF8).
        const uintptr_t UpdateEnd = Finder::FunctionEnd(HandleProfileUpdate);
        int32_t ChangedItemsSlot = -1;
        for (uintptr_t At = HandleProfileUpdate; UpdateEnd && At + 6 <= UpdateEnd; ++At)
        {
            const uint8_t* Code = reinterpret_cast<const uint8_t*>(At);
            if (Code[0] == 0xFF && Code[1] == 0x90 && Code[-3] == 0x48 && Code[-2] == 0x8B && (Code[-1] & 0xF8) == 0xC8)
            {
                ChangedItemsSlot = *reinterpret_cast<const int32_t*>(Code + 2) / 8;
            }
        }
        UObject* ProfileDefault = ProfileClass && ChangedItemsSlot > 0 ? ProfileClass->GetDefaultObject(false) : nullptr;
        const uintptr_t ChangedItems = ProfileDefault ? reinterpret_cast<uintptr_t>((*reinterpret_cast<void***>(ProfileDefault))[ChangedItemsSlot]) : 0;
        for (uintptr_t At = ChangedItems; At && At + 7 <= ChangedItems + 0x20; ++At)
        {
            const uint8_t* Code = reinterpret_cast<const uint8_t*>(At);
            const ptrdiff_t Offset = Code[0] == 0x48 && Code[1] == 0x8D && (Code[2] & 0xC7) == 0x81 ? *reinterpret_cast<const int32_t*>(Code + 3) : 0;
            if (Offset >= 0x28 && Offset + 0x10 <= ProfileSize)
            {
                Natives::UMcpProfile_ItemsChangedDelegate = Offset;
                break;
            }
        }
        // 12.00 (CL-11556442) moves both broadcasts out of HandleProfileUpdate (0xF88800) into a member it calls last
        // (0xF7A130): "mov rcx, [rsi+0E8h]; mov r8, r14; mov rdx, rbx; call 0xF7A260" (the holder's stats broadcast, which
        // ends "add rcx, 108h; ...; jmp"), then the changed items' broadcast inline: "add rsi, 0F8h; ...; inc dword ptr
        // [rsi+14h]". Only where the changed items' delegate wasn't found, so builds that have it keep what they had; the
        // stats' delegate is taken from it only where that one is missing too. 12.30 (CL-12624643) has the same member
        // (0x104A550, called last by HandleProfileUpdate 0x1058F00: "add rsi, 0E8h" at 0x104A5EF, "inc dword ptr [rsi+14h]"
        // at 0x104A60F), but the stats' delegate is found above (+0x110 of [profile+0xD8]), which skipped this, so the
        // changed items' delegate stayed unfound and an island made with the Island Select never reached CreativeIslands
        // (PongooDev/CoreV2#1131).
        for (const auto& [HelperCall, Helper] : Natives::UMcpProfile_ItemsChangedDelegate <= 0
            ? Finder::DecodedDirectCalls(HandleProfileUpdate) : std::vector<std::pair<uintptr_t, uintptr_t>>())
        {
            const uintptr_t HelperEnd = Finder::FunctionStart(Helper) == Helper ? Finder::FunctionEnd(Helper) : 0;
            if (!HelperEnd || HelperEnd - Helper > 0x200)
            {
                continue;
            }
            for (const auto& [Site, Target] : Natives::UMcpProfile_ItemsUpdatedDelegate <= 0 ? Finder::DecodedDirectCalls(Helper) : std::vector<std::pair<uintptr_t, uintptr_t>>())
            {
                ptrdiff_t Holder = -1;
                for (uintptr_t At = Site - 7; At + 7 > Site - 0x14 && Holder < 0; --At)
                {
                    const uint8_t* Load = reinterpret_cast<const uint8_t*>(At);
                    if (Finder::IsReadable(Load, 7) && Load[0] == 0x48 && Load[1] == 0x8B && (Load[2] & 0xF8) == 0x88 && (Load[2] & 7) != 4)
                    {
                        Holder = *reinterpret_cast<const int32_t*>(Load + 3);
                    }
                }
                const uintptr_t End = Holder > 0 ? Finder::FunctionEnd(Target) : 0;
                ptrdiff_t Inner = -1;
                for (uintptr_t At = Target; End && At + 12 <= End && Inner < 0; ++At)
                {
                    const uint8_t* Code = reinterpret_cast<const uint8_t*>(At);
                    if (Code[0] == 0x48 && Code[1] == 0x81 && Code[2] == 0xC1)
                    {
                        for (const uint8_t* Next = Code + 7; Next < Code + 0x30 && reinterpret_cast<uintptr_t>(Next) < End; ++Next)
                        {
                            if (*Next == 0xE9)
                            {
                                Inner = *reinterpret_cast<const int32_t*>(Code + 3);
                                break;
                            }
                        }
                    }
                }
                // 13.20 (CL-13777676, 0x14751B0, called at 0x14750B5) keeps the holder in r14: "lea rcx, [r14+110h]; ...; jmp"
                // (0x1475459).
                for (uintptr_t At = Target; End && At + 12 <= End && Inner < 0; ++At)
                {
                    const uint8_t* Code = reinterpret_cast<const uint8_t*>(At);
                    if ((Code[0] == 0x48 || Code[0] == 0x49) && Code[1] == 0x8D && (Code[2] & 0xF8) == 0x88 && (Code[2] & 7) != 4)
                    {
                        for (const uint8_t* Next = Code + 7; Next < Code + 0x30 && reinterpret_cast<uintptr_t>(Next) + 5 <= End; ++Next)
                        {
                            // The tail jump leaves the function.
                            const uintptr_t Jump = reinterpret_cast<uintptr_t>(Next);
                            const uintptr_t To = *Next == 0xE9 ? Finder::RelativeTarget(Jump, 1, 5) : 0;
                            if (To && Finder::FunctionStart(To) == To && To != Target)
                            {
                                Inner = *reinterpret_cast<const int32_t*>(Code + 3);
                                break;
                            }
                        }
                    }
                }
                // 16.00 (CL 15685441, 0x19D20BC) has that end in a cold piece: "lea rcx, [rdi+110h]; ...; jmp" (0x322F9B6).
                for (const auto& [ChunkBegin, ChunkEnd] : End && Inner < 0 && Finder::HasColdPieces() ? Finder::FunctionChunks(Target) : std::vector<std::pair<uintptr_t, uintptr_t>>())
                {
                    for (uintptr_t At = ChunkBegin; At + 12 <= ChunkEnd && Inner < 0; ++At)
                    {
                        const uint8_t* Code = reinterpret_cast<const uint8_t*>(At);
                        if (Code[0] != 0x48 || Code[1] != 0x8D || (Code[2] & 0xF8) != 0x88 || (Code[2] & 7) == 4)
                        {
                            continue;
                        }
                        for (uintptr_t Jump = At + 7; Jump < At + 0x30 && Jump + 5 <= ChunkEnd; ++Jump)
                        {
                            const uintptr_t To = *reinterpret_cast<const uint8_t*>(Jump) == 0xE9 ? Finder::RelativeTarget(Jump, 1, 5) : 0;
                            if (To && Finder::FunctionStart(To) == To && To != Target)
                            {
                                Inner = *reinterpret_cast<const int32_t*>(Code + 3);
                                break;
                            }
                        }
                    }
                }
                if (Holder >= 0x28 && Holder + 8 <= ProfileSize && Inner > 0 && Inner < 0x1000)
                {
                    Natives::UMcpProfile_ItemsUpdatedDelegateHolder = Holder;
                    Natives::UMcpProfile_ItemsUpdatedDelegate = Inner;
                    break;
                }
            }
            // 16.00 (0x16763A8) calls the changed items' broadcast: "lea rcx, [rdi+0E8h]; call 0xD89D50", which takes the lock
            // (inc dword ptr [rcx+14h]).
            for (const auto& [Site, Target] : Natives::UMcpProfile_ItemsChangedDelegate <= 0 && Finder::HasColdPieces() ? Finder::DecodedDirectCalls(Helper) : std::vector<std::pair<uintptr_t, uintptr_t>>())
            {
                const uint8_t* Lea = reinterpret_cast<const uint8_t*>(Site - 7);
                const ptrdiff_t Offset = Finder::IsReadable(Lea, 7) && Lea[0] == 0x48 && Lea[1] == 0x8D && (Lea[2] & 0xF8) == 0x88 && (Lea[2] & 7) != 4 ? *reinterpret_cast<const int32_t*>(Lea + 3) : 0;
                for (uintptr_t At = Target; Offset >= 0x28 && Offset + 0x10 <= ProfileSize && At < Target + 0x30 && Finder::IsReadable(reinterpret_cast<const void*>(At), 3); ++At)
                {
                    const uint8_t* Inc = reinterpret_cast<const uint8_t*>(At);
                    if (Inc[0] == 0xFF && Inc[1] == 0x41 && Inc[2] == 0x14)
                    {
                        Natives::UMcpProfile_ItemsChangedDelegate = Offset;
                        break;
                    }
                }
            }
            for (uintptr_t At = Helper; Natives::UMcpProfile_ItemsChangedDelegate <= 0 && At + 7 + 0x20 <= HelperEnd; ++At)
            {
                const uint8_t* Code = reinterpret_cast<const uint8_t*>(At);
                // add r64 (not rsp), imm32; then inc dword ptr [same+14h] (the broadcast's lock) within 0x30 bytes (12.30: 0x20
                // after the add).
                const bool bAdd = (Code[0] == 0x48 || Code[0] == 0x49) && Code[1] == 0x81 && (Code[2] & 0xF8) == 0xC0 && (Code[2] & 7) != 4;
                const ptrdiff_t Offset = bAdd ? *reinterpret_cast<const int32_t*>(Code + 3) : 0;
                if (Offset < 0x28 || Offset + 0x10 > ProfileSize)
                {
                    continue;
                }
                const uint8_t IncRex = Code[0] == 0x49 ? 0x41 : 0;
                for (const uint8_t* Next = Code + 7; Next < Code + 0x30 && reinterpret_cast<uintptr_t>(Next) + 3 <= HelperEnd; ++Next)
                {
                    const uint8_t* Inc = IncRex ? Next + 1 : Next;
                    if ((!IncRex || Next[0] == IncRex) && Inc[0] == 0xFF && Inc[1] == (0x40 | (Code[2] & 7)) && Inc[2] == 0x14)
                    {
                        Natives::UMcpProfile_ItemsChangedDelegate = Offset;
                        break;
                    }
                }
            }
        }
        UE_LOG(LogFortCreative, Log, TEXT("Finder: Creative's profile: the changed items' delegate +0x%llX (vtable slot 0x%s%X)"), Natives::UMcpProfile_ItemsChangedDelegate,
            ChangedItemsSlot < 0 ? TEXT("-") : TEXT(""), ChangedItemsSlot < 0 ? -ChangedItemsSlot : ChangedItemsSlot);
    }
    UE_LOG(LogFortCreative, Log, TEXT("Finder: Creative's profile: UMcpProfile::GetStat 0x%llX, UMcpProfile::ItemsUpdatedDelegate %s (HandleProfileUpdate 0x%llX, %llu member call(s))"),
        Natives::UMcpProfile_GetStat && Natives::UMcpProfile_GetStat != &GetStatInlined ? reinterpret_cast<uintptr_t>(Natives::UMcpProfile_GetStat) - Finder::ImageBase() : 0,
        Natives::UMcpProfile_ItemsUpdatedDelegateHolder >= 0
            ? *FString::Printf(L"+0x%X of [profile+0x%X]", Natives::UMcpProfile_ItemsUpdatedDelegate, Natives::UMcpProfile_ItemsUpdatedDelegateHolder)
            : *FString::Printf(L"+0x%X", Natives::UMcpProfile_ItemsUpdatedDelegate),
        HandleProfileUpdate ? HandleProfileUpdate - Finder::ImageBase() : 0, ProfileMemberCalls.size());
    if (!Natives::UMcpProfile_GetStat || Natives::UMcpProfile_ItemsUpdatedDelegate <= 0)
    {
        UE_LOG(LogFortCreative, Error, TEXT("Finder: Creative's profile reader is missing a part, so players' last used islands or their late profiles aren't read (see the line above)"));
    }

    const auto Address = [](const void* Function) { return Function ? reinterpret_cast<uintptr_t>(Function) - Finder::ImageBase() : 0; };
    const FString CloudSaveShape = Natives::UFortLevelSaveComponent_CloudSaveTakesData
        ? FString::Printf(L"takes the written record and its ESaveOperation; the record's writer 0x%llX", static_cast<uint64_t>(Address(reinterpret_cast<const void*>(Natives::ULevelSaveBaseComponent_SaveLevelRecordToBuffer))))
        : Natives::UFortLevelSaveComponent_CloudSaveTakesOperation ? L"takes its ESaveOperation"
        : Natives::UFortLevelSaveComponent_CloudSaveTakesCheckinOnly ? L"takes bCheckin only" : L"takes the plot, its owner and bCheckin";
    UE_LOG(LogFortCreative, Log, TEXT("Finder: Creative's island record: ULevelSaveRecord::ReadFromBuffer 0x%llX, UFortLevelSaveComponent's cloud save 0x%llX (%s), USidecarSys's meta setter 0x%llX"),
        Address(reinterpret_cast<const void*>(Natives::ULevelSaveRecord_ReadFromBuffer)), Address(reinterpret_cast<const void*>(Natives::UFortLevelSaveComponent_CloudSave)),
        *CloudSaveShape, Address(reinterpret_cast<const void*>(Natives::USidecarSys_SetMeta)));
    if (!Natives::ULevelSaveRecord_ReadFromBuffer || !Natives::UFortLevelSaveComponent_CloudSave || !Natives::USidecarSys_SetMeta
        || (Natives::UFortLevelSaveComponent_CloudSaveTakesData && !Natives::ULevelSaveBaseComponent_SaveLevelRecordToBuffer))
    {
        UE_LOG(LogFortCreative, Error, TEXT("Finder: Creative's island record is missing a native, so islands load or save incompletely (see the line above)"));
    }
#endif
}
