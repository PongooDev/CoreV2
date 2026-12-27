#include "pch.h"
#include "ConversationContext.h"
#include "ConversationInstance.h"
#include "ConversationNode.h"
#include "ConversationParticipantComponent.h"
#include "ConversationRegistry.h"
#include "GameFramework/Actor.h"
#include "UObject/Class.h"
#include "UObject/Stack.h"
#include "UObject/UnrealType.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogCommonDialogue, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogCommonDialogue)

FConversationContext FConversationContext::CreateServerContext(UConversationInstance* InActiveConversation, const UConversationTaskNode* InTaskBeingConsidered)
{
    FConversationContext Context;
    Context.ActiveConversation = InActiveConversation;
    Context.TaskBeingConsidered = InTaskBeingConsidered;
    Context.bServer = true;
    Context.ConversationRegistry = UConversationRegistry::GetFromWorld(InActiveConversation->GetWorld());
    return Context;
}

FConversationContext FConversationContext::CreateChildContext(const UConversationTaskNode* NewTaskBeingConsidered) const
{
    FConversationContext Result(*this);
    Result.TaskBeingConsidered = NewTaskBeingConsidered;
    return Result;
}

FConversationContext FConversationContext::CreateReturnScopeContext(const FConversationNodeHandle& NewReturnScope) const
{
    FConversationContext Result(*this);
    Result.ReturnScopeStack.Add(NewReturnScope);
    return Result;
}

UConversationParticipantComponent* UConversationContextHelpers::FindConversationComponent(AActor* Actor)
{
    UClass* const ComponentClass = Actor ? UConversationParticipantComponent::StaticClass() : nullptr;
    const TArray<UActorComponent*> Components = ComponentClass ? Actor->GetComponentsByClass(ComponentClass) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UConversationParticipantComponent*>(Components[0]) : nullptr;
}

void UConversationContextHelpers::MakeConversationParticipant(const FConversationContext& Context, AActor* ParticipantActor, FGameplayTag ParticipantTag)
{
    if (Context.ActiveConversation && ParticipantActor && ParticipantTag.IsValid())
    {
        Context.ActiveConversation->ServerAssignParticipant(ParticipantTag, ParticipantActor);
    }
}

// A parameter's own storage for a value the caller has no variable for. The structs hold texts and arrays, so the build's
// script struct makes and destroys them.
struct FConversationStructParameter
{
    explicit FConversationStructParameter(const UFunction* Function, const wchar_t* Name)
    {
        UProperty* const Property = Function->FindPropertyByName(FName(Name, FNAME_Find));
        Struct = Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty) ? static_cast<UStructProperty*>(Property)->Struct : nullptr;
        check(Struct && Struct->GetStructureSize() <= static_cast<int32_t>(sizeof(Buffer)));
        Struct->InitializeStruct(Buffer);
    }
    ~FConversationStructParameter() { Struct->DestroyStruct(Buffer); }

    UScriptStruct* Struct = nullptr;
    alignas(16) uint8_t Buffer[0x80]{};
};

// FConversationTaskResult's first member (15.00 0x2459BB0 writes it); the caller has initialized the rest.
static void SetTaskResult(UFunction* Function, void* Result, uint8_t Type, const wchar_t* PayloadName = nullptr, const UScriptStruct* PayloadStruct = nullptr, const void* Payload = nullptr)
{
    UStructProperty* const ReturnValue = static_cast<UStructProperty*>(Function->FindPropertyByName(FName(L"ReturnValue", FNAME_Find)));
    UProperty* const TypeProperty = ReturnValue->Struct->FindPropertyByName(FName(L"Type", FNAME_Find));
    *TypeProperty->ContainerPtrToValuePtr<uint8_t>(Result) = Type;
    if (UProperty* const PayloadProperty = PayloadName ? ReturnValue->Struct->FindPropertyByName(FName(PayloadName, FNAME_Find)) : nullptr)
    {
        PayloadStruct->CopyScriptStruct(PayloadProperty->ContainerPtrToValuePtr<uint8_t>(Result), Payload);
    }
}

// Four of the six share one exec (15.00 0xB7D980), so each function gets a native of its own.
#define DEFINE_CONVERSATION_RESULT(FunctionName, ResultType) \
    static DEFINE_FUNCTION(exec##FunctionName) \
    { \
        UFunction* const Function = UConversationContextHelpers::FindStaticFunction_##FunctionName(); \
        FConversationStructParameter ContextParameter(Function, L"Context"); \
        P_STACK.StepCompiledInRef<UStructProperty, uint8_t>(ContextParameter.Buffer); \
        P_FINISH; \
        SetTaskResult(Function, RESULT_PARAM, EConversationTaskResultType::Get##ResultType()); \
    }

#define DEFINE_CONVERSATION_RESULT_WITH(FunctionName, ParamName, MemberName) \
    static DEFINE_FUNCTION(exec##FunctionName) \
    { \
        UFunction* const Function = UConversationContextHelpers::FindStaticFunction_##FunctionName(); \
        FConversationStructParameter ContextParameter(Function, L"Context"); \
        P_STACK.StepCompiledInRef<UStructProperty, uint8_t>(ContextParameter.Buffer); \
        FConversationStructParameter Payload(Function, ParamName); \
        const uint8_t& Value = P_STACK.StepCompiledInRef<UStructProperty, uint8_t>(Payload.Buffer); \
        P_FINISH; \
        SetTaskResult(Function, RESULT_PARAM, EConversationTaskResultType::Get##FunctionName(), MemberName, Payload.Struct, &Value); \
    }

DEFINE_CONVERSATION_RESULT(AdvanceConversation, AdvanceConversation)
DEFINE_CONVERSATION_RESULT(ReturnToLastClientChoice, ReturnToLastClientChoice)
DEFINE_CONVERSATION_RESULT(ReturnToCurrentClientChoice, ReturnToCurrentClientChoice)
DEFINE_CONVERSATION_RESULT(ReturnToConversationStart, ReturnToConversationStart)
DEFINE_CONVERSATION_RESULT_WITH(AdvanceConversationWithChoice, L"Choice", L"AdvanceToChoice")
DEFINE_CONVERSATION_RESULT_WITH(PauseConversationAndSendClientChoices, L"Message", L"Message")

void UConversationContextHelpers::HookNatives()
{
#if WITH_SERVER_CODE
    // From 15.00 (the plugin's first build).
    if (!StaticClass() || !FConversationTaskResult::StaticStruct())
    {
        return;
    }
    UFunction* const Functions[] = { FindStaticFunction_AdvanceConversation(), FindStaticFunction_ReturnToLastClientChoice(), FindStaticFunction_ReturnToCurrentClientChoice(),
        FindStaticFunction_ReturnToConversationStart(), FindStaticFunction_AdvanceConversationWithChoice(), FindStaticFunction_PauseConversationAndSendClientChoices() };
    for (UFunction* const Function : Functions)
    {
        if (!Function)
        {
            UE_LOG(LogCommonDialogue, Error, TEXT("Finder: one of UConversationContextHelpers' functions isn't in this build, so conversations end at their first step"));
            return;
        }
    }
    // With server code each would answer something of its own; one exec for these two is the stripped form.
    if (Functions[0]->GetNativeFunc() != Functions[1]->GetNativeFunc())
    {
        UE_LOG(LogCommonDialogue, Log, TEXT("Finder: UConversationContextHelpers' functions have bodies in this build, left alone"));
        return;
    }
    Functions[0]->SetNativeFunc(&execAdvanceConversation);
    Functions[1]->SetNativeFunc(&execReturnToLastClientChoice);
    Functions[2]->SetNativeFunc(&execReturnToCurrentClientChoice);
    Functions[3]->SetNativeFunc(&execReturnToConversationStart);
    Functions[4]->SetNativeFunc(&execAdvanceConversationWithChoice);
    Functions[5]->SetNativeFunc(&execPauseConversationAndSendClientChoices);
    UE_LOG(LogCommonDialogue, Log, TEXT("Finder: UConversationContextHelpers' six task results are stripped, restored"));
#endif
}
