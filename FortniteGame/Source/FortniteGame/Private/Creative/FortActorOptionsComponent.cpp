#include "pch.h"
#include "Creative/FortActorOptionsComponent.h"
#include "Creative/FortVolume.h"
#include "Finder.h"
#include "FortPlaylistUserOptions.h"
#include "FortRuntimeOptions.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Minigame/FortMinigame.h"
#include "Natives.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

// std::vector and std::initializer_list here: Finder's results and byte patterns, kept by rule.

DEFINE_LOG_CATEGORY_STATIC(LogFortCreative, Log, All);

// An exec's call of its C++ function: the `call rel32` right after P_FINISH's store of the advanced Code
// (mov [reg+20h], r8). The call's address, or 0.
static uintptr_t ExecImplementationCall(UFunction* Function)
{
    // 16.00 on sets the arguments up between the store and the call.
    if (Finder::HasColdPieces())
    {
        return reinterpret_cast<uintptr_t>(Finder::ImplementationCall(Function));
    }
    const uintptr_t Exec = Function ? reinterpret_cast<uintptr_t>(Function->GetNativeFunc()) : 0;
    if (!Exec || !Finder::IsReadable(reinterpret_cast<const void*>(Exec), 0x100))
    {
        return 0;
    }
    const uint8_t* Code = reinterpret_cast<const uint8_t*>(Exec);
    for (size_t Offset = 0; Offset + 9 <= 0x100; ++Offset)
    {
        if (Code[Offset] == 0x4C && Code[Offset + 1] == 0x89 && (Code[Offset + 2] & 0xC7) == 0x43 && Code[Offset + 3] == 0x20 && Code[Offset + 4] == 0xE8)
        {
            return Exec + Offset + 4;
        }
    }
    return 0;
}

// The first copy of Pattern (-1 any byte) in [Begin, End), or 0.
static uintptr_t FindCode(uintptr_t Begin, uintptr_t End, std::initializer_list<int32_t> Pattern)
{
    for (uintptr_t Address = Begin; Address + Pattern.size() <= End; ++Address)
    {
        size_t Index = 0;
        for (const int32_t Expected : Pattern)
        {
            if (Expected >= 0 && *reinterpret_cast<const uint8_t*>(Address + Index) != static_cast<uint8_t>(Expected))
            {
                break;
            }
            ++Index;
        }
        if (Index == Pattern.size())
        {
            return Address;
        }
    }
    return 0;
}

bool UFortActorOptionsComponent::SetPropertyOverrides(const TMap<FString, FString>& NewOptions)
{
    AActor* Owner = GetOwner();
    if (!Owner || Owner->Role != ROLE_Authority)
    {
        return false;
    }
    UPlaylistUserOptions* Options = PlayerOptions;
    if (!Options)
    {
        UE_LOG(LogFortCreative, Warning, TEXT("PLAYER OPTIONS: Missing player options data for actor target %s"), *Owner->GetName());
        return false;
    }
    TMap<FString, FString> OptionValues;
    for (const TPair<FString, FString>& Option : NewOptions)
    {
        const UPlaylistUserOptionBase* Definition = Options->GetOption(Option.Key);
        if (!Definition)
        {
            if (!Option.Value.IsEmpty())
            {
                OptionValues.Add(Option.Key, Option.Value);
            }
            // Each option as it is converted (#830, #822: which device option arrives with which value).
            UE_LOG(LogFortCreative, Log, TEXT("PLAYER OPTIONS: %s: %s = \"%s\" (no definition, %s)"), *Owner->GetName(), *Option.Key, *Option.Value,
                Option.Value.IsEmpty() ? TEXT("skipped") : TEXT("taken as it is"));
        }
        else if (Definition->bCanHaveNoOverride && Option.Value.IsEmpty())
        {
            OptionValues.Add(Option.Key, FString());
            UE_LOG(LogFortCreative, Log, TEXT("PLAYER OPTIONS: %s: %s = \"\" (no override)"), *Owner->GetName(), *Option.Key);
        }
        else if (FString Value = Definition->GetOptionValueFromName(Option.Value); !Value.IsEmpty())
        {
            UE_LOG(LogFortCreative, Log, TEXT("PLAYER OPTIONS: %s: %s = \"%s\" -> \"%s\" (%s)"), *Owner->GetName(), *Option.Key, *Option.Value, *Value, *Definition->GetClass()->GetName());
            OptionValues.Add(Option.Key, Value);
        }
        else
        {
            // Dropped as the game drops it; logged for #822 ("some settings refuse to change").
            UE_LOG(LogFortCreative, Warning, TEXT("PLAYER OPTIONS: %s: option %s has no value named \"%s\", so it keeps its value"), *Owner->GetName(), *Option.Key, *Option.Value);
        }
    }
    return SetPropertyOverrideValues(OptionValues);
}

// 9.10's body is gone (the exec calls the return-zero stub); 9.00 has it inline at the end of SetPropertyOverrides
// (CL-6337466 0x12E072E..0x12E0791), which this follows.
bool UFortActorOptionsComponent::SetPropertyOverrideValues(const TMap<FString, FString>& NewOptions)
{
    AActor* Owner = GetOwner();
    if (!Owner || NewOptions.Num() <= 0 || !Natives::FPropertyOverrideData_SetPropertyOverrides(&GetMember_PlayerOptionData(), &NewOptions, true))
    {
        return false;
    }
    SaveChangedOptions(Owner);
    UE_LOG(LogFortCreative, Log, TEXT("SetPropertyOverrideValues: %s takes %d option value(s)"), *Owner->GetName(), NewOptions.Num());
    if (FPropertyOverrideData::IsRestored())
    {
        // The device's values reach a client only if every shared id is in its island's list, and apply only through the
        // target its BeginPlay set (SetBaseTarget, also what the clients get): log the cases that leave the device unchanged.
        const FPropertyOverrideData& OptionData = GetMember_PlayerOptionData();
        const AFortPropertyOverrideReplShared* Holder = nullptr;
        const int32_t Unlisted = OptionData.CountUnlistedSharedIds(Holder);
        if (Unlisted > 0 || !OptionData.MutableObject)
        {
            UE_LOG(LogFortCreative, Warning, TEXT("PLAYER OPTIONS: %s: %d of its %d shared value(s) aren't in %s's list, target %s (override mode %d)"), *Owner->GetName(),
                Unlisted, OptionData.SharedPropertyIds.Num(), Holder ? *Holder->GetName() : TEXT("no holder's"), OptionData.MutableObject ? *OptionData.MutableObject->GetName() : TEXT("none"),
                static_cast<int32_t>(OptionData.OverrideMode));
        }
    }
    return true;
}

void UFortActorOptionsComponent::SaveChangedOptions(AActor* Owner)
{
    if (AFortVolumeManager* VolumeManager = AFortVolumeManager::Get(this))
    {
        AFortVolume* Volume = VolumeManager->GetVolumeForActor(Owner);
        if (Volume && Volume->VolumeState != EVolumeState::ReadOnly && !Volume->bNeverAllowSaving)
        {
            VolumeManager->ResaveActorWithVolume(Owner, Volume);
        }
    }
    Owner->ForceNetUpdate();
    OnAnyPropertyChanged.ProcessMulticastDelegate(nullptr);
}

// 15.50's (CL-15526472 0x28893A0 on, less its stripped RemovePropertyOverride): the save only when an option was removed.
void UFortActorOptionsComponent::RemovePropertyOverrides(const TArray<FString>& Options)
{
    AActor* const Owner = GetOwner();
    if (!Owner || Owner->Role != ROLE_Authority)
    {
        return;
    }
    int32_t Removed = 0;
    for (const FString& Option : Options)
    {
        FString PropertyScope;
        FString PropertyName;
        if (!Option.Split(L":", &PropertyScope, &PropertyName))
        {
            PropertyScope = FString();
            PropertyName = Option;
        }
        Removed += GetMember_PlayerOptionData().RemovePropertyOverride(PropertyName, PropertyScope) ? 1 : 0;
    }
    if (Removed > 0)
    {
        SaveChangedOptions(Owner);
        UE_LOG(LogFortCreative, Log, TEXT("RemovePropertyOverrides: %s resets %d of %d option(s)"), *Owner->GetName(), Removed, Options.Num());
    }
}

// 9.21's (CL-6922310 0x13CBAC0). The level save's ApplyTemplate (9.30 0x1695480) reads a component's saved properties
// only after FinishSpawning has run BeginPlay, so the loaded values are put into the owner here: the island's record and
// a phone copy's template both come this way.
void UFortActorOptionsComponent::PostFinishSpawning_Implementation()
{
    FPropertyOverrideData& OptionData = GetMember_PlayerOptionData();
    OptionData.SetPropertyOverrides(PlayerOptions, false);
    const UFortRuntimeOptions* RuntimeOptions = UFortRuntimeOptions::Get();
    TArray<TPair<FString, FString>> DisabledOverrides;
    for (const FPropertyOverrideMk2& PropertyOverride : OptionData.PropertyOverrides)
    {
        if (RuntimeOptions && !RuntimeOptions->IsMatchmakingKnobEnabled(PropertyOverride.GetScopedName()))
        {
            DisabledOverrides.Add({ PropertyOverride.PropertyName, PropertyOverride.PropertyScope });
        }
    }
    for (const TPair<FString, FString>& DisabledOverride : DisabledOverrides)
    {
        OptionData.RemovePropertyOverride(DisabledOverride.Key, DisabledOverride.Value);
    }
    OptionData.ApplyPropertyOverridesToTarget();
    OnPropertiesLoaded.ProcessMulticastDelegate(nullptr);
}

// Core's name (#879; 21.40 names none). 10.40's BeginPlay (0x150A730; 11.00's the same at 0x166A440) gives
// PlayerOptionData its knob defaults and SetBaseTarget(Owner, 1) only when
// IFortPropertyOverrideReplProvider::GetPropertyOverrideRepl (slot 3, 0x16527F0) returns a list. Its other branch
// (0x150A83F) is stripped to a Cast of the game state, so nothing gives the owner its target later. An
// IFortVolumeAccessor owner's list comes from its GetVolume, and the settings machine's (0xDB3E10) is SettingsVolume,
// still unset while its components begin play: its options then had no target, so its GAME and UI values never reached
// its properties, and its UpdateGameMode and UpdateEndConditions gave the island game the Blueprint's defaults (no end
// condition, the default HUD).
void UFortActorOptionsComponent::InitializeBaseTarget()
{
    AActor* const Owner = GetOwner();
    if (!Owner || Owner->Role != ROLE_Authority || !FPropertyOverrideData::IsRestored() || !FPropertyOverrideData::HasSetBaseTarget())
    {
        return;
    }
    FPropertyOverrideData& OptionData = GetMember_PlayerOptionData();
    UObject* const BaseObject = OptionData.BaseObject;
    if (BaseObject)
    {
        return;
    }
    UPlaylistUserOptions* const Options = PlayerOptions;
    OptionData.SetPropertyOverrides(Options, false);
    OptionData.SetBaseTarget(Owner, 1);
    UObject* const MutableObject = OptionData.MutableObject;
    UE_LOG(LogFortCreative, Log, TEXT("PLAYER OPTIONS: %s's options take it as their target (%s), as BeginPlay had no list for them"), *Owner->GetName(),
        MutableObject ? *MutableObject->GetName() : TEXT("none"));
}

void UFortActorOptionsComponent::PostFinishSpawning_ImplementationHK(void* LevelSaveSpawnable)
{
    reinterpret_cast<UFortActorOptionsComponent*>(static_cast<uint8_t*>(LevelSaveSpawnable) - LevelSaveSpawnableOffset)->PostFinishSpawning_Implementation();
}

void** UFortActorOptionsComponent::FindLevelSaveSpawnableVTable(UClass* ComponentClass, int32_t& OutOffset)
{
    // ILevelSaveSpawnable is the first interface after UActorComponent (21.40's order): its four _Implementation functions,
    // then _getUObject, a thunk back to the component (sub rcx, <the interface's offset>; jmp).
    UObject* const Default = ComponentClass ? ComponentClass->GetDefaultObject(false) : nullptr;
    OutOffset = (UActorComponent::StaticClass()->GetPropertiesSize() + 7) & ~7;
    void** const* VTableAddress = reinterpret_cast<void** const*>(reinterpret_cast<uint8_t*>(Default) + OutOffset);
    void** VTable = Default && Finder::IsReadable(VTableAddress, sizeof(void*)) ? *VTableAddress : nullptr;
    const auto IsCode = [](const void* Address)
    {
        return reinterpret_cast<uintptr_t>(Address) >= Finder::TextBegin() && reinterpret_cast<uintptr_t>(Address) < Finder::TextEnd();
    };
    bool bShape = VTable && Finder::IsReadable(VTable, 5 * sizeof(void*));
    for (int32_t Index = 0; bShape && Index < 5; ++Index)
    {
        bShape = IsCode(VTable[Index]);
    }
    const uint8_t* GetUObject = bShape ? static_cast<const uint8_t*>(VTable[4]) : nullptr;
    bShape = GetUObject && GetUObject[0] == 0x48 && GetUObject[1] == 0x81 && GetUObject[2] == 0xE9 && *reinterpret_cast<const int32_t*>(GetUObject + 3) == OutOffset;
    return bShape ? VTable : nullptr;
}

// 9.30 (CL-7095426) strips UFortActorOptionsComponent's ILevelSaveSpawnable::PostFinishSpawning_Implementation: its slot
// (+0x10, which Execute_PostFinishSpawning 0x1E66A10 calls) in the options' interface vtable 0x4633668 is the shared empty
// function 0x363610, where 9.21 has 0x13CBAC0. Saved device options and island settings then loaded into PlayerOptionData
// but never reached the device or the clients, which showed and sent back the defaults. Only with 9.30's restored
// FPropertyOverrideData writers, which it calls; 9.21 and older keep their own.
void UFortActorOptionsComponent::HookPostFinishSpawning()
{
#if WITH_SERVER_CODE
    UObject* Default = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    UClass* ComponentClass = UActorComponent::StaticClass();
    if (!Default || !ComponentClass || !UFortRuntimeOptions::HasMatchmakingKnobs() || !Member_OnPropertiesLoaded.IsAvailable())
    {
        UE_LOG(LogFort, Error, TEXT("Finder: UFortActorOptionsComponent::PostFinishSpawning_Implementation not restored (class default %s, runtime options' knobs %s, OnPropertiesLoaded %s), ")
            TEXT("so loaded device options stay unapplied"), (Default != nullptr) ? TEXT("true") : TEXT("false"), UFortRuntimeOptions::HasMatchmakingKnobs() ? TEXT("true") : TEXT("false"), Member_OnPropertiesLoaded.IsAvailable() ? TEXT("true") : TEXT("false"));
        return;
    }
    int32_t Offset = 0;
    void** const VTable = FindLevelSaveSpawnableVTable(StaticClass(), Offset);
    if (!VTable)
    {
        UE_LOG(LogFort, Error, TEXT("Finder: UFortActorOptionsComponent's ILevelSaveSpawnable vtable not found at +0x%X, so loaded device options stay unapplied"), Offset);
        return;
    }
    const uintptr_t PostFinishSpawning = reinterpret_cast<uintptr_t>(VTable[2]);
    if (!Finder::BodyIs(PostFinishSpawning, { 0xC3 }) && !Finder::BodyIs(PostFinishSpawning, { 0xC2, 0x00, 0x00 }))
    {
        UE_LOG(LogFort, Log, TEXT("Finder: UFortActorOptionsComponent::PostFinishSpawning_Implementation is native in this build"));
        return;
    }
    // The class finds no UFunction named PostFinishSpawning (9.30 boot), so Execute_PostFinishSpawning calls this slot.
    LevelSaveSpawnableOffset = Offset;
    Hooks::SwapVTable(L"UFortActorOptionsComponent::PostFinishSpawning_Implementation", VTable, 2, reinterpret_cast<void*>(&PostFinishSpawning_ImplementationHK));
    UE_LOG(LogFort, Log, TEXT("Finder: UFortActorOptionsComponent::PostFinishSpawning_Implementation is stripped (ILevelSaveSpawnable +0x%X, vtable +0x%llX): restored, so loaded and copied ")
        TEXT("options apply"), Offset, reinterpret_cast<uintptr_t>(VTable) - Finder::ImageBase());
#endif
}

bool UFortActorOptionsComponent::SetPropertyOverridesCall(UFortActorOptionsComponent* This, const TMap<FString, FString>& NewOptions)
{
    return This && This->SetPropertyOverrides(NewOptions);
}

bool UFortActorOptionsComponent::SetPropertyOverrideValuesCall(UFortActorOptionsComponent* This, const TMap<FString, FString>& NewOptions)
{
    return This && This->SetPropertyOverrideValues(NewOptions);
}

DEFINE_FUNCTION(UFortActorOptionsComponent::execSetPropertyOverrideValues)
{
    TMap<FString, FString> NewOptionsTemp;
    const TMap<FString, FString>& Z_Param_Out_NewOptions = P_STACK.StepCompiledInRef<UMapProperty, TMap<FString, FString>>(&NewOptionsTemp);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<bool*>(RESULT_PARAM) = static_cast<UFortActorOptionsComponent*>(Context)->SetPropertyOverrideValues(Z_Param_Out_NewOptions);
    P_NATIVE_END;
}

bool UFortActorOptionsComponent::CanEditOptionsComponent(AFortPawn* InteractingPawn)
{
    Reflection::FParams Params(FindStaticFunction_CanEditOptionsComponent(), true);
    return Params.Set(L"InteractingPawn", InteractingPawn) && Params.Call(this) && Params.Take<bool>(L"ReturnValue");
}

// 9.10 (CL-6573057 and CL-6639283) moves the end of SetPropertyOverrides (the store into PlayerOptionData, the island
// resave, ForceNetUpdate and OnAnyPropertyChanged) into the new SetPropertyOverrideValues, and strips that: its exec
// (CL-6573057 0x1A84680) calls the return-zero stub, and SetPropertyOverrides (0x1357A50; CL-6639283 0x1357E90) builds
// the option values and returns false, so no device or prop option was ever set. Both are restored at the game's calls of
// them: ServerUpdateActorOptions_Implementation's (0x183C54E) and the two execs'. 9.01 and older have no
// SetPropertyOverrideValues and keep the game's own.
void UFortActorOptionsComponent::HookCallSites()
{
#if WITH_SERVER_CODE
    UFunction* Values = StaticClass() ? FindStaticFunction_SetPropertyOverrideValues() : nullptr;
    UFunction* Overrides = Values ? FindStaticFunction_SetPropertyOverrides() : nullptr;
    if (!Values || !Overrides)
    {
        return;
    }
    const uintptr_t ValuesCall = ExecImplementationCall(Values);
    // 16.00 (CL-15685441) inlines the empty body into the exec (0x4C6395C) and into the end of SetPropertyOverrides (0x46445B0).
    const bool bInlinedAway = Finder::ExecHasNoBody(Values) && (Natives::FFrame_Step || Finder::ResolveScriptFrame());
    if (!bInlinedAway && (!ValuesCall || !Finder::IsStubFunction(Finder::RelativeTarget(ValuesCall, 1, 5))))
    {
        UE_LOG(LogFort, Log, TEXT("Finder: UFortActorOptionsComponent::SetPropertyOverrideValues is native in this build"));
        return;
    }
    const uintptr_t OverridesCall = ExecImplementationCall(Overrides);
    const uintptr_t GameSetPropertyOverrides = OverridesCall ? Finder::RelativeTarget(OverridesCall, 1, 5) : 0;

    // UPlaylistUserOptionBase::GetOptionValueFromName, which the game's SetPropertyOverrides still calls:
    // push rbx; sub rsp, 20h; cmp byte ptr [rcx+bCanHaveNoOverride], 0.
    if (GameSetPropertyOverrides && UPlaylistUserOptionBase::HasCanHaveNoOverride())
    {
        const int32_t CanHaveNoOverride = UPlaylistUserOptionBase::CanHaveNoOverrideOffset();
        for (const auto& [Site, Target] : Finder::DecodedDirectCalls(GameSetPropertyOverrides))
        {
            const uint8_t* Code = reinterpret_cast<const uint8_t*>(Target);
            if (Finder::BodyIs(Target, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x80, 0xB9 }) && Code[12] == 0x00 && *reinterpret_cast<const int32_t*>(Code + 8) == CanHaveNoOverride)
            {
                Natives::UPlaylistUserOptionBase_GetOptionValueFromName = reinterpret_cast<decltype(Natives::UPlaylistUserOptionBase_GetOptionValueFromName)>(Target);
                break;
            }
        }
    }

    int32_t GetOptionValueFromNameOffset = -1;
    if (Natives::UPlaylistUserOptionBase_GetOptionValueFromName)
    {
        const std::vector<int32_t> Slots = Finder::DecodedVirtualCallDisplacements(reinterpret_cast<uintptr_t>(Natives::UPlaylistUserOptionBase_GetOptionValueFromName));
        GetOptionValueFromNameOffset = Slots.size() == 1 ? Slots[0] : -1;
    }

    // 10.10 (CL-7955722): the game's SetPropertyOverrides (0x15780B0) no longer calls it, and no body of it is left. The one
    // function with its body (0x1668AD0: ...; jg; xor eax, eax; ...; call [rax+260h]) is GetOptionValueNameFromValue, which
    // execGetOptionValueNameFromValue (0x1F50F20) calls. Its _Internal is the slot after GetOptionValueFromName_Internal
    // (21.40's order; UPlaylistUserOptionIntEnum's vtable 0x4CA8420: +0x258 takes a choice's name to its value, +0x260 a
    // value to its name, +0x268 is GetDefaultOptionValue_Internal), so Core's GetOptionValueFromName calls that slot.
    if (!Natives::UPlaylistUserOptionBase_GetOptionValueFromName && GameSetPropertyOverrides && UPlaylistUserOptionBase::HasCanHaveNoOverride())
    {
        const int32_t CanHaveNoOverride = UPlaylistUserOptionBase::CanHaveNoOverrideOffset();
        const std::initializer_list<int32_t> Body = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x80, 0xB9, CanHaveNoOverride & 0xFF, (CanHaveNoOverride >> 8) & 0xFF, 0x00, 0x00, 0x00,
            0x48, 0x8B, 0xDA, 0x74, -1, 0x41, 0x83, 0x78, 0x08, 0x01, 0x7F };
        // 11.20 (CL-10297577 0x186ED00) adds bAllowNoOverride, tested first: test r9b, r9b; jz.
        const std::initializer_list<int32_t> BodyAllowNoOverride = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xDA, 0x45, 0x84, 0xC9, 0x74, -1, 0x80, 0xB9, CanHaveNoOverride & 0xFF,
            (CanHaveNoOverride >> 8) & 0xFF, 0x00, 0x00, 0x00, 0x74, -1, 0x41, 0x83, 0x78, 0x08, 0x01, 0x7F };
        // 16.00 (CL-15685441 0x46D0F64): xor eax, eax; mov rbx, rdx; test r9b, r9b; jz; cmp [rcx+bCanHaveNoOverride], al; jz.
        const std::initializer_list<int32_t> BodyCompareToAl = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x33, 0xC0, 0x48, 0x8B, 0xDA, 0x45, 0x84, 0xC9, 0x74, -1, 0x38, 0x81, CanHaveNoOverride & 0xFF,
            (CanHaveNoOverride >> 8) & 0xFF, 0x00, 0x00, 0x74, -1, 0x41, 0x83, 0x78, 0x08, 0x01, 0x7F };
        UFunction* NameFromValue = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.PlaylistUserOptionBase:GetOptionValueNameFromValue");
        const uintptr_t Exec = NameFromValue ? reinterpret_cast<uintptr_t>(NameFromValue->GetNativeFunc()) : 0;
        for (const auto& [Site, Target] : Exec ? Finder::DecodedDirectCalls(Exec) : std::vector<std::pair<uintptr_t, uintptr_t>>())
        {
            const bool bNameFromValue = FindCode(Target, Target + Body.size(), Body) == Target || FindCode(Target, Target + BodyAllowNoOverride.size(), BodyAllowNoOverride) == Target
                || FindCode(Target, Target + BodyCompareToAl.size(), BodyCompareToAl) == Target;
            const std::vector<int32_t> Slots = bNameFromValue ? Finder::DecodedVirtualCallDisplacements(Target) : std::vector<int32_t>();
            if (Slots.size() == 1 && Slots[0] > static_cast<int32_t>(sizeof(void*)))
            {
                GetOptionValueFromNameOffset = Slots[0] - static_cast<int32_t>(sizeof(void*));
                Natives::UPlaylistUserOptionBase_GetOptionValueFromNameOffset = GetOptionValueFromNameOffset;
                break;
            }
        }
    }

    // 9.30's FPropertyOverrideData writers are stripped too; their restoration is what SetPropertyOverrideValues calls there.
    FPropertyOverrideData::HookCallSites(GetOptionValueFromNameOffset);

    // FPropertyOverrideData::SetPropertyOverrides, through the mutator list's SetPropertyOverrides (CL-6573057 0x10D33C0),
    // which calls it with true: mov r8b, 1; lea rdx, [...]; mov rcx, rbx; call (mov [rsp+18h], r8b; mov [rsp+10h], rdx; ...).
    UFunction* MutatorListOverrides = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortMutatorListComponent:SetPropertyOverrides");
    const uintptr_t MutatorListCall = ExecImplementationCall(MutatorListOverrides);
    for (const auto& [Site, Target] : MutatorListCall ? Finder::DecodedDirectCalls(Finder::RelativeTarget(MutatorListCall, 1, 5)) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        const uint8_t* Before = reinterpret_cast<const uint8_t*>(Site - 12);
        bool bPassesTrue = false;
        for (int32_t Offset = 0; Offset + 3 <= 12 && Finder::IsReadable(Before, 12); ++Offset)
        {
            bPassesTrue |= Before[Offset] == 0x41 && Before[Offset + 1] == 0xB0 && Before[Offset + 2] == 0x01;
        }
        if (bPassesTrue && Finder::BodyIs(Target, { 0x44, 0x88, 0x44, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10 }))
        {
            Natives::FPropertyOverrideData_SetPropertyOverrides = reinterpret_cast<decltype(Natives::FPropertyOverrideData_SetPropertyOverrides)>(Target);
            break;
        }
    }

    if (!Natives::FPropertyOverrideData_SetPropertyOverrides && FPropertyOverrideData::IsRestored())
    {
        Natives::FPropertyOverrideData_SetPropertyOverrides = &FPropertyOverrideData::SetPropertyOverridesCall;
    }

    // AFortPlayerController::ServerUpdateActorOptions_Implementation's call of the game's SetPropertyOverrides.
    UFunction* UpdateActorOptions = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerController:ServerUpdateActorOptions");
    const int32_t UpdateIndex = UpdateActorOptions ? Finder::ImplementationIndex(UpdateActorOptions) : -1;
    UObject* Default = UpdateIndex >= 0 && AFortPlayerController::StaticClass() ? AFortPlayerController::StaticClass()->GetDefaultObject(false) : nullptr;
    const uintptr_t UpdateImplementation = Default ? reinterpret_cast<uintptr_t>((*reinterpret_cast<void***>(Default))[UpdateIndex]) : 0;
    uintptr_t UpdateCall = 0;
    for (const auto& [Site, Target] : GameSetPropertyOverrides && UpdateImplementation ? Finder::DecodedDirectCalls(UpdateImplementation) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        if (Target == GameSetPropertyOverrides)
        {
            UpdateCall = Site;
            break;
        }
    }

    const bool bHasGetOptionValueFromName = Natives::UPlaylistUserOptionBase_GetOptionValueFromName || Natives::UPlaylistUserOptionBase_GetOptionValueFromNameOffset >= 0;
    if (!GameSetPropertyOverrides || !bHasGetOptionValueFromName || !Natives::FPropertyOverrideData_SetPropertyOverrides || !UpdateCall
        || !UPlaylistUserOptions::StaticClass() || !AFortVolume::HasNeverAllowSaving())
    {
        UE_LOG(LogFort, Error, TEXT("Finder: UFortActorOptionsComponent::SetPropertyOverrideValues is stripped, but its restoration is missing a part (SetPropertyOverrides %s, ")
            TEXT("GetOptionValueFromName %s, FPropertyOverrideData::SetPropertyOverrides %s, ServerUpdateActorOptions_Implementation's call %s), so device options don't save"),
            (GameSetPropertyOverrides != 0) ? TEXT("true") : TEXT("false"), bHasGetOptionValueFromName ? TEXT("true") : TEXT("false"), (Natives::FPropertyOverrideData_SetPropertyOverrides != nullptr) ? TEXT("true") : TEXT("false"), (UpdateCall != 0) ? TEXT("true") : TEXT("false"));
        return;
    }
    Hooks::RedirectCall(L"AFortPlayerController::ServerUpdateActorOptions_Implementation -> UFortActorOptionsComponent::SetPropertyOverrides",
        reinterpret_cast<uint8_t*>(UpdateCall), reinterpret_cast<void*>(&SetPropertyOverridesCall));
    Hooks::RedirectCall(L"UFortActorOptionsComponent::execSetPropertyOverrides -> SetPropertyOverrides", reinterpret_cast<uint8_t*>(OverridesCall),
        reinterpret_cast<void*>(&SetPropertyOverridesCall));
    if (bInlinedAway)
    {
        Values->SetNativeFunc(&execSetPropertyOverrideValues);
    }
    else
    {
        Hooks::RedirectCall(L"UFortActorOptionsComponent::execSetPropertyOverrideValues -> SetPropertyOverrideValues", reinterpret_cast<uint8_t*>(ValuesCall),
            reinterpret_cast<void*>(&SetPropertyOverrideValuesCall));
    }
    const uintptr_t Base = Finder::ImageBase();
    UE_LOG(LogFort, Log, TEXT("Finder: UFortActorOptionsComponent::SetPropertyOverrideValues is stripped, restored with SetPropertyOverrides (game's +0x%llX; ")
        TEXT("ServerUpdateActorOptions_Implementation call +0x%llX, GetOptionValueFromName +0x%llX (0: Core's, calling its _Internal at vtable +0x%X), ")
        TEXT("FPropertyOverrideData::SetPropertyOverrides +0x%llX, 0 for Core's 9.30 one)"),
        GameSetPropertyOverrides - Base, UpdateCall - Base,
        Natives::UPlaylistUserOptionBase_GetOptionValueFromName ? reinterpret_cast<uintptr_t>(Natives::UPlaylistUserOptionBase_GetOptionValueFromName) - Base : 0, GetOptionValueFromNameOffset,
        FPropertyOverrideData::IsRestored() ? 0 : reinterpret_cast<uintptr_t>(Natives::FPropertyOverrideData_SetPropertyOverrides) - Base);
    if (FPropertyOverrideData::IsRestored())
    {
        HookPostFinishSpawning();
        UFortCreativeVolumeLinkComponent::HookPostFinishSpawning();
    }
#endif
}
