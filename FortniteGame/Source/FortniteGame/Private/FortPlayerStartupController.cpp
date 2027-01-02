#include "pch.h"
#include "FortPlayerStartupController.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/GameMode.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameSession.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Online/FortGameSession.h"
#include "Online/FortPartyBeaconHost.h"
#include "Player/FortPlayerControllerZone.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerStartupController, Log, All);

// NumPlayersReady (21.40's int after DestroyImmediately; 11.20 +0x23C), which the build doesn't reflect: read from
// its own GetNumPlayersCurrentlyReady exec (11.20 CL-10297577 0x220D720: mov eax, [rcx+23Ch]; mov [r8], eax). 0
// until found.
static int32_t NumPlayersReadyOffset = 0;
// The controller whose OnAllPlayersLoadedIn has run: it starts the holding area's last countdown once (21.40's game
// mode clears its own check the same way, AFortGameModeZone::CheckForAllPlayersIn returning true).
static TWeakObjectPtr<AFortPlayerStartupController> AllLoadedInController;

// The stripped OnAllPlayersLoadedIn: the only function with its log line, and nothing left in it but that log call
// (11.20 0x1876820). A build where it still has its body keeps it.
static uintptr_t FindOnAllPlayersLoadedIn()
{
    uintptr_t Found = 0;
    int32_t Matches = 0;
    for (const uintptr_t Ref : Finder::StringRefs(L"AFortPlayerStartupController::OnAllPlayersLoadedIn() called!"))
    {
        const uintptr_t Function = Finder::FunctionStart(Ref);
        const uintptr_t End = Function ? Finder::FunctionEnd(Function) : 0;
        if (End && Function != Found)
        {
            Found = Function;
            ++Matches;
        }
    }
    if (Matches != 1)
    {
        return 0;
    }
    const uintptr_t End = Finder::FunctionEnd(Found);
    if (End - Found > 0x80 || Finder::DirectCalls(Found, End).size() != 1)
    {
        UE_LOG(LogFort, Log, TEXT("Hook AFortPlayerStartupController::OnAllPlayersLoadedIn: the build has its body (0x%llX), kept"), Found);
        return 0;
    }
    return Found;
}

// mov eax, [rcx+disp32]; mov [r8], eax: the int the exec returns.
static int32_t FindNumPlayersReadyOffset(UFunction* Function)
{
    const uintptr_t Exec = Function ? Finder::Unthunk(reinterpret_cast<uintptr_t>(Function->GetNativeFunc())) : 0;
    if (!Exec || !Finder::IsReadable(reinterpret_cast<const void*>(Exec), 0x40))
    {
        return 0;
    }
    const uint8_t* Code = reinterpret_cast<const uint8_t*>(Exec);
    for (int32_t Index = 0; Index + 9 <= 0x40; ++Index)
    {
        if (Code[Index] == 0x8B && Code[Index + 1] == 0x81 && Code[Index + 6] == 0x41 && Code[Index + 7] == 0x89 && Code[Index + 8] == 0x00)
        {
            return *reinterpret_cast<const int32_t*>(Code + Index + 2);
        }
        if (Code[Index] == 0xC3)
        {
            break;
        }
    }
    return 0;
}

void AFortPlayerStartupController::Hook()
{
    if (const uintptr_t Function = FindOnAllPlayersLoadedIn())
    {
        Hooks::Detour(L"AFortPlayerStartupController::OnAllPlayersLoadedIn", reinterpret_cast<void*>(Function), &OnAllPlayersLoadedInHK, &OnAllPlayersLoadedInOG);
    }
}

void AFortPlayerStartupController::HookNatives()
{
    if (!OnAllPlayersLoadedInOG || !StaticClass())
    {
        return;
    }
    NumPlayersReadyOffset = FindNumPlayersReadyOffset(FindStaticFunction_GetNumPlayersCurrentlyReady());
    if (NumPlayersReadyOffset <= 0 || NumPlayersReadyOffset >= static_cast<int32_t>(StaticClass()->GetStructureSize()))
    {
        NumPlayersReadyOffset = 0;
        UE_LOG(LogFort, Error, TEXT("Finder: AFortPlayerStartupController::NumPlayersReady not found in GetNumPlayersCurrentlyReady"));
        return;
    }
    UE_LOG(LogFort, Log, TEXT("Finder: AFortPlayerStartupController::NumPlayersReady +0x%X"), NumPlayersReadyOffset);

    // Both share the build's empty exec with other functions: each gets a native of its own.
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        return;
    }
    if (UFunction* Function = FindStaticFunction_GetNumPlayersExpected())
    {
        Function->SetNativeFunc(&execGetNumPlayersExpected);
    }
    if (UFunction* Function = FindStaticFunction_GetNumPlayersStillWaitingFor())
    {
        Function->SetNativeFunc(&execGetNumPlayersStillWaitingFor);
    }
    UE_LOG(LogFort, Log, TEXT("Hook AFortPlayerStartupController::GetNumPlayersExpected, GetNumPlayersStillWaitingFor: native"));
    HookTick();
}

// Tick keeps only the client's half (14.60 CL-14786821 0x2723A50, slot 0x8B; 11.31 0x1A4EDB0, 12.60 0x1F49AC0, 14.50
// 0x2707610, 16.20 0x492EA48, 21.40 0x149FE9750): Super, then DomeMeshComponent's "Erode" parameter from ContainmentTimer
// and ErodeShieldTime. Nothing in those builds counts ContainmentTimer down or destroys the controller, so the dome
// stayed up for the whole match (#1312). The function is the one with that parameter's name, in the actors' Tick slot,
// which AGameMode::Tick's log line gives.
void AFortPlayerStartupController::HookTick()
{
    UObject* const ClassDefault = StaticClass()->GetDefaultObject(false);
    UObject* const GameModeDefault = AGameMode::StaticClass() ? AGameMode::StaticClass()->GetDefaultObject(false) : nullptr;
    void** const VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
    void** const GameModeVTable = GameModeDefault ? *reinterpret_cast<void***>(GameModeDefault) : nullptr;
    const std::vector<uintptr_t> GameModeRefs = Finder::StringRefs(L"GameMode returned ReadyToStartMatch");
    const uintptr_t GameModeTick = GameModeRefs.size() == 1 ? Finder::FunctionStart(GameModeRefs[0]) : 0;
    const int32_t TickIndex = GameModeTick ? Finder::VTableIndex(GameModeVTable, reinterpret_cast<void*>(GameModeTick), 0x200) : -1;
    bool bErodesShield = false;
    for (const uintptr_t Ref : Finder::StringRefs(L"Erode"))
    {
        const uintptr_t Function = Finder::FunctionStart(Ref);
        bErodesShield = bErodesShield || (VTable && TickIndex >= 0 && Function && reinterpret_cast<uintptr_t>(VTable[TickIndex]) == Function);
    }
    if (!bErodesShield || !Member_ContainmentTimer.IsAvailable() || !Member_DelayAfterFirstInTime.IsAvailable())
    {
        UE_LOG(LogFort, Warning, TEXT("Finder: AFortPlayerStartupController::Tick not restored (Tick slot %d), so a holding dome stays up"), TickIndex);
        return;
    }
    Hooks::SwapVTable(L"AFortPlayerStartupController::Tick", VTable, TickIndex, reinterpret_cast<void*>(&TickHK), reinterpret_cast<void**>(&TickOG));
}

void AFortPlayerStartupController::TickHK(AFortPlayerStartupController* This, float DeltaTime)
{
    TickOG(This, DeltaTime);
    This->Tick(DeltaTime);
}

void AFortPlayerStartupController::Tick(float DeltaTime)
{
#if WITH_SERVER_CODE
    // Zero until the first player is in (OnPlayerLoadedIn).
    if (Role != ROLE_Authority || ContainmentTimer <= 0.0f || IsPendingKill())
    {
        return;
    }
    ContainmentTimer = FMath::Max(ContainmentTimer - DeltaTime, 0.0f);
    if (ContainmentTimer > 0.0f)
    {
        return;
    }
    // Best guess for Epic's end of the holding time: the controller, whose DomeMesh is the shield, is destroyed, as
    // Mission_PlayerHoldingArea itself does to skip the bubble (HandleMissionEvent_SkipHoldingBubble: K2_DestroyActor).
    // HandlePlayerStartupControllerDestroyed isn't called: it undoes what HandlePlayerStartupControllerCreated blocks,
    // which nothing calls either.
    UE_LOG(LogFortPlayerStartupController, Log, TEXT("AFortPlayerStartupController: the holding time is over, %s goes"), *GetName());
    Destroy();
#endif
}

bool AFortPlayerStartupController::IsRestored()
{
    return OnAllPlayersLoadedInOG && NumPlayersReadyOffset > 0;
}

AFortPlayerStartupController* AFortPlayerStartupController::Find(UWorld* World)
{
    if (!World || !StaticClass())
    {
        return nullptr;
    }
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(World, StaticClass()))
    {
        if (Actor && !Actor->IsPendingKill())
        {
            return static_cast<AFortPlayerStartupController*>(Actor);
        }
    }
    return nullptr;
}

int32_t* AFortPlayerStartupController::NumPlayersReadyPtr() const
{
    return NumPlayersReadyOffset > 0 ? reinterpret_cast<int32_t*>(reinterpret_cast<uintptr_t>(this) + NumPlayersReadyOffset) : nullptr;
}

int32_t AFortPlayerStartupController::GetNumPlayersCurrentlyReady() const
{
    const int32_t* NumPlayersReady = NumPlayersReadyPtr();
    return NumPlayersReady ? *NumPlayersReady : 0;
}

int32_t AFortPlayerStartupController::GetNumPlayersExpected() const
{
#if WITH_SERVER_CODE
    UWorld* World = GetWorld();
    AGameModeBase* GameMode = World ? World->GetAuthGameMode() : nullptr;
    if (!GameMode)
    {
        return 0;
    }
    // Epic's: the players the matchmaking service reserved a place for on the game session's reservation beacon, what
    // AFortGameModeZone::CheckForAllPlayersIn (11.20 0x17D7800) waits for the players loaded in to reach (its
    // NumParticipatingPlayers, 0x17E1FA0: the beacon's consumed reservations).
    int32_t Reserved = 0;
    AFortGameSession* Session = AFortGameSession::HasReservationBeacon() ? Cast<AFortGameSession>(reinterpret_cast<UObject*>(static_cast<AGameSession*>(GameMode->GameSession))) : nullptr;
    APartyBeaconHost* Beacon = Session && APartyBeaconHost::IsReflected() ? static_cast<APartyBeaconHost*>(Session->ReservationBeaconHost) : nullptr;
    if (UPartyBeaconState* State = Beacon ? static_cast<UPartyBeaconState*>(Beacon->State) : nullptr)
    {
        const TStructArray<FPartyReservation>& Reservations = State->GetMember_Reservations();
        for (int32_t Index = 0; Index < Reservations.Num(); ++Index)
        {
            Reserved += Reservations[Index].GetMember_PartyMembers().Num();
        }
    }
    // Core's clients join without a reservation: the players who have logged in (a connection's id is set at its login,
    // so those still loading the map count too).
    int32_t LoggedIn = 0;
    UNetDriver* Driver = UNetConnection::HasPlayerID() ? World->GetNetDriver() : nullptr;
    if (Driver)
    {
        for (UNetConnection* Connection : static_cast<TArray<UNetConnection*>&>(Driver->ClientConnections))
        {
            if (Connection && Connection->PlayerID.IsValid())
            {
                ++LoggedIn;
            }
        }
    }
    return FMath::Max(Reserved, LoggedIn);
#else
    return 0;
#endif
}

int32_t AFortPlayerStartupController::GetNumPlayersStillWaitingFor() const
{
    return FMath::Max(GetNumPlayersExpected() - GetNumPlayersCurrentlyReady(), 0);
}

void AFortPlayerStartupController::SetNumPlayersReady(int32_t NumPlayers)
{
#if WITH_SERVER_CODE
    if (int32_t* NumPlayersReady = Role == ROLE_Authority ? NumPlayersReadyPtr() : nullptr)
    {
        *NumPlayersReady = NumPlayers;
    }
#endif
}

void AFortPlayerStartupController::OnPlayerLoadedIn(AFortPlayerController* NewPlayerPC)
{
#if WITH_SERVER_CODE
    // Epic's caller, AFortGameModeZone::AddKnownPlayer (21.40 0x149E0AEA0), set NumPlayersReady just before; the body
    // after 21.40's authority check is stripped (0x149FDD4D0). The holding area has bound StartCommencing by then (its
    // InitMission runs on NewPlayerHasBegunPlay, which AddKnownPlayer sends first).
    // Epic's own all-in trigger is not this count but AFortGameModeZone::Tick (21.40 0x149E47060, 12.61 0xFFFF80099AED3400,
    // intact) -> CheckForAllPlayersIn (0x149E11650; 12.61 0xFFFF80099AEB23B0) -> OnAllPlayersLoadedIn, run only while
    // bWaitForAllPlayers is set, and that and the PlayerStartupController weak pointer are set only by
    // AFortGameModeZone::SetPlayerStartupController (21.40 0x149E40D00), whose caller is compiled out of every client
    // (21.40 has no code reference; 7.40 keeps only its log string; 12.00/12.61 not even that). Restoring it is not done:
    // CheckForAllPlayersIn waits for KnownPlayerUniqueNetIds.Num() == GetNumParticipatingPlayers (0x149E24270: the
    // reservation beacon's consumed reservations), which Core's clients never make (they join without a reservation), so
    // the dome would never drop, or could drop at 0 known players where a session's settings let it. Core's count
    // against max(reserved, logged in) stays the all-in decision.
    const int32_t* NumPlayersReady = NumPlayersReadyPtr();
    if (!NumPlayersReady || !NewPlayerPC || Role != ROLE_Authority)
    {
        return;
    }
    if (UFunction* Function = FindStaticFunction_OnPlayerLoadedIn_BP())
    {
        Reflection::FParams Params(Function, true);
        Params.Set(L"NewPlayerPC", NewPlayerPC);
        Params.Call(this);
    }
    // The first player in starts the holding time, as it starts the holding area's own timer (InitCountdownTimer with the
    // same DelayAfterFirstInTime). Only where Tick runs it down.
    if (TickOG && ContainmentTimer <= 0.0f && AllLoadedInController.Get() != this)
    {
        ContainmentTimer = DelayAfterFirstInTime;
    }
    const int32_t Expected = GetNumPlayersExpected();
    UE_LOG(LogFortPlayerStartupController, Log, TEXT("AFortPlayerStartupController::OnPlayerLoadedIn() %s (%i / %i)"), *NewPlayerPC->GetName(), *NumPlayersReady, Expected);
    if (*NumPlayersReady >= Expected && AllLoadedInController.Get() != this)
    {
        OnAllPlayersLoadedIn();
    }
#endif
}

void AFortPlayerStartupController::OnAllPlayersLoadedIn()
{
    OnAllPlayersLoadedInHK(this);
}

void AFortPlayerStartupController::OnAllPlayersLoadedInHK(AFortPlayerStartupController* This)
{
    // The build's own log line.
    OnAllPlayersLoadedInOG(This);
#if WITH_SERVER_CODE
    if (!This || This->Role != ROLE_Authority || AllLoadedInController.Get() == This)
    {
        return;
    }
    AllLoadedInController = This;
    if (UFunction* Function = FindStaticFunction_OnAllPlayersLoadedIn_BP())
    {
        This->ProcessEvent(Function, nullptr);
    }
    This->DropContainmentTimeToAllInCountdownTime();
#endif
}

void AFortPlayerStartupController::DropContainmentTimeToAllInCountdownTime()
{
#if WITH_SERVER_CODE
    // 21.40's: the dome's remaining time comes down to the all-in countdown, and the holding area (bound in its
    // InitMission) runs StartCommencing: "Launching soon", AllInCountdownTime, then ActivatePrimary.
    if (ContainmentTimer > AllInCountdownTime)
    {
        ContainmentTimer = AllInCountdownTime;
    }
    UE_LOG(LogFortPlayerStartupController, Log, TEXT("AFortPlayerStartupController: all players are in, the all-in countdown (%.0f s) starts"), AllInCountdownTime);
    if (UFunction* Function = FindStaticFunction_HandleAllInCountdownInitiated())
    {
        ProcessEvent(Function, nullptr);
    }
    const FMulticastScriptDelegate& AllInCountdownInitiated = OnAllInCountdownInitiated;
    AllInCountdownInitiated.ProcessMulticastDelegate(nullptr);
#endif
}

DEFINE_FUNCTION(AFortPlayerStartupController::execGetNumPlayersExpected)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<int32_t*>(RESULT_PARAM) = static_cast<AFortPlayerStartupController*>(Context)->GetNumPlayersExpected();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortPlayerStartupController::execGetNumPlayersStillWaitingFor)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<int32_t*>(RESULT_PARAM) = static_cast<AFortPlayerStartupController*>(Context)->GetNumPlayersStillWaitingFor();
    P_NATIVE_END;
}
