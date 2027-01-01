#pragma once

#include "ConversationContext.h"
#include "ConversationTypes.h"
#include "Reflection.h"
#include "UObject/Object.h"

class AActor;

// A talk between its participants. All of its server side is stripped from 15.00 (CL-14835335), its members aren't.
class UConversationInstance : public UObject
{
    DefineMovedUnrealClass(UConversationInstance, CommonConversationRuntime, CommonDialogueRuntime)

public:
    DefineUProperty(FConversationParticipants, Participants)

    void ServerAssignParticipant(const FGameplayTag& ParticipantID, AActor* ParticipantActor);
    void ServerRemoveParticipant(const FGameplayTag& ParticipantID);
    void ServerStartConversation(const FGameplayTag& EntryPoint);
    void ServerAdvanceConversation(const FAdvanceConversationRequest& InChoicePicked);
    void ServerAbortConversation();
    // What the player can pick, worked out again while the talk waits: sent where it changed.
    void ServerRefreshConversationChoices();

    FConversationNodeHandle GetCurrentNodeHandle() const { return GetServerState().CurrentBranchPoint.ClientChoice.ChoiceReference.NodeReference; }

    // The nodes among PotentialStartingPoints whose requirements answer MaximumRequirementResult or better.
    static TArray<FGuid> DetermineBranches(const FConversationContext& Context, const TArray<FGuid>& PotentialStartingPoints,
        EConversationRequirementResult MaximumRequirementResult = EConversationRequirementResult::Passed);

    // The conversation's whole server side, where the build has it and it is stripped.
    static void HookNatives();
    // False where the build's instance isn't laid out as below: no conversation starts there.
    static bool IsAvailable();

private:
    struct FCheckpoint
    {
        FConversationBranchPoint ClientBranchPoint;
        TArray<FConversationChoiceReference> ScopeStack;
    };

    // Epic's unreflected members, in Epic's order right after Participants. They end where the class does (15.00: 0x38 to
    // 0x190), which IsAvailable checks.
    struct FServerState
    {
        FGameplayTag StartingEntryGameplayTag;
        FConversationBranchPoint StartingBranchPoint;
        FConversationBranchPoint CurrentBranchPoint;
        TArray<FCheckpoint> ClientBranchPoints;
        TArray<FConversationBranchPoint> CurrentBranchPoints;
        TArray<FClientConversationOptionEntry> CurrentUserChoices;
        TArray<FConversationChoiceReference> ScopeStack;
        // An FRandomStream.
        int32_t ConversationRNG[2];
        bool bConversationStarted;
    };
    static_assert(sizeof(FCheckpoint) == 0x90);

    FServerState& GetServerState() const { return *reinterpret_cast<FServerState*>(&GetMember_Participants() + 1); }

    void ResetConversationProgress();
    void UpdateNextChoices(const FConversationContext& Context);
    void SetNextChoices(const TArray<FConversationBranchPoint>& AllChoices);
    const FConversationBranchPoint* FindBranchPointFromClientChoice(const FConversationChoiceReference& InChoice) const;

    void ModifyCurrentConversationNode(const FConversationChoiceReference& NewChoice);
    void ModifyCurrentConversationNode(const FConversationBranchPoint& NewBranchPoint);
    void OnCurrentConversationNodeModified();
    void ReturnToLastClientChoice();
    void ReturnToCurrentClientChoice();
    void ReturnToStart();
    void PauseConversationAndSendClientChoices(const FConversationContext& Context, const FClientConversationMessage& ClientMessage);
};
