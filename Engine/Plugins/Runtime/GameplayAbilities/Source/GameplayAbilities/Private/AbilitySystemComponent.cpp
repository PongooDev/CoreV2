#include "pch.h"
#include "AbilitySystemComponent.h"
#include "Delegates/Delegate.h"
#include "Finder.h"
#include "Logging/LogMacros.h"
#include "Misc/Optional.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

// std::vector: Finder's results, kept by rule.
#include <vector>

DEFINE_LOG_CATEGORY_STATIC(LogAbilitySystem, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogAbilitySystem)

// The finder lines print an unfound offset (-1) as "-1", as std::format's {:X} did before UE_LOG.
static FString SignedHex(ptrdiff_t Value)
{
    return FString::Printf(TEXT("%s%llX"), Value < 0 ? TEXT("-") : TEXT(""), Value < 0 ? -Value : Value);
}

void UAbilitySystemComponent::AddLooseGameplayTag(const FGameplayTag& GameplayTag, int32_t Count)
{
    if (!CanAddLooseGameplayTags())
    {
        return;
    }
    void* const TagCountContainer = reinterpret_cast<uint8_t*>(this) + Natives::UAbilitySystemComponent_GameplayTagCountContainer;
    if (Natives::FGameplayTagCountContainer_UpdateTagCount(TagCountContainer, &GameplayTag, Count, false))
    {
        CallVirtual<void>(this, Natives::UAbilitySystemComponent_OnTagUpdatedIndex, &GameplayTag, Count > 0);
    }
}

void UAbilitySystemComponent::AddGameplayCue(const FGameplayTag& GameplayCueTag)
{
#if WITH_SERVER_CODE
    if (!HasActiveGameplayCues() || GameplayCueTag.TagName.IsNone())
    {
        return;
    }
    static_cast<FActiveGameplayCueContainer&>(ActiveGameplayCues).AddCue(GameplayCueTag);
    if (AActor* const Owner = GetOwner())
    {
        Owner->ForceNetUpdate();
    }
#endif
}

void UAbilitySystemComponent::RemoveGameplayCue(const FGameplayTag& GameplayCueTag)
{
#if WITH_SERVER_CODE
    AActor* const Owner = HasActiveGameplayCues() && static_cast<FActiveGameplayCueContainer&>(ActiveGameplayCues).RemoveCue(GameplayCueTag) ? GetOwner() : nullptr;
    if (Owner)
    {
        Owner->ForceNetUpdate();
    }
#endif
}

FOnGameplayAttributeChange* UAbilitySystemComponent::RegisterGameplayAttributeEvent(FGameplayAttribute Attribute)
{
    return HasGameplayAttributeEvents() ? static_cast<FActiveGameplayEffectsContainer&>(ActiveGameplayEffects).RegisterGameplayAttributeEvent(MoveTemp(Attribute)) : nullptr;
}

bool UAbilitySystemComponent::ResolveNatives()
{
    static TOptional<bool> bResolved;
    if (bResolved.IsSet())
    {
        return bResolved.GetValue();
    }
    bResolved = false;

    const auto Rva = [](uintptr_t Address) { return Address ? Address - Finder::ImageBase() : 0; };
    const ptrdiff_t ContainerOffset = Member_ActiveGameplayEffects.IsAvailable() ? Member_ActiveGameplayEffects.GetOffsetChecked() : -1;
    UStruct* const Super = StaticClass() ? StaticClass()->GetSuperStruct() : nullptr;
    const ptrdiff_t SuperSize = Super ? Super->GetPropertiesSize() : 0;

    // FActiveGameplayEffectsContainer::AddActiveGameplayEffectGrantedTagsAndModifiers (5.30 0x648670, 5.40 0x6519C0, 4.4
    // 0x5B9170, 3.2 0x51FB40, 1.8.1 0x3D84E50) ends with Owner->OnActiveGameplayEffectAddedDelegateToSelf.Broadcast(Owner,
    // Effect.Spec, Effect.Handle): inlined from UE 4.21, a call before. Epic declares it after UGameplayTasksComponent's
    // members (OnGameplayEffectAppliedDelegateToSelf and ...ToTarget before it) and before ActiveGameplayEffects.
    const std::vector<uintptr_t> AddedRefs = Finder::StringRefs(L"AddActiveGameplayEffectGrantedTagsAndModifiers called with null Def!");
    const uintptr_t AddTagsAndModifiers = AddedRefs.empty() ? 0 : Finder::FunctionStart(AddedRefs.front());
    ptrdiff_t AddedDelegate = AddTagsAndModifiers ? Finder::LastBroadcastDelegateOffset(AddTagsAndModifiers) : -1;
    // The ability system's default object has it as Epic's constructor left it.
    UObject* const AbilitySystemDefault = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    const auto IsAddedDelegate = [&]()
    {
        return AddedDelegate > SuperSize && ContainerOffset > AddedDelegate && AbilitySystemDefault
            && FMulticastDelegateBase::IsDefaultConstructedAt(reinterpret_cast<const uint8_t*>(AbilitySystemDefault) + AddedDelegate);
    };
    if (AddTagsAndModifiers && Finder::HasColdPieces() && !IsAddedDelegate())
    {
        // 16.00 calls the broadcast again, before other code of the function. 16.20 (CL-15987165 0x150127C: lea rcx, [rbx+1B0h]; call
        // 0x150181C) has a list at +0x248 after it, which LastBroadcastDelegateOffset takes.
        AddedDelegate = Finder::CalledBroadcastDelegateOffset(AddTagsAndModifiers, SuperSize, ContainerOffset);
    }
    if (IsAddedDelegate())
    {
        Natives::UAbilitySystemComponent_OnActiveGameplayEffectAddedDelegateToSelf = AddedDelegate;
    }
    else
    {
        UE_LOG(LogAbilitySystem, Error, TEXT("Finder: UAbilitySystemComponent::OnActiveGameplayEffectAddedDelegateToSelf not found (AddActiveGameplayEffectGrantedTagsAndModifiers 0x%llX, broadcast +0x%s, between +0x%s and ActiveGameplayEffects +0x%s)"),
            Rva(AddTagsAndModifiers), *SignedHex(AddedDelegate), *SignedHex(SuperSize), *SignedHex(ContainerOffset));
    }

    // OnGameplayEffectAppliedDelegateToSelf and ...ToTarget are declared right before it, each a TMulticastDelegate of the
    // heap layout (4.2 on: invocation list, compaction threshold, lock count; 0x18): 10.40 +0x1A0, +0x1B8, +0x1D0
    // (ApplyGameplayEffectSpecToSelf 0x32DA650 broadcasts the first two). Both have to be as Epic's constructor left them.
    constexpr ptrdiff_t HeapDelegateSize = 0x18;
    const ptrdiff_t AppliedDelegate = Natives::UAbilitySystemComponent_OnActiveGameplayEffectAddedDelegateToSelf - 2 * HeapDelegateSize;
    if (Natives::UAbilitySystemComponent_OnActiveGameplayEffectAddedDelegateToSelf > 0 && AbilitySystemDefault && DelegateBase::UsesHeapAllocator() && AppliedDelegate > SuperSize
        && FMulticastDelegateBase::IsDefaultConstructedAt(reinterpret_cast<const uint8_t*>(AbilitySystemDefault) + AppliedDelegate)
        && FMulticastDelegateBase::IsDefaultConstructedAt(reinterpret_cast<const uint8_t*>(AbilitySystemDefault) + AppliedDelegate + HeapDelegateSize))
    {
        Natives::UAbilitySystemComponent_OnGameplayEffectAppliedDelegateToSelf = AppliedDelegate;
        Natives::UAbilitySystemComponent_OnGameplayEffectAppliedDelegateToTarget = AppliedDelegate + HeapDelegateSize;
    }

    // FActiveGameplayEffectsContainer::InternalUpdateNumericalAttribute (5.30 0x65EC10, 4.4 0x5D07F0, 3.2 0x536AB0, 1.8.1
    // 0x3D9A0D0) logs the new value, then looks the attribute up in AttributeChangeDelegates (lea rcx, [rdi+148h]; call
    // FindId) to broadcast it (and from 4.17 in AttributeValueChangeDelegates the same way, after it). RegisterGameplay
    // AttributeEvent is the small FindOrAdd on that map (5.30 0x667D20, 4.4 0x5D8B50, 3.2 0x53E000, 1.8.1 0x3DA1080:
    // lea rbx, [rcx+Map]; FindId; Emplace when missing), the only other caller of that FindId to take the map off its
    // first argument.
    const std::vector<uintptr_t> UpdateRefs = Finder::StringRefs(L"Property %s new value is: %.2f");
    const uintptr_t InternalUpdate = UpdateRefs.empty() ? 0 : Finder::FunctionStart(UpdateRefs.front());
    const std::vector<std::pair<ptrdiff_t, uintptr_t>> Lookups = InternalUpdate ? Finder::MemberThisCalls(InternalUpdate) : std::vector<std::pair<ptrdiff_t, uintptr_t>>();
    ptrdiff_t MapOffset = Lookups.empty() ? -1 : Lookups.front().first;
    if (MapOffset < 0 && InternalUpdate && Finder::HasColdPieces())
    {
        // 16.00 (CL-15685441) 0x15594BC inlines the FindId; it starts with TMap::Num() (Num +8, NumFreeIndices +0x34), first of
        // AttributeChangeDelegates: mov eax, [rdi+1A0h]; mov r12, [rdi+140h]; cmp eax, [rdi+1CCh].
        const uintptr_t UpdateEnd = Finder::FunctionEnd(InternalUpdate);
        for (uintptr_t Site = InternalUpdate; MapOffset < 0 && Site + 6 <= UpdateEnd; ++Site)
        {
            const uint8_t* const Num = reinterpret_cast<const uint8_t*>(Site);
            if (Num[0] != 0x8B || (Num[1] & 0xF8) != 0x80 || (Num[1] & 7) == 4)
            {
                continue;
            }
            const int32_t NumOffset = *reinterpret_cast<const int32_t*>(Num + 2);
            for (uintptr_t Compare = Site + 6; Compare < Site + 0x10 && Compare + 6 <= UpdateEnd; ++Compare)
            {
                const uint8_t* const Free = reinterpret_cast<const uint8_t*>(Compare);
                if (Free[0] == 0x3B && Free[1] == Num[1] && *reinterpret_cast<const int32_t*>(Free + 2) == NumOffset + 0x2C)
                {
                    MapOffset = NumOffset - 8;
                    break;
                }
            }
        }
    }
    const uintptr_t FindId = Lookups.empty() ? 0 : Lookups.front().second;
    uintptr_t FindOrAdd = 0;
    int32_t Candidates = 0;
    for (const uintptr_t Call : FindId && MapOffset > 0 ? Finder::CallsTo(FindId, false) : std::vector<uintptr_t>())
    {
        const uintptr_t Caller = Finder::FunctionStart(Call);
        if (!Caller || Caller == InternalUpdate || Caller == FindOrAdd || Call - Caller > 0x40)
        {
            continue;
        }
        // lea r64, [rcx+Map] (REX.W 8D, ModRM mod 10 with rcx as base) or add rcx, Map (48 81 C1) before the call.
        bool bTakesMap = false;
        for (uintptr_t Site = Caller; Site + 7 <= Call && !bTakesMap; ++Site)
        {
            const uint8_t* Code = reinterpret_cast<const uint8_t*>(Site);
            const bool bLea = (Code[0] & 0xFB) == 0x48 && Code[1] == 0x8D && (Code[2] & 0xC7) == 0x81;
            const bool bAdd = Code[0] == 0x48 && Code[1] == 0x81 && Code[2] == 0xC1;
            bTakesMap = (bLea || bAdd) && *reinterpret_cast<const int32_t*>(Site + 3) == MapOffset;
        }
        if (bTakesMap)
        {
            FindOrAdd = Caller;
            ++Candidates;
        }
    }
    // 12.00 (CL-11556442) inlines the FindId: RegisterGameplayAttributeEvent 0xD1DAC0 starts hashing the attribute
    // (mov r9d, 9E3779B9h at +0x15), then "add rcx, 1A0h" at +0x24, and no caller of FindId 0xD08650 takes the map off
    // its first argument. Only that function has the hash constant followed by the map's add near its start.
    if (Candidates == 0 && MapOffset > 0)
    {
        for (const auto& [Begin, End] : Finder::ExecutableSections())
        {
            for (uintptr_t Site = Begin; Site + 0x20 <= End; ++Site)
            {
                const uint8_t* Code = reinterpret_cast<const uint8_t*>(Site);
                if (Code[0] != 0x41 || Code[1] != 0xB9 || *reinterpret_cast<const uint32_t*>(Code + 2) != 0x9E3779B9)
                {
                    continue;
                }
                for (uintptr_t Add = Site + 6; Add + 7 <= Site + 0x20; ++Add)
                {
                    const uint8_t* AddCode = reinterpret_cast<const uint8_t*>(Add);
                    const uintptr_t Caller = AddCode[0] == 0x48 && AddCode[1] == 0x81 && AddCode[2] == 0xC1 && *reinterpret_cast<const int32_t*>(Add + 3) == MapOffset ? Finder::FunctionStart(Site) : 0;
                    if (Caller && Add - Caller < 0x40 && Caller != FindOrAdd)
                    {
                        FindOrAdd = Caller;
                        ++Candidates;
                        break;
                    }
                }
            }
        }
    }
    // 12.10 (CL-11883027) hashes the attribute's TFieldPath in a call and adds by that hash: RegisterGameplayAttributeEvent
    // 0xD62C60 calls GetTypeHash (0xD158D0), then lea rcx, [rbx+1A0h]; mov r8, rdi; mov edx, eax; call the map's
    // FindOrAddByHash (0xD34BA0), and frees the by-value attribute's path and name.
    // 16.00 has the container's only inside the ability system's own of that name (0x3458E94: lea rcx, [rdi+9E8h], the container's
    // offset and the map's; it also sets a flag of the component's, or byte ptr [rcx+0BCh], 2), so that one is called there.
    ptrdiff_t FindOrAddMap = MapOffset;
    const auto FindByHash = [&]()
    {
        for (const auto& [Begin, End] : Finder::ExecutableSections())
        {
            for (uintptr_t Site = Begin + 5; Site + 13 <= End; ++Site)
            {
                // call GetTypeHash; lea rcx, [reg+Map]; mov r8, reg; mov edx, eax; call
                const uint8_t* Code = reinterpret_cast<const uint8_t*>(Site);
                if (Code[0] != 0x48 || Code[1] != 0x8D || (Code[2] & 0xF8) != 0x88 || (Code[2] & 0x07) == 0x04 || *reinterpret_cast<const int32_t*>(Site + 3) != FindOrAddMap
                    || Code[7] != 0x4C || Code[8] != 0x8B || Code[10] != 0x8B || Code[11] != 0xD0 || Code[12] != 0xE8 || *(Code - 5) != 0xE8)
                {
                    continue;
                }
                const uintptr_t Caller = Finder::FunctionStart(Site);
                if (Caller && Site - Caller < 0x40 && Caller != FindOrAdd)
                {
                    FindOrAdd = Caller;
                    ++Candidates;
                }
            }
        }
    };
    if (Candidates == 0 && MapOffset > 0)
    {
        FindByHash();
        if (Candidates == 0 && ContainerOffset > 0 && Finder::HasColdPieces())
        {
            FindOrAddMap = ContainerOffset + MapOffset;
            FindByHash();
        }
    }
    if (Candidates == 1)
    {
        Natives::FActiveGameplayEffectsContainer_RegisterGameplayAttributeEventOwner = FindOrAddMap - MapOffset;
        Natives::FActiveGameplayEffectsContainer_RegisterGameplayAttributeEvent = reinterpret_cast<decltype(Natives::FActiveGameplayEffectsContainer_RegisterGameplayAttributeEvent)>(FindOrAdd);
    }
    else
    {
        UE_LOG(LogAbilitySystem, Error, TEXT("Finder: FActiveGameplayEffectsContainer::RegisterGameplayAttributeEvent not found (InternalUpdateNumericalAttribute 0x%llX, AttributeChangeDelegates +0x%s, FindId 0x%llX, %d candidates)"),
            Rva(InternalUpdate), *SignedHex(MapOffset), Rva(FindId), Candidates);
    }

    UE_LOG(LogAbilitySystem, Log, TEXT("Finder: UAbilitySystemComponent::OnActiveGameplayEffectAddedDelegateToSelf +0x%s, OnGameplayEffectAppliedDelegateToSelf +0x%s, FActiveGameplayEffectsContainer::RegisterGameplayAttributeEvent 0x%llX (AttributeChangeDelegates +0x%s, ActiveGameplayEffects +0x%s)"),
        *SignedHex(Natives::UAbilitySystemComponent_OnActiveGameplayEffectAddedDelegateToSelf), *SignedHex(Natives::UAbilitySystemComponent_OnGameplayEffectAppliedDelegateToSelf), Rva(FindOrAdd), *SignedHex(MapOffset), *SignedHex(ContainerOffset));
    bResolved = Natives::UAbilitySystemComponent_OnActiveGameplayEffectAddedDelegateToSelf > 0 && Natives::FActiveGameplayEffectsContainer_RegisterGameplayAttributeEvent;
    return bResolved.GetValue();
}

FDelegateHandle UAbilitySystemComponent::AddGameplayEventTagContainerDelegate(const FGameplayTagContainer& TagFilter, const FGameplayEventTagMulticastDelegate::FDelegate& Delegate)
{
    using FAddFunction = FDelegateHandle* (*)(UAbilitySystemComponent* This, FDelegateHandle* Result, const FGameplayTagContainer& TagFilter, const FGameplayEventTagMulticastDelegate::FDelegate& Delegate);
    static const FAddFunction AddFunction = []() -> FAddFunction
    {
        // UAbilityTask_WaitGameplayEvent::Activate (15.10 CL-15014719 0xA10B70) is the first virtual its class fills in where
        // UAbilityTask has an empty one. It listens by the exact tag itself, or by this function (0xA50FF0): its one callee
        // that steps through the pairs of a container and its delegate, 0x38 bytes each (imul reg, reg, 38h).
        UClass* const TaskClass = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilityTask_WaitGameplayEvent");
        UClass* const BaseClass = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilityTask");
        if (!TaskClass || !BaseClass || !DelegateInstance::IsLayoutResolved())
        {
            return nullptr;
        }
        void** const TaskVTable = *reinterpret_cast<void***>(TaskClass->GetDefaultObject(false));
        void** const BaseVTable = *reinterpret_cast<void***>(BaseClass->GetDefaultObject(false));
        uintptr_t Activate = 0;
        for (int32_t Index = 0; Index < 0x58 && !Activate; ++Index)
        {
            const uintptr_t Own = Finder::Unthunk(reinterpret_cast<uintptr_t>(TaskVTable[Index]));
            if (TaskVTable[Index] != BaseVTable[Index] && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(BaseVTable[Index])) && Finder::FunctionStart(Own) == Own)
            {
                Activate = Own;
            }
        }
        uintptr_t Found = 0;
        int32_t Candidates = 0;
        for (const auto& [Call, Target] : Activate ? Finder::DecodedDirectCalls(Activate) : std::vector<std::pair<uintptr_t, uintptr_t>>())
        {
            const uintptr_t End = Target != Found && Finder::FunctionStart(Target) == Target ? Finder::FunctionEnd(Target) : 0;
            for (uintptr_t Site = Target; Site + 4 <= End && Site < Target + 0x80; ++Site)
            {
                const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Site);
                if ((Code[0] & 0xF8) == 0x48 && Code[1] == 0x6B && (Code[2] & 0xC0) == 0xC0 && Code[3] == 0x38)
                {
                    Found = Target;
                    ++Candidates;
                    break;
                }
            }
        }
        UE_LOG(LogAbilitySystem, Log, TEXT("Finder: UAbilitySystemComponent::AddGameplayEventTagContainerDelegate 0x%llX (%d candidates, UAbilityTask_WaitGameplayEvent::Activate 0x%llX)"),
            static_cast<unsigned long long>(Found ? Found - Finder::ImageBase() : 0), Candidates, static_cast<unsigned long long>(Activate ? Activate - Finder::ImageBase() : 0));
        return Candidates == 1 ? reinterpret_cast<FAddFunction>(Found) : nullptr;
    }();
    FDelegateHandle Result;
    if (AddFunction)
    {
        AddFunction(this, &Result, TagFilter, Delegate);
    }
    return Result;
}
