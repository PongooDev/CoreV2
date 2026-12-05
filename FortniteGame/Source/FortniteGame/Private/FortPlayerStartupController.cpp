#include "pch.h"
#include "FortPlayerStartupController.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "Finder.h"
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

#include <algorithm>

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerStartupController, Log, All);

namespace
{
    // NumPlayersReady (21.40's int after DestroyImmediately; 11.20 +0x23C), which the build doesn't reflect: read from
    // its own GetNumPlayersCurrentlyReady exec (11.20 CL-10297577 0x220D720: mov eax, [rcx+23Ch]; mov [r8], eax). 0
    // until found.
    int32_t NumPlayersReadyOffset = 0;
    // The controller whose OnAllPlayersLoadedIn has run: it starts the holding area's last countdown once (21.40's game
    // mode clears its own check the same way, AFortGameModeZone::CheckForAllPlayersIn returning true).
    TWeakObjectPtr<AFortPlayerStartupController> AllLoadedInController;

    // The stripped OnAllPlayersLoadedIn: the only function with its log line, and nothing left in it but that log call
    // (11.20 0x1876820). A build where it still has its body keeps it.
    uintptr_t FindOnAllPlayersLoadedIn()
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
            Log::Info(L"Hook AFortPlayerStartupController::OnAllPlayersLoadedIn: the build has its body (0x{:X}), kept", Found);
            return 0;
        }
        return Found;
    }

    // mov eax, [rcx+disp32]; mov [r8], eax: the int the exec returns.
    int32_t FindNumPlayersReadyOffset(UFunction* Function)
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
        Log::Error(L"Finder: AFortPlayerStartupController::NumPlayersReady not found in GetNumPlayersCurrentlyReady");
        return;
    }
    Log::Info(L"Finder: AFortPlayerStartupController::NumPlayersReady +0x{:X}", NumPlayersReadyOffset);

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
    Log::Info(L"Hook AFortPlayerStartupController::GetNumPlayersExpected, GetNumPlayersStillWaitingFor: native");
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
    return std::max(Reserved, LoggedIn);
#else
    return 0;
#endif
}

int32_t AFortPlayerStartupController::GetNumPlayersStillWaitingFor() const
{
    return std::max(GetNumPlayersExpected() - GetNumPlayersCurrentlyReady(), 0);
}

void AFortPlayerStartupController::OnPlayerLoadedIn(AFortPlayerControllerZone* NewPlayerPC)
{
#if WITH_SERVER_CODE
    // Core's call site: AFortWorldManager::SendNewPlayerEventHK, the moment the game sends the player's NewPlayer and
    // NewPlayerHasBegunPlay mission events (client and server have both finished loading). Epic's caller was stripped
    // with the rest of the class's server code; the holding area has bound StartCommencing by then (its InitMission
    // runs on NewPlayerHasBegunPlay).
    int32_t* NumPlayersReady = NumPlayersReadyPtr();
    if (!NumPlayersReady || !NewPlayerPC || Role != ROLE_Authority)
    {
        return;
    }
    ++*NumPlayersReady;
    if (UFunction* Function = FindStaticFunction_OnPlayerLoadedIn_BP())
    {
        Reflection::FParams Params(Function, true);
        Params.Set(L"NewPlayerPC", NewPlayerPC);
        Params.Call(this);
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
