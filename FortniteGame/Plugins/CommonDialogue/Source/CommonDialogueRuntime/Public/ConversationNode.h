#pragma once

#include "ConversationContext.h"
#include "Reflection.h"
#include "UObject/Object.h"

class UConversationNode : public UObject
{
    DefineMovedUnrealClass(UConversationNode, CommonConversationRuntime, CommonDialogueRuntime)

public:
    // What a node's GetWorld answers from, set while its code runs: some of it reads the world unchecked (15.00 CL-14835335 0x246948D).
    DefineUProperty(UObject*, EvalWorldContextObj)
};

// Epic's TGuardValue on EvalWorldContextObj.
struct FEvalWorldContextGuard
{
    FEvalWorldContextGuard(const UConversationNode* Node, UObject* NewValue)
        : Reference(Node->GetMember_EvalWorldContextObj())
        , OldValue(Reference)
    {
        Reference = NewValue;
    }
    ~FEvalWorldContextGuard() { Reference = OldValue; }

    UObject*& Reference;
    UObject* OldValue;
};

class UConversationNodeWithLinks : public UConversationNode
{
    DefineMovedUnrealClass(UConversationNodeWithLinks, CommonConversationRuntime, CommonDialogueRuntime)

public:
    DefineUProperty(TArray<FGuid>, OutputConnections)
    // UConversationNode's from 15.20 (CL-15070882), which a lookup from here finds as well.
    DefineRenamedUProperty(FGuid, Compiled_NodeGUID, NodeGUID)

    FConversationNodeHandle GetNodeHandle() const { return FConversationNodeHandle(Compiled_NodeGUID); }
};

class UConversationSubNode : public UConversationNode
{
    DefineMovedUnrealClass(UConversationSubNode, CommonConversationRuntime, CommonDialogueRuntime)
};

class UConversationRequirementNode : public UConversationSubNode
{
    DefineMovedUnrealClass(UConversationRequirementNode, CommonConversationRuntime, CommonDialogueRuntime)
    DefineUFunction(IsRequirementSatisfied)

public:
    EConversationRequirementResult IsRequirementSatisfied(const FConversationContext& Context) const;
};

class UConversationSideEffectNode : public UConversationSubNode
{
    DefineMovedUnrealClass(UConversationSideEffectNode, CommonConversationRuntime, CommonDialogueRuntime)
    DefineUFunction(ServerCauseSideEffect)

public:
    void ServerCauseSideEffect(const FConversationContext& Context) const;
};

class UConversationTaskNode : public UConversationNodeWithLinks
{
    DefineMovedUnrealClass(UConversationTaskNode, CommonConversationRuntime, CommonDialogueRuntime)
    DefineUFunction(ExecuteTaskNode)
    DefineUFunction(GetNodeBodyColor)
    DefineUFunction(IsRequirementSatisfied)

public:
    DefineUProperty(TArray<UConversationNode*>, SubNodes)

    EConversationRequirementResult IsRequirementSatisfied(const FConversationContext& Context) const;
    // The worst answer of the task and its requirement sub nodes.
    EConversationRequirementResult CheckRequirements(const FConversationContext& InContext) const;
    FConversationTaskResult ExecuteTaskNode(const FConversationContext& Context) const;
    FConversationTaskResult ExecuteTaskNodeWithSideEffects(const FConversationContext& InContext) const;
    void GatherChoices(FConversationBranchPointBuilder& BranchBuilder, const FConversationContext& Context) const;

    static void GenerateChoicesForDestinations(FConversationBranchPointBuilder& BranchBuilder, const FConversationContext& InContext, const TArray<FGuid>& CandidateDestinations);

    // GatherChoices' vtable slot; -1 where the build has none.
    static int32_t GetGatherChoicesIndex();
};

class UConversationLinkNode : public UConversationTaskNode
{
    DefineMovedUnrealClass(UConversationLinkNode, CommonConversationRuntime, CommonDialogueRuntime)

public:
    DefineUProperty(FGameplayTag, RemoteEntryTag)

    static void HookVTable();

private:
    static void GatherChoicesHK(const UConversationLinkNode* Node, FConversationBranchPointBuilder& BranchBuilder, const FConversationContext& Context);
};
