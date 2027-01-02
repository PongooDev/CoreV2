#include "pch.h"
#include "Conversation/FortConversationTaskNode.h"
#include "Abilities/FortGameplayAbility_ShowFutureStormCircle.h"
#include "Conversation/FortControllerEffect.h"
#include "Conversation/FortConversationTaskNode_GrantPlayerBounty.h"
#include "Conversation/FortNPCConversationParticipantComponent.h"
#include "ConversationInstance.h"
#include "ConversationRegistry.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Player/FortControllerComponent_TransientQuests.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortConversation, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortConversation)

// The task's virtuals by their distance from GatherChoices, in the order Epic declares them (15.00 CL-14835335 0x51 to 0x59
// around 0x54, as in 21.40).
enum ETaskNodeSlot : int32_t
{
    TaskNodeSlot_ExecuteTaskNode = -3,
    TaskNodeSlot_IsRequirementSatisfied = -2,
    TaskNodeSlot_GatherDynamicChoices = 2,
    TaskNodeSlot_GatherStaticExtraData = 3,
    TaskNodeSlot_HasPreviewData = 4,
    TaskNodeSlot_FillPreviewData = 5,
};

static void** GetVTable(UClass* Class)
{
    UObject* const Default = Class ? Class->GetDefaultObject() : nullptr;
    return Default ? *reinterpret_cast<void***>(Default) : nullptr;
}

template <class TFunction>
static TFunction GetTaskNodeVirtual(const UFortConversationTaskNode* Node, ETaskNodeSlot Slot)
{
    return reinterpret_cast<TFunction>((*reinterpret_cast<void** const*>(Node))[UConversationTaskNode::GetGatherChoicesIndex() + Slot]);
}

void UFortConversationTaskNode::GatherStaticExtraData(const FConversationContext& Context, TArray<FConversationNodeParameterPair>& InOutExtraData) const
{
    using FGatherStaticExtraData = void (*)(const UFortConversationTaskNode*, const FConversationContext&, TArray<FConversationNodeParameterPair>&);
    GetTaskNodeVirtual<FGatherStaticExtraData>(this, TaskNodeSlot_GatherStaticExtraData)(this, Context, InOutExtraData);
}

bool UFortConversationTaskNode::HasPreviewData(const FConversationContext& Context, const FClientConversationOptionEntry& PreviewedChoice) const
{
    return GetTaskNodeVirtual<bool (*)(const UFortConversationTaskNode*, const FConversationContext&, const FClientConversationOptionEntry&)>(this, TaskNodeSlot_HasPreviewData)(this, Context, PreviewedChoice);
}

void UFortConversationTaskNode::FillPreviewData(const FConversationContext& Context, const FClientConversationOptionEntry& PreviewedChoice, TArray<FConversationNodeParameterPair>& InOutExtraData) const
{
    using FFillPreviewData = void (*)(const UFortConversationTaskNode*, const FConversationContext&, const FClientConversationOptionEntry&, TArray<FConversationNodeParameterPair>&);
    GetTaskNodeVirtual<FFillPreviewData>(this, TaskNodeSlot_FillPreviewData)(this, Context, PreviewedChoice, InOutExtraData);
}

// 15.00 (CL-14835335) 0x2465E60 only jumps to the base's (0xB77480), so FillPreviewData (0x2465E70) has no caller left. Best
// guess: the first service behind the choice is the one shown.
// The base's returns nothing in 15.00 (21.40's a bool, always true): what is left in al is the low byte of ChoiceEntry's address,
// which is 0 for some depths of the stack.
bool UFortConversationChoiceWithPreviewNode::GenerateChoiceHK(const UFortConversationChoiceWithPreviewNode* Node, const FConversationContext& Context, FClientConversationOptionEntry& ChoiceEntry)
{
    GenerateChoiceOG(Node, Context, ChoiceEntry);
    // What is behind the choice may lead back to it.
    static bool bGatheringPreview = false;
    if (bGatheringPreview || !Context.bServer || !Context.ActiveConversation || !Context.ConversationRegistry || !Context.TaskBeingConsidered)
    {
        return true;
    }
    bGatheringPreview = true;
    FConversationBranchPointBuilder BranchBuilder;
    UConversationTaskNode::GenerateChoicesForDestinations(BranchBuilder, Context, Context.TaskBeingConsidered->OutputConnections);
    bGatheringPreview = false;
    for (const FConversationBranchPoint& BranchPoint : BranchBuilder.BranchPoints)
    {
        UConversationNode* const Previewed = Context.ConversationRegistry->GetRuntimeNodeFromGUID(BranchPoint.ClientChoice.ChoiceReference.NodeReference.NodeGUID);
        const UFortConversationTaskNode* const Task = Previewed && Previewed->IsA<UFortConversationTaskNode>() ? static_cast<UFortConversationTaskNode*>(Previewed) : nullptr;
        if (Task && Task->HasPreviewData(Context, BranchPoint.ClientChoice))
        {
            const FEvalWorldContextGuard Guard(Task, Context.ActiveConversation->GetWorld());
            Task->FillPreviewData(Context.CreateChildContext(Task), BranchPoint.ClientChoice, ChoiceEntry.ExtraData);
            break;
        }
    }
    return true;
}

// The virtuals' own names for a class's bodies: a result comes back through the caller's storage.
template <class T>
static FConversationTaskResult* ExecuteTaskNodeHK(const T* Node, void* Result, const FConversationContext& Context)
{
    return new (Result) FConversationTaskResult(Node->ExecuteTaskNode_Implementation(Context));
}

template <class T>
static EConversationRequirementResult IsRequirementSatisfiedHK(const T* Node, const FConversationContext& Context)
{
    return Node->IsRequirementSatisfied_Implementation(Context);
}

static void GatherDynamicChoicesHK(const UFortConversationTaskNode_SellItem* Node, FConversationBranchPointBuilder& BranchBuilder, const FConversationContext& Context)
{
    Node->GatherDynamicChoices(BranchBuilder, Context);
}

// A condition that answers a constant: ret 0 or 1, or refused (mov al, 2).
static bool IsConstantRequirement(void* Function)
{
    return Finder::IsStubFunction(reinterpret_cast<uintptr_t>(Function)) || Finder::BodyIs(reinterpret_cast<uintptr_t>(Function), { 0xB0, 0x02, 0xC3 });
}

template <class T>
static void RestoreExecuteTaskNode(const wchar_t* Name, int32_t Index, uintptr_t MaxStrippedSize = 0x20)
{
    void** const VTable = GetVTable(T::StaticClass());
    void** const Base = GetVTable(UConversationTaskNode::StaticClass());
    if (!VTable || !Base)
    {
        return;
    }
    // Stripped is the base's, or one that only hands back one of the context helpers' results (15.00 CL-14835335 0x2465C90,
    // 0x2465CB0: 0x1A bytes).
    const uintptr_t Function = reinterpret_cast<uintptr_t>(VTable[Index]);
    const uintptr_t End = Finder::FunctionEnd(Function);
    if (VTable[Index] != Base[Index] && (End <= Function || End - Function > MaxStrippedSize))
    {
        UE_LOG(LogFortConversation, Log, TEXT("Finder: %s is the build's own, left alone"), Name);
        return;
    }
    Hooks::SwapVTable(Name, VTable, Index, reinterpret_cast<void*>(&ExecuteTaskNodeHK<T>));
}

void UFortConversationTaskNode::HookVTables()
{
#if WITH_SERVER_CODE
    // Once, as UConversationInstance::HookNatives.
    static bool bHooked = false;
    if (bHooked || !StaticClass() || !UConversationInstance::IsAvailable() || GetGatherChoicesIndex() < 0)
    {
        return;
    }
    bHooked = true;
    const int32_t ExecuteIndex = GetGatherChoicesIndex() + TaskNodeSlot_ExecuteTaskNode;
    const int32_t RequirementIndex = GetGatherChoicesIndex() + TaskNodeSlot_IsRequirementSatisfied;
    const int32_t DynamicChoicesIndex = GetGatherChoicesIndex() + TaskNodeSlot_GatherDynamicChoices;
    void** const Base = GetVTable(StaticClass());
    void** const SellItem = GetVTable(UFortConversationTaskNode_SellItem::StaticClass());
    void** const HireNPC = GetVTable(UFortConversationTaskNode_HireNPC::StaticClass());
    void** const GrantQuest = GetVTable(UFortConversationTaskNode_GrantQuest::StaticClass());
    // One body for all of them, and none of its own for the quests': that is how the stripped ones look (15.00 CL-14835335
    // 0x2465C90 and the base's 0xB77430). On 15.50 (CL-15526472) the quests' has the others' body (0x2726610).
    if (!Base || !SellItem || !HireNPC || !GrantQuest || Finder::ImplementationIndex(FindStaticFunction_ExecuteTaskNode()) != ExecuteIndex
        || Finder::ImplementationIndex(FindStaticFunction_IsRequirementSatisfied()) != RequirementIndex || SellItem[ExecuteIndex] != HireNPC[ExecuteIndex]
        || (GrantQuest[ExecuteIndex] != Base[ExecuteIndex] && GrantQuest[ExecuteIndex] != SellItem[ExecuteIndex])
        || SellItem[DynamicChoicesIndex] != Base[DynamicChoicesIndex])
    {
        UE_LOG(LogFortConversation, Warning, TEXT("Finder: the characters' services aren't stripped as expected (slot %d), left alone"), ExecuteIndex);
        return;
    }
    RestoreExecuteTaskNode<UFortConversationTaskNode_SellItem>(L"UFortConversationTaskNode_SellItem::ExecuteTaskNode_Implementation", ExecuteIndex);
    RestoreExecuteTaskNode<UFortConversationTaskNode_UpgradeItem>(L"UFortConversationTaskNode_UpgradeItem::ExecuteTaskNode_Implementation", ExecuteIndex);
    RestoreExecuteTaskNode<UFortConversationTaskNode_HireNPC>(L"UFortConversationTaskNode_HireNPC::ExecuteTaskNode_Implementation", ExecuteIndex);
    RestoreExecuteTaskNode<UFortConversationTaskNode_DuelNPC>(L"UFortConversationTaskNode_DuelNPC::ExecuteTaskNode_Implementation", ExecuteIndex);
    RestoreExecuteTaskNode<UFortConversationTaskNode_FindActorByClass>(L"UFortConversationTaskNode_FindActorByClass::ExecuteTaskNode_Implementation", ExecuteIndex);
    RestoreExecuteTaskNode<UFortConversationTaskNode_GrantPlayerBounty>(L"UFortConversationTaskNode_GrantPlayerBounty::ExecuteTaskNode_Implementation", ExecuteIndex);
    // From 16.00, where the two share one vtable: the first swap is for both, and the log calls the second the build's own.
    if (UFortConversationTaskNode_ApplyAbility::HasGrantedAbility())
    {
        // Here, as the server starts: a scan of the whole code.
        Finder::ResolveAbilityAnimationTriggerLive();
        RestoreExecuteTaskNode<UFortConversationTaskNode_RiftToGo>(L"UFortConversationTaskNode_RiftToGo::ExecuteTaskNode_Implementation", ExecuteIndex);
        RestoreExecuteTaskNode<UFortConversationTaskNode_PropDisguise>(L"UFortConversationTaskNode_PropDisguise::ExecuteTaskNode_Implementation", ExecuteIndex);
    }
    if (UFortConversationTaskNode_ShowFutureStormCircle::HasGrantedAbility() && UFortGameplayAbility_ShowFutureStormCircle::IsRestored())
    {
        RestoreExecuteTaskNode<UFortConversationTaskNode_ShowFutureStormCircle>(L"UFortConversationTaskNode_ShowFutureStormCircle::ExecuteTaskNode_Implementation", ExecuteIndex);
    }
    RestoreExecuteTaskNode<UFortConversationTaskNode_RevealDisguise>(L"UFortConversationTaskNode_RevealDisguise::ExecuteTaskNode_Implementation", ExecuteIndex);
    if (UFortNPCConversationParticipantComponent::HasGifts() && UFortControllerEffect::StaticClass() && FConversationGiftTypeDefinition::StaticStruct())
    {
        RestoreExecuteTaskNode<UFortConversationTaskNode_GiveGift>(L"UFortConversationTaskNode_GiveGift::ExecuteTaskNode_Implementation", ExecuteIndex);
        UFortControllerEffect_NPCGiveItem::HookVTable();
    }
    // Looked for now, so that a start without a player's talk shows a miss too.
    UFortControllerComponent_TransientQuests::CanGrantTransientQuest();
    // The two that say which quest; the class between them is abstract.
    RestoreExecuteTaskNode<UFortConversationTaskNode_GrantStaticQuest>(L"UFortConversationTaskNode_GrantStaticQuest::ExecuteTaskNode_Implementation", ExecuteIndex);
    RestoreExecuteTaskNode<UFortConversationTaskNode_GrantSlottedQuest>(L"UFortConversationTaskNode_GrantSlottedQuest::ExecuteTaskNode_Implementation", ExecuteIndex);
    // What is left of it (16.10 CL-15913292 0x467DD1C) finds the player's quest manager and advances the conversation.
    RestoreExecuteTaskNode<UFortConversationTaskNode_TurnInQuest>(L"UFortConversationTaskNode_TurnInQuest::ExecuteTaskNode_Implementation", ExecuteIndex, 0x80);

    // Hire, upgrade and intel keep their own conditions; these two answer a constant.
    if (IsConstantRequirement(SellItem[RequirementIndex]))
    {
        Hooks::SwapVTable(L"UFortConversationTaskNode_SellItem::IsRequirementSatisfied_Implementation", SellItem, RequirementIndex, reinterpret_cast<void*>(&IsRequirementSatisfiedHK<UFortConversationTaskNode_SellItem>));
    }
    void** const GrantPlayerBounty = GetVTable(UFortConversationTaskNode_GrantPlayerBounty::StaticClass());
    if (GrantPlayerBounty && IsConstantRequirement(GrantPlayerBounty[RequirementIndex]))
    {
        Hooks::SwapVTable(L"UFortConversationTaskNode_GrantPlayerBounty::IsRequirementSatisfied_Implementation", GrantPlayerBounty, RequirementIndex,
            reinterpret_cast<void*>(&IsRequirementSatisfiedHK<UFortConversationTaskNode_GrantPlayerBounty>));
    }
    Hooks::SwapVTable(L"UFortConversationTaskNode_SellItem::GatherDynamicChoices", SellItem, DynamicChoicesIndex, reinterpret_cast<void*>(&GatherDynamicChoicesHK));

    // GenerateChoice is a choice node's first virtual, as IsRequirementSatisfied is a requirement's.
    const int32_t GenerateChoiceIndex = Finder::ImplementationIndex(UConversationRequirementNode::FindStaticFunction_IsRequirementSatisfied());
    void** const ChoiceWithPreview = GetVTable(UFortConversationChoiceWithPreviewNode::StaticClass());
    // Stripped is a jump to the base's.
    if (ChoiceWithPreview && GenerateChoiceIndex > 0 && *static_cast<const uint8_t*>(ChoiceWithPreview[GenerateChoiceIndex]) != 0xE9)
    {
        UE_LOG(LogFortConversation, Log, TEXT("Finder: UFortConversationChoiceWithPreviewNode::GenerateChoice is the build's own, left alone"));
    }
    else if (ChoiceWithPreview && GenerateChoiceIndex > 0)
    {
        Hooks::SwapVTable(L"UFortConversationChoiceWithPreviewNode::GenerateChoice", ChoiceWithPreview, GenerateChoiceIndex, reinterpret_cast<void*>(&UFortConversationChoiceWithPreviewNode::GenerateChoiceHK),
            reinterpret_cast<void**>(&UFortConversationChoiceWithPreviewNode::GenerateChoiceOG));
    }
#endif
}
