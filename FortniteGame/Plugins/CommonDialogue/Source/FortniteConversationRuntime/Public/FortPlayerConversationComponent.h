#pragma once

#include "ConversationParticipantComponent.h"
#include "UObject/Stack.h"

class AController;
class AFortWeapon;

// On the player controller.
class UFortPlayerConversationComponent : public UConversationParticipantComponent
{
    DefineUnrealClass(UFortPlayerConversationComponent, FortniteConversationRuntime)
    DefineUFunction(ClientReceiveConversationGiftUINotification)
    DefineUFunction(HandleWaponEquipped)
    DefineUFunction(RequestServerAbortConversation)

public:
    DefineOptionalUProperty(float, AbortConversationRange)
    static bool HasAbortConversationRange() { return Member_AbortConversationRange.IsAvailable(); }

    // Core's name: null without one.
    static UFortPlayerConversationComponent* Get(AController* Player);
    // From 16.00. Epic's takes an FConversationGiftUINotificationInfo: the item, and how many of it.
    void ClientReceiveConversationGiftUINotification(const FString& ItemDefinitionPath, int32_t Count);

    // The talk of a player who leaves, dies or is knocked. Nothing on a build without conversations.
    static void ServerAbortConversation(AController* Player);
    // Whether the player may still choose: on their feet, and near the character.
    bool CanServerAdvanceConversation() const;

    // What the player carries or holds changed while they talk.
    void HandleInventoryChanged();
    // The build's own spelling.
    void HandleWaponEquipped(AFortWeapon* NewWeapon, AFortWeapon* PrevWeapon);

    static void HookVTable();

private:
    static void HookExternalRefreshTriggers();
    static void HandleInventoryChangedHK(UFortPlayerConversationComponent* Component);
    DECLARE_FUNCTION(execHandleWaponEquipped);
    static void RequestServerAbortConversation_ImplementationHK(UFortPlayerConversationComponent* Component);
};
