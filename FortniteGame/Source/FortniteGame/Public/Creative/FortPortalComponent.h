#pragma once

#include "Components/ActorComponent.h"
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
    DefineUFunction(ServerSetLinkCode)
    DefineUFunction(ServerSetLinkCode_Complete)
    DefineUFunction(CanSetLinkCode)
    DefineUFunction(OnRep_LoadedLinkData)
    DefineUFunction(OnRep_LinkDataErrorStatus)
    DefineUFunction(OnRep_LinkCodeLockStatus)

public:
    // The game's own UFunction (intact in 12.21): false where the build has none.
    bool CanSetLinkCode() const;
    // Restored (12.10 and 12.21 compile it out): looks InLinkCode up in the links service and hands the answer to
    // ServerSetLinkCode_Complete.
    void ServerSetLinkCode(const FString& InLinkCode);

    static void HookNatives();

    DECLARE_FUNCTION(execServerSetLinkCode);
    DECLARE_FUNCTION(execServerSetLinkCode_Complete);

private:
    // Restored (compiled out with ServerSetLinkCode): the link, or the links service's error, into the replicated state.
    void ServerSetLinkCode_Complete(bool bSuccess, const FString& ErrorMessage, const FCreativeLoadedLinkData& InLinkData);
    void CallRepNotify(UFunction* RepNotify);
};
