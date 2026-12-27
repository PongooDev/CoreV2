#include "pch.h"
#include "ConversationTypes.h"
#include "ConversationContext.h"
#include "ConversationParticipantComponent.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetTextLibrary.h"

// A text the engine can read: Core's own default FText has no data.
static const FText& GetEmptyText()
{
    static const FText EmptyText = UKismetTextLibrary::Conv_StringToText(FString());
    return EmptyText;
}

FClientConversationMessage::FClientConversationMessage()
    : ParticipantDisplayName(GetEmptyText())
    , Text(GetEmptyText())
{
}

FClientConversationOptionEntry::FClientConversationOptionEntry()
    : ChoiceText(GetEmptyText())
{
}

bool FConversationChoiceReference::operator==(const FConversationChoiceReference& Other) const
{
    if (!(NodeReference == Other.NodeReference) || NodeParameters.Num() != Other.NodeParameters.Num())
    {
        return false;
    }
    for (int32_t Index = 0; Index < NodeParameters.Num(); ++Index)
    {
        if (!(NodeParameters[Index].Name == Other.NodeParameters[Index].Name) || !(NodeParameters[Index].Value == Other.NodeParameters[Index].Value))
        {
            return false;
        }
    }
    return true;
}

UConversationParticipantComponent* FConversationParticipantEntry::GetParticipantComponent() const
{
    return UConversationContextHelpers::FindConversationComponent(Actor);
}

const FConversationParticipantEntry* FConversationParticipants::GetParticipant(const FGameplayTag& ParticipantID) const
{
    for (const FConversationParticipantEntry& ParticipantEntry : List)
    {
        if (ParticipantEntry.ParticipantID == ParticipantID)
        {
            return &ParticipantEntry;
        }
    }
    return nullptr;
}
