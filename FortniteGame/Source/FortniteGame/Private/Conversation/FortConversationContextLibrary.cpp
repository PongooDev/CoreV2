#include "pch.h"
#include "Conversation/FortConversationContextLibrary.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"

template <class T>
static T* GetParticipant(UFunction* Function, const FConversationContext& Context)
{
    Reflection::FParams Params(Function, true);
    if (!Function || !Params.Set(L"Context", Context) || !Params.Call(UFortConversationContextLibrary::StaticClass()->GetDefaultObject()))
    {
        return nullptr;
    }
    return Params.Take<T*>(L"ReturnValue");
}

AActor* UFortConversationContextLibrary::GetParticipantActorNPC(const FConversationContext& Context)
{
    return GetParticipant<AActor>(FindStaticFunction_GetParticipantActorNPC(), Context);
}

UConversationParticipantComponent* UFortConversationContextLibrary::GetParticipantComponentNPC(const FConversationContext& Context)
{
    return GetParticipant<UConversationParticipantComponent>(FindStaticFunction_GetParticipantComponentNPC(), Context);
}

AFortPlayerController* UFortConversationContextLibrary::GetParticipantPlayerController(const FConversationContext& Context)
{
    return GetParticipant<AFortPlayerController>(FindStaticFunction_GetParticipantPlayerController(), Context);
}
