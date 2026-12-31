#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_RespawnWave.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Containers/UnrealString.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "HAL/IConsoleManager.h"
#include "Hooks.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortRespawnWave, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortRespawnWave)

// The shortest respawn time the override answers, as CreativeRespawnWave's clamps it (12.50 0x1AA4100: maxss with 1e-8):
// the controller's respawn timer would take 0 for no timer at all.
// The install's switch (HookVTables). Off: a live 12.50 Payload match (retest 6, ef401424) left every wave player on a black
// screen. Before switching it on, a live match must show, for a squad whose players die within one wave's time: one
// "joins" line per death (no second join for the same death), one "launches" line, every player of the wave restarted
// within ~2 s of the launch with the client out of RespawnLoading, no RespawnLoading on the client after its pawn is back,
// and a player who is out of the match (no respawn) joining no wave.
static constexpr bool bRespawnWavesEnabled = false;
static constexpr float MinRespawnTime = 1e-8f;
// How far a wave's launch may be ahead of the world time when its timer runs: the timer manager and the server's world
// time count the same seconds in floats, so a wave launches at its own timer even when the two differ in the last bits.
static constexpr float WaveLaunchTolerance = 0.01f;

// Core's: the death each wave player is waiting on, so the respawn time is answered once per death. Who asks (12.50):
// - AFortPlayerControllerZone::PrepareDeathReport (0x23A0880), the death report's countdown;
// - the pawn's death handler (0x19E8D50), once: its answer is the one respawn timer, RespawnPlayerAfterDeath (0x19C1160)
//   on the controller's +0x2C50 via 0x19C7700. When it runs it waits (every 0.1 s, +0x2E98) for the player state's
//   RespawnData (+0xD38 available, +0xD39 client ready, +0xD3A server ready), then restarts the player (slot 0x105);
// - AFortAthenaMutator_SpectateBeforeRespawn's slot 0x105 (0x1AF2980), on each SpectateOnDeath tick (Athena's 0x19CD8F0
//   asks the game mode, 0x192A6D0): while the controller's +0x2EC8 timer isn't running it re-asks and arms +0x2EC8 for
//   (answer - its ScalableFloat at +0x268) to 0x1B028A0, which clears the spectate timer at +0x26D8 and sends
//   ClientHideScreenWhileRespawning (0x2A0C3F0, the client's RespawnLoading). Core's spectate timer is its own handle,
//   not +0x26D8, so its ticks (5 s, then every 2 s) go on after the hide and re-ask every 2 s (retest 6's "asked again"
//   lines: death 04:20:22.502, then 29.504, 31.515, ...).
// So only the death's first answers set the respawn; a later one only arms the hide. Retest 3b answered a later query
// with a new wave (a hide 10 s on, after the respawn: RespawnLoading again over the new pawn); retest 6 answered 1e-8 (a
// hide on every tick: the client never got out of RespawnLoading, never reported ready, and the restart waited on it).
// After its wave launched the same death is left to the game (not handled: the playlist's own time, as without waves).
// The death ends only once the player is seen with a living pawn (retest 6: at 04:20:24.011 the dead pawn was gone, and
// comparing pawns made the same death a new one). 21.40's unreflected members have nothing like it.
struct FRespawnWaveDeath
{
    TWeakObjectPtr<AFortPlayerStateAthena> PlayerState;
    bool bLaunched = false;
};
struct FRespawnWaveDeaths
{
    FWeakObjectPtr Mutator;
    TArray<FRespawnWaveDeath> Deaths;
};
static FRespawnWaveDeaths RespawnWaveDeaths;

static TArray<FRespawnWaveDeath>& DeathsOf(const AFortAthenaMutator_RespawnWave* Mutator)
{
    if (RespawnWaveDeaths.Mutator.Get() != reinterpret_cast<const UObject*>(Mutator))
    {
        RespawnWaveDeaths = FRespawnWaveDeaths();
        RespawnWaveDeaths.Mutator = reinterpret_cast<const UObject*>(Mutator);
    }
    return RespawnWaveDeaths.Deaths;
}

// A message that outlives the call, for the install's one warning.
static const wchar_t* Mismatch(const wchar_t* What, int32_t Expected, int32_t Found)
{
    static FString Message;
    Message = FString::Printf(TEXT("%s is 0x%X, expected 0x%X"), What, Found, Expected);
    return *Message;
}

const wchar_t* FFortAthenaMutator_RespawnWaveTeamData::FindLayoutMismatch()
{
    // 12.50's (params 0x7907E88..0x7907F40): Team at +0 and TimeStamp at +4, unreflected, then ReplicatedTimeStamp (+8)
    // and PlayerStates (+0x10), 0x20 bytes.
    if (!StaticStruct())
    {
        return TEXT("struct FortAthenaMutator_RespawnWaveTeamData not found");
    }
    if (!Member_ReplicatedTimeStamp.IsAvailable())
    {
        return TEXT("FortAthenaMutator_RespawnWaveTeamData.ReplicatedTimeStamp not reflected");
    }
    if (!Member_PlayerStates.IsAvailable())
    {
        return TEXT("FortAthenaMutator_RespawnWaveTeamData.PlayerStates not reflected");
    }
    if (Member_ReplicatedTimeStamp.GetOffsetChecked() != 8)
    {
        return Mismatch(TEXT("FortAthenaMutator_RespawnWaveTeamData.ReplicatedTimeStamp's offset"), 8, Member_ReplicatedTimeStamp.GetOffsetChecked());
    }
    if (Member_PlayerStates.GetOffsetChecked() != 0x10)
    {
        return Mismatch(TEXT("FortAthenaMutator_RespawnWaveTeamData.PlayerStates's offset"), 0x10, Member_PlayerStates.GetOffsetChecked());
    }
    if (StaticStruct()->GetStructureSize() != 0x20)
    {
        return Mismatch(TEXT("FortAthenaMutator_RespawnWaveTeamData's size"), 0x20, StaticStruct()->GetStructureSize());
    }
    return nullptr;
}

const wchar_t* AFortAthenaMutator_RespawnWave::FindMissingRequirement()
{
    if (!StaticClass())
    {
        return TEXT("class FortAthenaMutator_RespawnWave not found");
    }
    if (!Member_DefaultWaveTime.IsAvailable())
    {
        return TEXT("DefaultWaveTime not reflected");
    }
    if (!Member_WaveDataArray.IsAvailable())
    {
        return TEXT("WaveDataArray not reflected");
    }
    if (!FindStaticFunction_GetWaveTime())
    {
        return TEXT("GetWaveTime not found");
    }
    const int32_t HandleEnd = Member_WaveDataArray.GetOffsetChecked() + static_cast<int32_t>(sizeof(FScriptArray) + sizeof(FTimerHandle));
    if (StaticClass()->GetStructureSize() != HandleEnd)
    {
        return Mismatch(TEXT("the class's size (NextWaveTimerHandle's place after WaveDataArray)"), HandleEnd, StaticClass()->GetStructureSize());
    }
    return FFortAthenaMutator_RespawnWaveTeamData::FindLayoutMismatch();
}

FTimerHandle& AFortAthenaMutator_RespawnWave::NextWaveTimerHandle() const
{
    return *reinterpret_cast<FTimerHandle*>(reinterpret_cast<uintptr_t>(this) + Member_WaveDataArray.GetOffsetChecked() + sizeof(FScriptArray));
}

float AFortAthenaMutator_RespawnWave::GetWaveTime(uint8_t Team)
{
    UFunction* const Function = FindStaticFunction_GetWaveTime();
    Reflection::FParams Params(Function, true);
    if (!Function || !Params.Set<uint8_t>(L"Team", Team) || !Params.Call(reinterpret_cast<UObject*>(this)))
    {
        return -1.0f;
    }
    const float* const WaveTime = Params.Get<float>(L"ReturnValue");
    return WaveTime ? *WaveTime : -1.0f;
}

// Core's best guess at Epic's body (stripped in every build on hand; 12.30 had one). As CreativeRespawnWave's override
// keeps a timer per team and answers the time left on it, a team's first death opens its wave, GetWaveTime(Team) from
// then, and each teammate who dies before it launches joins it and is told the same moment, so the game's own respawn
// timers bring them back together. The answer is asked several times for one death (the death report, the pawn's death
// handler, the controller's timers), so a player already in an open wave gets that wave again. 12.50's
// WaveTeamImbalanceTimeMultiplier isn't used: GetWaveTime_Implementation (0x1AD4930) doesn't read it and Payload's is 1.
uint8_t AFortAthenaMutator_RespawnWave::FortGameStateAthena_GetRespawnTimeOverride(const AController& Controller, float& OutRespawnTime)
{
    // Like CreativeRespawnWave's: only a player's controller (a bot's gets the game's own time).
    AFortPlayerControllerAthena* const PlayerController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(const_cast<AController*>(&Controller)));
    if (Role != ROLE_Authority || !PlayerController)
    {
        return 0;
    }
    AFortPlayerStateAthena* const PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerController->PlayerState));
    UWorld* const World = GetWorld();
    AGameStateBase* const GameState = World ? World->GetGameState() : nullptr;
    if (!PlayerState || !GameState)
    {
        UE_LOG(LogFortRespawnWave, Warning, TEXT("Respawn waves: %s has no player state or game state, respawns on the game's own time"), *PlayerController->GetName());
        return 0;
    }
    // A player who won't respawn joins no wave (retest 6, 04:08:52.442: the last player out joined one).
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    if (!GameMode || !GameMode->IsRespawningAllowed(PlayerState))
    {
        return 0;
    }
    const float Now = GameState->GetServerWorldTimeSeconds();
    const uint8_t Team = static_cast<uint8_t>(PlayerState->TeamIndex);
    const TWeakObjectPtr<AFortPlayerStateAthena> WeakPlayerState(PlayerState);
    TArray<FRespawnWaveDeath>& Deaths = DeathsOf(this);
    AFortPawn* const FortPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(PlayerController->GetPawn()));
    const bool bAlive = FortPawn && !FortPawn->IsDead();
    int32_t DeathIndex = Deaths.IndexOfByPredicate([&WeakPlayerState](const FRespawnWaveDeath& Death) { return Death.PlayerState == WeakPlayerState; });
    if (bAlive)
    {
        // Back: the death is over, and nothing is asked about a living player.
        if (DeathIndex >= 0)
        {
            Deaths.RemoveAt(DeathIndex);
        }
        return 0;
    }
    const bool bSameDeath = DeathIndex >= 0;
    TStructArray<FFortAthenaMutator_RespawnWaveTeamData>& Waves = GetMember_WaveDataArray();
    // 15.20's (3 s; no code reads it): "The minimum amount of time the current respawn bucket must have available to allow a
    // player into it.  Prevents issues with screen fades/transitions if the MinRespawnTime is set too low." A player who dies
    // later than that before the launch opens the next wave.
    IConsoleVariable* const MinTimeAllowed = Natives::IConsoleManager_Singleton ? IConsoleManager::Get().FindConsoleVariable(L"Fort.WaveRespawn.MinTimeAllowed") : nullptr;
    const float MinTimeLeft = MinTimeAllowed ? MinTimeAllowed->GetFloat() : 0.0f;
    int32_t OpenWave = -1;
    for (int32_t Index = 0; Index < Waves.Num(); ++Index)
    {
        FFortAthenaMutator_RespawnWaveTeamData& Wave = Waves[Index];
        const bool bOpen = Wave.TimeStamp() > Now && Wave.Team() == Team;
        const int32_t PlayerIndex = Wave.PlayerStates.Find(WeakPlayerState);
        if (PlayerIndex >= 0 && bOpen && bSameDeath)
        {
            OutRespawnTime = FMath::Max(Wave.TimeStamp() - Now, MinRespawnTime);
            return 2;
        }
        if (PlayerIndex >= 0)
        {
            // A wave that launched (or of the team the player was on) before this death.
            Wave.PlayerStates.RemoveAt(PlayerIndex);
        }
        if (bOpen && OpenWave < 0 && Wave.TimeStamp() - Now >= MinTimeLeft)
        {
            OpenWave = Index;
        }
    }
    if (bSameDeath)
    {
        // Its wave has launched: the respawn timer armed at the death has run, and this answer only times the hide
        // (see FRespawnWaveDeath), so the game's own time is left to it.
        if (!Deaths[DeathIndex].bLaunched)
        {
            Deaths[DeathIndex].bLaunched = true;
            UE_LOG(LogFortRespawnWave, Log, TEXT("Respawn waves: %s is asked again after its wave launched, left to the game's own time"), *PlayerController->GetName());
        }
        return 0;
    }
    if (OpenWave < 0)
    {
        const float WaveTime = GetWaveTime(Team);
        if (!(WaveTime > 0.0f))
        {
            UE_LOG(LogFortRespawnWave, Warning, TEXT("Respawn waves: team %d's wave time is %.2f, %s respawns on the game's own time"), Team, WaveTime, *PlayerController->GetName());
            return 0;
        }
        FFortAthenaMutator_RespawnWaveTeamData& Wave = Waves.AddDefaulted();
        Wave.Team() = Team;
        Wave.TimeStamp() = Now + WaveTime;
        Wave.ReplicatedTimeStamp = Now + WaveTime;
        OpenWave = Waves.Num() - 1;
        SetNextWaveTimer(Now);
    }
    FRespawnWaveDeath& Death = Deaths[Deaths.AddDefaulted()];
    Death.PlayerState = WeakPlayerState;
    FFortAthenaMutator_RespawnWaveTeamData& Wave = Waves[OpenWave];
    Wave.PlayerStates.Add(WeakPlayerState);
    // The HUD's "With {num} teammates" (Uranium_WaveRespawn) reads the replicated waves.
    ForceNetUpdate();
    OutRespawnTime = FMath::Max(Wave.TimeStamp() - Now, MinRespawnTime);
    UE_LOG(LogFortRespawnWave, Log, TEXT("Respawn waves: %s joins team %d's wave (%d players), it launches in %.1f s"), *PlayerController->GetName(), Team, Wave.PlayerStates.Num(),
        OutRespawnTime);
    return 2;
}

// Core's best guess (stripped in 21.40 too): the players were told this moment, so the game's own respawn timers bring
// them back now; the waves whose moment it is are done.
void AFortAthenaMutator_RespawnWave::OnWaveLaunched()
{
    UWorld* const World = GetWorld();
    AGameStateBase* const GameState = World ? World->GetGameState() : nullptr;
    if (!GameState)
    {
        return;
    }
    const float Now = GameState->GetServerWorldTimeSeconds();
    TStructArray<FFortAthenaMutator_RespawnWaveTeamData>& Waves = GetMember_WaveDataArray();
    bool bLaunched = false;
    for (int32_t Index = Waves.Num() - 1; Index >= 0; --Index)
    {
        FFortAthenaMutator_RespawnWaveTeamData& Wave = Waves[Index];
        if (Wave.TimeStamp() > Now + WaveLaunchTolerance)
        {
            continue;
        }
        int32_t Players = 0;
        TArray<FRespawnWaveDeath>& Deaths = DeathsOf(this);
        for (const TWeakObjectPtr<AFortPlayerStateAthena>& PlayerState : static_cast<TArray<TWeakObjectPtr<AFortPlayerStateAthena>>&>(Wave.PlayerStates))
        {
            Players += PlayerState.IsValid() ? 1 : 0;
            if (FRespawnWaveDeath* const Death = Deaths.FindByPredicate([&PlayerState](const FRespawnWaveDeath& Entry) { return Entry.PlayerState == PlayerState; }))
            {
                Death->bLaunched = true;
            }
        }
        // Players who left are gone from the deaths too.
        for (int32_t DeathIndex = Deaths.Num() - 1; DeathIndex >= 0; --DeathIndex)
        {
            if (!Deaths[DeathIndex].PlayerState.IsValid())
            {
                Deaths.RemoveAt(DeathIndex);
            }
        }
        UE_LOG(LogFortRespawnWave, Log, TEXT("Respawn waves: team %d's wave launches with %d players"), Wave.Team(), Players);
        Waves.RemoveAt(Index);
        bLaunched = true;
    }
    if (bLaunched)
    {
        ForceNetUpdate();
    }
    SetNextWaveTimer(Now);
}

void AFortAthenaMutator_RespawnWave::SetNextWaveTimer(float Now)
{
    UWorld* const World = GetWorld();
    if (!World)
    {
        return;
    }
    TStructArray<FFortAthenaMutator_RespawnWaveTeamData>& Waves = GetMember_WaveDataArray();
    float NextLaunch = -1.0f;
    for (int32_t Index = 0; Index < Waves.Num(); ++Index)
    {
        if (NextLaunch < 0.0f || Waves[Index].TimeStamp() < NextLaunch)
        {
            NextLaunch = Waves[Index].TimeStamp();
        }
    }
    if (NextLaunch < 0.0f)
    {
        World->GetTimerManager().ClearTimer(NextWaveTimerHandle());
        return;
    }
    // Bound to the mutator, so the timer manager drops it with the mutator.
    World->GetTimerManager().SetTimer(NextWaveTimerHandle(), FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_RespawnWave::OnWaveLaunched),
        FMath::Max(NextLaunch - Now, WaveLaunchTolerance), false);
}

DEFINE_FUNCTION(AFortAthenaMutator_RespawnWave::execOnWaveLaunched)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_RespawnWave*>(Context)->OnWaveLaunched();
    P_NATIVE_END;
}

uint8_t AFortAthenaMutator_RespawnWave::GetRespawnTimeOverrideHK(AFortAthenaMutator_RespawnWave* This, const AController* Controller, float* OutRespawnTime)
{
    return Controller && OutRespawnTime ? This->FortGameStateAthena_GetRespawnTimeOverride(*Controller, *OutRespawnTime) : 0;
}

void AFortAthenaMutator_RespawnWave::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked)
    {
        return;
    }
    bHooked = true;
    // 12.40+ only. Every Blueprint wave mutator (Mutator_UraniumRespawnWave_C, Mutator_InfiltrationRespawnWave_C) runs on
    // this class's vtable.
    UObject* const Default = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default)
    {
        return;
    }
    // Off until a live match proves the restore: on a live 12.50 server (build-1767) no wave player was ever respawned
    // after the wave launched. Players respawn on the playlist's own time, as before 07f15c5e.
    if (!bRespawnWavesEnabled)
    {
        UE_LOG(LogFortRespawnWave, Log, TEXT("Finder: AFortAthenaMutator_RespawnWave's respawn waves are off pending a live-proven fix, players respawn on the playlist's own time"));
        return;
    }
    if (const wchar_t* const Missing = FindMissingRequirement())
    {
        UE_LOG(LogFortRespawnWave, Warning, TEXT("Finder: AFortAthenaMutator_RespawnWave can't be restored (%s), respawn waves aren't restored"), Missing);
        return;
    }
    if (!Finder::ResolveGetRespawnTimeOverrideLive())
    {
        UE_LOG(LogFortRespawnWave, Warning, TEXT("Finder: AFortAthenaMutator_RespawnWave's FortGameStateAthena_GetRespawnTimeOverride slot not found, respawn waves aren't restored"));
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    const int32_t Index = Natives::AFortAthenaMutator_GetRespawnTimeOverrideIndex;
    // 12.50's is the shared return-0 stub (0x6879C0); a build with its body keeps it.
    if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])))
    {
        UE_LOG(LogFortRespawnWave, Log, TEXT("Finder: AFortAthenaMutator_RespawnWave::FortGameStateAthena_GetRespawnTimeOverride has a body in this build, left alone"));
        return;
    }
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        UE_LOG(LogFortRespawnWave, Error, TEXT("Finder: FFrame::Step not found, respawn waves aren't restored"));
        return;
    }
    Hooks::SwapVTable(L"AFortAthenaMutator_RespawnWave::FortGameStateAthena_GetRespawnTimeOverride", VTable, Index, reinterpret_cast<void*>(&GetRespawnTimeOverrideHK));
    // OnWaveLaunched's exec is the shared stub 0x752DE0: its own exec, for this UFunction only. The wave timer calls the
    // member itself.
    UFunction* const LaunchedFunction = FindStaticFunction_OnWaveLaunched();
    const uintptr_t LaunchedTarget = LaunchedFunction ? Finder::ParameterlessExecTarget(reinterpret_cast<uintptr_t>(LaunchedFunction->GetNativeFunc())) : 0;
    const bool bLaunchedStripped = LaunchedFunction && (Finder::ExecHasNoBody(LaunchedFunction) || Finder::StrippedBodyCall(LaunchedFunction, &Finder::IsStubFunction) || (LaunchedTarget && Finder::IsStubFunction(LaunchedTarget)));
    if (bLaunchedStripped)
    {
        LaunchedFunction->SetNativeFunc(&execOnWaveLaunched);
    }
    UE_LOG(LogFortRespawnWave, Log, TEXT("Finder: AFortAthenaMutator_RespawnWave's FortGameStateAthena_GetRespawnTimeOverride (slot 0x%X) is stripped, restored (OnWaveLaunched's exec %s)"), Index,
        bLaunchedStripped ? TEXT("restored") : TEXT("left alone"));
#endif
}
