#include "pch.h"
#include "ConversationNode.h"
#include "ConversationInstance.h"
#include "ConversationRegistry.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Hooks.h"
#include "ReflectionParams.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogCommonDialogueNodes, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogCommonDialogueNodes)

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

// The Blueprint native events' own C++ calls (FindFunctionChecked by name): a node's Blueprint may override each, as Speech_C
// does ExecuteTaskNode, and ProcessEvent runs the function it is given.
static UFunction* FindEvent(const UConversationNode* Node, const UFunction* Function)
{
    return Function ? const_cast<UConversationNode*>(Node)->FindFunction(Function->GetFName()) : nullptr;
}
static EConversationRequirementResult CallIsRequirementSatisfied(const UConversationNode* Node, UFunction* Function, const FConversationContext& Context)
{
    Reflection::FParams Params(FindEvent(Node, Function), true);
    if (!Params.Set(L"Context", Context) || !Params.Call(const_cast<UConversationNode*>(Node)))
    {
        return EConversationRequirementResult::FailedAndHidden;
    }
    return Params.Take<EConversationRequirementResult>(L"ReturnValue");
}

EConversationRequirementResult UConversationRequirementNode::IsRequirementSatisfied(const FConversationContext& Context) const
{
    return CallIsRequirementSatisfied(this, FindStaticFunction_IsRequirementSatisfied(), Context);
}

EConversationRequirementResult UConversationTaskNode::IsRequirementSatisfied(const FConversationContext& Context) const
{
    return CallIsRequirementSatisfied(this, FindStaticFunction_IsRequirementSatisfied(), Context);
}

void UConversationSideEffectNode::ServerCauseSideEffect(const FConversationContext& Context) const
{
    Reflection::FParams Params(FindEvent(this, FindStaticFunction_ServerCauseSideEffect()), true);
    if (Params.Set(L"Context", Context))
    {
        Params.Call(const_cast<UConversationSideEffectNode*>(this));
    }
}

EConversationRequirementResult UConversationTaskNode::CheckRequirements(const FConversationContext& InContext) const
{
    const FConversationContext Context = InContext.CreateChildContext(this);
    UObject* const World = InContext.ActiveConversation->GetWorld();
    EConversationRequirementResult FinalResult;
    {
        const FEvalWorldContextGuard Guard(this, World);
        FinalResult = IsRequirementSatisfied(Context);
    }
    for (UConversationNode* const SubNode : SubNodes)
    {
        if (SubNode && SubNode->IsA<UConversationRequirementNode>())
        {
            const FEvalWorldContextGuard Guard(SubNode, World);
            const EConversationRequirementResult RequirementResult = static_cast<UConversationRequirementNode*>(SubNode)->IsRequirementSatisfied(Context);
            FinalResult = RequirementResult > FinalResult ? RequirementResult : FinalResult;
        }
    }
    return FinalResult;
}

FConversationTaskResult UConversationTaskNode::ExecuteTaskNode(const FConversationContext& Context) const
{
    Reflection::FParams Params(FindEvent(this, FindStaticFunction_ExecuteTaskNode()), true);
    if (!Params.Set(L"Context", Context) || !Params.Call(const_cast<UConversationTaskNode*>(this)))
    {
        FConversationTaskResult Aborted;
        Aborted.Type = EConversationTaskResultType::GetAbortConversation();
        return Aborted;
    }
    return *Params.Get<FConversationTaskResult>(L"ReturnValue");
}

FConversationTaskResult UConversationTaskNode::ExecuteTaskNodeWithSideEffects(const FConversationContext& InContext) const
{
    UObject* const World = InContext.ActiveConversation->GetWorld();
    const FEvalWorldContextGuard Guard(this, World);
    const FConversationTaskResult Result = ExecuteTaskNode(InContext);
    for (UConversationNode* const SubNode : SubNodes)
    {
        if (SubNode && SubNode->IsA<UConversationSideEffectNode>())
        {
            const FEvalWorldContextGuard SubNodeGuard(SubNode, World);
            static_cast<UConversationSideEffectNode*>(SubNode)->ServerCauseSideEffect(InContext);
        }
    }
    return Result;
}

int32_t UConversationTaskNode::GetGatherChoicesIndex()
{
    // Epic declares it right after GetNodeBodyColor (15.00 CL-14835335 slots 0x53 and 0x54, as in 21.40).
    static const int32_t Index = []
    {
        UFunction* const Function = StaticClass() ? FindStaticFunction_GetNodeBodyColor() : nullptr;
        const int32_t BodyColorIndex = Function ? Finder::ImplementationIndex(Function) : -1;
        return BodyColorIndex > 0 ? BodyColorIndex + 1 : -1;
    }();
    return Index;
}

void UConversationTaskNode::GatherChoices(FConversationBranchPointBuilder& BranchBuilder, const FConversationContext& Context) const
{
    using FGatherChoices = void (*)(const UConversationTaskNode*, FConversationBranchPointBuilder&, const FConversationContext&);
    const int32_t Index = GetGatherChoicesIndex();
    if (Index > 0)
    {
        (*reinterpret_cast<FGatherChoices* const*>(this))[Index](this, BranchBuilder, Context);
    }
}

void UConversationTaskNode::GenerateChoicesForDestinations(FConversationBranchPointBuilder& BranchBuilder, const FConversationContext& InContext, const TArray<FGuid>& CandidateDestinations)
{
    for (const FGuid& DestinationGUID : CandidateDestinations)
    {
        UConversationNode* const DestinationNode = InContext.ConversationRegistry->GetRuntimeNodeFromGUID(DestinationGUID);
        if (!DestinationNode || !DestinationNode->IsA<UConversationTaskNode>())
        {
            continue;
        }
        const UConversationTaskNode* const DestinationTaskNode = static_cast<UConversationTaskNode*>(DestinationNode);
        const FEvalWorldContextGuard Guard(DestinationTaskNode, InContext.ActiveConversation->GetWorld());
        const int32_t StartingNumber = BranchBuilder.Num();
        const FConversationContext DestinationContext = InContext.CreateChildContext(DestinationTaskNode);
        DestinationTaskNode->GatherChoices(BranchBuilder, DestinationContext);
        // A task without a choice of its own is still a way on, one only the server takes.
        if (BranchBuilder.Num() == StartingNumber && DestinationTaskNode->CheckRequirements(InContext) == EConversationRequirementResult::Passed)
        {
            FConversationBranchPoint BranchPoint;
            BranchPoint.ReturnScopeStack = DestinationContext.ReturnScopeStack;
            BranchPoint.ClientChoice.ChoiceReference = FConversationChoiceReference(DestinationTaskNode->GetNodeHandle());
            BranchBuilder.BranchPoints.Add(BranchPoint);
        }
    }
}

void UConversationLinkNode::GatherChoicesHK(const UConversationLinkNode* Node, FConversationBranchPointBuilder& BranchBuilder, const FConversationContext& Context)
{
    if (!Context.bServer || !Context.ActiveConversation || !Context.ConversationRegistry)
    {
        return;
    }
    const TArray<FGuid> LegalStartingPoints = UConversationInstance::DetermineBranches(Context, Context.ConversationRegistry->GetOutputLinkGUIDs(Node->RemoteEntryTag),
        EConversationRequirementResult::FailedButVisible);
    if (LegalStartingPoints.Num() == 0)
    {
        return;
    }
    // What is behind the link comes back to it when it runs out of steps.
    GenerateChoicesForDestinations(BranchBuilder, Context.CreateReturnScopeContext(Node->GetNodeHandle()), LegalStartingPoints);
}

void UConversationLinkNode::HookVTable()
{
    const int32_t Index = GetGatherChoicesIndex();
    UObject* const Default = StaticClass() ? StaticClass()->GetDefaultObject() : nullptr;
    if (Index < 0 || !Default || !Finder::IsStubFunction((*reinterpret_cast<uintptr_t**>(Default))[Index]))
    {
        UE_LOG(LogCommonDialogueNodes, Warning, TEXT("Finder: UConversationLinkNode::GatherChoices isn't stripped where it is expected (slot %d), left alone"), Index);
        return;
    }
    Hooks::SwapVTable(L"UConversationLinkNode::GatherChoices", *reinterpret_cast<void***>(Default), Index, reinterpret_cast<void*>(&GatherChoicesHK));
}
