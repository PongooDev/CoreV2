#pragma once

#include "Components/ActorComponent.h"
#include "Misc/DateTime.h"
#include "Containers/UnrealString.h"
#include "Creative/FortLevelSaveComponent.h"
#include "Reflection.h"
#include "UObject/Stack.h"

#include <cstdint>

enum class EPortalLinkCodeLockMode : uint8_t
{
    NeverLocked,
    WindowLocked,
    AlwaysLocked,
};

enum class EPortalLinkCodeLockStatus : uint8_t
{
    Unlocked_NotSet,
    Unlocked,
    Locked,
};

// The island link of a Creative device that sends players to another island (12.x: BP_Creative_MatchmakingPortal's
// FortPortal). The device sets its code with ServerSetLinkCode (its island code option) and a player through
// UFortControllerComponent_Portal::ServerSetPortalLinkCode; the link the links service gives replicates in
// LoadedLinkData, whose OnRep_LoadedLinkData broadcasts OnLinkDataLoaded for the device's screen.
class UFortPortalComponent : public UActorComponent
{
    DefineUnrealClass(UFortPortalComponent, FortniteGame)
    DefineUStructProperty(FCreativeLoadedLinkData, LoadedLinkData)
    DefineUProperty(FString, LinkDataErrorStatus)
    DefineUProperty(EPortalLinkCodeLockMode, LinkCodeLockMode)
    DefineUProperty(EPortalLinkCodeLockStatus, LinkCodeLockStatus)
    DefineUProperty(bool, bHasValidLinkData)
    // 14.60 (CL-14786821): replicated, read by LinkRequiresCreativeContent alone.
    DefineUProperty(bool, bLinkRequiresCreativeContent)
    DefineUProperty(FDateTime, LinkCodeLockExpirationTime)
    DefineUFunction(ServerSetLinkCode)
    DefineUFunction(ServerSetLinkCode_Complete)
    DefineUFunction(CanSetLinkCode)
    DefineUFunction(OnRep_LoadedLinkData)
    DefineUFunction(OnRep_LinkDataErrorStatus)
    DefineUFunction(OnRep_LinkCodeLockStatus)
    DefineUFunction(OnMinigameStarted)
    DefineUFunction(OnLinkCodeLockExpired)

public:
    // The game's own UFunction (intact in 12.21): false where the build has none.
    bool CanSetLinkCode() const;
    // Restored (12.10 and 12.21 compile it out): looks InLinkCode up in the links service and hands the answer to
    // ServerSetLinkCode_Complete. bIgnoreCanSetLinkCode is 15.30's; before it nothing is asked here.
    void ServerSetLinkCode(const FString& InLinkCode, bool bIgnoreCanSetLinkCode = true);

    static void HookNatives();
    // The WindowLocked lock ("Code Override: On With Timeout"): BeginPlay and EndPlay, compiled out to Super's, and
    // OnMinigameStarted, stripped. After HookNatives.
    static void HookVTables();

    DECLARE_FUNCTION(execServerSetLinkCode);
    DECLARE_FUNCTION(execServerSetLinkCode_Complete);
    DECLARE_FUNCTION(execOnMinigameStarted);

private:
    // Restored (compiled out with ServerSetLinkCode): the link, or the links service's error, into the replicated state.
    void ServerSetLinkCode_Complete(bool bSuccess, const FString& ErrorMessage, const FCreativeLoadedLinkData& InLinkData);
    void CallRepNotify(UFunction* RepNotify);

    // Restored (12.21 keeps only Super's): bind and unbind OnMinigameStarted to the island's game.
    void BeginPlay();
    void EndPlay(EEndPlayReason::Type EndPlayReason);
    // Restored (stripped): a WindowLocked portal's code locks for the game's first Portal.WindowLockExpirationSeconds.
    void OnMinigameStarted();
    // The game's own (intact in 12.21): a WindowLocked portal unlocks.
    void OnLinkCodeLockExpired();

    static void BeginPlayHK(UFortPortalComponent* This);
    static void EndPlayHK(UFortPortalComponent* This, EEndPlayReason::Type EndPlayReason);
};
