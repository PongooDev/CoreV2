#include "pch.h"
#include "Online/FortGameSession.h"
#include "Online/FortGameSessionDedicated.h"
#include "Online/FortPartyBeaconHost.h"
#include "Athena/FortGameModeAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "HAL/IConsoleManager.h"
#include "Hooks.h"
#include "Log.h"
#include "MeshNetworkSubsystem.h"
#include "Natives.h"
#include "Player/FortPlayerController.h"
#include "Quests/FortQuestManager.h"
#include "Templates/SharedPointer.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "Templates/UnrealTemplate.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogOnlineGame, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogOnlineGame)

namespace
{
    using FOnVerifyAuthComplete = void (*)(AFortGameSession* This, bool bWasSuccessful, const FAuthTokenMcp& AuthToken, const void* VerifyResponse, const FString& Error);

    // Each game session class's own OnVerifyAuthComplete (AFortGameSessionDedicated's override ends in a jump to
    // AFortGameSession's), by the class's vtable.
    struct FVerifyAuthOriginal
    {
        void** VTable = nullptr;
        FOnVerifyAuthComplete Original = nullptr;
    };
}

static void MarkKickedCall(UFortRegisteredPlayerInfo* PlayerInfo, EFortKickReason Reason)
{
    PlayerInfo->MarkKicked(Reason);
}

#if WITH_SERVER_CODE
// 16.00 (CL-15685441 0x4845888) lost its call of MarkKicked, which stood between the log and the kick itself.
static bool (*KickPlayerOG)(AFortGameSession* This, APlayerController* KickedPlayer, const FText& KickReason) = nullptr;

static bool KickPlayerHK(AFortGameSession* This, APlayerController* KickedPlayer, const FText& KickReason)
{
    AFortPlayerController* const Controller = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(KickedPlayer));
    if (UFortRegisteredPlayerInfo* const PlayerInfo = Controller ? static_cast<UFortRegisteredPlayerInfo*>(Controller->MyPlayerInfo) : nullptr)
    {
        PlayerInfo->MarkKicked(EFortKickReason::GenericKick);
    }
    return KickPlayerOG(This, KickedPlayer, KickReason);
}
#endif

static bool ShouldWaitToRestartCall(const AFortGameModeAthena* GameMode)
{
    return GameMode->ShouldWaitToRestart();
}

// 16.00's check: `GameModeAthena = Cast<AFortGameModeAthena>(GameMode); GameModeAthena && !GameModeAthena->ShouldWaitToRestart()`
// without the call. No class makes the cast fail, which is that test's other way to be false.
static UClass* ShouldWaitToRestartClassCall()
{
    UWorld* const World = GWorld;
    const AFortGameModeAthena* const GameMode = World ? Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
    return GameMode && GameMode->ShouldWaitToRestart() ? nullptr : AFortGameModeAthena::StaticClass();
}

static FVerifyAuthOriginal VerifyAuthOriginals[8];
static int32_t VerifyAuthOriginalCount = 0;

void AFortGameSessionDedicated::ResolveReservationAbandonment()
{
#if WITH_SERVER_CODE
    UObject* const SessionDefault = StaticClass() && Member_ReservationAbandonmentTime.IsAvailable() ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (SessionDefault)
    {
        Finder::ResolveReservationAbandonmentLive(*reinterpret_cast<void***>(SessionDefault), Member_ReservationAbandonmentTime.GetOffsetChecked());
    }
#endif
}

// 13.40's BeginPlay (0x2735830) starts a timer of ReservationAbandonmentTime in an AFortGameModePvE's world, on Restart
// (0x275E3F0), which doesn't ask for players; 13.30's session has no BeginPlay. In the build only Restart and the shutdown
// (0x2761B00) clear it, so every zone would end 10 minutes after its map began, with its players. Where Epic clears it as a
// player comes wasn't found (13.40 and 21.40 are clients); best guess: the login. A server nobody comes to still restarts.
void AFortGameSessionDedicated::ClearReservationAbandonedTimer()
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    if (!World || Natives::AFortGameSessionDedicated_ReservationAbandonedTimerHandleOffset < 0)
    {
        return;
    }
    FTimerHandle& TimerHandle = *reinterpret_cast<FTimerHandle*>(reinterpret_cast<uint8_t*>(this) + Natives::AFortGameSessionDedicated_ReservationAbandonedTimerHandleOffset);
    if (TimerHandle.IsValid())
    {
        World->GetTimerManager().ClearTimer(TimerHandle);
        UE_LOG(LogOnlineGame, Log, TEXT("%s: a player came, the reservation's abandonment timer (%.0f s) is off"), *GetName(), static_cast<float>(ReservationAbandonmentTime));
    }
#endif
}

void AFortGameSession::HookCallSites()
{
#if WITH_SERVER_CODE
    const ptrdiff_t MyPlayerInfo = AFortPlayerController::StaticClass() ? AFortPlayerController::MyPlayerInfoOffset() : -1;
    if (uint8_t* const Call = Finder::ResolveMarkKicked(MyPlayerInfo))
    {
        Hooks::RedirectCall(L"AFortGameSession::KickPlayer -> UFortRegisteredPlayerInfo::MarkKicked", Call, reinterpret_cast<void*>(&MarkKickedCall));
    }
    else if (Finder::HasColdPieces() && Natives::UFortRegisteredPlayerInfo_KickedFromSessionReasonOffset > 0 && StaticClass() && Finder::ResolveGameSessionKickLive())
    {
        // The session classes share the one KickPlayer (0x4845888).
        const int32_t Index = Natives::AGameSession_KickPlayerIndex;
        const UObject* const SessionDefault = StaticClass()->GetDefaultObject(false);
        void* const Original = SessionDefault ? (*reinterpret_cast<void** const*>(SessionDefault))[Index] : nullptr;
        KickPlayerOG = reinterpret_cast<decltype(KickPlayerOG)>(Original);
        for (TObjectIterator<UClass> It; It && Original; ++It)
        {
            UObject* const ClassDefault = (*It)->IsChildOf(StaticClass()) ? (*It)->GetDefaultObject(false) : nullptr;
            void** const VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[Index] == Original)
            {
                Hooks::SwapVTable(L"AFortGameSession::KickPlayer -> UFortRegisteredPlayerInfo::MarkKicked", VTable, Index, reinterpret_cast<void*>(&KickPlayerHK));
            }
        }
    }
    uint8_t* const RestartCall = AFortGameModeAthena::StaticClass() ? Finder::ShouldWaitToRestartCall() : nullptr;
    if (RestartCall)
    {
        Hooks::RedirectCall(L"AFortGameSessionDedicated::CheckForPossibleIdleRestart -> AFortGameModeAthena::ShouldWaitToRestart", RestartCall, reinterpret_cast<void*>(&ShouldWaitToRestartCall));
    }
    else if (uint8_t* const ClassCall = AFortGameModeAthena::StaticClass() ? Finder::ShouldWaitToRestartClassCall(AFortGameModeAthena::StaticClass()) : nullptr)
    {
        Hooks::RedirectCall(L"AFortGameSessionDedicated::CheckForPossibleIdleRestart -> AFortGameModeAthena::ShouldWaitToRestart", ClassCall, reinterpret_cast<void*>(&ShouldWaitToRestartClassCall));
    }
#endif
}

void AFortGameSession::HookVTables()
{
    AFortGameSessionDedicated::ResolveReservationAbandonment();
    UObject* SessionDefault = StaticClass()->GetDefaultObject(false);
    void** SessionVTable = SessionDefault ? *reinterpret_cast<void***>(SessionDefault) : nullptr;
    if (!SessionVTable || !Finder::ResolveGameSessionVerifyAuthLive(SessionVTable) || Natives::AFortGameSession_bOnVerifyAuthCompleteTestsSuccess)
    {
        return;
    }

    // Exception to the no-hooks rule, OK'd by the owner (2026-11-02): 2.4 (CL-3858292) dropped OnVerifyAuthComplete's
    // `if (!bWasSuccessful)`, so the result of every joining player's ValidateAuth, a successful one included, kicks
    // them to the login screen ("User auth check failed."). This puts 2.1-2.3's test back: a failed verify still kicks.
    const int32_t Index = Natives::AFortGameSession_OnVerifyAuthCompleteIndex;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (!VTable || VTable[Index] == reinterpret_cast<void*>(&OnVerifyAuthCompleteHK))
        {
            continue;
        }
        if (VerifyAuthOriginalCount >= static_cast<int32_t>(UE_ARRAY_COUNT(VerifyAuthOriginals)))
        {
            UE_LOG(LogOnlineGame, Warning, TEXT("AFortGameSession::OnVerifyAuthComplete: more game session classes than expected"));
            break;
        }
        FVerifyAuthOriginal& Entry = VerifyAuthOriginals[VerifyAuthOriginalCount];
        Entry.VTable = VTable;
        Entry.Original = reinterpret_cast<FOnVerifyAuthComplete>(VTable[Index]);
        if (Hooks::SwapVTable(L"AFortGameSession::OnVerifyAuthComplete", VTable, Index, reinterpret_cast<void*>(&OnVerifyAuthCompleteHK)))
        {
            ++VerifyAuthOriginalCount;
        }
    }
}

void AFortGameSession::OnVerifyAuthCompleteHK(AFortGameSession* This, bool bWasSuccessful, const FAuthTokenMcp& AuthToken, const void* VerifyResponse, const FString& Error)
{
    if (bWasSuccessful)
    {
        return;
    }

    void** const VTable = *reinterpret_cast<void***>(This);
    for (int32_t Index = 0; Index < VerifyAuthOriginalCount; ++Index)
    {
        if (VerifyAuthOriginals[Index].VTable == VTable)
        {
            VerifyAuthOriginals[Index].Original(This, bWasSuccessful, AuthToken, VerifyResponse, Error);
            return;
        }
    }
}

bool AFortGameSession::ClientsWaitForContentBeacon()
{
    if (!AContentBeaconHostObject::StaticClass())
    {
        return false;
    }
    static const IConsoleVariable* const EnableContentBeacon = IConsoleManager::Get().FindConsoleVariable(L"FortMatchmakingV2.EnableContentBeacon");
    return EnableContentBeacon && EnableContentBeacon->GetInt() > 0;
}

void AFortGameSession::PauseBeaconRequests(bool bPause)
{
#if WITH_SERVER_CODE
    // The session's beacon host is the live AFortOnlineBeaconHost its unreflected BeaconHost member holds, just before
    // ReservationBeaconHost.
    if (HasReservationBeacon() && AFortOnlineBeaconHost::StaticClass() && Finder::ResolveBeaconPauseLive())
    {
        TArray<AOnlineBeaconHost*> Hosts;
        for (TObjectIterator<AFortOnlineBeaconHost> It; It; ++It)
        {
            Hosts.Add(*It);
        }
        AOnlineBeaconHost* const* Member = reinterpret_cast<AOnlineBeaconHost* const*>(&GetMember_ReservationBeaconHost());
        AOnlineBeaconHost* BeaconHost = nullptr;
        for (int32_t Back = 1; Back <= 4 && !BeaconHost; ++Back)
        {
            if (Hosts.Contains(Member[-Back]))
            {
                BeaconHost = Member[-Back];
            }
        }
        if (BeaconHost)
        {
            BeaconHost->PauseBeaconRequests(bPause);
            UE_LOG(LogOnlineGame, Log, TEXT("The game session's beacon host %s %s"), *BeaconHost->GetName(), bPause ? TEXT("is paused") : TEXT("takes requests again"));
        }
        else
        {
            UE_LOG(LogOnlineGame, Warning, TEXT("The game session's beacon host wasn't found (%d beacon hosts), so it stays as it is and clients may not reach it"), Hosts.Num());
        }
    }
#endif
}

void AFortGameSession::AllowFriendsToJoin()
{
#if WITH_SERVER_CODE
    // The beacon host first: registering with the matchmaking service paused it, so a friend's
    // ConnectToReservationBeaconForJoinPartyToGame timed out on the beacon port (Core-Backend #490). Epic's Creative
    // servers were likely mesh nodes (OnServerMatchAssignment keeps invites only on one), which never register (the MMS step runs only without a mesh node type, 9.10 0x164FA30), and
    // pause it only when the world's owner leaves (11.20 0x17BFE90).
    PauseBeaconRequests(false);

    // NAME_GameSession, the session the dedicated server made (AFortGameSessionDedicated::CreateDedicatedSession).
    const FName SessionName(L"GameSession");
    FJoinabilitySettings Settings;
    // Only where the assignment turned invites off (OnServerMatchAssignment: 7.00 0x11194E0, 7.10 0x114A3D0, 7.20
    // 0x121B9B0, 7.30 and 8.20; 5.21 has no such step), so other builds' sessions aren't updated again.
    if (!Finder::ResolveSessionJoinabilityLive(MaxPlayersOffset()) || !GetSessionJoinability(SessionName, Settings) || Settings.bAllowInvites)
    {
        return;
    }
    // UpdateSessionJoinability sets invites and presence but not bAllowJoinInProgress, which the assignment turned off with
    // them: FOnlineSessionSettings' second flag (+0x11, after bShouldAdvertise at +0x10; bAllowInvites is +0x15).
    TSharedPtr<IOnlineSession, ESPMode::ThreadSafe> Sessions;
    Natives::Online_GetSessionInterface(&Sessions, GetWorld(), NAME_None);
    uint8_t* SessionSettings = Sessions.IsValid() ? CallVirtual<uint8_t*>(Sessions.Get(), Natives::IOnlineSession_GetSessionSettingsIndex, SessionName) : nullptr;
    if (SessionSettings)
    {
        SessionSettings[0x11] = 1;
    }
    UpdateSessionJoinability(SessionName, Settings.bPublicSearchable, true, true, false);
    UE_LOG(LogOnlineGame, Log, TEXT("Creative: the game session is open to the players' friends again (invites, join via presence%s)"), SessionSettings ? L" and join in progress" : L"; join in progress stays off, no session settings");
#endif
}

void AOnlineBeaconHost::PauseBeaconRequests(bool bPause)
{
    Natives::AOnlineBeacon_PauseBeaconRequests(this, bPause);
}

void AFortGameSession::SetMeshNodeType(const FString& NodeType)
{
#if WITH_SERVER_CODE
    UMeshNetworkSubsystem* Mesh = UMeshNetworkSubsystem::HasNodeType() ? UMeshNetworkSubsystem::Get(this) : nullptr;
    if (!Mesh || Mesh->GetMeshNetworkNodeType() != EMeshNetworkNodeType::Unknown)
    {
        return;
    }
    if (NodeType == FString(L"root"))
    {
        Mesh->SetMeshNetworkNodeType(EMeshNetworkNodeType::Root);
    }
    else if (NodeType == FString(L"inner") || NodeType == FString(L"leaf"))
    {
        Mesh->SetMeshNetworkNodeType(EMeshNetworkNodeType::Inner);
    }
    else if (NodeType == FString(L"edge"))
    {
        Mesh->SetMeshNetworkNodeType(EMeshNetworkNodeType::Edge);
    }
#endif
}
