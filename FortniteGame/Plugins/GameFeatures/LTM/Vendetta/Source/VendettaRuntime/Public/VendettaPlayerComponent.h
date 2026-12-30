#pragma once

#include "Engine/NetSerialization.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Stack.h"

class AController;
class AFortAthenaMutator_Vendetta;
class AFortPlayerStateAthena;
class UObject;

enum class EVendettaHuntedStatus : uint8_t
{
    NotHunted,
    Hunted_Far,
    Hunted_Near
};

// A squadmate's or the player's own: the client reads its own from the array too.
struct FVendettaPlayerHuntedStatus : public FFastArraySerializerItem
{
    DefineUnrealStruct(FVendettaPlayerHuntedStatus, VendettaRuntime)
    DefineUProperty(AFortPlayerStateAthena*, PlayerState)
    DefineUProperty(uint8_t, HuntedStatusReplicated)
    DefineUProperty(uint8_t, MasterHunterHuntedStatusReplicated)
    static bool IsAvailable() { return Member_PlayerState.IsAvailable() && Member_HuntedStatusReplicated.IsAvailable() && Member_MasterHunterHuntedStatusReplicated.IsAvailable(); }
};

struct FVendettaPlayerHuntedStatusArray : public FFastArraySerializer
{
    DefineUnrealStruct(FVendettaPlayerHuntedStatusArray, VendettaRuntime)
    DefineUStructArrayProperty(FVendettaPlayerHuntedStatus, Entries)
};

// Where the bounty of a squadmate or of the player is, for the map.
struct FVendettaActiveBountyTargetData : public FFastArraySerializerItem
{
    DefineUnrealStruct(FVendettaActiveBountyTargetData, VendettaRuntime)
    DefineUProperty(AFortPlayerStateAthena*, BountyOwningPlayerState)
    DefineUProperty(FVector2D, BountyTargetLocation2D)
    static bool IsAvailable() { return Member_BountyOwningPlayerState.IsAvailable() && Member_BountyTargetLocation2D.IsAvailable(); }
};

struct FVendettaActiveBountyTargetDataArray : public FFastArraySerializer
{
    DefineUnrealStruct(FVendettaActiveBountyTargetDataArray, VendettaRuntime)
    DefineUStructArrayProperty(FVendettaActiveBountyTargetData, Entries)
};

// Mando's Bounty's part of a player's controller (15.30). The client's halves (the OnReps, the Client functions) are intact;
// whatever made it and wrote it isn't in the build.
class UVendettaPlayerComponent : public UFortControllerComponent
{
    DefineUnrealClass(UVendettaPlayerComponent, VendettaRuntime)
    DefineUFunction(SetActiveBountyPuckGuid)
    DefineUFunction(ClearActiveBountyPuckGuid)
    DefineUFunction(GetActiveBountyPuckTarget)
    DefineUFunction(ClientOnBountyPuckTargetDied)
    DefineUFunction(ClientOnBountyPuckReceivedByAlly)
    DefineUFunction(ClientOnKilledNonTarget)
    DefineUFunction(ClientPlayDeathMusic)

public:
    // All replicated.
    DefineUProperty(AFortAthenaMutator_Vendetta*, ManagingMutator)
    DefineUProperty(FGuid, ActiveBountyPuckGuid)
    DefineUProperty(uint8_t, HunterStatus)
    DefineUStructProperty(FVendettaPlayerHuntedStatusArray, SquadmateHuntedStatuses)
    DefineUStructProperty(FVendettaActiveBountyTargetDataArray, ActiveBountyTargetDataArray)

    static bool IsAvailable();

    // Core's: the controller's component, null where it has none.
    static UVendettaPlayerComponent* FindFor(AController* Controller);

    void SetActiveBountyPuckGuid(const FGuid& InBountyPuckGuid, bool bPreviousBountyWasCompleted);
    void ClearActiveBountyPuckGuid();

    // Core's: each sends an entry only as it changes. Without a location the entry goes.
    void SetHuntedStatus(AFortPlayerStateAthena* PlayerState, EVendettaHuntedStatus HuntedStatus, EVendettaHuntedStatus MasterHunterHuntedStatus);
    void SetHunterStatus(EVendettaHuntedStatus NewHunterStatus);
    void SetBountyTargetLocation(AFortPlayerStateAthena* BountyOwner, const FVector2D* Location);

    void ClientOnBountyPuckTargetDied(AFortPlayerStateAthena* VictimPlayerState, AFortPlayerStateAthena* KillerPlayerState, AFortPlayerStateAthena* NewTargetPlayerState, int32_t VictimRewardValue, int32_t VictimBonusValue);
    void ClientOnBountyPuckReceivedByAlly(AFortPlayerStateAthena* BountyPuckTargetPlayerState, AFortPlayerStateAthena* ReceiverPlayerState, int32_t BonusRewardValue);
    void ClientOnKilledNonTarget(AFortPlayerStateAthena* VictimPlayerState, int32_t VictimRewardValue);
    void ClientPlayDeathMusic(UObject* DeathMusic);

    static void HookNatives();

private:
    // Whether a player's client is behind the component. A bot's has nobody to tell.
    bool HasClient();
    // Not reflected: right after ActiveBountyPuckGuid (15.30 +0x378), as GetActiveBountyPuckTarget's exec reads it.
    void SetActiveBountyPuckTarget(AFortPlayerStateAthena* Target);

    DECLARE_FUNCTION(execSetActiveBountyPuckGuid);
    DECLARE_FUNCTION(execClearActiveBountyPuckGuid);
};
