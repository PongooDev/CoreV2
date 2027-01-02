#include "pch.h"
#include "Conversation/FortControllerComponent_ConversationHistory.h"
#include "Containers/Map.h"
#include "Conversation/FortControllerEffect.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "Logging/LogMacros.h"
#include "Player/FortPlayerController.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortConversation, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortConversation)

UFortControllerComponent_ConversationHistory* UFortControllerComponent_ConversationHistory::Get(const AFortPlayerController* Controller)
{
    const TArray<UActorComponent*> Components = Controller && StaticClass() ? reinterpret_cast<const AActor*>(Controller)->GetComponentsByClass(StaticClass()) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UFortControllerComponent_ConversationHistory*>(Components[0]) : nullptr;
}

// The member a requirement reads off the component it has just got: the displacement of the first instruction with Opcode
// (its two bytes and a rax base) in the class's IsRequirementMetInternal, -1 for none.
static ptrdiff_t FindHistoryMember(const wchar_t* RequirementClass, uint8_t Rex, uint8_t Opcode, uint8_t ModRm)
{
    UClass* const Class = FindObject<UClass>(nullptr, RequirementClass);
    const int32_t Index = Class ? Finder::ImplementationIndex(UFortControllerRequirement::FindStaticFunction_IsRequirementMetInternal()) : -1;
    const uint8_t* const Function = Index > 0 ? reinterpret_cast<const uint8_t*>((*reinterpret_cast<void***>(Class->GetDefaultObject()))[Index]) : nullptr;
    const uint8_t* const End = Function ? reinterpret_cast<const uint8_t*>(Finder::FunctionEnd(reinterpret_cast<uintptr_t>(Function))) : nullptr;
    for (const uint8_t* Code = Function; Code && Code + 7 <= End; ++Code)
    {
        if (Code[1] == Opcode && Code[2] == ModRm && (Rex == 0 || Code[0] == Rex))
        {
            const int32_t Offset = *reinterpret_cast<const int32_t*>(Code + 3);
            const int32_t Size = UFortControllerComponent_ConversationHistory::StaticClass()->GetStructureSize();
            return Offset > 0 && Offset < Size ? Offset : -1;
        }
    }
    return -1;
}

// Best guess: the count is for the match and by the character's tag, the flag for the talk that begins.
bool UFortControllerComponent_ConversationHistory::OnConversationStarted(const FGameplayTag& Character, bool bFirstEver)
{
#if WITH_SERVER_CODE
    // 16.00 (CL-15685441): mov al, [rax + 100h] in 0x4566D50, and lea rcx, [rax + 0B0h] in 0x4566620, a TMap<FGameplayTag, uint16>.
    static const ptrdiff_t FirstEverOffset = FindHistoryMember(L"/Script/FortniteGame.FortControllerRequirement_IsFirstEverConversationWithNPC", 0, 0x8A, 0x80);
    static const ptrdiff_t MatchCountsOffset = FindHistoryMember(L"/Script/FortniteGame.FortControllerRequirement_CheckNPCMatchConversationCount", 0x48, 0x8D, 0x88);
    if (FirstEverOffset < 0)
    {
        UE_LOG(LogFortConversation, Warning, TEXT("Finder: the conversation history's first talk flag wasn't found, characters greet everybody as they know them"));
        return false;
    }
    *(reinterpret_cast<bool*>(this) + FirstEverOffset) = bFirstEver;
    if (MatchCountsOffset >= 0 && MatchCountsOffset + static_cast<ptrdiff_t>(sizeof(TMap<FGameplayTag, uint16_t>)) <= FirstEverOffset)
    {
        uint16_t& Count = reinterpret_cast<TMap<FGameplayTag, uint16_t>*>(reinterpret_cast<uint8_t*>(this) + MatchCountsOffset)->FindOrAdd(Character);
        ++Count;
        UE_LOG(LogFortConversation, Log, TEXT("%s talks to %s: %d this match%s"), *GetOwner()->GetName(), *Character.TagName.ToString(), static_cast<int32_t>(Count), bFirstEver ? TEXT(", the first ever") : TEXT(""));
        return Count == 1;
    }
#endif
    return false;
}
