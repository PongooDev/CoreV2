#include "pch.h"
#include "STW/FortGameStateBoss.h"
#include "Building/BuildingActor.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Missions/FortMission.h"
#include "Pawns/FortAIPawn.h"
#include "Pawns/FortPawn.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

DEFINE_LOG_CATEGORY_STATIC(LogFortBossFight, Log, All);

namespace
{
    // 21.40's AFortGameStateBoss::FightStats (FFortBossFightStats) and bSentAnalytics. Kept here: the old builds' class
    // has 0x10 unreflected bytes of its own, and what they hold isn't known.
    struct FBossFight
    {
        TWeakObjectPtr<AFortGameStateBoss> GameState;
        float StartTime = 0.0f;
        bool bSentAnalytics = false;
        int32_t LoggedEvents = 0;
    };
}

static FBossFight Fight;

static FBossFight& GetFight(AFortGameStateBoss* GameState)
{
    if (Fight.GameState.Get() != GameState)
    {
        Fight = FBossFight();
        Fight.GameState = GameState;
    }
    return Fight;
}

void AFortGameStateBoss::CountPlayers(int32_t& OutPlayersAlive, int32_t& OutTotalPlayers) const
{
    OutPlayersAlive = 0;
    OutTotalPlayers = 0;
    const UWorld* const World = GetWorld();
    if (!World)
    {
        return;
    }
    for (FConstPlayerControllerIterator Iterator = World->GetPlayerControllerIterator(); Iterator; ++Iterator)
    {
        AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Iterator->Get()));
        if (!PlayerController)
        {
            continue;
        }
        ++OutTotalPlayers;
        AFortPawn* Pawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(PlayerController->Pawn)));
        OutPlayersAlive += Pawn && !Pawn->IsDead() ? 1 : 0;
    }
}

void AFortGameStateBoss::BossSpawned()
{
#if WITH_SERVER_CODE
    FBossFight& Current = GetFight(this);
    UWorld* World = GetWorld();
    Current.StartTime = World ? World->GetTimeSeconds() : 0.0f;
    Current.bSentAnalytics = false;
    int32_t PlayersAlive = 0;
    int32_t TotalPlayers = 0;
    CountPlayers(PlayersAlive, TotalPlayers);
    UE_LOG(LogFortBossFight, Log, TEXT("BossSpawned: the fight starts at %.1f, difficulty %.1f, %d of %d player(s) alive"), Current.StartTime,
        static_cast<float>(GameDifficulty), PlayersAlive, TotalPlayers);
#endif
}

void AFortGameStateBoss::BossKilled(const AController* InstigatingController)
{
#if WITH_SERVER_CODE
    if (InstigatingController)
    {
        UE_LOG(LogFortBossFight, Log, TEXT("BossKilled: by %s"), *InstigatingController->GetName());
    }
    SendAnalytics(TEXT("BossKilled"));
#endif
}

void AFortGameStateBoss::AllPlayersDied()
{
#if WITH_SERVER_CODE
    SendAnalytics(TEXT("AllPlayersDied"));
#endif
}

// Epic sent the fight's stats to its analytics here, once per fight. Core has no such service, so they go to the log.
void AFortGameStateBoss::SendAnalytics(const wchar_t* Outcome)
{
    FBossFight& Current = GetFight(this);
    if (Current.bSentAnalytics)
    {
        return;
    }
    Current.bSentAnalytics = true;
    UWorld* World = GetWorld();
    int32_t PlayersAlive = 0;
    int32_t TotalPlayers = 0;
    CountPlayers(PlayersAlive, TotalPlayers);
    UE_LOG(LogFortBossFight, Log, TEXT("%s: after %.1f s, %d of %d player(s) alive"), Outcome, (World ? World->GetTimeSeconds() : 0.0f) - Current.StartTime,
        PlayersAlive, TotalPlayers);
}

// The boss's weak points and horns are buildings attached to his pawn (the Storm King's BGA_DUDEBRO_WeakPoint, _Horn); the
// 0/0 ones are his building blockers.
FString AFortGameStateBoss::DescribeBossParts() const
{
    FString Parts;
    const TArray<AActor*> Buildings = UGameplayStatics::GetAllActorsOfClass(this, ABuildingActor::StaticClass());
    for (int32_t Index = 0; Index < Buildings.Num(); ++Index)
    {
        Reflection::FParams Params(Buildings[Index]->FindFunction(FName(L"GetAttachParentActor", FNAME_Find)), true);
        AActor* Parent = Params.Call(Buildings[Index]) ? Params.Take<AActor*>(L"ReturnValue") : nullptr;
        if (!Cast<AFortAIPawn>(Parent))
        {
            continue;
        }
        const ABuildingActor* Part = static_cast<ABuildingActor*>(Buildings[Index]);
        Parts += FString::Printf(TEXT("%s%.0f/%.0f"), Parts.IsEmpty() ? TEXT("; parts' health ") : TEXT(", "), Part->GetHealth(), Part->GetMaxHealth());
    }
    return Parts;
}

void AFortGameStateBoss::LogMissionEvent(const AFortMission* Mission, const FFortMissionEvent& MissionEvent)
{
#if WITH_SERVER_CODE
    UWorld* World = Mission && bHasBossGameState ? Mission->GetWorld() : nullptr;
    AFortGameStateBoss* GameState = World ? Cast<AFortGameStateBoss>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    constexpr int32_t MaxLoggedEvents = 500;
    if (!GameState || GetFight(GameState).LoggedEvents >= MaxLoggedEvents)
    {
        return;
    }
    ++Fight.LoggedEvents;
    const FString EventType = MissionEvent.EventType.ToString();
    const bool bPartEvent = EventType.StartsWith(TEXT("Weakpoint")) || EventType.StartsWith(TEXT("Horn")) || EventType == TEXT("DBNOBegin");
    UE_LOG(LogFortBossFight, Log, TEXT("%s: mission event %s%s"), *Mission->GetName(), *EventType, bPartEvent ? *GameState->DescribeBossParts() : TEXT(""));
#endif
}

DEFINE_FUNCTION(AFortGameStateBoss::execBossSpawned)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortGameStateBoss*>(Context)->BossSpawned();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortGameStateBoss::execBossKilled)
{
    // 11.20 (CL-10297577 0x20E3040) passes who killed him, with what and the damage's tags.
    static const bool bHasInstigator = StaticFunction_BossKilled()->FindPropertyByName(FName(L"InstigatingController", FNAME_Find)) != nullptr;
    const AController* Z_Param_InstigatingController = nullptr;
    if (bHasInstigator)
    {
        P_GET_OBJECT(AController, Z_Param_InstigatingControllerParam);
        P_GET_OBJECT(AActor, Z_Param_DamageCausingActor);
        P_GET_STRUCT(FGameplayTagContainer, Z_Param_DamageTags);
        Z_Param_InstigatingController = Z_Param_InstigatingControllerParam;
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortGameStateBoss*>(Context)->BossKilled(Z_Param_InstigatingController);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortGameStateBoss::execAllPlayersDied)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortGameStateBoss*>(Context)->AllPlayersDied();
    P_NATIVE_END;
}

void AFortGameStateBoss::HookNatives()
{
    // 11.10 (CL-9901083): the three share one exec (0xA22DA0: P_FINISH and a jump to the shared empty function 0x3CB610),
    // in 11.01 (CL-9728272) too.
    bHasBossGameState = StaticClass() != nullptr;
    if (!bHasBossGameState)
    {
        return;
    }
    auto Restore = [](UFunction* Function, FNativeFuncPtr Exec, const wchar_t* Name)
    {
        if (!Function)
        {
            return;
        }
        // 11.20's BossKilled frees its tag parameter after the call, so the stub's call isn't its exec's last.
        if (!Finder::ExecRunsStub(Function) && !Finder::StrippedBodyCall(Function, &Finder::IsStubFunction))
        {
            UE_LOG(LogFort, Log, TEXT("Finder: AFortGameStateBoss::%s is native in this build"), Name);
            return;
        }
        Function->SetNativeFunc(Exec);
        UE_LOG(LogFort, Log, TEXT("Hook AFortGameStateBoss::%s: native"), Name);
    };
    Restore(FindStaticFunction_BossSpawned(), &execBossSpawned, TEXT("BossSpawned"));
    Restore(FindStaticFunction_BossKilled(), &execBossKilled, TEXT("BossKilled"));
    Restore(FindStaticFunction_AllPlayersDied(), &execAllPlayersDied, TEXT("AllPlayersDied"));
}
