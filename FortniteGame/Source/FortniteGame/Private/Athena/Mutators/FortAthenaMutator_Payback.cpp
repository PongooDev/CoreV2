#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Payback.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Pawns/FortPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

// The rows (OverrideGameData_PB's PB.*) are playlist game data, read at level 0 as the game's other playlist values are.
static constexpr float PaybackCurveLevel = 0.0f;

static UAbilitySystemComponent* AbilitySystemOf(AFortPlayerStateAthena* PlayerState)
{
    AController* const Controller = PlayerState ? PlayerState->GetOwningController() : nullptr;
    AFortPawn* const Pawn = Controller ? Cast<AFortPawn>(reinterpret_cast<UObject*>(Controller->GetPawn())) : nullptr;
    return Pawn && !Pawn->bIsDying ? static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent) : nullptr;
}

// The mark's effect ends (and with it GA_ApplyPBMarker's marker).
static void RemoveMarkEffect(FPaybackMutatorEffectData& Mark)
{
    AController* const Controller = Mark.KillerPlayerState ? Mark.KillerPlayerState->GetOwningController() : nullptr;
    AFortPawn* const Pawn = Controller ? Cast<AFortPawn>(reinterpret_cast<UObject*>(Controller->GetPawn())) : nullptr;
    UAbilitySystemComponent* const AbilitySystem = Pawn ? static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent) : nullptr;
    if (AbilitySystem && Mark.EffectHandle.IsValid())
    {
        AbilitySystem->RemoveActiveGameplayEffect(Mark.EffectHandle);
    }
    Mark.EffectHandle = FActiveGameplayEffectHandle();
}

FPaybackMutatorEffectData& AFortAthenaMutator_Payback::AddPaybackEffectData(AFortPlayerStateAthena* KillerPlayerState, uint8_t VictimTeam)
{
    FEffectDataArray& Marks = GetPaybackEffectDataArray();
    FPaybackMutatorEffectData& Mark = Marks[Marks.Add(FPaybackMutatorEffectData())];
    Mark.KillerPlayerState = KillerPlayerState;
    Mark.VictimTeam = VictimTeam;
    return Mark;
}

FPaybackMutatorEffectData& AFortAthenaMutator_Payback::FindOrAddPaybackEffectData(AFortPlayerStateAthena* KillerPlayerState, uint8_t VictimTeam)
{
    FEffectDataArray& Marks = GetPaybackEffectDataArray();
    for (int32_t Index = 0; Index < Marks.Num(); ++Index)
    {
        if (Marks[Index].KillerPlayerState == KillerPlayerState && Marks[Index].VictimTeam == VictimTeam)
        {
            return Marks[Index];
        }
    }
    return AddPaybackEffectData(KillerPlayerState, VictimTeam);
}

void AFortAthenaMutator_Payback::MarkKiller(AFortPlayerStateAthena* KillerPlayerState, AFortPlayerStateAthena* VictimPlayerState, float Now, float Duration)
{
#if WITH_SERVER_CODE
    const uint8_t VictimTeam = static_cast<uint8_t>(VictimPlayerState->TeamIndex);
    const bool bNewMark = bNewEffectPerKill.GetValueAtLevel(PaybackCurveLevel) != 0.0f;
    FPaybackMutatorEffectData* const Mark = bNewMark ? &AddPaybackEffectData(KillerPlayerState, VictimTeam) : &FindOrAddPaybackEffectData(KillerPlayerState, VictimTeam);
    if (Mark->VictimPlayerStates.Num() > 0)
    {
        RemoveMarkEffect(*Mark);
    }
    else
    {
        Mark->StartTime = Now;
    }
    if (!Mark->VictimPlayerStates.Contains(VictimPlayerState))
    {
        Mark->VictimPlayerStates.Add(VictimPlayerState);
    }
    Mark->EndTime = Now + Duration;

    // GE_ApplyPBMarker: Duration by SetByCallerDurationTag, and it grants GA_ApplyPBMarker, which casts the effect's causer
    // to a player state and shows the marker to that one's team. So the causer is the victim's player state.
    UAbilitySystemComponent* const AbilitySystem = AbilitySystemOf(KillerPlayerState);
    UClass* const EffectClass = PaybackMarkerEffectClass;
    const UScriptStruct* const ContextStruct = FindObject<UScriptStruct>(nullptr, L"/Script/GameplayAbilities.GameplayEffectContext");
    const UProperty* const EffectCauser = ContextStruct ? ContextStruct->FindPropertyByName(FName(L"EffectCauser", FNAME_Find)) : nullptr;
    UObject* const Library = UAbilitySystemBlueprintLibrary::StaticClass() ? UAbilitySystemBlueprintLibrary::StaticClass()->GetDefaultObject() : nullptr;
    bool bApplied = false;
    Reflection::FParams Context(UAbilitySystemComponent::FindStaticFunction_MakeEffectContext(), true);
    if (AbilitySystem && EffectClass && EffectCauser && Library && Context.Call(AbilitySystem))
    {
        // The handle's shared context follows its vtable.
        const void* const ContextHandle = Context.GetAddress(L"ReturnValue");
        uint8_t* const ContextData = ContextHandle ? static_cast<uint8_t* const*>(ContextHandle)[1] : nullptr;
        if (ContextData)
        {
            *reinterpret_cast<FWeakObjectPtr*>(ContextData + EffectCauser->GetOffset_ForInternal()) = reinterpret_cast<UObject*>(VictimPlayerState);
        }
        Reflection::FParams Outgoing(UAbilitySystemComponent::FindStaticFunction_MakeOutgoingSpec(), true);
        const bool bSpec = ContextData && Outgoing.Set(L"GameplayEffectClass", EffectClass) && Outgoing.Set(L"Level", 0.0f)
            && Outgoing.CopyStruct(L"Context", ContextHandle) && Outgoing.Call(AbilitySystem);
        const void* const SpecHandle = bSpec ? Outgoing.GetAddress(L"ReturnValue") : nullptr;
        if (SpecHandle && *static_cast<void* const*>(SpecHandle))
        {
            const FGameplayTag DurationTag = SetByCallerDurationTag;
            Reflection::FParams SetByCaller(FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary:AssignTagSetByCallerMagnitude"), true);
            Reflection::FParams Apply(UAbilitySystemComponent::FindStaticFunction_BP_ApplyGameplayEffectSpecToSelf(), true);
            if (SetByCaller.CopyStruct(L"SpecHandle", SpecHandle) && SetByCaller.Set(L"DataTag", DurationTag) && SetByCaller.Set(L"Magnitude", Duration) && SetByCaller.Call(Library)
                && Apply.CopyStruct(L"SpecHandle", SpecHandle) && Apply.Call(AbilitySystem))
            {
                Mark->EffectHandle = Apply.Take<FActiveGameplayEffectHandle>(L"ReturnValue");
                bApplied = Mark->EffectHandle.IsValid();
            }
        }
    }
    UE_LOG(LogFort, Log, TEXT("Payback: %s (team %d) is marked for team %d for %.1f s (%d eliminations; marker effect %s)"), *KillerPlayerState->GetPlayerName(),
        static_cast<int32_t>(static_cast<uint8_t>(KillerPlayerState->TeamIndex)), static_cast<int32_t>(VictimTeam), Duration, Mark->VictimPlayerStates.Num(), bApplied ? TEXT("applied") : TEXT("not applied"));
#endif
}

void AFortAthenaMutator_Payback::OnDeadStateChanged(AFortPlayerStateAthena* VictimPlayerState, bool bDead)
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
    if (Role != ROLE_Authority || !GameState || !VictimPlayerState)
    {
        return;
    }
    FEffectDataArray& Marks = GetPaybackEffectDataArray();
    const float Now = GameState->GetServerWorldTimeSeconds();
    const bool bUntilRespawn = bEffectLastsUntilRespawn.GetValueAtLevel(PaybackCurveLevel) != 0.0f;

    // The eliminator the death stored, of another team. The storm and a fall name the player's own state.
    AFortPlayerStateAthena* Killer = nullptr;
    if (bDead && AFortPlayerStateAthena::HasEliminator())
    {
        const FDeathInfo& DeathInfo = VictimPlayerState->DeathInfo;
        const uint8_t DeathCause = AFortPlayerStateAthena::HasToDeathCause() ? static_cast<uint8_t>(DeathInfo.DeathCause) : EDeathCause::GetUnspecified();
        Killer = DeathCause != EDeathCause::GetOutsideSafeZone() && DeathCause != EDeathCause::GetFallDamage()
            ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<AActor*>(DeathInfo.FinisherOrDowner))) : nullptr;
        Killer = Killer && static_cast<uint8_t>(Killer->TeamIndex) != static_cast<uint8_t>(VictimPlayerState->TeamIndex) ? Killer : nullptr;
    }

    bool bPayback = false;
    for (int32_t Index = Marks.Num() - 1; Index >= 0; --Index)
    {
        FPaybackMutatorEffectData& Mark = Marks[Index];
        bool bEnds = Mark.EndTime < Now;
        if (bDead && Mark.KillerPlayerState == VictimPlayerState)
        {
            // A marked player is eliminated: payback, if the team they are marked for did it.
            bPayback = bPayback || (!bEnds && Killer && Mark.VictimTeam == static_cast<uint8_t>(Killer->TeamIndex));
            bEnds = true;
        }
        else if (!bDead && bUntilRespawn)
        {
            bEnds = (Mark.VictimPlayerStates.RemoveSingle(VictimPlayerState) > 0 && Mark.VictimPlayerStates.Num() == 0) || bEnds;
        }
        if (bEnds)
        {
            RemoveMarkEffect(Mark);
            Marks.RemoveAt(Index);
        }
    }

    if (bPayback)
    {
        const int32_t ExtraPoints = static_cast<int32_t>(ExtraPointsPerPaybackKill.GetValueAtLevel(PaybackCurveLevel));
        const TArray<UObject*>* const MutatorList = GameState->GetGameplayMutatorList();
        UClass* const TdmClass = AFortAthenaMutator_TDM::StaticClass();
        for (int32_t Index = 0; ExtraPoints > 0 && MutatorList && TdmClass && Index < MutatorList->Num(); ++Index)
        {
            if ((*MutatorList)[Index] && (*MutatorList)[Index]->IsA(TdmClass))
            {
                reinterpret_cast<AFortAthenaMutator_TDM*>((*MutatorList)[Index])->UpdateTeamScore(ExtraPoints, static_cast<uint8_t>(Killer->TeamIndex));
            }
        }
        Reflection::FParams PaybackKill(FindStaticFunction_NetMulticast_OnPaybackKill());
        if (PaybackKill.Set(L"KillerPlayerState", Killer) && PaybackKill.Set(L"VictimPlayerState", VictimPlayerState))
        {
            PaybackKill.Call(this);
        }
        UE_LOG(LogFort, Log, TEXT("Payback: %s eliminated the marked %s, %d more for team %d"), *Killer->GetPlayerName(), *VictimPlayerState->GetPlayerName(), ExtraPoints,
            static_cast<int32_t>(static_cast<uint8_t>(Killer->TeamIndex)));
    }

    if (Killer)
    {
        // Until the victim is back (Respawn.RespawnTime, 13 s in both playlists): the getters and the effect end by time, so
        // a bot's mark ends with it too. A victim who doesn't come back (the storm) leaves DefaultEffectDuration's.
        const UFortPlaylistAthena* const Playlist = GameState->GetCurrentPlaylist();
        AFortGameModeAthena* const GameMode = Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(GetWorld()->GetAuthGameMode()));
        const bool bRespawns = bUntilRespawn && Playlist && UFortPlaylistAthena::HasRespawnTime() && GameMode && GameMode->IsRespawningAllowed(VictimPlayerState);
        MarkKiller(Killer, VictimPlayerState, Now, bRespawns ? Playlist->RespawnTime.GetValueAtLevel(PaybackCurveLevel) : DefaultEffectDuration.GetValueAtLevel(PaybackCurveLevel));
    }
    ForceNetUpdate();
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_Payback::execOnDeadStateChanged)
{
    P_GET_OBJECT(AFortPlayerStateAthena, Z_Param_VictimPlayerState);
    P_GET_UBOOL(Z_Param_bDead);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Payback*>(Context)->OnDeadStateChanged(Z_Param_VictimPlayerState, Z_Param_bDead);
    P_NATIVE_END;
}

void AFortAthenaMutator_Payback::NotifyDeadStateChanged(AFortGameStateAthena* GameState, AFortPlayerStateAthena* PlayerState, bool bDead)
{
#if WITH_SERVER_CODE
    // Epic most likely binds the handler to the player state's OnDeadStateChanged event (13.30 AFortPlayerStateAthena
    // +0x10E0, void(player state, bool), which the minigame binds too: 0x26A7F20). AFortPlayerStateAthena::
    // CheckForStateChanges (0x1F19A90) fires it when IsDead changes, but the controller's tick (0x1EDA710) checks only the
    // states of the player's own squad, so a squad of bots never fires it. Called instead by the death code, where the
    // game state's mutators hear of the elimination, and by a player's restart.
    const TArray<UObject*>* const MutatorList = bNativesRestored && GameState && PlayerState && GameState->Role == ROLE_Authority ? GameState->GetGameplayMutatorList() : nullptr;
    for (int32_t Index = 0; MutatorList && Index < MutatorList->Num(); ++Index)
    {
        UObject* const Mutator = (*MutatorList)[Index];
        if (Mutator && Mutator->IsA(StaticClass()))
        {
            reinterpret_cast<AFortAthenaMutator_Payback*>(Mutator)->OnDeadStateChanged(PlayerState, bDead);
        }
    }
#endif
}

void AFortAthenaMutator_Payback::HookNatives()
{
#if WITH_SERVER_CODE
    UFunction* const Function = StaticClass() ? FindStaticFunction_OnDeadStateChanged() : nullptr;
    if (!Function || !Finder::ExecRunsStub(Function))
    {
        return;
    }
    // 13.20 has the class and RespawnPBMutator before the mode is finished: no NetMulticast_OnPaybackKill to tell the clients.
    if (!FindStaticFunction_NetMulticast_OnPaybackKill())
    {
        UE_LOG(LogFort, Log, TEXT("AFortAthenaMutator_Payback: Payback! isn't finished in this build (no NetMulticast_OnPaybackKill), so it stays as the build has it"));
        return;
    }
    // The array's element is written whole, so its layout has to be the one above.
    const UScriptStruct* const Struct = FPaybackMutatorEffectData::StaticStruct();
    const auto IsAt = [Struct](const wchar_t* Name, size_t Offset)
    {
        const UProperty* const Property = Struct ? Struct->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
        return Property && static_cast<size_t>(Property->GetOffset_ForInternal()) == Offset;
    };
    const bool bLayout = Struct && Struct->GetStructureSize() == sizeof(FPaybackMutatorEffectData) && IsAt(L"KillerPlayerState", offsetof(FPaybackMutatorEffectData, KillerPlayerState))
        && IsAt(L"VictimTeam", offsetof(FPaybackMutatorEffectData, VictimTeam)) && IsAt(L"VictimPlayerStates", offsetof(FPaybackMutatorEffectData, VictimPlayerStates))
        && IsAt(L"StartTime", offsetof(FPaybackMutatorEffectData, StartTime)) && IsAt(L"EndTime", offsetof(FPaybackMutatorEffectData, EndTime));
    if (!bLayout || !Member_PaybackEffectDataArray.IsAvailable() || !Member_PaybackMarkerEffectClass.IsAvailable() || !Member_bEffectLastsUntilRespawn.IsAvailable()
        || !Member_DefaultEffectDuration.IsAvailable() || !Member_SetByCallerDurationTag.IsAvailable() || !Member_bNewEffectPerKill.IsAvailable()
        || !Member_ExtraPointsPerPaybackKill.IsAvailable() || !AFortAthenaMutator_TDM::HasUpdateTeamScore())
    {
        UE_LOG(LogFort, Error, TEXT("Finder: AFortAthenaMutator_Payback::OnDeadStateChanged is stripped but not restored (layout %s, UpdateTeamScore %s)"), bLayout ? TEXT("known") : TEXT("unknown"),
            AFortAthenaMutator_TDM::HasUpdateTeamScore() ? TEXT("found") : TEXT("missing"));
        return;
    }
    const uintptr_t Exec = reinterpret_cast<uintptr_t>(Function->GetNativeFunc());
    Function->SetNativeFunc(&execOnDeadStateChanged);
    bNativesRestored = true;
    UE_LOG(LogFort, Log, TEXT("Finder: AFortAthenaMutator_Payback::OnDeadStateChanged (exec 0x%llX) is stripped, restored (native; called by the death code and the restart)"), Exec - Finder::ImageBase());
#endif
}
