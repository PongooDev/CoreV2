#pragma once

#include "Containers/ScriptMap.h"
#include "FortGameState.h"
#include "Player/FortPlayerController.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"

class AFortPlayerState;
class UFortAbilitySet;
class UFortGadgetItemDefinition;
class UFortItem;
struct FFortAbilitySetHandle;
struct FMcpQueryResult;
struct FGameplayAttribute;

// What a player's client is told of their death (ClientOnPawnDied), which the controller keeps as PlayerDeathReport.
// PrepareDeathReport (1.10 0x8DB450) fills the killer from the death's instigating controller: none for a fall or the
// storm. The 1.10 elimination screen (EliminatedOverlay) shows KillerPlayerState's Banner.
struct FFortPlayerDeathReport
{
    DefineUnrealStruct(FFortPlayerDeathReport, FortniteGame)
    DefineUProperty(AFortPlayerState*, KillerPlayerState)
    // The server's world time the player comes back at, which Athena's respawn countdown on the client counts down to
    // (4.5 AFortPlayerControllerAthena 0xA9AB10: ServerTimeForRespawn less the game state's server world time).
    DefineUProperty(float, ServerTimeForRespawn)
    // Whether the client shows the death UI (ClientOnPawnDied sets bClientNotifiedOfPawnDied only for such a report).
    // AFortPlayerControllerAthena::PrepareDeathReport clears it for a player the game mode will respawn.
    DefineBitfieldUProperty(bNotifyUI)

public:
    static ptrdiff_t KillerPlayerStateOffset() { return Member_KillerPlayerState.GetOffsetChecked(); }
    static bool HasServerTimeForRespawn() { return Member_ServerTimeForRespawn.IsAvailable(); }
    static bool HasNotifyUI() { return Member_bNotifyUI.IsAvailable(); }
};

// 11.10+.
struct ELeecherStatus
{
    DefineUnrealEnum(ELeecherStatus, FortniteGame)
    DefineUEnumValue(NonLeecher)
};

class AFortPlayerControllerZone : public AFortPlayerController
{
    DefineUnrealClass(AFortPlayerControllerZone, FortniteGame)
    // 11.10+ (replicated), instead of bShouldShowLeecherMessage.
    DefineUProperty(ELeecherStatus, PlayerLeecherStatus)
    // Replicated: the match's voice channel the client joins (OnRep_VoiceChatChannel; none when empty), which the game mode
    // sets (AFortGameModeZone::UpdateVoiceChatChannel). The client leaves the old one and asks for the new one's token.
    DefineUProperty(FString, VoiceChatChannel)
    static ptrdiff_t VoiceChatChannelOffset() { return Member_VoiceChatChannel.IsAvailable() ? Member_VoiceChatChannel.GetOffsetChecked() : -1; }
    static bool HasPlayerLeecherStatus() { return Member_PlayerLeecherStatus.IsAvailable(); }
    DefineUFunction(ServerTriggerSetupTeleportCameraEvent)
    DefineUFunction(ServerBeginGameplayVote)
    DefineUFunction(ServerSubmitGameplayVote)
    DefineUFunction(ServerEndGameplayVote)
    // 12.50+ (Party Royale's changing booths): the booth lets the player's locker change their outfit in the match.
    DefineUFunction(AllowLoadoutRefresh)
    // 12.21+ (replicated): the client asks for its loadout again once its locker closes.
    DefineUFunction(ServerRequestLoadoutRefresh)
    // 3.5-6.10 (Transient): the applied gadget's item, where 6.20+ keep a container of them.
    DefineUProperty(FGuid, GadgetTrackedAttributeItemInstanceId)
    static bool HasGadgetTrackedAttributeItemInstanceId() { return Member_GadgetTrackedAttributeItemInstanceId.IsAvailable(); }
    static ptrdiff_t GadgetTrackedAttributeItemInstanceIdOffset() { return Member_GadgetTrackedAttributeItemInstanceId.GetOffsetChecked(); }
    // TSet<FGuid> (reflected in 13.00 +0x2708, 13.20 +0x2758, 13.30 +0x2768): the applied gadgets' items, which
    // ApplyGadgetItemAttributeSet (13.30 0x2910290) fills and RemoveGadgetItemAttributeSet (0x292C8A0) empties.
    DefineUProperty(FScriptMap, GadgetTrackedAttributeItemInstanceIds)
    // TMap<FGuid, FFortAbilitySetHandle> (Transient, reflected 7.40 to 9.10 and 13.20 to 14.00): the gadget items whose ability
    // set ApplyGadgetItemAbilitySet applied, by item guid (9.00 +0x2350, 8.51 +0x2168). The player pawn's death (9.00
    // 0x1752130) empties it; only RemoveGadgetItemAttributeSet takes an item out of the applied items' set.
    DefineUProperty(FScriptMap, AppliedInGameModifierAbilitySetHandles)
    static bool HasAppliedInGameModifierAbilitySetHandles() { return Member_AppliedInGameModifierAbilitySetHandles.IsAvailable(); }

public:
    void ServerTriggerSetupTeleportCameraEvent_Implementation();
    // Mission Control's votes (5.0+, used from 5.10): the player's widget asks for them, and the game state, for the player's net id
    // (their player state's UniqueId), runs them. Begin takes the vote's settings alone on 5.0-5.21, an FFortVoteConfig
    // from 5.30.
    void ServerBeginGameplayVote_Implementation(EFortVoteType VoteType, float VoteDuration, float FailedVoteLockOutDuration, EFortVoteArbitratorType VoteArbitratorType);
    void ServerBeginGameplayVote_Implementation(EFortVoteType VoteType, const FFortVoteConfig& VoteConfig);
    void ServerSubmitGameplayVote_Implementation(EFortVoteType VoteType, int32_t VoteDecision);
    void ServerEndGameplayVote_Implementation(EFortVoteType VoteType);
    // The client's ServerAcknowledgePossession, sent once it has taken a new pawn (APlayerController::ClientRestart).
    void ServerAcknowledgePossession_Implementation(APawn* P);

    static void HookVTables();

    // Party Royale's changing booths (12.50, #1160). The booth (B_HidingProp_Papaya_Booth's PrepareForLoadoutRefresh, on
    // the server) calls AllowLoadoutRefresh; GA_Athena_PapayaBooth opens the client's locker, whose close
    // (UFortStandaloneFrontend 0x4D67170) sends ServerRequestLoadoutRefresh and waits for the pawn's
    // OnFinishedCharacterCustomization before the ability ends. 12.50 strips both: AllowLoadoutRefresh's exec is the
    // shared empty exec (0x752DE0) and the _Implementation (slot 0x427) the shared empty function (0x6879A0).
    void AllowLoadoutRefresh();
    void ServerRequestLoadoutRefresh_Implementation();
    // Core's name: the athena profile's query from ServerRequestLoadoutRefresh_Implementation is in.
    void OnLoadoutRefreshQueryComplete(const FMcpQueryResult& Result);

    // 4.0+ gadgets with tracked attributes (7.20's Glider item: its charges). ApplyGadgetItemAttributeSet binds this
    // to each tracked attribute's change delegate (the ability system's RegisterGameplayAttributeEvent): the item keeps
    // its gadget's tracked attributes in its entry (GenericAttributeValues, GenericAttributeValueSet), which
    // ApplyGadgetItemAttributeSet sets back on the next holder, and an item whose gadget has
    // bDestroyGadgetWhenTrackedAttributesIsZero goes once all of them are used up. The build binds the shared empty
    // function instead (server code); Core's name, 21.40 binds a lambda (IFortInventoryOwnerInterface::
    // BindGadgetAttributeChangeDelegate). ChangedAttribute: the binding's payload, null where the build's has none.
    void OnGadgetTrackedAttributeChanged(float NewValue, const void* ModCallbackData, const FGameplayAttribute* ChangedAttribute);

    // Core's name (21.40's ApplyCurrentAttributeValueToPickupItemEntry is the pickup's side): the gadget item's tracked
    // attributes, read from the pawn's ability system into its entry (GenericAttributeValues, GenericAttributeValueSet)
    // before the item leaves the inventory, where the build keeps no handler that does it on every change
    // (OnGadgetTrackedAttributeChanged isn't restored). Returns whether it wrote them.
    static bool KeepGadgetTrackedAttributes(UFortWorldItem* Item, AFortPawn* Pawn);

    // Core's name (21.40 names none): on the controller's new pawn, the gadget data of each world inventory gadget with
    // tracked attributes whose attribute set was never applied (it isn't in the controller's set of applied items), as
    // UFortGadgetItemDefinition::OnItemInstanceAdded applies it when the item comes with a pawn; after a respawn, the
    // gadget data of each kept gadget, with or without tracked attributes, whose ability set the death took
    // (RemoveGadgetData first). Returns how many.
    int32_t ApplyInventoryGadgetData();
    // Whether the build's functions and set of applied items that takes are found.
    static bool CanApplyInventoryGadgetData();
    // Where the controller's set of applied items is, -1 where unknown. The native's offset is only set with Core's
    // OnGadgetTrackedAttributeChanged (KeepGadgetTrackedAttributes reads it so); where the build's own handler is intact
    // the set is the reflected member.
    static ptrdiff_t AppliedGadgetItemsOffset();

    // Epic's name (21.40's IFortInventoryOwnerInterface virtual): whether the item's ability set is applied.
    bool HasItemInAppliedInGameModifierAbilitySetHandles(const FGuid& ItemGuid) const;

    // Epic's names (AFortPlayerControllerGameplay's virtuals; ApplyGadgetData and RemoveGadgetData call them on the server).
    // 14.10+: the build's own, and with them the set's AdditionalItemsToAdd.
    bool ApplyItemAbilitySet(UFortAbilitySet* AbilitySet, UFortItem* Item);
    bool RemoveItemAbilitySet(UFortAbilitySet* AbilitySet, UFortItem* Item);

private:
    static void HookItemAbilitySets();
    static bool ApplyItemAbilitySetHK(uint8_t* This, UFortAbilitySet* AbilitySet, UFortItem* Item);
    static bool RemoveItemAbilitySetHK(uint8_t* This, UFortAbilitySet* AbilitySet, UFortItem* Item);
    static inline bool (*ApplyItemAbilitySetOG)(uint8_t* This, UFortAbilitySet* AbilitySet, UFortItem* Item) = nullptr;
    static inline bool (*RemoveItemAbilitySetOG)(uint8_t* This, UFortAbilitySet* AbilitySet, UFortItem* Item) = nullptr;
    // How far into the controller the object is that these two and OnGadgetTrackedAttributeChanged are called on: 14.30 makes
    // them IFortInventoryOwnerInterface's, 0 before.
    static inline ptrdiff_t GadgetOwnerOffset = 0;
    // The applied set's handle in AppliedInGameModifierAbilitySetHandles, null without one.
    FFortAbilitySetHandle* FindAppliedAbilitySetHandle(const FGuid& ItemGuid) const;
    // Whether an applied set's handle names the item among its additional ones.
    bool IsAdditionalItemOfAbilitySet(const FGuid& ItemGuid) const;
    void GiveAdditionalItems(UFortAbilitySet* AbilitySet, const FGuid& ItemGuid);
    void RemoveAdditionalItems(UFortAbilitySet* AbilitySet);

    static inline FWeakObjectPtr SetupTeleportOutCameraGameState;

    static void HookGadgetTrackedAttributeDelegate();
    static void OnGadgetTrackedAttributeChangedHK(AFortPlayerControllerZone* This, float NewValue, const void* ModCallbackData);
    // 11.00's binding passes the tracked attribute as a by-value payload, which the handler destroys.
    static void OnGadgetTrackedAttributeChangedPayloadHK(uint8_t* This, float NewValue, const void* ModCallbackData, FGameplayAttribute* Attribute);
    // The tracked attributes' item goes (on the next tick, out of the ability system's attribute update), and every
    // client plays the gadget's destroy effects.
    void DestroyGadgetTrackedAttributeItem(const FGuid& ItemGuid, const UFortGadgetItemDefinition* GadgetItemDefinition);

    static void ServerTriggerSetupTeleportCameraEvent_ImplementationHK(AFortPlayerControllerZone* This);
    static void HookLoadoutRefresh();
    DECLARE_FUNCTION(execAllowLoadoutRefresh);
    static void ServerRequestLoadoutRefresh_ImplementationHK(AFortPlayerControllerZone* This);
    // Where the game state's vote functions are stripped (AFortGameStateZone::AreGameplayVotesStripped), the three
    // _Implementations, which only pass the player's net id to them, call Core's.
    static void HookGameplayVoteVTables();
    static void ServerBeginGameplayVote_ImplementationHK(AFortPlayerControllerZone* This, uint8_t VoteType, float VoteDuration, float FailedVoteLockOutDuration, uint8_t VoteArbitratorType);
    // 5.30+: the exec passes a pointer to its copy of the RPC's FFortVoteConfig.
    static void ServerBeginGameplayVoteConfig_ImplementationHK(AFortPlayerControllerZone* This, uint8_t VoteType, const FFortVoteConfig* VoteConfig);
    static void ServerSubmitGameplayVote_ImplementationHK(AFortPlayerControllerZone* This, uint8_t VoteType, int32_t VoteDecision);
    static void ServerEndGameplayVote_ImplementationHK(AFortPlayerControllerZone* This, uint8_t VoteType);
    // The player's game state and net id, as the _Implementations find them (5.10 0x11AF870: the world's game mode's
    // AFortGameStateZone and the controller's player state's UniqueId).
    AFortGameStateZone* GetVoteGameState(const FUniqueNetIdRepl*& OutPlayerNetId) const;
    // Restores ServerAcknowledgePossession_Implementation where the build strips this class's override (5.0).
    static void HookPossessionVTables();
    static void ServerAcknowledgePossession_ImplementationHK(AFortPlayerControllerZone* This, APawn* P);
    // The super class's (AFortPlayerController's, which is APlayerController's) ServerAcknowledgePossession_Implementation.
    static inline void (*ServerAcknowledgePossession_ImplementationSuper)(AFortPlayerControllerZone* This, APawn* P) = nullptr;

public:
    // Core runs the controllers' ServerAcknowledgePossession_Implementation (5.0+), so it sees a client take its pawn.
    static bool HasServerAcknowledgePossession() { return ServerAcknowledgePossession_ImplementationSuper != nullptr; }
};
