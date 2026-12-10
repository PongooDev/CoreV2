#include "pch.h"
#include "Online/FortGameSession.h"
#include "Online/FortPartyBeaconHost.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "MeshNetworkSubsystem.h"
#include "Natives.h"
#include "Templates/SharedPointer.h"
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

static FVerifyAuthOriginal VerifyAuthOriginals[8];
static int32_t VerifyAuthOriginalCount = 0;

void AFortGameSession::HookVTables()
{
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

void AFortGameSession::AllowFriendsToJoin()
{
#if WITH_SERVER_CODE
    // The beacon host first: registering with the matchmaking service paused it (RegisterWithMMS, 9.10 CL-6573057
    // 0x1649FE0, and 11.20 alike, right after "Dedicated Server Ready!") and nothing in the build unpauses it, so a friend's
    // ConnectToReservationBeaconForJoinPartyToGame timed out on the beacon port (Core-Backend #490). Epic's Creative
    // servers were likely mesh nodes (OnServerMatchAssignment keeps invites only on one), which never register (the MMS step runs only without a mesh node type, 9.10 0x164FA30), and
    // pause it only when the world's owner leaves (11.20 0x17BFE90). The session's beacon host is the live
    // AFortOnlineBeaconHost its unreflected BeaconHost member holds, just before ReservationBeaconHost.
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
            BeaconHost->PauseBeaconRequests(false);
            UE_LOG(LogOnlineGame, Log, TEXT("Creative: the game session's beacon host %s takes reservation requests again"), *BeaconHost->GetName());
        }
        else
        {
            UE_LOG(LogOnlineGame, Warning, TEXT("Creative: the game session's beacon host wasn't found (%d beacon hosts), so friends can't join through the reservation beacon"), Hosts.Num());
        }
    }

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
