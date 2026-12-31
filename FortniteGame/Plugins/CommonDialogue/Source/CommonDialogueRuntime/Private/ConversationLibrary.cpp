#include "pch.h"
#include "ConversationLibrary.h"
#include "ConversationContext.h"
#include "Conversation/FortNonPlayerConversationParticipantComponent.h"
#include "ConversationInstance.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "Hooks.h"
#include "UObject/Stack.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

#include <type_traits>

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogConversationLibrary, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogConversationLibrary)

// The game's calls pass both tags in registers.
static_assert(std::is_trivially_copyable_v<FGameplayTag> && sizeof(FGameplayTag) == sizeof(void*));

UConversationInstance* UConversationLibrary::StartConversation(FGameplayTag ConversationEntryTag, AActor* Instigator, FGameplayTag InstigatorTag, AActor* Target, FGameplayTag TargetTag)
{
    UWorld* const World = Instigator && Target ? Instigator->GetWorld() : nullptr;
    if (!World)
    {
        return nullptr;
    }
    const UConversationSettings* const Settings = GetDefault<UConversationSettings>();
    UClass* const SettingsClass = Settings ? Settings->ConversationInstanceClass.LoadSynchronous() : nullptr;
    UConversationInstance* const ConversationInstance = NewObject<UConversationInstance>(World, SettingsClass ? SettingsClass : UConversationInstance::StaticClass());
    if (ConversationInstance)
    {
        const FConversationContext Context = FConversationContext::CreateServerContext(ConversationInstance, nullptr);
        UConversationContextHelpers::MakeConversationParticipant(Context, Target, TargetTag);
        UConversationContextHelpers::MakeConversationParticipant(Context, Instigator, InstigatorTag);
        ConversationInstance->ServerStartConversation(ConversationEntryTag);
    }
    return ConversationInstance;
}

static DEFINE_FUNCTION(execStartConversation)
{
    P_GET_STRUCT(FGameplayTag, Z_Param_ConversationEntryTag);
    P_GET_OBJECT(AActor, Z_Param_Instigator);
    P_GET_STRUCT(FGameplayTag, Z_Param_InstigatorTag);
    P_GET_OBJECT(AActor, Z_Param_Target);
    P_GET_STRUCT(FGameplayTag, Z_Param_TargetTag);
    P_FINISH;
    *static_cast<UConversationInstance**>(RESULT_PARAM) = UConversationLibrary::StartConversation(Z_Param_ConversationEntryTag, Z_Param_Instigator, Z_Param_InstigatorTag, Z_Param_Target, Z_Param_TargetTag);
}

void UConversationLibrary::HookNatives()
{
    UFunction* const Function = StaticClass() ? FindStaticFunction_StartConversation() : nullptr;
    if (Function && Finder::ExecHasNoBody(Function))
    {
        Function->SetNativeFunc(&execStartConversation);
        const bool bInteractions = UFortNonPlayerConversationParticipantComponent::HookNatives();
        UE_LOG(LogConversationLibrary, Log, TEXT("Finder: UConversationLibrary::StartConversation has no body, restored; the characters' interactions %s"), bInteractions ? TEXT("call it") : TEXT("weren't found, nobody can be talked to"));
        return;
    }
    uint8_t* const BodyCall = Function ? Finder::StrippedBodyCall(Function, &Finder::IsStubFunction) : nullptr;
    UClass* const ComponentClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortNonPlayerConversationParticipantComponent");
    UProperty* const EntryTag = ComponentClass ? ComponentClass->FindPropertyByName(FName(L"ConversationEntryTag", FNAME_Find)) : nullptr;
    if (!BodyCall || !EntryTag)
    {
        UE_LOG(LogConversationLibrary, Error, TEXT("Finder: UConversationLibrary::StartConversation: stripped body %s, characters' entry tag %s; nobody can be talked to"),
            BodyCall ? TEXT("found") : TEXT("not found"), EntryTag ? TEXT("found") : TEXT("not found"));
        return;
    }
    const uintptr_t Stripped = Finder::RelativeTarget(reinterpret_cast<uintptr_t>(BodyCall), 1, 5);

    // A character's interaction calls it with the component's tags once the component lets the player talk (15.00: the player
    // pawn's at 0x2B45029, ABuildingGameplayActor's at 0x232CE7C). The stub has other callers: these are the ones with
    // mov rcx, [reg+ConversationEntryTag] right before, a spill of the fifth argument between at most.
    int32_t NumCalls = 0;
    for (const uintptr_t Call : Finder::CallsTo(Stripped, false))
    {
        for (const int32_t Spill : { 0, 5 })
        {
            const uint8_t* const Load = reinterpret_cast<const uint8_t*>(Call) - Spill - 7;
            if (Load[0] == 0x48 && Load[1] == 0x8B && (Load[2] & 0xF8) == 0x88 && *reinterpret_cast<const int32_t*>(Load + 3) == EntryTag->GetOffset_ForInternal())
            {
                Hooks::RedirectCall(L"A character's interaction -> UConversationLibrary::StartConversation", reinterpret_cast<uint8_t*>(Call), reinterpret_cast<void*>(&StartConversation));
                ++NumCalls;
                break;
            }
        }
    }
    Function->SetNativeFunc(&execStartConversation);
    UE_LOG(LogConversationLibrary, Log, TEXT("Finder: UConversationLibrary::StartConversation is stripped, restored with %d of the interactions' calls"), NumCalls);
}
