#include "pch.h"
#include "FortGameState.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemInterface.h"
#include "AI/FortAIEncounterInfo.h"
#include "Building/BuildingActor.h"
#include "Building/BuildingSMActor.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "DeployableBases/FortDeployableBaseLibrary.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/PlayerState.h"
#include "Heroes/FortHeroType.h"
#include "Hooks.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortLootPackage.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetMathLibrary.h"
#include "Log.h"
#include "Missions/FortMission.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Pawns/FortPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "Templates/Tuple.h"
#include "TimerManager.h"
#include "UI/FrontEnd/FortMissionGenerator.h"
#include "UObject/StructOnScope.h"
#include "UObject/WeakObjectPtr.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

static void ScheduleRemoveGameplayVote(AFortGameStateZone* GameStateZone, EFortVoteType VoteType);

void AFortGameState::SpawnMissionManager(const FFortMissionManagerRecord& MissionManagerRecord)
{
    if (Natives::AFortGameState_SpawnMissionManager || Finder::ResolveMissionManagerLive(MissionManagerOffset()))
    {
        Natives::AFortGameState_SpawnMissionManager(this, MissionManagerRecord);
    }
}

// The unreflected TMulticastDelegate at Offset, only while it looks like one: its invocation list (a TArray, a handful of
// bindings at most), then CompactionThreshold and the lock count, not held by a broadcast.
static TMulticastDelegate<>* NativeMulticastDelegateAt(AFortGameState* GameState, ptrdiff_t Offset)
{
    if (Offset <= 0)
    {
        return nullptr;
    }
    uint8_t* const Delegate = reinterpret_cast<uint8_t*>(GameState) + Offset;
    const int32_t ArrayNum = *reinterpret_cast<const int32_t*>(Delegate + 8);
    const int32_t ArrayMax = *reinterpret_cast<const int32_t*>(Delegate + 12);
    const int32_t LockCount = *reinterpret_cast<const int32_t*>(Delegate + 20);
    if (ArrayNum < 0 || ArrayNum > 16 || ArrayMax < ArrayNum || ArrayMax > 64 || LockCount != 0)
    {
        return nullptr;
    }
    return reinterpret_cast<TMulticastDelegate<>*>(Delegate);
}

TMulticastDelegate<>* AFortGameState::GetOnMissionManagerCreatedEvent()
{
    if (Natives::AFortGameState_OnMissionManagerCreatedEvent < 0)
    {
        // SpawnMissionManager's last broadcast (7.10 0xEEF970: it spawns the manager deferred, has it load its record's
        // missions, finishes spawning it, then lea rcx, [rbx+678h]; call, the delegate's Broadcast). It is taken only as
        // AFortGameState's own member, after MissionManager and inside the class (7.10: +0x678 of 0x690, the last one).
        const ptrdiff_t MissionManager = MissionManagerOffset();
        const uintptr_t Spawn = Natives::AFortGameState_SpawnMissionManager || Finder::ResolveMissionManagerLive(MissionManager) ? reinterpret_cast<uintptr_t>(Natives::AFortGameState_SpawnMissionManager) : 0;
        const ptrdiff_t Offset = Spawn ? Finder::LastBroadcastDelegateOffset(Spawn) : -1;
        UClass* Class = StaticClass();
        const ptrdiff_t Size = Class ? Class->GetPropertiesSize() : 0;
        const bool bValid = MissionManager > 0 && Offset > MissionManager && Offset + 0x18 <= Size;
        Natives::AFortGameState_OnMissionManagerCreatedEvent = bValid ? Offset : 0;
        if (bValid)
        {
            UE_LOG(LogFort, Log, TEXT("Finder: AFortGameState::OnMissionManagerCreatedEvent +0x%llX (broadcast by SpawnMissionManager)"), Offset);
        }
        else
        {
            UE_LOG(LogFort, Log, TEXT("Finder: AFortGameState::OnMissionManagerCreatedEvent not found (SpawnMissionManager %s, last broadcast offset %lld), unused on this build"), Spawn ? L"found" : L"missing", Offset);
        }
    }
    return NativeMulticastDelegateAt(this, Natives::AFortGameState_OnMissionManagerCreatedEvent);
}

bool AFortGameState::ResolveOnAllAdditionalPlaylistLevelsVisibleDelegate()
{
    if (Natives::AFortGameState_OnAllAdditionalPlaylistLevelsVisibleDelegate < 0 && Natives::AFortGameState_AdditonalPlaylistLevelsOffset >= 0)
    {
        // OnFinishedShowingAdditionalPlaylistLevel's body (12.50 exec 0x28C7870 jumps to 0x1E69F90): once every
        // AdditonalPlaylistLevels entry's level is visible, lea rcx, [rsi+608h]; call, the delegate's Broadcast. Taken only
        // as AFortGameState's own member, after AdditonalPlaylistLevels and inside the class (12.50: +0x608, the array +0x348).
        UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortGameState:OnFinishedShowingAdditionalPlaylistLevel");
        const uintptr_t Body = Function ? Finder::ParameterlessExecTarget(reinterpret_cast<uintptr_t>(Function->GetNativeFunc())) : 0;
        const ptrdiff_t Offset = Body ? Finder::LastBroadcastDelegateOffset(Body) : -1;
        UClass* const Class = StaticClass();
        const ptrdiff_t Size = Class ? Class->GetPropertiesSize() : 0;
        const ptrdiff_t Levels = Natives::AFortGameState_AdditonalPlaylistLevelsOffset;
        const bool bValid = Levels > 0 && Offset > Levels && Offset + 0x18 <= Size;
        Natives::AFortGameState_OnAllAdditionalPlaylistLevelsVisibleDelegate = bValid ? Offset : 0;
        UE_LOG(LogFort, Log, TEXT("Finder: AFortGameState::OnAllAdditionalPlaylistLevelsVisibleDelegate %s (offset %lld, AdditonalPlaylistLevels %lld)"),
            bValid ? TEXT("found") : TEXT("not found, unused on this build"), Offset, Levels);
    }
    return Natives::AFortGameState_OnAllAdditionalPlaylistLevelsVisibleDelegate > 0;
}

TMulticastDelegate<>* AFortGameState::GetOnAllAdditionalPlaylistLevelsVisibleDelegate()
{
    return ResolveOnAllAdditionalPlaylistLevelsVisibleDelegate() ? NativeMulticastDelegateAt(this, Natives::AFortGameState_OnAllAdditionalPlaylistLevelsVisibleDelegate) : nullptr;
}

bool AFortGameState::Client_RefreshEventCalendar()
{
    UFunction* Function = FindStaticFunction_Client_RefreshEventCalendar();
    if (!Function)
    {
        return false;
    }
    Reflection::FParams Params(Function);
    Params.Call(this);
    return true;
}

const TMap<FString, FString>* AFortGameState::GetMatchOptions() const
{
    const ptrdiff_t Offset = Natives::AFortGameState_MatchOptions;
    return Offset > 0 ? reinterpret_cast<const TMap<FString, FString>*>(reinterpret_cast<const uint8_t*>(this) + Offset) : nullptr;
}

// 10.40 CL-9380822 0x15AF470: every AdditonalPlaylistLevels entry with a level streaming object (+0x0) has its loaded
// flag (+0x10) set. The entries are 24 bytes (11.00's AreAllAdditionalPlaylistLevelsVisible steps the same array by 24).
bool AFortGameState::AreAllAdditionalPlaylistLevelsLoaded() const
{
    const ptrdiff_t Offset = Natives::AFortGameState_AdditonalPlaylistLevelsOffset;
    if (Offset <= 0)
    {
        return true;
    }
    const FScriptArray& Levels = *reinterpret_cast<const FScriptArray*>(reinterpret_cast<const uint8_t*>(this) + Offset);
    const uint8_t* Entry = static_cast<const uint8_t*>(Levels.GetData());
    for (int32_t Index = 0; Entry && Index < Levels.Num(); ++Index, Entry += 24)
    {
        if (*reinterpret_cast<UObject* const*>(Entry) && !Entry[16])
        {
            return false;
        }
    }
    return true;
}

bool AFortGameState::AreAllAdditionalPlaylistLevelsVisible() const
{
    // 12.00 (CL-11556442) inlined it into its only caller (0x1C81D00); the finder then hands over
    // ULevelStreaming::IsLevelVisible (0x3ED2880) and the same 24-byte array instead.
    if (Natives::ULevelStreaming_IsLevelVisible && Natives::AFortGameState_AdditonalPlaylistLevelsOffset > 0)
    {
        const FScriptArray& Levels = *reinterpret_cast<const FScriptArray*>(reinterpret_cast<const uint8_t*>(this) + Natives::AFortGameState_AdditonalPlaylistLevelsOffset);
        const uint8_t* Entry = static_cast<const uint8_t*>(Levels.GetData());
        for (int32_t Index = 0; Entry && Index < Levels.Num(); ++Index, Entry += 24)
        {
            const UObject* LevelStreaming = *reinterpret_cast<UObject* const*>(Entry);
            if (LevelStreaming && !Natives::ULevelStreaming_IsLevelVisible(LevelStreaming))
            {
                return false;
            }
        }
        return true;
    }
    return !Natives::AFortGameState_AreAllAdditionalPlaylistLevelsVisible || Natives::AFortGameState_AreAllAdditionalPlaylistLevelsVisible(this);
}

UFortMissionGenerator* AFortGameStateZone::GetMissionGenerator() const
{
    const TAssetSubclassOf<UFortMissionGenerator>& GeneratorClass = MissionGeneratorClass;
    UClass* LoadedClass = GeneratorClass.LoadSynchronous();
    if (!LoadedClass || !LoadedClass->IsChildOf(UFortMissionGenerator::StaticClass()))
    {
        return nullptr;
    }
    return static_cast<UFortMissionGenerator*>(LoadedClass->GetDefaultObject());
}

// Set by AFortGameStateZone::SetDifficultyIncreaseRewardTier (3.0 0xB7E650, intact), which Mission_BluGloPylon calls on
// each deposit and which refuses a tier above the zone's difficulty row's NumDifficultyIncreases. 3.0's own reader
// left is the mission status analytics (0xCA1140); its EndPrimaryMission sender is stripped (the FName is only made,
// 0xFFF10), so Core's sends it.
bool AFortGameStateZone::IsRespawningAllowed(AFortPlayerState* PlayerState) const
{
    // Never asked with no player: the build's own rule says no to that (14.30 0x2085D70), but a mutator's may read the player
    // unchecked (14.30's AFortAthenaMutator_Argon, 0x1320790).
    UFunction* Function = PlayerState ? FindStaticFunction_IsRespawningAllowed() : nullptr;
    if (!Function)
    {
        return false;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"PlayerState", PlayerState);
    Params.Call(const_cast<AFortGameStateZone*>(this));
    const bool* Result = Params.Get<bool>(L"ReturnValue");
    return Result && *Result;
}

int32_t AFortGameStateZone::GetDifficultyIncreaseRewardTier() const
{
    return Member_DifficultyIncreaseRewardTier.IsAvailable() ? DifficultyIncreaseRewardTier : 0;
}

bool AFortGameStateZone::GetPlayerStructures(int32_t& OutTotal, int32_t& OutMax) const
{
    if (!Member_TotalPlayerStructures.IsAvailable() || !Member_MaxPlayerStructures.IsAvailable())
    {
        return false;
    }
    OutTotal = TotalPlayerStructures;
    OutMax = MaxPlayerStructures;
    return true;
}

bool AFortGameStateZone::SetMaxPlayerStructures(int32_t NewMax)
{
    if (!Member_MaxPlayerStructures.IsAvailable())
    {
        return false;
    }
    MaxPlayerStructures = NewMax;
    return true;
}

void AFortGameStateZone::SetGameplayState(EFortGameplayState NewGameplayState)
{
    if (Natives::AFortGameStateZone_SetGameplayStateIndex >= 0)
    {
        CallVirtual<void>(this, Natives::AFortGameStateZone_SetGameplayStateIndex, static_cast<uint8_t>(NewGameplayState));
    }
}

// Takes the game state's gameplay modifiers' persistent effects off the player's ability system before they are given again.
// It is the player state's and outlives the pawn, and the build's own function applies every effect anew on each call
// (15.10 0x1CEB4B0: ApplyGameplayEffectSpecToTarget, no look at the active ones), so a zone's modifier counted once more
// after each respawn, and a Battle Royale bot of Core's had the playlist's from its warmup pawn and from the one off the
// bus. Only those the global environment ability actor gave; the ability sets skip what is there already.
static void RemovePersistentGameplayEffects(AFortGameStateZone* GameStateZone, UAbilitySystemComponent* AbilitySystem)
{
    if (!UAbilitySystemComponent::FindStaticFunction_RemoveActiveGameplayEffectBySourceEffect() || !AFortGameStateZone::HasActiveGameplayModifiers()
        || !UFortGameplayModifierItemDefinition::HasPersistentGameplayEffects())
    {
        return;
    }
    AActor* const EnvironmentActor = reinterpret_cast<AActor*>(static_cast<AFortGlobalEnvironmentAbilityActor*>(GameStateZone->GlobalEnvironmentAbilityActor));
    UAbilitySystemComponent* const Source = EnvironmentActor ? UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(EnvironmentActor) : nullptr;
    if (!Source)
    {
        return;
    }
    const FActiveGameplayModifierArray& Active = GameStateZone->ActiveGameplayModifiers;
    const TStructArray<FActiveGameplayModifier>& Items = Active.Items;
    for (int32_t Index = 0; Index < Items.Num(); ++Index)
    {
        const UFortGameplayModifierItemDefinition* const Modifier = Items[Index].ModifierDef;
        if (!Modifier)
        {
            continue;
        }
        const TStructArray<FFortGameplayEffectDeliveryInfo>& Deliveries = Modifier->PersistentGameplayEffects;
        for (int32_t DeliveryIndex = 0; DeliveryIndex < Deliveries.Num(); ++DeliveryIndex)
        {
            const TStructArray<FGameplayEffectApplicationInfo>& Effects = Deliveries[DeliveryIndex].GameplayEffects;
            for (int32_t EffectIndex = 0; EffectIndex < Effects.Num(); ++EffectIndex)
            {
                // One that is active is loaded.
                const TAssetSubclassOf<UGameplayEffect>& EffectClass = Effects[EffectIndex].GameplayEffect;
                if (UClass* const Effect = EffectClass.Get())
                {
                    AbilitySystem->RemoveActiveGameplayEffectBySourceEffect(Effect, Source);
                }
            }
        }
    }
}

bool AFortGameStateZone::OnAbilitySystemInterfaceReadyForPersistentGameplayEffects(IAbilitySystemInterface* AbilitySystemInterface)
{
    if (!AbilitySystemInterface || !Finder::ResolvePersistentGameplayEffectsLive())
    {
        return false;
    }
    if (UAbilitySystemComponent* const AbilitySystem = AbilitySystemInterface->GetAbilitySystemComponent())
    {
        RemovePersistentGameplayEffects(this, AbilitySystem);
    }
    Natives::AFortGameStateZone_OnAbilitySystemInterfaceReadyForPersistentGameplayEffects(this, AbilitySystemInterface);
    return true;
}

FActiveGameplayModifierHandle AFortGameStateZone::RegisterGameplayModifier(const UFortGameplayModifierItemDefinition* InModifierToRegister, int32_t Expiration)
{
    Reflection::FParams Params(FindStaticFunction_RegisterGameplayModifier());
    if (!Params.Set(L"InModifierToRegister", const_cast<UFortGameplayModifierItemDefinition*>(InModifierToRegister)) || !Params.Set(L"Expiration", Expiration) || !Params.Call(this))
    {
        return {};
    }
    return Params.Take<FActiveGameplayModifierHandle>(L"ReturnValue");
}

void AFortGameStateZone::UnregisterGameplayModifier(const FActiveGameplayModifierHandle& InHandleToUnregister)
{
    Reflection::FParams Params(FindStaticFunction_UnregisterGameplayModifier());
    if (Params.Set(L"InHandleToUnregister", InHandleToUnregister))
    {
        Params.Call(this);
    }
}

// Gives the modifiers with these handles to the actors whose ability systems were ready before they were registered.
// How many actors were asked.
static int32_t ApplyGameplayModifiersToReadyActors(AFortGameStateZone* GameStateZone, const TArray<FActiveGameplayModifierHandle>& Handles)
{
#if WITH_SERVER_CODE
    // As AFortGameStateAthena::UpdatePlaylistDependentData does after it registers a playlist's (11.10 0x135DD00): only the
    // new handles, from the global environment ability actor, to the player pawns there are. A wave's modifiers are for
    // enemies, buildings and the environment actor itself too (GM_HarvestingDisable); each modifier's delivery requirements
    // choose. An actor whose ability system isn't there yet gets them when it is ready.
    static UClass* const AbilitySystemInterfaceClass = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilitySystemInterface");
    UObject* const EnvironmentActor = reinterpret_cast<UObject*>(static_cast<AFortGlobalEnvironmentAbilityActor*>(GameStateZone->GlobalEnvironmentAbilityActor));
    if (Handles.Num() == 0 || !EnvironmentActor || !AbilitySystemInterfaceClass
        || !Finder::ResolveApplyGameplayModifierLive(AFortGameStateZone::ActiveGameplayModifiersOffset() + FActiveGameplayModifierArray::ShutdownOffset()))
    {
        return 0;
    }
    IAbilitySystemInterface* const Source = static_cast<IAbilitySystemInterface*>(Natives::UObject_GetInterfaceAddress(EnvironmentActor, AbilitySystemInterfaceClass));
    if (!Source)
    {
        return 0;
    }

    TArray<UObject*> Targets;
    Targets.Add(EnvironmentActor);
    UWorld* const World = GameStateZone->GetWorld();
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(World, AFortPawn::StaticClass()))
    {
        if (static_cast<UAbilitySystemComponent*>(reinterpret_cast<AFortPawn*>(Actor)->AbilitySystemComponent))
        {
            Targets.Add(reinterpret_cast<UObject*>(Actor));
        }
    }
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(World, ABuildingActor::StaticClass()))
    {
        if (static_cast<UAbilitySystemComponent*>(reinterpret_cast<ABuildingActor*>(Actor)->AbilitySystemComponent))
        {
            Targets.Add(reinterpret_cast<UObject*>(Actor));
        }
    }

    FActiveGameplayModifierArray& Active = GameStateZone->ActiveGameplayModifiers;
    TStructArray<FActiveGameplayModifier>& Items = Active.Items;
    const bool bSupportShutdown = Active.bSupportRuntimeModifierShutdown;
    for (UObject* const Target : Targets)
    {
        IAbilitySystemInterface* const TargetInterface = static_cast<IAbilitySystemInterface*>(Natives::UObject_GetInterfaceAddress(Target, AbilitySystemInterfaceClass));
        for (int32_t Index = 0; TargetInterface && Index < Items.Num(); ++Index)
        {
            const FActiveGameplayModifierHandle ItemHandle = Items[Index].ModifierHandle;
            if (Handles.Contains(ItemHandle))
            {
                Natives::FActiveGameplayModifier_ApplyModifierToAbilitySystemInterface(&Items[Index], Source, TargetInterface, bSupportShutdown);
            }
        }
    }
    return Targets.Num();
#else
    return 0;
#endif
}

bool AFortGameStateZone::ApplyModifierToActor(UFortGameplayModifierItemDefinition* Modifier, UObject* Source, UObject* Target)
{
#if WITH_SERVER_CODE
    static UClass* const AbilitySystemInterfaceClass = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilitySystemInterface");
    UScriptStruct* const ModifierStruct = FActiveGameplayModifier::StaticStruct();
    if (!Modifier || !Source || !Target || !AbilitySystemInterfaceClass || !ModifierStruct || !FActiveGameplayModifier::IsAvailable() || !FActiveGameplayModifierArray::IsAvailable()
        || !Member_ActiveGameplayModifiers.IsAvailable() || !Finder::ResolveApplyGameplayModifierLive(Member_ActiveGameplayModifiers.GetOffsetChecked() + FActiveGameplayModifierArray::ShutdownOffset()))
    {
        return false;
    }
    IAbilitySystemInterface* const SourceInterface = static_cast<IAbilitySystemInterface*>(Natives::UObject_GetInterfaceAddress(Source, AbilitySystemInterfaceClass));
    IAbilitySystemInterface* const TargetInterface = static_cast<IAbilitySystemInterface*>(Natives::UObject_GetInterfaceAddress(Target, AbilitySystemInterfaceClass));
    if (!SourceInterface || !TargetInterface)
    {
        return false;
    }
    // Without bSupportRuntimeModifierShutdown the function only reads the entry's ModifierDef (11.20 0x17D3760).
    TArray<uint8_t> Storage;
    Storage.AddZeroed(ModifierStruct->GetStructureSize());
    FActiveGameplayModifier* const Entry = reinterpret_cast<FActiveGameplayModifier*>(Storage.GetData());
    Entry->ModifierDef = Modifier;
    Natives::FActiveGameplayModifier_ApplyModifierToAbilitySystemInterface(Entry, SourceInterface, TargetInterface, false);
    return true;
#else
    return false;
#endif
}

void AFortGameStateZone::SetWorldLootLevel(const int32_t NewLootLevel)
{
#if WITH_SERVER_CODE
    if (Role == ROLE_Authority && WorldLevel != NewLootLevel)
    {
        UE_LOG(LogFort, Log, TEXT("AFortGameStateZone::SetWorldLootLevel: %d to %d"), static_cast<int32_t>(WorldLevel), NewLootLevel);
        WorldLevel = NewLootLevel;
        ForceNetUpdate();
    }
#endif
}

DEFINE_FUNCTION(AFortGameStateZone::execSetWorldLootLevel)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_NewLootLevel);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortGameStateZone*>(Context)->SetWorldLootLevel(Z_Param_NewLootLevel);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortGameStateZone::execServerBeginGameplayVote)
{
    P_GET_PROPERTY(UByteProperty, Z_Param_VoteType);
    FStructOnScope Z_Param_PlayerNetId(FUniqueNetIdRepl::StaticStruct());
    P_STACK.StepCompiledIn<UStructProperty>(Z_Param_PlayerNetId.GetStructMemory());
    FStructOnScope Z_Param_VoteConfig(FFortVoteConfig::StaticStruct());
    P_STACK.StepCompiledIn<UStructProperty>(Z_Param_VoteConfig.GetStructMemory());
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortGameStateZone*>(Context)->ServerBeginGameplayVote(EFortVoteType{ Z_Param_VoteType }, *reinterpret_cast<const FUniqueNetIdRepl*>(Z_Param_PlayerNetId.GetStructMemory()),
        *reinterpret_cast<const FFortVoteConfig*>(Z_Param_VoteConfig.GetStructMemory()));
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortGameStateZone::execServerSubmitGameplayVote)
{
    P_GET_PROPERTY(UByteProperty, Z_Param_VoteType);
    P_GET_PROPERTY(UIntProperty, Z_Param_VoteDecision);
    FStructOnScope Z_Param_PlayerNetId(FUniqueNetIdRepl::StaticStruct());
    P_STACK.StepCompiledIn<UStructProperty>(Z_Param_PlayerNetId.GetStructMemory());
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortGameStateZone*>(Context)->ServerSubmitGameplayVote(EFortVoteType{ Z_Param_VoteType }, Z_Param_VoteDecision, *reinterpret_cast<const FUniqueNetIdRepl*>(Z_Param_PlayerNetId.GetStructMemory()));
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortGameStateZone::execServerEndGameplayVote)
{
    P_GET_PROPERTY(UByteProperty, Z_Param_VoteType);
    FStructOnScope Z_Param_PlayerNetId(FUniqueNetIdRepl::StaticStruct());
    P_STACK.StepCompiledIn<UStructProperty>(Z_Param_PlayerNetId.GetStructMemory());
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortGameStateZone*>(Context)->ServerEndGameplayVote(EFortVoteType{ Z_Param_VoteType }, *reinterpret_cast<const FUniqueNetIdRepl*>(Z_Param_PlayerNetId.GetStructMemory()));
    P_NATIVE_END;
}

// Whether the function's exec calls the shared empty function. Not Finder::ExecRunsStub, which only looks at the last call:
// these execs destroy their FUniqueNetIdRepl after it. 16.00's (CL-15685441 0x4D6ABBC, 0x4D6AD64, 0x4D6B138) have the empty
// function inlined, so no call is left.
static bool IsVoteFunctionStripped(UFunction* Function)
{
    if (Finder::ExecHasNoBody(Function))
    {
        return true;
    }
    const uintptr_t Exec = Function ? reinterpret_cast<uintptr_t>(Function->GetNativeFunc()) : 0;
    const uintptr_t ExecEnd = Exec ? Finder::FunctionEnd(Exec) : 0;
    if (!ExecEnd)
    {
        return false;
    }
    for (const auto& [Site, Target] : Finder::DirectCalls(Exec, ExecEnd))
    {
        if (Finder::IsStubFunction(Target))
        {
            return true;
        }
    }
    return false;
}

void AFortGameStateZone::HookNatives()
{
#if WITH_SERVER_CODE
    UFunction* const Function = FindStaticFunction_SetWorldLootLevel();
    if (Function && (Natives::FFrame_Step || Finder::ResolveScriptFrame()) && Finder::ExecRunsStub(Function))
    {
        Function->SetNativeFunc(&execSetWorldLootLevel);
        UE_LOG(LogFort, Log, TEXT("Hook AFortGameStateZone::SetWorldLootLevel: native"));
    }

    // Hit the Road votes on a reward after Bridge Out, Minor Delay and Pit Stop: MaydayMission_Parent's EndMission calls the
    // vote, and only the vote's end (VoteComplete, EndMission again) sends StartVehicle, gives the reward and takes back the
    // players' and the truck's invulnerability. Mission_Mayday_VotingComp calls ServerBeginGameplayVote on the game state,
    // whose exec (13.30 0x2EAA170) calls the shared empty function: no vote began, and the truck stood there. The player
    // controllers' RPCs don't come through here (AFortPlayerControllerZone::HookGameplayVoteVTables).
    if (!FVoteData::HasVoteConfig() || !FUniqueNetIdRepl::StaticStruct() || !AreGameplayVotesStripped() || !(Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        return;
    }
    const auto RestoreVoteFunction = [](UFunction* VoteFunction, int32_t NumParms, FNativeFuncPtr Native, const wchar_t* Name)
    {
        if (!VoteFunction || VoteFunction->NumParms != NumParms || !IsVoteFunctionStripped(VoteFunction))
        {
            UE_LOG(LogFort, Warning, TEXT("AFortGameStateZone::%s: not restored for the missions' own votes (missing, not stripped, or other parameters)"), Name);
            return;
        }
        VoteFunction->SetNativeFunc(Native);
        UE_LOG(LogFort, Log, TEXT("Hook AFortGameStateZone::%s: native"), Name);
    };
    RestoreVoteFunction(FindStaticFunction_ServerBeginGameplayVote(), 3, &execServerBeginGameplayVote, L"ServerBeginGameplayVote");
    RestoreVoteFunction(FindStaticFunction_ServerEndGameplayVote(), 2, &execServerEndGameplayVote, L"ServerEndGameplayVote");
    RestoreVoteFunction(FindStaticFunction_ServerSubmitGameplayVote(), 3, &execServerSubmitGameplayVote, L"ServerSubmitGameplayVote");
#endif
}

// Best guess: no build has a body, 21.40 neither (0x149E73760, whose name and parameters these are). AFortMission::ApplyTieredModifierSet (7.40 0x1200720, 11.10 0x18D8D30) and
// UFortDeployableBaseLibrary's (5.0 0xDB01A0, 7.40 0x1006340, 11.10 0x1C5B7F0) end in a call of the shared empty function
// with these parameters.
// - The loot groups (MTG.*, HMTG.*) are in MutatorTierData and MutatorPackages, two of the game data's own loot tables.
// - Nothing native reads a modifier's Expiration, so the modifiers whose waves are over end here, at the next wave's call.
// - bDeferTemporaryModifiers is true on the waves with a Mini-Boss (TieredWaveSets), except in Frostnite's Cold Chaos and Big
//   Fort, whose ApplyWaveModifiers passes false. So it is taken as: those waves have no modifiers that last a number of
//   waves. Epic kept them in DeferredGameplayModifiers for a later wave, but no shipped mission has such modifiers past such
//   a wave (it is the last one of a Horde tier), so here they end.
void AFortGameStateZone::ApplyWaveBasedModifiers(const TStructArray<FTieredModifierSetData>& ModifierSetData, int32_t Tier, int32_t WaveNum, bool bDeferTemporaryModifiers,
    FFortBuildingRandomList* ModifiersRRV, TArray<FActiveGameplayModifierHandle>& OutAppliedModifiers)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return;
    }

    const auto AddName = [](FString& Names, UFortGameplayModifierItemDefinition* Modifier)
    {
        if (!Names.IsEmpty())
        {
            Names += L", ";
        }
        Names += GetNameSafe(Modifier);
    };

    TArray<FActiveGameplayModifierHandle> Ended;
    FString EndedNames;
    TStructArray<FActiveGameplayModifier>& Items = static_cast<FActiveGameplayModifierArray&>(ActiveGameplayModifiers).Items;
    for (int32_t Index = 0; Index < Items.Num(); ++Index)
    {
        const int32_t Expiration = Items[Index].Expiration;
        if (Expiration > 0 && (bDeferTemporaryModifiers || Expiration <= WaveNum))
        {
            Ended.Add(Items[Index].ModifierHandle);
            AddName(EndedNames, Items[Index].ModifierDef);
        }
    }
    for (const FActiveGameplayModifierHandle& Handle : Ended)
    {
        UnregisterGameplayModifier(Handle);
    }

    // The mission's or the deployable base manager's random variable (InitializeModifiersRRV, OnPreHordeTierStart: 2000
    // numbers from a seed, the tier's own on some Horde layouts). Random numbers until one is set.
    FFortBuildingRandomList* const RandomList = ModifiersRRV && ModifiersRRV->Values && ModifiersRRV->Num > 0 && ModifiersRRV->Num <= ModifiersRRV->ArrayNum && ModifiersRRV->Index >= 0 ? ModifiersRRV : nullptr;
    const int32_t ZoneLevel = WorldLevel;
    const FGameplayTagContainer ContextTags;
    TArray<FActiveGameplayModifierHandle> Applied;
    TArray<UFortGameplayModifierItemDefinition*> ModifiersApplied;
    FString AppliedNames;
    for (int32_t Index = 0; Index < ModifierSetData.Num(); ++Index)
    {
        const FTieredModifierSetData& Row = ModifierSetData[Index];
        const int32_t Duration = Row.ModifierDuration;
        if (Row.WaveNumber != WaveNum || (bDeferTemporaryModifiers && Duration > 0))
        {
            continue;
        }

        const FName TierGroup = Row.ModifierLootTierGroup;
        TArray<FFortLootTierRow> TierRows;
        float TotalWeight = 0.0f;
        FName LootTierKey;
        int32_t LootTier = -1;
        TStructArray<FFortItemEntry> LootDrops{};
        UFortLootTier::GetLootTierRows(TierRows, TotalWeight, TierGroup, ZoneLevel, -1, ContextTags, ELootQuotaLevel::GetUnlimited());
        if (UFortLootTier::PickLootTierFromRows(LootTierKey, LootTier, TotalWeight, TierRows, RandomList))
        {
            UFortLootPackage::PickLootDrops(LootDrops, ZoneLevel, LootTierKey, nullptr, ContextTags, false, false, nullptr, RandomList);
        }
        if (LootDrops.Num() == 0)
        {
            UE_LOG(LogFort, Warning, TEXT("ApplyWaveBasedModifiers: wave %d: nothing rolled from %s (%d tier row(s))"), WaveNum, *TierGroup.ToString(), TierRows.Num());
        }
        for (int32_t Drop = 0; Drop < LootDrops.Num(); ++Drop)
        {
            UFortGameplayModifierItemDefinition* const Modifier = Cast<UFortGameplayModifierItemDefinition>(static_cast<UFortItemDefinition*>(LootDrops[Drop].ItemDefinition));
            const FActiveGameplayModifierHandle Handle = Modifier ? RegisterGameplayModifier(Modifier, Duration > 0 ? WaveNum + Duration : 0) : FActiveGameplayModifierHandle{};
            if (Handle.Handle == -1)
            {
                continue;
            }
            Applied.Add(Handle);
            OutAppliedModifiers.Add(Handle);
            ModifiersApplied.Add(Modifier);
            AddName(AppliedNames, Modifier);
        }
        LootDrops.Empty();
    }

    const int32_t Targets = ApplyGameplayModifiersToReadyActors(this, Applied);
    if (ModifiersApplied.Num() > 0)
    {
        // Each player's announcement of the new modifiers.
        Reflection::FParams Params(FindStaticFunction_OnWaveBasedModifiersAppliedMulticast());
        if (Params.Set(L"ModifiersApplied", ModifiersApplied))
        {
            Params.Call(this);
        }
    }
    if (Ended.Num() > 0 || Applied.Num() > 0)
    {
        UE_LOG(LogFort, Log, TEXT("ApplyWaveBasedModifiers: tier %d wave %d%s: started [%s], given to %d ready actor(s), ended [%s], %d active"), Tier, WaveNum, bDeferTemporaryModifiers ? L" (temporary ones deferred)" : L"",
            *AppliedNames, Targets, *EndedNames, Items.Num());
    }
#endif
}

static void ApplyWaveBasedModifiersCall(AFortGameStateZone* This, const TStructArray<FTieredModifierSetData>* ModifierSetData, int32_t Tier, int32_t WaveNum, bool bDeferTemporaryModifiers,
    FFortBuildingRandomList* ModifiersRRV, TArray<FActiveGameplayModifierHandle>* OutAppliedModifiers)
{
    if (This && ModifierSetData && OutAppliedModifiers)
    {
        This->ApplyWaveBasedModifiers(*ModifierSetData, Tier, WaveNum, bDeferTemporaryModifiers, ModifiersRRV, *OutAppliedModifiers);
    }
}

void AFortGameStateZone::HookApplyWaveBasedModifiers()
{
#if WITH_SERVER_CODE
    // 3.0 to 4.5 have the library's without bDeferTemporaryModifiers, for a Horde that wasn't out yet.
    for (const auto& [Function, Native, Name] : { MakeTuple(AFortMission::FindStaticFunction_ApplyTieredModifierSet(), &AFortMission::execApplyTieredModifierSet, L"AFortMission::ApplyTieredModifierSet"),
             MakeTuple(UFortDeployableBaseLibrary::FindStaticFunction_ApplyTieredModifierSet(), &UFortDeployableBaseLibrary::execApplyTieredModifierSet, L"UFortDeployableBaseLibrary::ApplyTieredModifierSet") })
    {
        if (!Function || !Function->FindPropertyByName(FName(L"bDeferTemporaryModifiers", FNAME_Find)))
        {
            continue;
        }
        uint8_t* const Call = Finder::SharedEmptyCallInImplementation(Function);
        // 16.00 (CL-15685441) inlines both into their execs, whose calls are gone: the UFunctions get Core's natives.
        const bool bInlined = !Call && Finder::HasColdPieces() && (Natives::FFrame_Step || Finder::ResolveScriptFrame());
        if ((!Call && !bInlined) || !FTieredModifierSetData::IsAvailable() || !FActiveGameplayModifier::IsAvailable() || !FActiveGameplayModifierArray::IsAvailable() || !Member_ActiveGameplayModifiers.IsAvailable()
            || !Member_GlobalEnvironmentAbilityActor.IsAvailable() || !FindStaticFunction_RegisterGameplayModifier() || !FindStaticFunction_UnregisterGameplayModifier())
        {
            UE_LOG(LogFort, Error, TEXT("Finder: AFortGameStateZone::ApplyWaveBasedModifiers: %s's stripped call %s, its waves have no modifiers"), Name, Call || bInlined ? L"found, but a member is missing" : L"not found");
            continue;
        }
        if (bInlined)
        {
            Function->SetNativeFunc(Native);
            UE_LOG(LogFort, Log, TEXT("Hook %s: native (random lists: missions +0x%llX, deployable bases +0x%llX)"), Name, static_cast<uint64_t>(Finder::MissionModifiersRRVOffset()),
                static_cast<uint64_t>(Finder::DeployableBaseManagerModifiersRRVOffset()));
            continue;
        }
        Hooks::RedirectCall(Name, Call, reinterpret_cast<void*>(&ApplyWaveBasedModifiersCall));
    }
#endif
}

// Mission Control (5.10's patch notes: the new mission activation and voting replaces the Difficulty Pylon on Retrieve
// the Data and Ride the Lightning; with more than one player, a difficulty increase, and starting before the mission
// ready timer runs out, take a majority vote). The mission (Mission_DeadDrop, with UseNewReadyUp from
// UFortRuntimeOptions::bEnableMissionActivationVote, on by default: 0x12DF540 sets +0x3F4) runs GenericObjective_ReadyUp,
// which spawns BP_ReadyUp_Interact, the console. Interacting opens MissionActivationWidget on the player's client
// (OpenMissionControl, a multicast, which also binds the console's VoteCalled to the game state's
// BindDelegateOnGameplayVoteUpdated for both vote types, on the server too). The widget's UFortMissionActivationInfo
// RequestVote (5.10 0x2E3C120) sends ServerBeginGameplayVote (AutomaticPass when the player is alone), then
// ServerSubmitGameplayVote for a yes, then, alone or with AutomaticPass, ServerEndGameplayVote; the other players' widgets
// send their ServerSubmitGameplayVote. 6.02's RequestVote (0x2FCF9F0) sends ServerBeginGameplayVote with an
// FFortVoteConfig (two options, one vote each) and its ServerSubmitGameplayVote for a yes, and never ends the vote: the
// last voter's vote or VoteDuration does. The controller's _Implementations pass the player state's UniqueId to the game
// state's functions below. On the server the console hears Begin or Update (takes the BluGlo), End with result 1 (starts
// the mission: Global.ActivatePrimary; or raises the difficulty: Mission_BluGloPylon.IncreaseDifficulty, which sets the
// zone's DifficultyIncreaseRewardTier, and the next difficulty vote costs 2, then 3 BluGlo), and BeginLockout (returns
// the BluGlo). OnRep_GameplayVotes (5.10 0xE142E0, 6.02 0xE97120, intact) is what tells the delegates: it compares each
// vote's VoteStatus with its LastVoteStatus, and after a failed End with a lockout also sends BeginLockout.
static FVoteData* FindGameplayVote(AFortGameStateZone* GameStateZone, EFortVoteType VoteType)
{
    TStructArray<FVoteData>& Votes = GameStateZone->GameplayVotesArray;
    for (int32_t Index = 0; Index < Votes.Num(); ++Index)
    {
        if (static_cast<uint8_t>(Votes[Index].VoteType) == static_cast<uint8_t>(VoteType))
        {
            return &Votes[Index];
        }
    }
    return nullptr;
}

// The vote's result: the decision its arbitrator picks from the voters', -1 for none. The build's own (5.10
// 0xDFA840; 6.02 0xE7FA90, which takes the config's NumVoteOptions too; both called by OnRep_GameplayVotes) is: no
// voters, -1; AutomaticPass (5.10-5.21), 1; Majority, the one decision whose voters times NumVoteOptions outnumber
// the voters (with two options, more than half of them); Unanimous, the one decision every voter made.
static int32_t GetVoteResult(EFortVoteArbitratorType VoteArbitratorType, int32_t NumVoteOptions, const TStructArray<FVoter>& Voters)
{
    if (Voters.Num() == 0)
    {
        return -1;
    }
    if (VoteArbitratorType == EFortVoteArbitratorType::GetAutomaticPassIfAvailable())
    {
        return 1;
    }

    // The voters per decision (-1, not voted, is a decision too: it can be the majority, and then there's no result).
    TMap<int32_t, int32_t> VotesPerDecision;
    for (int32_t Index = 0; Index < Voters.Num(); ++Index)
    {
        ++VotesPerDecision.FindOrAdd(Voters[Index].VoteDecision);
    }
    if (VoteArbitratorType == EFortVoteArbitratorType::GetMajority())
    {
        int32_t NumMajorities = 0;
        int32_t Result = -1;
        for (const auto& Votes : VotesPerDecision)
        {
            if (static_cast<int64_t>(Votes.Value) * NumVoteOptions > Voters.Num())
            {
                ++NumMajorities;
                Result = Votes.Key;
            }
        }
        return NumMajorities == 1 ? Result : -1;
    }
    if (VoteArbitratorType == EFortVoteArbitratorType::GetUnanimous() && VotesPerDecision.Num() == 1)
    {
        return Voters[0].VoteDecision;
    }
    return -1;
}

// Runs OnRep_GameplayVotes on the server too, so the delegates bound on it (BindDelegateOnGameplayVoteUpdated: the
// mission's BP_ReadyUp_Interact takes or returns the BluGlo and acts on the result) hear each change.
static void GameplayVotesChanged(AFortGameStateZone* GameStateZone)
{
    if (UFunction* OnRep = AFortGameStateZone::FindStaticFunction_OnRep_GameplayVotes())
    {
        Reflection::FParams Params(OnRep);
        Params.Call(GameStateZone);
    }
    if (Natives::AActor_ForceNetUpdateIndex >= 0)
    {
        GameStateZone->ForceNetUpdate();
    }
}

// The new vote both Begins make, every player in the zone a voter who hasn't voted; null when a vote of that type is
// in progress or locked out.
static FVoteData* AddGameplayVote(AFortGameStateZone* GameStateZone, EFortVoteType VoteType, const FUniqueNetIdRepl& PlayerNetId)
{
    if (FindGameplayVote(GameStateZone, VoteType))
    {
        UE_LOG(LogFort, Log, TEXT("Mission Control: a vote for %s is already in progress or has recently failed"), *VoteType.ToString());
        return nullptr;
    }

    UScriptStruct* const NetIdStruct = FUniqueNetIdRepl::StaticStruct();
    FVoteData& NewVote = GameStateZone->GameplayVotesArray.AddDefaulted();
    NewVote.VoteType = VoteType;
    NetIdStruct->CopyScriptStruct(&NewVote.GetMember_VoteInstigatorNetId(), &PlayerNetId);
    NewVote.SetVoteStartTime(UKismetMathLibrary::UtcNow(), GameStateZone->GetServerWorldTimeSeconds());
    NewVote.VoteStatus = EFortVoteStatus::GetBegin();
    NewVote.ResetLastVoteStatus();

    // Every player in the zone votes, none of them yet.
    for (APlayerState* Player : GameStateZone->PlayerArray)
    {
        if (!Player || Player->bIsABot || !Player->GetMember_UniqueId().IsValid())
        {
            continue;
        }
        FVoter& Voter = NewVote.GetMember_Voters().AddDefaulted();
        Voter.VoteDecision = -1;
        Voter.LastVoteDecision = -1;
        NetIdStruct->CopyScriptStruct(&Voter.GetMember_NetId(), &Player->GetMember_UniqueId());
    }
    return &NewVote;
}

// Once a vote's settings are in: starts its EndVoteTimerHandle timer (the world's FTimerManager), which ends it when
// VoteDuration runs out, and tells the delegates it began.
static void StartGameplayVote(AFortGameStateZone* GameStateZone, EFortVoteType VoteType)
{
    FVoteData* Vote = FindGameplayVote(GameStateZone, VoteType);
    UWorld* World = Vote ? GameStateZone->GetWorld() : nullptr;
    if (!Vote)
    {
        return;
    }
    UE_LOG(LogFort, Log, TEXT("Mission Control: %s starts a %s vote (%d voters, %s for %.0fs, lockout %.0fs, %d options, %d votes each)"),
        *Vote->GetMember_VoteInstigatorNetId().ToString(), *VoteType.ToString(), Vote->GetMember_Voters().Num(),
        *Vote->GetVoteArbitratorType().ToString(), Vote->GetVoteDuration(), Vote->GetFailedVoteLockOutDuration(), Vote->GetNumVoteOptions(),
        Vote->GetMaxVotesAllowedPerPlayer());

    // When the time runs out the vote ends with what the voters have decided by then.
    if (World && Vote->GetVoteDuration() > 0.0f)
    {
        const TWeakObjectPtr<AFortGameStateZone> WeakThis(GameStateZone);
        World->GetTimerManager().SetTimer(Vote->GetMember_EndVoteTimerHandle(), FTimerDelegate::CreateLambda([WeakThis, VoteType]()
        {
            AFortGameStateZone* GameState = WeakThis.Get();
            FVoteData* Running = GameState ? FindGameplayVote(GameState, VoteType) : nullptr;
            if (!Running || Running->VoteStatus == EFortVoteStatus::GetEnd())
            {
                return;
            }
            Running->GetMember_EndVoteTimerHandle().Invalidate();
            UE_LOG(LogFort, Log, TEXT("Mission Control: the %s vote's time has run out"), *VoteType.ToString());
            GameState->ServerEndGameplayVote(VoteType, Running->GetMember_VoteInstigatorNetId());
        }), Vote->GetVoteDuration(), false);
    }
    GameplayVotesChanged(GameStateZone);
}

void AFortGameStateZone::ServerBeginGameplayVote(EFortVoteType VoteType, const FUniqueNetIdRepl& PlayerNetId, float VoteDuration, float FailedVoteLockOutDuration, EFortVoteArbitratorType VoteArbitratorType)
{
#if WITH_SERVER_CODE
    if (static_cast<ENetRole>(static_cast<uint8_t>(Role)) != ROLE_Authority || !FVoteData::HasVoteSettings())
    {
        return;
    }
    FVoteData* NewVote = AddGameplayVote(this, VoteType, PlayerNetId);
    if (!NewVote)
    {
        return;
    }
    NewVote->VoteDuration = VoteDuration;
    NewVote->FailedVoteLockOutDuration = FailedVoteLockOutDuration;
    NewVote->VoteArbitratorType = VoteArbitratorType;
    StartGameplayVote(this, VoteType);
#endif
}

void AFortGameStateZone::ServerBeginGameplayVote(EFortVoteType VoteType, const FUniqueNetIdRepl& PlayerNetId, const FFortVoteConfig& VoteConfig)
{
#if WITH_SERVER_CODE
    if (static_cast<ENetRole>(static_cast<uint8_t>(Role)) != ROLE_Authority || !FVoteData::HasVoteConfig())
    {
        return;
    }
    FVoteData* NewVote = AddGameplayVote(this, VoteType, PlayerNetId);
    if (!NewVote)
    {
        return;
    }
    FFortVoteConfig::StaticStruct()->CopyScriptStruct(&NewVote->GetMember_VoteConfig(), &VoteConfig);
    NewVote->NumVotersWithMaxVotes = 0;
    StartGameplayVote(this, VoteType);
#endif
}

void AFortGameStateZone::ServerSubmitGameplayVote(EFortVoteType VoteType, int32_t VoteDecision, const FUniqueNetIdRepl& PlayerNetId)
{
#if WITH_SERVER_CODE
    if (static_cast<ENetRole>(static_cast<uint8_t>(Role)) != ROLE_Authority)
    {
        return;
    }
    FVoteData* Vote = FindGameplayVote(this, VoteType);
    if (!Vote || Vote->VoteStatus == EFortVoteStatus::GetEnd())
    {
        UE_LOG(LogFort, Log, TEXT("Mission Control: a vote for %s is not in progress"), *VoteType.ToString());
        return;
    }

    // The player's vote; a player who came in after the vote began votes too.
    const FString PlayerId = PlayerNetId.ToString();
    TStructArray<FVoter>& Voters = Vote->GetMember_Voters();
    FVoter* Voter = nullptr;
    for (int32_t Index = 0; Index < Voters.Num() && !Voter; ++Index)
    {
        Voter = Voters[Index].GetMember_NetId().ToString().Equals(PlayerId) ? &Voters[Index] : nullptr;
    }
    if (!Voter && PlayerNetId.IsValid())
    {
        Voter = &Voters.AddDefaulted();
        Voter->LastVoteDecision = -1;
        FUniqueNetIdRepl::StaticStruct()->CopyScriptStruct(&Voter->GetMember_NetId(), &PlayerNetId);
    }
    if (!Voter)
    {
        return;
    }

    // 5.30+: each voter casts up to the vote's MaxVotesAllowedPerPlayer votes, and the vote is decided once every voter
    // has cast them all (NumVotersWithMaxVotes). 5.0-5.21's voters have one vote, which they may change until everyone
    // has voted.
    const bool bCountsVotes = FVoteData::HasVoteConfig();
    const int32_t MaxVotes = Vote->GetMaxVotesAllowedPerPlayer();
    if (bCountsVotes && MaxVotes > 0 && Voter->NumVotesCast >= MaxVotes)
    {
        UE_LOG(LogFort, Log, TEXT("Mission Control: %s has cast all %d of their votes on %s"), *PlayerId, MaxVotes, *VoteType.ToString());
        return;
    }
    Voter->VoteDecision = VoteDecision;
    if (bCountsVotes)
    {
        Voter->NumVotesCast = Voter->NumVotesCast + 1;
        if (Voter->NumVotesCast == MaxVotes)
        {
            Vote->NumVotersWithMaxVotes = Vote->NumVotersWithMaxVotes + 1;
        }
    }
    // VoteStatus stays Begin: a vote only replicates Begin and End. Update is what OnRep_GameplayVotes tells the delegates
    // itself when the status is unchanged and a voter's VoteDecision differs from their LastVoteDecision (5.10 0xE13A05,
    // 6.22 0xF3D9A7, 6.31 0xF7DEAC: the decisions copied over, then the broadcast with status 1), as it tells BeginLockout
    // after a failed End. VoteStartTime and VoteEndTime are RepSkip: each client sets them when OnRep sees Begin, and End
    // (6.31 0xF7DEEA, 0xF7DF42), and GetTimeRemainingToEndVote (0xF780B0) counts down from that VoteStartTime. Set to
    // Update here, the instigator's yes (sent with ServerBeginGameplayVote, so handled in the same frame) meant the
    // clients never saw Begin: their VoteStartTime stayed zero and the vote's timer showed 0 the whole vote (#469).
    int32_t NumVoted = 0;
    for (int32_t Index = 0; Index < Voters.Num(); ++Index)
    {
        NumVoted += Voters[Index].VoteDecision != -1 ? 1 : 0;
    }
    const int32_t NumDone = bCountsVotes ? Vote->NumVotersWithMaxVotes : NumVoted;
    const int32_t NumVoters = Voters.Num();
    UE_LOG(LogFort, Log, TEXT("Mission Control: %s votes %d on %s (%d of %d voted)"), *PlayerId, VoteDecision, *VoteType.ToString(), NumVoted, NumVoters);
    GameplayVotesChanged(this);

    // Once everyone has voted the vote is decided: it ends without waiting out its time.
    if (NumDone >= NumVoters)
    {
        if (FVoteData* Decided = FindGameplayVote(this, VoteType))
        {
            ServerEndGameplayVote(VoteType, Decided->GetMember_VoteInstigatorNetId());
        }
    }
#endif
}

void AFortGameStateZone::ServerEndGameplayVote(EFortVoteType VoteType, const FUniqueNetIdRepl& PlayerNetId)
{
#if WITH_SERVER_CODE
    if (static_cast<ENetRole>(static_cast<uint8_t>(Role)) != ROLE_Authority)
    {
        return;
    }
    FVoteData* Vote = FindGameplayVote(this, VoteType);
    if (!Vote || Vote->VoteStatus == EFortVoteStatus::GetEnd())
    {
        UE_LOG(LogFort, Log, TEXT("Mission Control: a vote for %s is not in progress or has already ended"), *VoteType.ToString());
        return;
    }
    // Only the player who called the vote ends it early (5.10's widget does when they're alone, or for an automatic
    // pass); the others' votes end it, or its time does.
    if (!PlayerNetId.ToString().Equals(Vote->GetMember_VoteInstigatorNetId().ToString()))
    {
        UE_LOG(LogFort, Warning, TEXT("Mission Control: %s can't end the %s vote %s called"), *PlayerNetId.ToString(), *VoteType.ToString(),
            *Vote->GetMember_VoteInstigatorNetId().ToString());
        return;
    }

    UWorld* World = GetWorld();
    if (World && Vote->GetMember_EndVoteTimerHandle().IsValid())
    {
        World->GetTimerManager().ClearTimer(Vote->GetMember_EndVoteTimerHandle());
    }
    Vote->SetVoteEndTime(UKismetMathLibrary::UtcNow(), GetServerWorldTimeSeconds());
    Vote->VoteStatus = EFortVoteStatus::GetEnd();
    const int32_t VoteResult = GetVoteResult(Vote->GetVoteArbitratorType(), Vote->GetNumVoteOptions(), Vote->GetMember_Voters());
    UE_LOG(LogFort, Log, TEXT("Mission Control: the %s vote ends with result %d (%s)"), *VoteType.ToString(), VoteResult, VoteResult == 1 ? L"passed" : L"failed");
    GameplayVotesChanged(this);
    ScheduleRemoveGameplayVote(this, VoteType);
#endif
}

// Once a vote has ended: the vote stays in the array while it is locked (IsGameplayVoteLocked, 6.02 0xE946B0, is
// "in the array with VoteStatus End or later"), a moment for a passed one so every client sees it end, its
// FailedVoteLockOutDuration for a failed one, and then goes (a failed one with NotifyEndFailedGameplayVoteLockout),
// so the next vote of its type can begin.
static void ScheduleRemoveGameplayVote(AFortGameStateZone* GameStateZone, EFortVoteType VoteType)
{
#if WITH_SERVER_CODE
    // The delegates OnRep_GameplayVotes told may have changed the array: find the vote again.
    FVoteData* Vote = FindGameplayVote(GameStateZone, VoteType);
    UWorld* World = Vote && Vote->VoteStatus == EFortVoteStatus::GetEnd() ? GameStateZone->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    // A moment, so that every client sees the vote end (its OnRep tells the widget the result) before it goes and the
    // next vote of its type can begin; a failed one with a lockout stays locked that long.
    constexpr float EndedVoteSeconds = 2.0f;
    const bool bFailed = GetVoteResult(Vote->GetVoteArbitratorType(), Vote->GetNumVoteOptions(), Vote->GetMember_Voters()) <= 0;
    const bool bLockout = bFailed && Vote->GetFailedVoteLockOutDuration() > 0.0f;
    const float Remain = bLockout ? FMath::Max(Vote->GetFailedVoteLockOutDuration(), EndedVoteSeconds) : EndedVoteSeconds;

    const TWeakObjectPtr<AFortGameStateZone> WeakThis(GameStateZone);
    World->GetTimerManager().SetTimer(Vote->GetMember_EndVoteTimerHandle(), FTimerDelegate::CreateLambda([WeakThis, VoteType, bLockout]()
    {
        AFortGameStateZone* GameState = WeakThis.Get();
        if (!GameState)
        {
            return;
        }
        TStructArray<FVoteData>& Votes = GameState->GameplayVotesArray;
        for (int32_t Index = Votes.Num() - 1; Index >= 0; --Index)
        {
            if (static_cast<uint8_t>(Votes[Index].VoteType) == static_cast<uint8_t>(VoteType) && Votes[Index].VoteStatus == EFortVoteStatus::GetEnd())
            {
                Votes.RemoveAt(Index);
            }
        }
        GameplayVotesChanged(GameState);
        if (!bLockout)
        {
            return;
        }
        UE_LOG(LogFort, Log, TEXT("Mission Control: the %s vote's lockout is over"), *VoteType.ToString());
        if (UFunction* Notify = AFortGameStateZone::FindStaticFunction_NotifyEndFailedGameplayVoteLockout())
        {
            Reflection::FParams Params(Notify);
            Params.Set(L"VoteType", VoteType);
            Params.Call(GameState);
        }
    }), Remain, false);
#endif
}

bool AFortGameStateZone::AreGameplayVotesStripped()
{
    // The votes' functions share one #if: the game state's ServerSubmitGameplayVote is the shared empty function (5.10
    // CL-4240749: its exec, 0x13ACC80, calls nullsub_2; 6.02 CL-4461277: 0x147AB60 calls nullsub_3) wherever the server
    // code is stripped.
    // Asked once: HookNatives gives that UFunction Core's native.
    static const bool bStripped = FVoteData::IsAvailable() && FVoter::StaticStruct() && FindStaticFunction_OnRep_GameplayVotes()
        && IsVoteFunctionStripped(FindStaticFunction_ServerSubmitGameplayVote());
    return bStripped;
}

ptrdiff_t AFortGameState::MissionManagerOffset()
{
    return Member_MissionManager.GetOffsetChecked();
}

ptrdiff_t AFortGameState::GameplayStateOffset()
{
    return Member_GameplayState.GetOffsetChecked();
}
