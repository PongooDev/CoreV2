#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "GameplayTagContainer.h"
#include "Internationalization/Text.h"
#include "Misc/Guid.h"
#include "Reflection.h"

class AActor;
class UConversationParticipantComponent;

// Epic's CommonConversation types as 15.00 (CL-14835335) lays them out. Every member is reflected:
// UConversationInstance::HookNatives compares the sizes with the build's before anything uses them.

enum class EConversationRequirementResult : uint8_t
{
    Passed,
    FailedButVisible,
    FailedAndHidden,
};

enum class EConversationChoiceType : uint8_t
{
    ServerOnly,
    UserChoiceAvailable,
    UserChoiceUnavailable,
};

struct FConversationNodeHandle
{
    DefineUnrealStruct(FConversationNodeHandle, CommonDialogueRuntime)

    FConversationNodeHandle() = default;
    FConversationNodeHandle(const FGuid& InNodeGUID) : NodeGUID(InNodeGUID) {}

    bool IsValid() const { return NodeGUID.IsValid(); }
    bool operator==(const FConversationNodeHandle& Other) const { return NodeGUID == Other.NodeGUID; }

    FGuid NodeGUID;
};

struct FConversationNodeParameterPair
{
    DefineUnrealStruct(FConversationNodeParameterPair, CommonDialogueRuntime)

    FString Name;
    FString Value;
};

struct FConversationChoiceReference
{
    DefineUnrealStruct(FConversationChoiceReference, CommonDialogueRuntime)

    FConversationChoiceReference() = default;
    FConversationChoiceReference(const FConversationNodeHandle& InNodeReference) : NodeReference(InNodeReference) {}

    bool operator==(const FConversationChoiceReference& Other) const;

    FConversationNodeHandle NodeReference;
    TArray<FConversationNodeParameterPair> NodeParameters;
};

struct FAdvanceConversationRequest
{
    DefineUnrealStruct(FAdvanceConversationRequest, CommonDialogueRuntime)

    FConversationChoiceReference Choice;
    TArray<FConversationNodeParameterPair> UserParameters;
};

struct FClientConversationMessage
{
    DefineUnrealStruct(FClientConversationMessage, CommonDialogueRuntime)

    FClientConversationMessage();

    FGameplayTag SpeakerID;
    FText ParticipantDisplayName;
    FText Text;
};

struct FConversationParticipantEntry
{
    DefineUnrealStruct(FConversationParticipantEntry, CommonDialogueRuntime)

    UConversationParticipantComponent* GetParticipantComponent() const;

    AActor* Actor = nullptr;
    FGameplayTag ParticipantID;
};

struct FConversationParticipants
{
    DefineUnrealStruct(FConversationParticipants, CommonDialogueRuntime)

    const FConversationParticipantEntry* GetParticipant(const FGameplayTag& ParticipantID) const;

    TArray<FConversationParticipantEntry> List;
};

struct FClientConversationOptionEntry
{
    DefineUnrealStruct(FClientConversationOptionEntry, CommonDialogueRuntime)

    FClientConversationOptionEntry();

    FText ChoiceText;
    FGameplayTagContainer ChoiceTags;
    EConversationChoiceType ChoiceType = EConversationChoiceType::ServerOnly;
    FConversationChoiceReference ChoiceReference;
    TArray<FConversationNodeParameterPair> ExtraData;
};

struct FClientConversationMessagePayload
{
    DefineUnrealStruct(FClientConversationMessagePayload, CommonDialogueRuntime)

    FClientConversationMessage Message;
    FConversationParticipants Participants;
    FConversationNodeHandle CurrentNode;
    TArray<FClientConversationOptionEntry> Options;
};

struct FConversationBranchPoint
{
    DefineUnrealStruct(FConversationBranchPoint, CommonDialogueRuntime)

    TArray<FConversationNodeHandle> ReturnScopeStack;
    FClientConversationOptionEntry ClientChoice;
};

// What the nodes' GatherChoices fill (no reflection): the array and nothing else.
struct FConversationBranchPointBuilder
{
    int32_t Num() const { return BranchPoints.Num(); }

    TArray<FConversationBranchPoint> BranchPoints;
};

static_assert(sizeof(FConversationNodeHandle) == 0x10);
static_assert(sizeof(FConversationNodeParameterPair) == 0x20);
static_assert(sizeof(FConversationChoiceReference) == 0x20);
static_assert(sizeof(FAdvanceConversationRequest) == 0x30);
static_assert(sizeof(FClientConversationMessage) == 0x38);
static_assert(sizeof(FConversationParticipantEntry) == 0x10);
static_assert(sizeof(FConversationParticipants) == 0x10);
static_assert(sizeof(FClientConversationOptionEntry) == 0x70);
static_assert(sizeof(FClientConversationMessagePayload) == 0x68);
static_assert(sizeof(FConversationBranchPoint) == 0x80);
