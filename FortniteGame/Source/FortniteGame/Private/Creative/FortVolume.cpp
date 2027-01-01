#include "pch.h"
#include "Creative/FortVolume.h"
#include "AI/FortAIDirector.h"
#include "AsyncTaskQueue.h"
#include "Athena/Mutators/FortMutatorListComponent.h"
#include "Containers/Set.h"
#include "Creative/CreativeQuickbarComponent.h"
#include "Creative/FortActorOptionsComponent.h"
#include "Creative/FortCreativePersistenceComponent.h"
#include "Creative/FortLevelSaveComponent.h"
#include "Creative/FortPlayerSaveComponent.h"
#include "Finder.h"
#include "FortPlaylistUserOptions.h"
#include "FortRuntimeOptions.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Math/NumericLimits.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortVolume, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortVolume)

UAsyncTaskQueue* AFortVolume::GetTaskQueue()
{
    return Natives::AFortVolume_GetTaskQueue ? static_cast<UAsyncTaskQueue*>(Natives::AFortVolume_GetTaskQueue(this)) : nullptr;
}

FMulticastScriptDelegate* AFortVolume::ClearVolumeOnServer()
{
    return Natives::AFortVolume_ClearVolumeOnServer ? static_cast<FMulticastScriptDelegate*>(Natives::AFortVolume_ClearVolumeOnServer(this)) : nullptr;
}

FMulticastScriptDelegate* AFortVolume::SetVolumeStateAsync(uint8_t NewState)
{
    return Natives::AFortVolume_SetVolumeStateAsync ? static_cast<FMulticastScriptDelegate*>(Natives::AFortVolume_SetVolumeStateAsync(this, NewState)) : nullptr;
}

bool AFortVolume::IsIslandVolume() const
{
    // UFortGlobals::GameplayTags()->CreativeIslandVolume.
    return Member_VolumeTags.IsAvailable() && VolumeTags.HasTag(FGameplayTag{ FName(L"Creative.Island.Volume") });
}

// 15.50 0x265B250. 16.00's (CL-15685441, 0x44E2284) still asks for the world (0x44E243D) and drops the rest: every island's
// AIGroupEncounterID stayed 0, a group the director doesn't know, which may have no enemy at all (0x402DD34: "blocked by total AI
// spawn cap"), so no creature spawner gave a creature.
void AFortVolume::BeginPlay()
{
    BeginPlayOG(this);
#if WITH_SERVER_CODE
    AFortAIDirector* const AIDirector = IsIslandVolume() ? AFortAIDirector::GetCurrent(this) : nullptr;
    if (AIDirector)
    {
        AIGroupEncounterID = AIDirector->RegisterEncounterGroup(FEncounterGroupData{ MaxActiveAI, 0 });
        // Epic's own: 15.50 sets the same bit here, and its creature spawners work with it.
        AIDirector->bAIDisabled = true;
        UE_LOG(LogFortVolume, Log, TEXT("AFortVolume::BeginPlay: %s is the AI director's encounter group %d, up to %d enemies"), *GetName(), static_cast<int32_t>(AIGroupEncounterID), static_cast<int32_t>(MaxActiveAI));
    }
    // 16.10's two components for the Save Point device. Nothing in its exe makes either, and the natives of the
    // players' saves and the island menu look for them here (+0x608, +0x610).
    if (Role == ROLE_Authority && UFortPlayerSaveComponent::IsAvailable() && IsIslandVolume() && !PlayerSaveComponent)
    {
        PlayerSaveComponent = UCreativeQuickbarComponent::CreateFor(reinterpret_cast<AActor*>(this), UFortPlayerSaveComponent::StaticClass(), false);
        FortVolumePersistenceOptions = UCreativeQuickbarComponent::CreateFor(reinterpret_cast<AActor*>(this), UFortVolumePersistenceOptions::StaticClass());
    }
#endif
}

void AFortVolume::BeginPlayHK(AFortVolume* This)
{
    This->BeginPlay();
}

void AFortVolume::HookVTables()
{
#if WITH_SERVER_CODE
    UObject* const Default = !BeginPlayOG && Finder::HasColdPieces() && Natives::AActor_BeginPlayIndex >= 0 && StaticClass() && Member_MaxActiveAI.IsAvailable() && Member_AIGroupEncounterID.IsAvailable() && Member_VolumeTags.IsAvailable()
        && AFortAIDirector::StaticClass() && AFortAIDirector::HasEncounterGroups() ? StaticClass()->GetDefaultObject(false) : nullptr;
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    if (!VTable || Finder::FunctionUsesDisplacement(reinterpret_cast<uintptr_t>(VTable[Natives::AActor_BeginPlayIndex]), Member_MaxActiveAI.GetOffsetChecked()))
    {
        return;
    }
    Hooks::SwapVTable(L"AFortVolume::BeginPlay", VTable, Natives::AActor_BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK), reinterpret_cast<void**>(&BeginPlayOG));
    UE_LOG(LogFortVolume, Log, TEXT("Finder: AFortVolume::BeginPlay (slot 0x%X) lost the island's AFortAIDirector::RegisterEncounterGroup, restored"), Natives::AActor_BeginPlayIndex);
#endif
}

void AFortVolume::AddActor(AActor* Actor)
{
    if (Natives::AFortVolume_AddActor)
    {
        Natives::AFortVolume_AddActor(this, Actor);
    }
    else if (AFortVolumeManager* const Manager = AFortVolumeManager::Get(this))
    {
        Manager->HandleActorEnteredVolume(Actor, this);
    }
}

void AFortVolume::FindAddActor()
{
#if WITH_SERVER_CODE
    // The volume manager's tick after an actor's spawn: AddActor(GetVolumeForActor(Actor), Actor), the second call 0x10 bytes
    // past the first (10.40 0x1414750, 12.00 0x1A77F70). 9.41's (0x13784F0) calls HandleActorEnteredVolume there, 0x26 past.
    UFunction* const GetVolumeForActor = AFortVolumeManager::FindStaticFunction_GetVolumeForActor();
    // std::vector: the Finder's own returns.
    const std::vector<std::pair<uintptr_t, uintptr_t>> ExecCalls = GetVolumeForActor
        ? Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(GetVolumeForActor->GetNativeFunc())) : std::vector<std::pair<uintptr_t, uintptr_t>>();
    const std::vector<uintptr_t> Refs = Finder::StringRefs(L"STAT_Handle_Actor_Spawned");
    const uintptr_t HandleActorSpawned = Refs.empty() ? 0 : Finder::FunctionStart(Refs.front());
    const std::vector<std::pair<uintptr_t, uintptr_t>> Calls = HandleActorSpawned && !ExecCalls.empty()
        ? Finder::DecodedDirectCalls(HandleActorSpawned) : std::vector<std::pair<uintptr_t, uintptr_t>>();
    for (size_t Index = 0; Index + 1 < Calls.size(); ++Index)
    {
        if (Calls[Index].second == ExecCalls.back().second && Calls[Index + 1].first - Calls[Index].first <= 0x18)
        {
            Natives::AFortVolume_AddActor = reinterpret_cast<decltype(Natives::AFortVolume_AddActor)>(Calls[Index + 1].second);
            break;
        }
    }
    const uintptr_t Found = reinterpret_cast<uintptr_t>(Natives::AFortVolume_AddActor);
    UE_LOG(LogFortVolume, Log, TEXT("Finder: AFortVolume::AddActor 0x%llX%s"), static_cast<uint64_t>(Found ? Found - Finder::ImageBase() : 0),
        Found ? TEXT("") : TEXT(" (the volume manager's HandleActorEnteredVolume instead)"));
#endif
}

int32_t AFortVolume::TaskQueueOffset()
{
    return Member_TaskQueue.IsAvailable() ? Member_TaskQueue.GetOffsetChecked() : -1;
}

int32_t AFortVolume::OnFinishVolumeClearOffset()
{
    return Member_OnFinishVolumeClear.IsAvailable() ? Member_OnFinishVolumeClear.GetOffsetChecked() : -1;
}

bool AFortVolume::ContainsLocation(const FVector& Location) const
{
    FVector Origin;
    FVector Extent;
    GetActorBounds(false, Origin, Extent);
    return Extent.X > 0.0f && Extent.Y > 0.0f && Location.X >= Origin.X - Extent.X && Location.X <= Origin.X + Extent.X && Location.Y >= Origin.Y - Extent.Y
        && Location.Y <= Origin.Y + Extent.Y;
}

AFortPlayerStartCreative* AFortVolume::FindPlayerStart(const wchar_t* Tag, const FVector& Near) const
{
    AFortPlayerStartCreative* Best = nullptr;
    float BestDistance = TNumericLimits<float>::Max();
    UClass* StartClass = AFortPlayerStartCreative::StaticClass();
    for (AActor* Actor : StartClass ? UGameplayStatics::GetAllActorsOfClass(this, StartClass) : TArray<AActor*>())
    {
        AFortPlayerStartCreative* Start = static_cast<AFortPlayerStartCreative*>(Actor);
        const FVector Location = Start ? Start->GetTransform().GetLocation() : FVector();
        if (!Start || !ContainsLocation(Location) || (Tag && !Start->HasTag(Tag)))
        {
            continue;
        }
        const float Distance = (Location - Near).SizeSquared();
        if (Distance < BestDistance)
        {
            BestDistance = Distance;
            Best = Start;
        }
    }
    return Best;
}

AFortPlayerStartCreative* AFortVolume::FindIslandStart() const
{
    // The game's pick (7.20 0xE8BFF0): the world's AFortPlayerStartCreative in actor order whose CreativeLinkComponent's
    // LinkedVolume is the island and which is set as an island start. The game also skips a start it can't claim (full,
    // or its spot blocked for the player's pawn: AFortPlayerStartCreative::Claim, 7.20 0x1084E40, and its check
    // 0x1084900) and takes an unclaimed one before one claimed this frame; that occupancy isn't reflected, so it isn't
    // read here, and the pawn's own TeleportTo finds it a free spot by the start instead (no spot: the rift falls back to
    // the air over the island, FortAthenaCreativePortal.cpp's FinishTeleportToLinkedVolume). A start whose link has no
    // volume yet is taken by the volume's box (ContainsLocation).
    UClass* StartClass = AFortPlayerStartCreative::StaticClass();
    if (!StartClass || !AFortPlayerStartCreative::HasUseAsIslandStart())
    {
        return nullptr;
    }
    const bool bLinked = AFortPlayerStartCreative::HasCreativeLinkComponent() && UFortCreativeVolumeLinkComponent::HasLinkedVolume();
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(this, StartClass))
    {
        AFortPlayerStartCreative* Start = static_cast<AFortPlayerStartCreative*>(Actor);
        if (!Start || !Start->bUseAsIslandStart)
        {
            continue;
        }
        UFortCreativeVolumeLinkComponent* Link = bLinked ? static_cast<UFortCreativeVolumeLinkComponent*>(Start->CreativeLinkComponent) : nullptr;
        AFortVolume* Linked = Link ? static_cast<AFortVolume*>(Link->LinkedVolume) : nullptr;
        if (Linked ? Linked == this : ContainsLocation(Start->GetTransform().GetLocation()))
        {
            return Start;
        }
    }
    return nullptr;
}

AFortVolume* AFortVolumeManager::GetVolumeForActor(const AActor* Actor)
{
    Reflection::FParams Params(FindStaticFunction_GetVolumeForActor(), true);
    if (!Actor || !Params.Set(L"Actor", const_cast<AActor*>(Actor)) || !Params.Call(this))
    {
        return nullptr;
    }
    AFortVolume** Result = Params.Get<AFortVolume*>(L"ReturnValue");
    return Result ? *Result : nullptr;
}

void AFortVolumeManager::HandleActorEnteredVolume(AActor* Actor, AFortVolume* Volume)
{
    Reflection::FParams Params(FindStaticFunction_HandleActorEnteredVolume(), true);
    if (Actor && Volume && Params.Set(L"Actor", Actor) && Params.Set(L"Volume", Volume))
    {
        Params.Call(this);
    }
}

AFortVolume* AFortVolumeManager::GetVolumeForPlayerState(const APlayerState* PlayerState)
{
    Reflection::FParams Params(FindStaticFunction_GetVolumeForPlayerState(), true);
    if (!PlayerState || !Params.Set(L"PlayerState", const_cast<APlayerState*>(PlayerState)) || !Params.Call(this))
    {
        return nullptr;
    }
    AFortVolume** Result = Params.Get<AFortVolume*>(L"ReturnValue");
    return Result ? *Result : nullptr;
}

AFortVolume* AFortVolumeManager::GetVolumeForLocation(const FVector& Location)
{
    Reflection::FParams Params(FindStaticFunction_GetVolumeForLocation(), true);
    if (!Params.Set(L"Location", Location) || !Params.Call(this))
    {
        return nullptr;
    }
    AFortVolume** Result = Params.Get<AFortVolume*>(L"ReturnValue");
    return Result ? *Result : nullptr;
}

void AFortVolumeManager::ResaveActor(AActor* Actor)
{
    Reflection::FParams Params(FindStaticFunction_ResaveActor(), true);
    if (Params.Set(L"Actor", Actor))
    {
        Params.Call(this);
    }
}

void AFortVolumeManager::ResaveActorWithVolume(AActor* Actor, AFortVolume* Volume)
{
    Reflection::FParams Params(FindStaticFunction_ResaveActorWithVolume(), true);
    if (Params.Set(L"Actor", Actor) && Params.Set(L"Volume", Volume))
    {
        Params.Call(this);
    }
}

TArray<AController*> AFortVolumeManager::GetAllPlayersInVolume(AFortVolume* Volume)
{
    TArray<AController*> Players;
    UFunction* Function = FindStaticFunction_GetAllPlayersInVolume();
    Reflection::FParams Params(Function, true);
    if (!Function || !Volume || !Params.Set(L"Volume", Volume) || !Params.Call(this))
    {
        return Players;
    }
    if (const TArray<AController*>* Result = Params.Get<TArray<AController*>>(L"ReturnValue"))
    {
        for (int32_t Index = 0; Index < Result->Num(); ++Index)
        {
            Players.Add((*Result)[Index]);
        }
    }
    return Players;
}

void AFortVolumeManager::ResetVolumeAndLevelRecord(AFortVolume* Volume, AFortPlayerController* RequestingFortPC)
{
    Reflection::FParams Params(FindStaticFunction_ResetVolumeAndLevelRecord(), true);
    if (!Volume || !Params.Set(L"Volume", Volume))
    {
        return;
    }
    // 7.10 (CL-4667333) also takes the player who asked for it; a reset of the server's own (an unload, a reload) has none.
    if (RequestingFortPC && Params.Has(L"RequestingFortPC"))
    {
        Params.Set(L"RequestingFortPC", RequestingFortPC);
    }
    Params.Call(this);
}

bool AFortVolumeManager::AreIslandsLoading() const
{
    Reflection::FParams Params(FindStaticFunction_AreIslandsLoading(), true);
    if (!Params.Call(const_cast<AFortVolumeManager*>(this)))
    {
        return false;
    }
    const bool* Result = Params.Get<bool>(L"ReturnValue");
    return Result && *Result;
}

void AFortVolumeManager::IncrementUserIslandLoading()
{
    Reflection::FParams Params(FindStaticFunction_IncrementUserIslandLoading(), true);
    Params.Call(this);
}

void AFortVolumeManager::DecrementUserIslandLoading()
{
    Reflection::FParams Params(FindStaticFunction_DecrementUserIslandLoading(), true);
    Params.Call(this);
}

namespace
{
    // The volume manager's TQueue's node: NextNode, then the item (TWeakObjectPtr<ULevelSaveRecord>, bool
    // bComplexShouldSpawn). Tail is the consumed node; the items follow it.
    struct FRecordNode
    {
        FRecordNode* NextNode;
        FWeakObjectPtr Record;
        bool bComplexShouldSpawn;
    };
}

void AFortVolumeManager::PrioritizeLevelRecord(const ULevelSaveRecord* Record)
{
#if WITH_SERVER_CODE
    if (!Record || Natives::AFortVolumeManager_LevelRecordQueueTail < 0)
    {
        return;
    }
    const FRecordNode* const Tail = *reinterpret_cast<FRecordNode* const*>(reinterpret_cast<const uint8_t*>(this) + Natives::AFortVolumeManager_LevelRecordQueueTail);
    TArray<FRecordNode*> Nodes;
    int32_t From = -1;
    for (FRecordNode* Node = Tail ? Tail->NextNode : nullptr; Node && From < 0; Node = Node->NextNode)
    {
        if (Node->Record.Get() == reinterpret_cast<const UObject*>(Record))
        {
            From = Nodes.Num();
        }
        Nodes.Add(Node);
    }
    // The first is spawning. After it, the first published or featured island (no player's plot) gives way: players'
    // islands, and prefabs, which have no UFortLevelSaveComponent, keep their turn.
    int32_t To = -1;
    for (int32_t Index = 1; Index < From && To < 0; ++Index)
    {
        const UObject* const Queued = Nodes[Index]->Record.Get();
        const UFortLevelSaveComponent* const Component = Queued ? UFortLevelSaveComponent::GetForVolume(Cast<AActor>(Queued->GetOuter())) : nullptr;
        if (Component && !static_cast<UFortCreativeRealEstatePlotItem*>(Component->LoadedPlot))
        {
            To = Index;
        }
    }
    if (To < 0)
    {
        return;
    }
    // The items move, the nodes stay: each is a weak pointer and a flag, and the manager binds a record only as it starts
    // (11.10 CL-9901083: ApplyLevelSaveToWorld 0x156CBF0, FinishedSpawningCurrentLevelRecord 0x157AEF0), all on the game
    // thread.
    const FWeakObjectPtr Moved = Nodes[From]->Record;
    const bool bMovedComplexShouldSpawn = Nodes[From]->bComplexShouldSpawn;
    for (int32_t Index = From; Index > To; --Index)
    {
        Nodes[Index]->Record = Nodes[Index - 1]->Record;
        Nodes[Index]->bComplexShouldSpawn = Nodes[Index - 1]->bComplexShouldSpawn;
    }
    Nodes[To]->Record = Moved;
    Nodes[To]->bComplexShouldSpawn = bMovedComplexShouldSpawn;
    UE_LOG(LogFortVolume, Log, TEXT("Creative: a player's island (%s) spawns before %d published island(s) that were queued first"), *Record->GetName(), From - To);
#endif
}

AFortVolumeManager* AFortVolumeManager::Get(const UObject* WorldContextObject)
{
    // One per world (AFortGameStateAthena::VolumeManager on 7.00): the first the world has.
    UClass* Class = StaticClass();
    const TArray<AActor*> Managers = Class && WorldContextObject ? UGameplayStatics::GetAllActorsOfClass(WorldContextObject, Class) : TArray<AActor*>();
    return Managers.Num() > 0 ? static_cast<AFortVolumeManager*>(Managers[0]) : nullptr;
}

bool AFortPlayerStartCreative::HasTag(const wchar_t* Tag) const
{
    const FGameplayTagContainer& Tags = PlayerStartTags;
    const FName TagName(Tag, FNAME_Find);
    if (TagName.IsNone())
    {
        return false;
    }
    for (const FGameplayTag& Each : Tags.GameplayTags)
    {
        if (Each.TagName == TagName)
        {
            return true;
        }
    }
    return false;
}

void UFortCreativeVolumeLinkComponent::PostFinishSpawning_Implementation()
{
#if WITH_SERVER_CODE
    AFortVolume* const Volume = LinkedVolume;
    const UFortRuntimeOptions* const RuntimeOptions = UFortRuntimeOptions::Get();
    const TArray<UActorComponent*> Lists = Volume ? Volume->GetComponentsByClass(UFortMutatorListComponent::StaticClass()) : TArray<UActorComponent*>();
    if (Lists.Num() == 0 || (RuntimeOptions && RuntimeOptions->bDisableAllKnobs))
    {
        return;
    }
    TMap<FString, FString> Settings;
    const FPropertyOverrideData& Saved = GetMember_LinkedVolumeProperties();
    for (const FPropertyOverrideMk2& PropertyOverride : Saved.PropertyOverrides)
    {
        Settings.Add(PropertyOverride.GetScopedName(), PropertyOverride.PropertyData);
    }
    UFortMutatorListComponent* const List = static_cast<UFortMutatorListComponent*>(Lists[0]);
    const UPlaylistUserOptions* const Knobs = UFortMutatorListComponent::HasUserOptions() ? static_cast<UPlaylistUserOptions*>(List->UserOptions) : nullptr;

    // #1028: an island saved before 11.20 has its settings under the old CreativeMutator_<X>:<Name> keys, which 11.20+'s
    // SetPropertyOverrides drops (it takes only the island knobs' scoped keys). Best guess of Epic's place: the saved
    // overrides read through UFortPropertyOverrideRedirects as they load, before they reach the list. Builds before
    // 11.20 have no redirects class, and their knobs (if any) still use the old keys, so nothing moves there.
    int32_t Redirected = 0;
    FString RedirectedNames;
    if (const UFortPropertyOverrideRedirects* const Redirects = Knobs ? UFortPropertyOverrideRedirects::Get() : nullptr)
    {
        Redirects->ApplyPropertyOverrideRedirect(List->GetClass()->GetName(), Knobs, Settings, Redirected, RedirectedNames);
    }
    if (RuntimeOptions)
    {
        TArray<FString> Disabled;
        for (const TPair<FString, FString>& Setting : Settings)
        {
            if (!RuntimeOptions->IsMatchmakingKnobEnabled(Setting.Key))
            {
                Disabled.Add(Setting.Key);
            }
        }
        for (const FString& Key : Disabled)
        {
            Settings.Remove(Key);
        }
    }
    // #1051: islands Core saved before then hold an empty value for every knob that can have no override, which 12.10's
    // CreativeIslandUserKnobs (bSupportNoOverride false) doesn't allow: the clients sent those back from My Island and
    // ServerUpdateGameplayOptions refused the whole set. Such a value is left out here, as that RPC's filter (12.10
    // 0x1DD9E60) leaves it out, so the knob keeps its default. Core's (Epic never saved one).
    TArray<FString> NoOverrides;
    for (const TPair<FString, FString>& Setting : Settings)
    {
        const UPlaylistUserOptionBase* const Option = Knobs && Setting.Value.IsEmpty() ? Knobs->GetOption(Setting.Key) : nullptr;
        if (Option && !Knobs->AllowsNoOverride(Option))
        {
            NoOverrides.Add(Setting.Key);
        }
    }
    for (const FString& Key : NoOverrides)
    {
        Settings.Remove(Key);
    }
    List->SetPropertyOverrides(Settings);
    UE_LOG(LogFortVolume, Log, TEXT("Creative: %s's settings machine gives the island its %d saved setting(s)%s"), *Volume->GetName(), Settings.Num(),
        NoOverrides.Num() > 0 ? *FString::Printf(TEXT(", %d empty one(s) left at their knob's default (%s takes no empty value)"), NoOverrides.Num(), *Knobs->GetName()) : TEXT(""));

    // #979/#960: name the saved settings 11.20+'s SetPropertyOverrides still drops (no knob for them, even after the
    // redirects), so a live log shows which of an island's settings don't load.
    if (!Knobs)
    {
        return;
    }
    TSet<FString> KnobKeys;
    for (const UPlaylistUserOptionBase* const Option : Knobs->Options)
    {
        if (Option)
        {
            KnobKeys.Add(Option->GetOptionKey(true).ToLower());
        }
    }
    FString Dropped;
    int32_t DroppedCount = 0;
    for (const TPair<FString, FString>& Setting : Settings)
    {
        if (!KnobKeys.Contains(Setting.Key.ToLower()))
        {
            Dropped += FString::Printf(TEXT("%s%s=%s"), DroppedCount == 0 ? TEXT("") : TEXT(", "), *Setting.Key, *Setting.Value);
            ++DroppedCount;
        }
    }
    if (Redirected > 0)
    {
        UE_LOG(LogFortVolume, Log, TEXT("Creative: %s's island: %d old setting(s) carried over to the knobs' names, %d still dropped%s%s (carried over: %s)"), *Volume->GetName(),
            Redirected, DroppedCount, DroppedCount > 0 ? L": " : L"", *Dropped, *RedirectedNames);
    }
    else if (DroppedCount > 0)
    {
        UE_LOG(LogFortVolume, Warning, TEXT("Creative: %s's island knobs %s (%d options) have no option for %d of its saved settings, which the build's SetPropertyOverrides drops: %s"),
            *Volume->GetName(), *Knobs->GetName(), KnobKeys.Num(), DroppedCount, *Dropped);
    }
#endif
}

void UFortCreativeVolumeLinkComponent::PostFinishSpawning_ImplementationHK(void* LevelSaveSpawnable)
{
    reinterpret_cast<UFortCreativeVolumeLinkComponent*>(static_cast<uint8_t*>(LevelSaveSpawnable) - LevelSaveSpawnableOffset)->PostFinishSpawning_Implementation();
}

void UFortCreativeVolumeLinkComponent::HookPostFinishSpawning()
{
#if WITH_SERVER_CODE
    int32_t Offset = 0;
    void** const VTable = StaticClass() && Member_LinkedVolumeProperties.IsAvailable() && HasLinkedVolume() && UFortRuntimeOptions::HasMatchmakingKnobs() && UFortMutatorListComponent::StaticClass()
        && UFortMutatorListComponent::FindStaticFunction_SetPropertyOverrides() ? UFortActorOptionsComponent::FindLevelSaveSpawnableVTable(StaticClass(), Offset) : nullptr;
    if (!VTable || !Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[2])))
    {
        return;
    }
    LevelSaveSpawnableOffset = Offset;
    Hooks::SwapVTable(L"UFortCreativeVolumeLinkComponent::PostFinishSpawning_Implementation", VTable, 2, reinterpret_cast<void*>(&PostFinishSpawning_ImplementationHK));
    UE_LOG(LogFortVolume, Log, TEXT("Finder: UFortCreativeVolumeLinkComponent::PostFinishSpawning_Implementation is stripped (ILevelSaveSpawnable +0x%X): restored, so a loaded island has its saved settings"), Offset);
#endif
}
