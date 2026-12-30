#include "pch.h"
#include "ConversationInstance.h"
#include "Conversation/FortNPCConversationParticipantComponent.h"
#include "ConversationLibrary.h"
#include "ConversationNode.h"
#include "ConversationParticipantComponent.h"
#include "ConversationRegistry.h"
#include "Finder.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetTextLibrary.h"
#include "Math/UnrealMathUtility.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogCommonConversation, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogCommonConversation)

// A step's task is at work. What it gives and takes sets off the players' inventory events, and the step sends its own choices.
static int32_t RunningTasks = 0;

struct FRunningTaskScope
{
    FRunningTaskScope() { ++RunningTasks; }
    ~FRunningTaskScope() { --RunningTasks; }
};

// The flow is Epic's CommonConversation's. 21.40's build still holds ResetConversationProgress (0x1440D4080),
// SetNextChoices (0x1440D55A0), UpdateNextChoices (0x1440D84C0) and FindBranchPointFromClientChoice (0x1440C8CF0).

bool UConversationInstance::IsAvailable()
{
    static const bool bAvailable = []
    {
        if (!StaticClass() || !Member_Participants.IsAvailable())
        {
            return false;
        }
        // 14.60 (CL-14786821) has the plugin, with other layouts, and no characters to talk to.
        if (!UFortTandemCharacterData::StaticClass())
        {
            UE_LOG(LogCommonConversation, Log, TEXT("Finder: this build has no characters to talk to, so no conversation starts"));
            return false;
        }
        struct FStructSize
        {
            UScriptStruct* Struct;
            size_t Size;
        };
        const FStructSize Structs[] = { { FConversationContext::StaticStruct(), sizeof(FConversationContext) }, { FConversationTaskResult::StaticStruct(), sizeof(FConversationTaskResult) },
            { FConversationBranchPoint::StaticStruct(), sizeof(FConversationBranchPoint) }, { FClientConversationMessagePayload::StaticStruct(), sizeof(FClientConversationMessagePayload) },
            { FAdvanceConversationRequest::StaticStruct(), sizeof(FAdvanceConversationRequest) }, { FConversationParticipantEntry::StaticStruct(), sizeof(FConversationParticipantEntry) } };
        for (const FStructSize& Entry : Structs)
        {
            if (!Entry.Struct || static_cast<size_t>(Entry.Struct->GetStructureSize()) != Entry.Size)
            {
                UE_LOG(LogCommonConversation, Error, TEXT("Finder: one of the conversation's structs has another size in this build, so no conversation starts"));
                return false;
            }
        }
        if (!UConversationRegistry::IsAvailable())
        {
            UE_LOG(LogCommonConversation, Error, TEXT("Finder: UConversationRegistry has another layout in this build, so no conversation starts"));
            return false;
        }
        const size_t End = static_cast<size_t>(Member_Participants.GetOffsetChecked()) + sizeof(FConversationParticipants) + sizeof(FServerState);
        if (static_cast<size_t>(StaticClass()->GetStructureSize()) != End)
        {
            UE_LOG(LogCommonConversation, Error, TEXT("Finder: UConversationInstance is 0x%X bytes, not 0x%X, so no conversation starts"), StaticClass()->GetStructureSize(), static_cast<int32_t>(End));
            return false;
        }
        return true;
    }();
    return bAvailable;
}

void UConversationInstance::HookNatives()
{
#if WITH_SERVER_CODE
    // Asked for each world: the next match's would find Core's own in place of the stripped ones.
    static bool bHooked = false;
    if (bHooked || !StaticClass() || !IsAvailable())
    {
        return;
    }
    bHooked = true;
    UConversationContextHelpers::HookNatives();
    UConversationLinkNode::HookVTable();
    UConversationParticipantComponent::HookVTables();
    UConversationLibrary::HookNatives();
#endif
}

void UConversationInstance::ServerRemoveParticipant(const FGameplayTag& ParticipantID)
{
    for (int32_t Index = 0; Index < Participants.List.Num(); ++Index)
    {
        const FConversationParticipantEntry Entry = Participants.List[Index];
        if (!(Entry.ParticipantID == ParticipantID))
        {
            continue;
        }
        UConversationParticipantComponent* const Component = GetServerState().bConversationStarted ? Entry.GetParticipantComponent() : nullptr;
        if (Component)
        {
            Component->ServerNotifyConversationEnded(this);
        }
        Participants.List.RemoveAt(Index);
        break;
    }
}

void UConversationInstance::ServerAssignParticipant(const FGameplayTag& ParticipantID, AActor* ParticipantActor)
{
    if (!ParticipantID.IsValid() || !ParticipantActor)
    {
        return;
    }
    ServerRemoveParticipant(ParticipantID);

    FConversationParticipantEntry NewEntry;
    NewEntry.ParticipantID = ParticipantID;
    NewEntry.Actor = ParticipantActor;
    Participants.List.Add(NewEntry);

    UConversationParticipantComponent* const Component = GetServerState().bConversationStarted ? NewEntry.GetParticipantComponent() : nullptr;
    if (Component)
    {
        Component->ServerNotifyConversationStarted(this, ParticipantID);
    }
}

TArray<FGuid> UConversationInstance::DetermineBranches(const FConversationContext& Context, const TArray<FGuid>& PotentialStartingPoints, EConversationRequirementResult MaximumRequirementResult)
{
    TArray<FGuid> EnabledPaths;
    for (const FGuid& TestGUID : PotentialStartingPoints)
    {
        UConversationNode* const TestNode = Context.ConversationRegistry->GetRuntimeNodeFromGUID(TestGUID);
        if (TestNode && TestNode->IsA<UConversationTaskNode>() && static_cast<UConversationTaskNode*>(TestNode)->CheckRequirements(Context) <= MaximumRequirementResult)
        {
            EnabledPaths.Add(TestGUID);
        }
    }
    return EnabledPaths;
}

void UConversationInstance::ServerStartConversation(const FGameplayTag& EntryPoint)
{
    FServerState& State = GetServerState();
    ResetConversationProgress();
    State.StartingEntryGameplayTag = EntryPoint;

    const FConversationContext Context = FConversationContext::CreateServerContext(this, nullptr);
    const TArray<FGuid> LegalStartingPoints = Context.ConversationRegistry ? DetermineBranches(Context, Context.ConversationRegistry->GetOutputLinkGUIDs(EntryPoint)) : TArray<FGuid>();
    if (LegalStartingPoints.Num() == 0)
    {
        UE_LOG(LogCommonConversation, Warning, TEXT("Conversation %s has no entry point to start from (registry %s)"), *EntryPoint.TagName.ToString(), Context.ConversationRegistry ? TEXT("found") : TEXT("not found"));
        ServerAbortConversation();
        return;
    }

    State.StartingBranchPoint.ClientChoice.ChoiceReference = FConversationChoiceReference(LegalStartingPoints[FMath::RandRange(0, LegalStartingPoints.Num() - 1)]);
    State.CurrentBranchPoint = State.StartingBranchPoint;

    const TArray<FConversationParticipantEntry> ListCopy = Participants.List;
    for (const FConversationParticipantEntry& ParticipantEntry : ListCopy)
    {
        if (UConversationParticipantComponent* const Component = ParticipantEntry.GetParticipantComponent())
        {
            Component->ServerNotifyConversationStarted(this, ParticipantEntry.ParticipantID);
        }
    }
    State.bConversationStarted = true;
    // Epic's OnStarted and OnEnded aren't called: UFortConversationInstance's (15.00 CL-14835335 0x2472250, 0x24702E0) only send
    // Athena.NPC.StartConversation and its end to the player's analytics provider, unchecked: without one the server crashes.
    UE_LOG(LogCommonConversation, Log, TEXT("Conversation %s started with %d participants"), *EntryPoint.TagName.ToString(), ListCopy.Num());

    OnCurrentConversationNodeModified();
}

void UConversationInstance::ServerAdvanceConversation(const FAdvanceConversationRequest& InChoicePicked)
{
    FServerState& State = GetServerState();
    if (!State.bConversationStarted || !GetCurrentNodeHandle().IsValid())
    {
        return;
    }

    TArray<FConversationBranchPoint> CandidateDestinations;
    if (InChoicePicked.Choice.NodeReference.IsValid())
    {
        // Only what the server offered can be chosen.
        const FConversationBranchPoint* const BranchPoint = FindBranchPointFromClientChoice(InChoicePicked.Choice);
        if (!BranchPoint)
        {
            UE_LOG(LogCommonConversation, Warning, TEXT("A conversation's choice wasn't among the ones offered, the conversation ends"));
            ServerAbortConversation();
            return;
        }
        CandidateDestinations.Add(*BranchPoint);
    }
    else
    {
        for (const FConversationBranchPoint& BranchPoint : State.CurrentBranchPoints)
        {
            if (BranchPoint.ClientChoice.ChoiceType != EConversationChoiceType::UserChoiceUnavailable)
            {
                CandidateDestinations.Add(BranchPoint);
            }
        }
    }

    // The requirements may have changed since the choices were sent.
    const FConversationContext Context = FConversationContext::CreateServerContext(this, nullptr);
    TArray<FConversationBranchPoint> ValidDestinations;
    for (const FConversationBranchPoint& BranchPoint : CandidateDestinations)
    {
        UConversationNode* const Node = Context.ConversationRegistry ? Context.ConversationRegistry->GetRuntimeNodeFromGUID(BranchPoint.ClientChoice.ChoiceReference.NodeReference.NodeGUID) : nullptr;
        if (Node && Node->IsA<UConversationTaskNode>() && static_cast<UConversationTaskNode*>(Node)->CheckRequirements(Context) == EConversationRequirementResult::Passed)
        {
            ValidDestinations.Add(BranchPoint);
        }
    }

    if (ValidDestinations.Num() > 0)
    {
        ModifyCurrentConversationNode(FConversationBranchPoint(ValidDestinations[FMath::RandRange(0, ValidDestinations.Num() - 1)]));
    }
    else if (State.ScopeStack.Num() > 0 && CandidateDestinations.Num() == 0)
    {
        ModifyCurrentConversationNode(State.ScopeStack.Pop());
    }
    else
    {
        ServerAbortConversation();
    }
}

void UConversationInstance::ServerAbortConversation()
{
    FServerState& State = GetServerState();
    if (State.bConversationStarted)
    {
        // First, so nothing the end sets off comes back in.
        State.bConversationStarted = false;
        const TArray<FConversationParticipantEntry> ListCopy = Participants.List;
        for (const FConversationParticipantEntry& ParticipantEntry : ListCopy)
        {
            if (UConversationParticipantComponent* const Component = ParticipantEntry.GetParticipantComponent())
            {
                Component->ServerNotifyConversationEnded(this);
            }
        }
        UE_LOG(LogCommonConversation, Log, TEXT("Conversation %s ended"), *State.StartingEntryGameplayTag.TagName.ToString());
    }
    ResetConversationProgress();
    State.ScopeStack.Reset();
}

void UConversationInstance::ModifyCurrentConversationNode(const FConversationChoiceReference& NewChoice)
{
    FConversationBranchPoint BranchPoint;
    BranchPoint.ClientChoice.ChoiceReference = NewChoice;
    ModifyCurrentConversationNode(BranchPoint);
}

void UConversationInstance::ModifyCurrentConversationNode(const FConversationBranchPoint& NewBranchPoint)
{
    FServerState& State = GetServerState();
    State.CurrentBranchPoint = NewBranchPoint;
    for (const FConversationNodeHandle& ReturnNode : State.CurrentBranchPoint.ReturnScopeStack)
    {
        State.ScopeStack.Add(FConversationChoiceReference(ReturnNode));
    }
    OnCurrentConversationNodeModified();
}

void UConversationInstance::OnCurrentConversationNodeModified()
{
    const FRunningTaskScope TaskScope;
    const FConversationNodeHandle CurrentNode = GetCurrentNodeHandle();
    FConversationContext Context = FConversationContext::CreateServerContext(this, nullptr);
    UConversationNode* const Node = Context.ConversationRegistry ? Context.ConversationRegistry->GetRuntimeNodeFromGUID(CurrentNode.NodeGUID) : nullptr;
    if (!Node || !Node->IsA<UConversationTaskNode>())
    {
        ServerAbortConversation();
        return;
    }
    const UConversationTaskNode* const TaskNode = static_cast<UConversationTaskNode*>(Node);
    Context.TaskBeingConsidered = TaskNode;
    const FConversationTaskResult TaskResult = TaskNode->ExecuteTaskNodeWithSideEffects(Context);
    // The task may have ended the talk itself (a duel).
    if (!GetServerState().bConversationStarted)
    {
        return;
    }

    const TArray<FConversationParticipantEntry> ListCopy = Participants.List;
    for (const FConversationParticipantEntry& ParticipantEntry : ListCopy)
    {
        if (UConversationParticipantComponent* const Component = ParticipantEntry.GetParticipantComponent())
        {
            Component->ServerNotifyExecuteTaskAndSideEffects(CurrentNode);
        }
    }

    if (TaskResult.Type == EConversationTaskResultType::GetAdvanceConversation())
    {
        UpdateNextChoices(Context);
        ServerAdvanceConversation(FAdvanceConversationRequest());
    }
    else if (TaskResult.Type == EConversationTaskResultType::GetAdvanceConversationWithChoice())
    {
        ModifyCurrentConversationNode(TaskResult.AdvanceToChoice.Choice);
    }
    else if (TaskResult.Type == EConversationTaskResultType::GetPauseConversationAndSendClientChoices())
    {
        PauseConversationAndSendClientChoices(Context, TaskResult.Message);
    }
    else if (TaskResult.Type == EConversationTaskResultType::GetReturnToLastClientChoice())
    {
        ReturnToLastClientChoice();
    }
    else if (TaskResult.Type == EConversationTaskResultType::GetReturnToCurrentClientChoice())
    {
        ReturnToCurrentClientChoice();
    }
    else if (TaskResult.Type == EConversationTaskResultType::GetReturnToConversationStart())
    {
        ReturnToStart();
    }
    else
    {
        ServerAbortConversation();
    }
}

void UConversationInstance::PauseConversationAndSendClientChoices(const FConversationContext& Context, const FClientConversationMessage& ClientMessage)
{
    FServerState& State = GetServerState();
    UpdateNextChoices(Context);

    FCheckpoint Checkpoint;
    Checkpoint.ClientBranchPoint = State.CurrentBranchPoint;
    Checkpoint.ScopeStack = State.ScopeStack;
    // A step returned to is the last one already.
    if (State.ClientBranchPoints.Num() == 0 || !(State.ClientBranchPoints.Last().ClientBranchPoint.ClientChoice.ChoiceReference == State.CurrentBranchPoint.ClientChoice.ChoiceReference))
    {
        State.ClientBranchPoints.Add(Checkpoint);
    }

    FClientConversationMessagePayload Payload;
    Payload.Message = ClientMessage;
    Payload.Options = State.CurrentUserChoices;
    Payload.CurrentNode = GetCurrentNodeHandle();
    Payload.Participants = Participants;
    const TArray<FConversationParticipantEntry> ListCopy = Participants.List;
    for (const FConversationParticipantEntry& ParticipantEntry : ListCopy)
    {
        if (UConversationParticipantComponent* const Component = ParticipantEntry.GetParticipantComponent())
        {
            Component->SendClientConversationMessage(Context, Payload);
        }
    }
}

static bool HasSameChoices(const TArray<FClientConversationOptionEntry>& Left, const TArray<FClientConversationOptionEntry>& Right)
{
    if (Left.Num() != Right.Num())
    {
        return false;
    }
    for (int32_t Index = 0; Index < Left.Num(); ++Index)
    {
        const TArray<FConversationNodeParameterPair>& LeftData = Left[Index].ExtraData;
        const TArray<FConversationNodeParameterPair>& RightData = Right[Index].ExtraData;
        if (Left[Index].ChoiceType != Right[Index].ChoiceType || !(Left[Index].ChoiceReference == Right[Index].ChoiceReference) || LeftData.Num() != RightData.Num())
        {
            return false;
        }
        for (int32_t Pair = 0; Pair < LeftData.Num(); ++Pair)
        {
            if (!(LeftData[Pair].Name == RightData[Pair].Name) || !(LeftData[Pair].Value == RightData[Pair].Value))
            {
                return false;
            }
        }
    }
    return true;
}

void UConversationInstance::ServerRefreshConversationChoices()
{
    FServerState& State = GetServerState();
    if (!State.bConversationStarted || RunningTasks > 0)
    {
        return;
    }
    const FConversationContext Context = FConversationContext::CreateServerContext(this, nullptr);
    if (!Context.ConversationRegistry)
    {
        return;
    }
    const TArray<FClientConversationOptionEntry> OldChoices = State.CurrentUserChoices;
    UpdateNextChoices(Context);
    if (HasSameChoices(OldChoices, State.CurrentUserChoices))
    {
        return;
    }
    UE_LOG(LogCommonConversation, Log, TEXT("Conversation %s: the choices changed while it waits, %d are sent"), *State.StartingEntryGameplayTag.TagName.ToString(), State.CurrentUserChoices.Num());
    const TArray<FConversationParticipantEntry> ListCopy = Participants.List;
    for (const FConversationParticipantEntry& ParticipantEntry : ListCopy)
    {
        if (UConversationParticipantComponent* const Component = ParticipantEntry.GetParticipantComponent())
        {
            Component->SendClientUpdatedChoices(Context, State.CurrentUserChoices);
        }
    }
}

void UConversationInstance::ReturnToLastClientChoice()
{
    FServerState& State = GetServerState();
    if (State.ClientBranchPoints.Num() > 1)
    {
        State.ClientBranchPoints.Pop();
    }
    ReturnToCurrentClientChoice();
}

void UConversationInstance::ReturnToCurrentClientChoice()
{
    FServerState& State = GetServerState();
    if (State.ClientBranchPoints.Num() == 0)
    {
        ServerAbortConversation();
        return;
    }
    const FCheckpoint Checkpoint = State.ClientBranchPoints.Last();
    State.CurrentBranchPoint = Checkpoint.ClientBranchPoint;
    State.ScopeStack = Checkpoint.ScopeStack;
    OnCurrentConversationNodeModified();
}

void UConversationInstance::ReturnToStart()
{
    FServerState& State = GetServerState();
    const FGameplayTag EntryPoint = State.StartingEntryGameplayTag;
    const FConversationBranchPoint StartingPoint = State.StartingBranchPoint;
    ResetConversationProgress();
    State.ScopeStack.Reset();
    State.StartingEntryGameplayTag = EntryPoint;
    State.StartingBranchPoint = StartingPoint;
    State.CurrentBranchPoint = StartingPoint;
    OnCurrentConversationNodeModified();
}

void UConversationInstance::ResetConversationProgress()
{
    FServerState& State = GetServerState();
    State.StartingEntryGameplayTag = FGameplayTag();
    State.StartingBranchPoint = FConversationBranchPoint();
    State.CurrentBranchPoint = FConversationBranchPoint();
    State.CurrentBranchPoints.Reset();
    State.ClientBranchPoints.Reset();
    State.CurrentUserChoices.Reset();
}

void UConversationInstance::UpdateNextChoices(const FConversationContext& Context)
{
    FConversationBranchPointBuilder BranchBuilder;
    const FGuid CurrentNode = GetCurrentNodeHandle().NodeGUID;
    UConversationNode* const Node = Context.ConversationRegistry->GetRuntimeNodeFromGUID(CurrentNode);
    if (Node && Node->IsA<UConversationTaskNode>())
    {
        UConversationTaskNode::GenerateChoicesForDestinations(BranchBuilder, Context.CreateChildContext(static_cast<UConversationTaskNode*>(Node)),
            Context.ConversationRegistry->GetOutputLinkGUIDs(CurrentNode));
    }
    SetNextChoices(BranchBuilder.BranchPoints);
}

void UConversationInstance::SetNextChoices(const TArray<FConversationBranchPoint>& AllChoices)
{
    FServerState& State = GetServerState();
    State.CurrentUserChoices.Reset();
    State.CurrentBranchPoints = AllChoices;
    for (const FConversationBranchPoint& BranchPoint : State.CurrentBranchPoints)
    {
        if (BranchPoint.ClientChoice.ChoiceType != EConversationChoiceType::ServerOnly)
        {
            State.CurrentUserChoices.Add(BranchPoint.ClientChoice);
        }
    }
    // The talk goes on, but the player has nothing to pick: one choice without a node, which takes any way there is.
    if ((State.CurrentBranchPoints.Num() > 0 || State.ScopeStack.Num() > 0) && State.CurrentUserChoices.Num() == 0)
    {
        // Epic's is the localized text ConversationInstance_DefaultText (ConversationInstance).
        static const FText DefaultText = UKismetTextLibrary::Conv_StringToText(FString(TEXT("Continue")));
        FClientConversationOptionEntry DefaultChoice;
        DefaultChoice.ChoiceText = DefaultText;
        DefaultChoice.ChoiceType = EConversationChoiceType::UserChoiceAvailable;
        State.CurrentUserChoices.Add(DefaultChoice);
    }
}

const FConversationBranchPoint* UConversationInstance::FindBranchPointFromClientChoice(const FConversationChoiceReference& InChoice) const
{
    for (const FConversationBranchPoint& BranchPoint : GetServerState().CurrentBranchPoints)
    {
        if (BranchPoint.ClientChoice.ChoiceType != EConversationChoiceType::ServerOnly && BranchPoint.ClientChoice.ChoiceReference == InChoice)
        {
            return &BranchPoint;
        }
    }
    return nullptr;
}
