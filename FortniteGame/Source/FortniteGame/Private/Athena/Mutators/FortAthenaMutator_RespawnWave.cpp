#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_RespawnWave.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Containers/UnrealString.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "Hooks.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortRespawnWave, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortRespawnWave)

// The shortest respawn time the override answers, as CreativeRespawnWave's clamps it (12.50 0x1AA4100: maxss with 1e-8):
// the controller's respawn timer would take 0 for no timer at all.
static constexpr float MinRespawnTime = 1e-8f;
// How far a wave's launch may be ahead of the world time when its timer runs: the timer manager and the server's world
// time count the same seconds in floats, so a wave launches at its own timer even when the two differ in the last bits.
static constexpr float WaveLaunchTolerance = 0.01f;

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
    const float Now = GameState->GetServerWorldTimeSeconds();
    const uint8_t Team = static_cast<uint8_t>(PlayerState->TeamIndex);
    const TWeakObjectPtr<AFortPlayerStateAthena> WeakPlayerState(PlayerState);
    TStructArray<FFortAthenaMutator_RespawnWaveTeamData>& Waves = GetMember_WaveDataArray();
    int32_t OpenWave = -1;
    for (int32_t Index = 0; Index < Waves.Num(); ++Index)
    {
        FFortAthenaMutator_RespawnWaveTeamData& Wave = Waves[Index];
        const bool bOpen = Wave.TimeStamp() > Now && Wave.Team() == Team;
        const int32_t PlayerIndex = Wave.PlayerStates.Find(WeakPlayerState);
        if (PlayerIndex >= 0 && bOpen)
        {
            OutRespawnTime = FMath::Max(Wave.TimeStamp() - Now, MinRespawnTime);
            return 2;
        }
        if (PlayerIndex >= 0)
        {
            // A wave that launched (or of the team the player was on) before this death.
            Wave.PlayerStates.RemoveAt(PlayerIndex);
        }
        if (bOpen && OpenWave < 0)
        {
            OpenWave = Index;
        }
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
        for (const TWeakObjectPtr<AFortPlayerStateAthena>& PlayerState : static_cast<TArray<TWeakObjectPtr<AFortPlayerStateAthena>>&>(Wave.PlayerStates))
        {
            Players += PlayerState.IsValid() ? 1 : 0;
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
    const bool bLaunchedStripped = LaunchedFunction && (Finder::StrippedBodyCall(LaunchedFunction, &Finder::IsStubFunction) || (LaunchedTarget && Finder::IsStubFunction(LaunchedTarget)));
    if (bLaunchedStripped)
    {
        LaunchedFunction->SetNativeFunc(&execOnWaveLaunched);
    }
    UE_LOG(LogFortRespawnWave, Log, TEXT("Finder: AFortAthenaMutator_RespawnWave's FortGameStateAthena_GetRespawnTimeOverride (slot 0x%X) is stripped, restored (OnWaveLaunched's exec %s)"), Index,
        bLaunchedStripped ? TEXT("restored") : TEXT("left alone"));
#endif
}
