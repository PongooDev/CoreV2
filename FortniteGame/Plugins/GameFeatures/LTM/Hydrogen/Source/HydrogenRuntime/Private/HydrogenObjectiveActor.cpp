#include "pch.h"
#include "HydrogenObjectiveActor.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortAthenaMutator_Hydrogen.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortLTMHydrogen, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortLTMHydrogen)

#if WITH_SERVER_CODE
// The class reflects no handle for the capture's loop.
static TMap<TWeakObjectPtr<AHydrogenObjectiveActor>, FTimerHandle> CaptureTimerHandles;
#endif
// The build's own, 14.20 0x130FF80: the parent's, then what only a client does.
static void (*HydrogenObjectiveBeginPlay)(AHydrogenObjectiveActor* This) = nullptr;

bool AHydrogenObjectiveActor::IsAvailable()
{
    return StaticClass() && FTeamPlayerCountEntry::IsAvailable() && Member_bIsActive.IsAvailable() && Member_bIsInStormShield.IsAvailable() && Member_bBeenCaptured.IsAvailable()
        && Member_OwningTeam.IsAvailable() && Member_PreviousOwningTeam.IsAvailable() && Member_CapturingTeam.IsAvailable() && Member_CaptureProgress.IsAvailable()
        && Member_HydrogenCaptureStateEnum.IsAvailable() && Member_NumberOfPlayersOnPoint.IsAvailable() && Member_NumberOfTeamsOnPoint.IsAvailable()
        && Member_MaxPlayerMultiplier.IsAvailable() && Member_UpdateTime.IsAvailable() && Member_CheckForStormRate.IsAvailable() && Member_CheckForStormTimerHandle.IsAvailable()
        && Member_TeamsOnPoint.IsAvailable() && Member_TeamsOnCapturePoint.IsAvailable() && Member_CaptureProgressGoal.IsAvailable() && Member_AmountOfGainEveryLoop.IsAvailable()
        && Member_CaptureProgressAdditionalPlayersMultiplier.IsAvailable() && Member_PathGameplayTags.IsAvailable() && Member_CaptureCollisionComponent.IsAvailable()
        && FindStaticFunction_SetActive() && FindStaticFunction_CheckForStorm() && FindStaticFunction_ProcessOverlap() && FindStaticFunction_OnOverlapBegin()
        && FindStaticFunction_OnComponentBeginOverlap() && FindStaticFunction_OnRep_OwningTeam() && FindStaticFunction_OnRep_HydrogenCaptureStateEnum()
        && FindStaticFunction_OnRep_TeamsOnCapturePoint() && FindStaticFunction_OnRep_bIsActive();
}

TArray<AFortPlayerPawnAthena*> AHydrogenObjectiveActor::GetPlayersOnPoint(bool bIncludeDowned) const
{
    TArray<AFortPlayerPawnAthena*> Players;
#if WITH_SERVER_CODE
    AGameStateBase* const GameState = GetWorld() ? GetWorld()->GetGameState() : nullptr;
    const UPrimitiveComponent* const Collision = CaptureCollisionComponent;
    for (APlayerState* const State : GameState ? static_cast<TArray<APlayerState*>&>(GameState->PlayerArray) : TArray<APlayerState*>())
    {
        const AController* const Controller = State ? State->GetOwningController() : nullptr;
        AFortPlayerPawnAthena* const Pawn = Controller ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(Controller->GetPawn())) : nullptr;
        if (!Pawn || Pawn->IsDead() || (Pawn->bIsDBNO && !bIncludeDowned))
        {
            continue;
        }
        const AActor* const PawnActor = reinterpret_cast<const AActor*>(Pawn);
        if (Collision ? Collision->IsOverlappingActor(PawnActor) : IsOverlappingActor(PawnActor))
        {
            Players.Add(Pawn);
        }
    }
#endif
    return Players;
}

void AHydrogenObjectiveActor::SetCaptureState(EHydrogenCaptureStateEnum NewState)
{
#if WITH_SERVER_CODE
    if (HydrogenCaptureStateEnum == NewState)
    {
        return;
    }
    HydrogenCaptureStateEnum = NewState;
    ProcessEvent(FindStaticFunction_OnRep_HydrogenCaptureStateEnum(), nullptr);
    ForceNetUpdate();
#endif
}

void AHydrogenObjectiveActor::SetTeamsOnPoint(const TArray<uint8_t>& Teams, const TArray<int32_t>& Counts)
{
#if WITH_SERVER_CODE
    TStructArray<FTeamPlayerCountEntry>& Entries = TeamsOnCapturePoint;
    int32_t NumPlayers = 0;
    bool bChanged = Entries.Num() != Teams.Num();
    for (int32_t Index = 0; Index < Teams.Num(); ++Index)
    {
        NumPlayers += Counts[Index];
        bChanged = bChanged || Entries[Index].Team != Teams[Index] || Entries[Index].PlayerCount != Counts[Index];
    }
    NumberOfPlayersOnPoint = NumPlayers;
    NumberOfTeamsOnPoint = Teams.Num();
    if (!bChanged)
    {
        return;
    }
    TeamsOnPoint = Teams;
    Entries.Empty();
    for (int32_t Index = 0; Index < Teams.Num(); ++Index)
    {
        FTeamPlayerCountEntry& Entry = Entries.AddDefaulted();
        Entry.Team = Teams[Index];
        Entry.PlayerCount = Counts[Index];
    }
    ProcessEvent(FindStaticFunction_OnRep_TeamsOnCapturePoint(), nullptr);
    ForceNetUpdate();
#endif
}

void AHydrogenObjectiveActor::SetOwningTeam(uint8_t NewTeam)
{
#if WITH_SERVER_CODE
    const uint8_t OldTeam = OwningTeam;
    if (OldTeam == NewTeam)
    {
        return;
    }
    PreviousOwningTeam = OldTeam;
    OwningTeam = NewTeam;
    // OnCapturePointChange's listeners (0x1315110) are told of a first capture by bBeenCaptured.
    bBeenCaptured = bBeenCaptured || NewTeam != NoTeam;
    ForceNetUpdate();
    ProcessEvent(FindStaticFunction_OnRep_OwningTeam(), nullptr);
    if (AFortAthenaMutator_Hydrogen* const Mutator = AFortAthenaMutator_Hydrogen::GetCurrent(this))
    {
        Mutator->OwningTeamChange(this, NewTeam, OldTeam);
    }
#endif
}

void AHydrogenObjectiveActor::ProcessOverlap(AActor* OtherActor)
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    if (Role != ROLE_Authority || !World || !bIsActive || !Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(OtherActor)))
    {
        return;
    }
    for (auto It = CaptureTimerHandles.CreateIterator(); It; ++It)
    {
        if (!It.Key().IsValid())
        {
            It.RemoveCurrent();
        }
    }
    FTimerHandle& Handle = CaptureTimerHandles.FindOrAdd(TWeakObjectPtr<AHydrogenObjectiveActor>(this));
    if (!Handle.IsValid())
    {
        World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateUObject(this, &AHydrogenObjectiveActor::UpdateCapture), FMath::Max(static_cast<float>(UpdateTime), 0.05f), true, 0.05f);
    }
#endif
}

void AHydrogenObjectiveActor::OnComponentBeginOverlap(AActor* OverlappedActor, AActor* OtherActor)
{
    ProcessOverlap(OtherActor);
}

void AHydrogenObjectiveActor::UpdateCapture()
{
#if WITH_SERVER_CODE
    // Core's best guess at the stripped loop, from the members it left behind: every UpdateTime seconds a team alone on the
    // point adds AmountOfGainEveryLoop, more for each further player up to MaxPlayerMultiplier. What another team had put in
    // goes first (Erasing), and the owner keeps the point until the new team has all of CaptureProgressGoal.
    TArray<uint8_t> Teams;
    TArray<int32_t> Counts;
    for (const AFortPlayerPawnAthena* const Pawn : bIsActive ? GetPlayersOnPoint() : TArray<AFortPlayerPawnAthena*>())
    {
        const AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Pawn->PlayerState)));
        if (!State)
        {
            continue;
        }
        const uint8_t Team = static_cast<uint8_t>(State->TeamIndex);
        int32_t Index = Teams.Find(Team);
        if (Index == INDEX_NONE)
        {
            Index = Teams.Add(Team);
            Counts.Add(0);
        }
        ++Counts[Index];
    }
    SetTeamsOnPoint(Teams, Counts);
    const AFortAthenaMutator_Hydrogen* const Mutator = AFortAthenaMutator_Hydrogen::GetCurrent(this);
    const float Goal = FMath::Max(CaptureProgressGoal.GetValueAtLevel(0.0f), 0.0001f);
    const EHydrogenCaptureStateEnum Rest = OwningTeam != NoTeam && CapturingTeam == OwningTeam && CaptureProgress >= Goal ? EHydrogenCaptureStateEnum::Captured : EHydrogenCaptureStateEnum::Idle;
    if (Teams.Num() == 0 || !Mutator || Mutator->bWinnerDeclared)
    {
        SetCaptureState(Rest);
        // A downed player who is revived on the point begins no new overlap.
        const bool bWaitForRevive = bIsActive && Mutator && !Mutator->bWinnerDeclared && GetPlayersOnPoint(true).Num() > 0;
        if (FTimerHandle* const Handle = bWaitForRevive ? nullptr : CaptureTimerHandles.Find(TWeakObjectPtr<AHydrogenObjectiveActor>(this)))
        {
            GetWorld()->GetTimerManager().ClearTimer(*Handle);
        }
        return;
    }
    if (Teams.Num() > 1)
    {
        SetCaptureState(EHydrogenCaptureStateEnum::Contested);
        return;
    }
    const uint8_t Team = Teams[0];
    if (Team == OwningTeam && Rest == EHydrogenCaptureStateEnum::Captured)
    {
        SetCaptureState(Rest);
        return;
    }
    const int32_t Players = FMath::Min(Counts[0], FMath::Max(static_cast<int32_t>(MaxPlayerMultiplier), 1));
    const float Gain = AmountOfGainEveryLoop.GetValueAtLevel(0.0f) * (1.0f + (Players - 1) * CaptureProgressAdditionalPlayersMultiplier.GetValueAtLevel(0.0f));
    if (CapturingTeam != Team && CaptureProgress > 0.0f)
    {
        CaptureProgress = FMath::Max(CaptureProgress - Gain, 0.0f);
        SetCaptureState(EHydrogenCaptureStateEnum::Erasing);
        ForceNetUpdate();
        return;
    }
    CapturingTeam = Team;
    CaptureProgress = FMath::Min(CaptureProgress + Gain, Goal);
    ForceNetUpdate();
    if (CaptureProgress < Goal)
    {
        SetCaptureState(EHydrogenCaptureStateEnum::Capturing);
        return;
    }
    const bool bNewOwner = OwningTeam != Team;
    SetCaptureState(EHydrogenCaptureStateEnum::Captured);
    SetOwningTeam(Team);
    if (bNewOwner)
    {
        const_cast<AFortAthenaMutator_Hydrogen*>(Mutator)->OnObjectiveCaptured(this, Team);
    }
#endif
}

void AHydrogenObjectiveActor::SetActive(bool bInIsActive)
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    if (Role != ROLE_Authority || !World || bIsActive == bInIsActive)
    {
        return;
    }
    if (!bInIsActive)
    {
        // The storm has the point: "NewTeam NOT FOUND - lost to storm" (OwningTeamChange, 0x13155A0).
        SetOwningTeam(NoTeam);
        CapturingTeam = NoTeam;
        CaptureProgress = 0.0f;
        SetTeamsOnPoint(TArray<uint8_t>(), TArray<int32_t>());
        SetCaptureState(EHydrogenCaptureStateEnum::Idle);
    }
    bIsActive = bInIsActive;
    ForceNetUpdate();
    ProcessEvent(FindStaticFunction_OnRep_bIsActive(), nullptr);
    // Who stands there already begins no overlap.
    const TArray<AFortPlayerPawnAthena*> Players = bInIsActive ? GetPlayersOnPoint() : TArray<AFortPlayerPawnAthena*>();
    if (Players.Num() > 0)
    {
        ProcessOverlap(reinterpret_cast<AActor*>(Players[0]));
    }
#endif
}

void AHydrogenObjectiveActor::CheckForStorm()
{
#if WITH_SERVER_CODE
    const AFortAthenaMutator_Hydrogen* const Mutator = AFortAthenaMutator_Hydrogen::GetCurrent(this);
    if (!Mutator || !Mutator->bStormActive)
    {
        return;
    }
    const bool bInside = Mutator->IsInStormShield(GetTransform().GetLocation());
    if (bIsInStormShield != bInside)
    {
        bIsInStormShield = bInside;
        ForceNetUpdate();
    }
    SetActive(bInside);
#endif
}

DEFINE_FUNCTION(AHydrogenObjectiveActor::execSetActive)
{
    P_GET_UBOOL(Z_Param_bInIsActive);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AHydrogenObjectiveActor*>(Context)->SetActive(Z_Param_bInIsActive);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AHydrogenObjectiveActor::execCheckForStorm)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AHydrogenObjectiveActor*>(Context)->CheckForStorm();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AHydrogenObjectiveActor::execProcessOverlap)
{
    P_GET_OBJECT(AActor, Z_Param_OtherActor);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AHydrogenObjectiveActor*>(Context)->ProcessOverlap(Z_Param_OtherActor);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AHydrogenObjectiveActor::execOnOverlapBegin)
{
    P_GET_OBJECT(UPrimitiveComponent, Z_Param_OverlappedComponent);
    P_GET_OBJECT(AActor, Z_Param_OtherActor);
    P_GET_OBJECT(UPrimitiveComponent, Z_Param_OtherComp);
    P_GET_PROPERTY(UIntProperty, Z_Param_OtherBodyIndex);
    P_GET_UBOOL(Z_Param_bFromSweep);
    // The last parameter, SweepResult, isn't needed: a FHitResult by reference, larger than Core has a type for.
    alignas(16) uint8_t SweepResultStorage[0x200] = {};
    P_STACK.StepCompiledInRef<UStructProperty, uint8_t>(SweepResultStorage);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AHydrogenObjectiveActor*>(Context)->ProcessOverlap(Z_Param_OtherActor);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AHydrogenObjectiveActor::execOnComponentBeginOverlap)
{
    P_GET_OBJECT(AActor, Z_Param_OverlappedActor);
    P_GET_OBJECT(AActor, Z_Param_OtherActor);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AHydrogenObjectiveActor*>(Context)->OnComponentBeginOverlap(Z_Param_OverlappedActor, Z_Param_OtherActor);
    P_NATIVE_END;
}

void AHydrogenObjectiveActor::BeginPlay()
{
    HydrogenObjectiveBeginPlay(this);
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return;
    }
    // The build's own ends by setting CaptureCollisionComponent, if the first component with the "CaptureCollision" tag is a
    // UShapeComponent; the search below is for one that isn't. Core's best guess at the stripped server half: nothing left in the
    // build calls WaitForMutator first. That (0x1316410) waits for the mutator, then binds the overlaps (0x1314C30) and loops the
    // stripped CheckForStorm on CheckForStormTimerHandle, a timer ActivateTheStormShield sets again.
    if (!static_cast<UPrimitiveComponent*>(CaptureCollisionComponent))
    {
        const FName CaptureCollision(L"CaptureCollision");
        for (UActorComponent* const Component : GetComponentsByClass(UPrimitiveComponent::StaticClass()))
        {
            if (Component && Component->ComponentHasTag(CaptureCollision))
            {
                CaptureCollisionComponent = static_cast<UPrimitiveComponent*>(Component);
                break;
            }
        }
    }
    ProcessEvent(FindStaticFunction_WaitForMutator(), nullptr);
#endif
}

void AHydrogenObjectiveActor::BeginPlayHK(AHydrogenObjectiveActor* This)
{
    This->BeginPlay();
}

void AHydrogenObjectiveActor::HookVTables()
{
#if WITH_SERVER_CODE
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    const int32_t Index = Natives::AFortAthenaMutator_BeginPlayIndex;
    if (!Default || Index < 0 || !FindStaticFunction_WaitForMutator() || !Finder::ExecRunsStub(FindStaticFunction_ProcessOverlap()))
    {
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    HydrogenObjectiveBeginPlay = reinterpret_cast<decltype(HydrogenObjectiveBeginPlay)>(VTable[Index]);
    Hooks::SwapVTable(L"AHydrogenObjectiveActor::BeginPlay", VTable, Index, reinterpret_cast<void*>(&BeginPlayHK));
#endif
}

void AHydrogenObjectiveActor::HookNatives()
{
#if WITH_SERVER_CODE
    // The execs are shared with many functions: each stripped one gets a native of its own.
    if (Finder::ExecRunsStub(FindStaticFunction_SetActive()))
    {
        FindStaticFunction_SetActive()->SetNativeFunc(&execSetActive);
    }
    if (Finder::ExecRunsStub(FindStaticFunction_CheckForStorm()))
    {
        FindStaticFunction_CheckForStorm()->SetNativeFunc(&execCheckForStorm);
    }
    if (Finder::ExecRunsStub(FindStaticFunction_ProcessOverlap()))
    {
        FindStaticFunction_ProcessOverlap()->SetNativeFunc(&execProcessOverlap);
    }
    if (Finder::ExecRunsStub(FindStaticFunction_OnOverlapBegin()))
    {
        FindStaticFunction_OnOverlapBegin()->SetNativeFunc(&execOnOverlapBegin);
    }
    if (Finder::ExecRunsStub(FindStaticFunction_OnComponentBeginOverlap()))
    {
        FindStaticFunction_OnComponentBeginOverlap()->SetNativeFunc(&execOnComponentBeginOverlap);
    }
#endif
}
