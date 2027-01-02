#include "pch.h"
#include "Creative/PropertyOverrideData.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/Mutators/FortMutatorListComponent.h"
#include "Containers/Set.h"
#include "Creative/FortActorOptionsComponent.h"
#include "Creative/FortPropertyOverrideReplComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortPlaylistUserOptions.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Misc/Crc.h"
#include "Natives.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

#include <intrin.h>

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

// std::vector here: Finder's results, kept by rule.

DEFINE_LOG_CATEGORY_STATIC(LogFortCreative, Log, All);

FPropertyOverrideId::FPropertyOverrideId(const FString& PropertyScopedName, const FString& PropertyData)
    : PropertyHashes((static_cast<uint64_t>(FCrc::StrCrc32(*PropertyScopedName)) << 32) | FCrc::StrCrc32(*PropertyData))
{
}

FString FPropertyOverrideMk2::GetScopedName() const
{
    return PropertyScope.IsEmpty() ? PropertyName : FString::Printf(L"%s:%s", *PropertyScope, *PropertyName);
}

// Both of 9.30's IFortPropertyOverrideReplProvider::GetPropertyOverrideRepl (the device options' 0x1430400, the mutator
// list's 0x1157810) return this: the world's AFortGameStateAthena::ReplOverrideData->ReplOverrides.
FPropertyOverrideDataRepl* FPropertyOverrideDataRepl::GetGlobalPropertyOverrideRepl(const UObject* WorldContextObject)
{
    AFortPropertyOverrideReplShared* Shared = AFortPropertyOverrideReplShared::Get(WorldContextObject);
    return Shared ? &Shared->ReplOverrides : nullptr;
}

AFortPropertyOverrideReplShared* AFortPropertyOverrideReplShared::Get(const UObject* WorldContextObject)
{
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(World->GetGameState()) : nullptr;
    return GameState ? GameState->ReplOverrideData : nullptr;
}

FWeakObjectPtr& FPropertyOverrideData::GetReplProviderObj() const
{
    return *reinterpret_cast<FWeakObjectPtr*>(reinterpret_cast<uintptr_t>(&GetMember_PendingPropertyIds()) + sizeof(TArray<FPropertyOverrideId>));
}

// 10.40+: the provider's own (Cast<IFortPropertyOverrideReplProvider>(ReplProviderObj)->GetPropertyOverrideRepl()), its
// island's list.
FPropertyOverrideDataRepl* FPropertyOverrideData::GetPropertyOverrideRepl() const
{
    UObject* Provider = GetReplProviderObj().Get();
    if (GetPropertyOverrideReplIndex < 0)
    {
        return FPropertyOverrideDataRepl::GetGlobalPropertyOverrideRepl(Provider);
    }
    void* Interface = Provider ? Natives::UObject_GetInterfaceAddress(Provider, ReplProviderInterface) : nullptr;
    using FGetPropertyOverrideRepl = FPropertyOverrideDataRepl* (*)(void*);
    return Interface ? (*static_cast<FGetPropertyOverrideRepl**>(Interface))[GetPropertyOverrideReplIndex](Interface) : nullptr;
}

// FlushNetDormancy does nothing for an awake actor, so 9.30's holder is left as it was. A 10.40 island's list before its
// holder exists (PendingReplOverrides) has none: the holder takes it when it's spawned.
void FPropertyOverrideData::FlushPropertyOverrideRepl(const FPropertyOverrideDataRepl* Repl) const
{
    if (!Natives::AActor_FlushNetDormancy || !Repl)
    {
        return;
    }
    AFortPropertyOverrideReplShared* Shared = GetPropertyOverrideReplIndex >= 0 ? UFortPropertyOverrideReplComponent::FindReplOverrideData(Repl) : nullptr;
    if (!Shared)
    {
        AFortPropertyOverrideReplShared* Global = AFortPropertyOverrideReplShared::Get(GetReplProviderObj().Get());
        Shared = Global && &Global->ReplOverrides == Repl ? Global : nullptr;
    }
    if (!Shared)
    {
        return;
    }
    // 9.40-10.31: the game state's holder is DORM_DormantAll too, and a flush alone isn't enough (#793, likely #786: an option's
    // later values never reached a client that had joined, only a rejoin showed them), as on 10.40 (#830,
    // UFortPropertyOverrideReplComponent::BeginPlay). Woken with its first value, it stays awake as 9.30's.
    if (Shared->NetDormancy > DORM_Awake)
    {
        Shared->SetNetDormancy(DORM_Awake);
        UE_LOG(LogFortCreative, Log, TEXT("PLAYER OPTIONS: %s, the shared override values, is kept awake"), *Shared->GetName());
    }
    Shared->FlushNetDormancy();
}

int32_t FPropertyOverrideData::CountUnlistedSharedIds(const AFortPropertyOverrideReplShared*& OutHolder) const
{
    OutHolder = nullptr;
    FPropertyOverrideDataRepl* Repl = GetPropertyOverrideRepl();
    if (!Repl)
    {
        return SharedPropertyIds.Num();
    }
    OutHolder = GetPropertyOverrideReplIndex >= 0 ? UFortPropertyOverrideReplComponent::FindReplOverrideData(Repl) : AFortPropertyOverrideReplShared::Get(GetReplProviderObj().Get());
    const TArray<FPropertyOverrideRepl>& Entries = Repl->GetPropertyOverridesRepl();
    int32_t Unlisted = 0;
    for (const FPropertyOverrideId& PropertyId : SharedPropertyIds)
    {
        bool bListed = false;
        for (const FPropertyOverrideRepl& Entry : Entries)
        {
            bListed |= Entry.PropertyId == PropertyId;
        }
        Unlisted += bListed ? 0 : 1;
    }
    return Unlisted;
}

FPropertyOverrideMk2* FPropertyOverrideData::FindPropertyOverride(const FString& PropertyName, const FString& PropertyScope)
{
    for (FPropertyOverrideMk2& PropertyOverride : PropertyOverrides)
    {
        if (PropertyOverride.PropertyScope == PropertyScope && PropertyOverride.PropertyName == PropertyName)
        {
            return &PropertyOverride;
        }
    }
    return nullptr;
}

// 9.21's (CL-6922310 0x14EE250), less its fast array dirtying: 9.30's PropertyOverrides doesn't replicate.
FPropertyOverrideMk2* FPropertyOverrideData::CreateOrFindPropertyOverride(const FString& PropertyName, const FString& PropertyScope)
{
    if (FPropertyOverrideMk2* Existing = FindPropertyOverride(PropertyName, PropertyScope))
    {
        return Existing;
    }
    const int32_t Index = PropertyOverrides.AddDefaulted();
    FPropertyOverrideMk2& PropertyOverride = PropertyOverrides[Index];
    PropertyOverride.PropertyScope = PropertyScope;
    PropertyOverride.PropertyName = PropertyName;
    return &PropertyOverride;
}

// 9.21's (0x14FAC30). 9.30 has it only inline in ApplyPropertyOverridesToTarget (0x155DDB0).
UObject* FPropertyOverrideData::GetMutableTarget(bool bCreateIfNeeded)
{
    if (MutableObject || !bCreateIfNeeded)
    {
        return MutableObject;
    }
    if (OverrideMode == 1)
    {
        MutableObject = BaseObject;
    }
    else if (OverrideMode == 2 && BaseObject && Natives::FPropertyOverrideData_ApplyPropertyOverridesToTarget)
    {
        // Core's: ImmutableTarget's copy of BaseObject (StaticDuplicateObject) is made by the game's
        // ApplyPropertyOverridesToTarget, which also puts the overrides already set into it.
        Natives::FPropertyOverrideData_ApplyPropertyOverridesToTarget(this);
    }
    return MutableObject;
}

void FPropertyOverrideData::ApplyPropertyOverrideToObject(FPropertyOverrideMk2& PropertyOverride, UObject* Target)
{
    FName PropertyName;
    Natives::FPropertyOverrideData_ApplyPropertyOverrideToObject(this, &PropertyName, &PropertyOverride, Target);
}

// 9.21's (0x150BA10): the property back to the override's default.
bool FPropertyOverrideData::ResetPropertyToObject(const FPropertyOverrideMk2& PropertyOverride, UObject* Target) const
{
    if (!PropertyOverride.PropertyScope.IsEmpty() || !Target)
    {
        return false;
    }
    UProperty* Property = Target->GetClass()->FindPropertyByName(FName(*PropertyOverride.PropertyName, FNAME_Find));
    if (!Property)
    {
        UE_LOG(LogFortCreative, Verbose, TEXT("PLAYER OPTIONS: Unknown property override %s"), *PropertyOverride.PropertyName);
        return false;
    }
    const UPlaylistUserOptionBase* Knob = PropertyOverride.PropertyKnob.Get();
    if ((PropertyOverride.DefaultPropertyData.IsEmpty() && Knob && Knob->bCanHaveNoOverride)
        || !Natives::FPropertyOverrideMk2_ImportPropertyData(&PropertyOverride.DefaultPropertyData, Property, Target))
    {
        UE_LOG(LogFortCreative, Warning, TEXT("PLAYER OPTIONS: Unable to parse property override %s"), *PropertyOverride.PropertyName);
        return false;
    }
    UE_LOG(LogFortCreative, Log, TEXT("PLAYER OPTIONS: Reverted property override %s"), *PropertyOverride.PropertyName);
    return true;
}

// 9.30's shared values (21.40 names it, its body is a stub there too): the override's id joins this object's
// SharedPropertyIds, taking the place of its id for an older value of the same scoped name, and the world's list gets
// the value if no object had it yet. Core's: ReferenceObjs holds ReplProviderObj, the one object an FPropertyOverrideData
// always knows (the component; BaseObject isn't set yet when BeginPlay sets the defaults).
void FPropertyOverrideData::AddOrUpdateReplicatedOverride(const FPropertyOverrideMk2& PropertyOverride)
{
    FPropertyOverrideDataRepl* Repl = GetPropertyOverrideRepl();
    UObject* Provider = GetReplProviderObj().Get();
    if (!Repl || !Provider)
    {
        return;
    }
    const FString PropertyScopedName = PropertyOverride.GetScopedName();
    const FPropertyOverrideId PropertyId(PropertyScopedName, PropertyOverride.PropertyData);
    TArray<FPropertyOverrideRepl>& Entries = Repl->GetPropertyOverridesRepl();
    // An id this object already shares stays, as long as its current list holds it. 10.40's list is the island's, which
    // changes when the object does (a device moved to another island): there the id joins the new list, or the clients,
    // which apply an object's values only once every id resolves, would never apply any of them.
    if (SharedPropertyIds.Contains(PropertyId))
    {
        for (const FPropertyOverrideRepl& Existing : Entries)
        {
            if (Existing.PropertyId == PropertyId)
            {
                return;
            }
        }
    }
    RemoveReplicatedOverride(PropertyScopedName);

    FPropertyOverrideRepl* Entry = nullptr;
    for (FPropertyOverrideRepl& Existing : Entries)
    {
        if (Existing.PropertyId == PropertyId)
        {
            Entry = &Existing;
            break;
        }
    }
    if (!Entry)
    {
        Entry = &Entries[Entries.Emplace(PropertyId, PropertyScopedName, PropertyOverride.PropertyData)];
        Repl->MarkItemDirty(*reinterpret_cast<FFastArraySerializerItem*>(Entry));
        FlushPropertyOverrideRepl(Repl);
    }
    Entry->ReferenceObjs.Add(FObjectKey(Provider));
    SharedPropertyIds.Add(PropertyId);
}

// This object's id for the scoped name (the high half of the id) leaves SharedPropertyIds, and the world's list loses
// the value when no other object holds it.
void FPropertyOverrideData::RemoveReplicatedOverride(const FString& PropertyScopedName)
{
    FPropertyOverrideDataRepl* Repl = GetPropertyOverrideRepl();
    if (!Repl)
    {
        return;
    }
    const FObjectKey ProviderKey(GetReplProviderObj().Get());
    const uint32_t ScopedNameHash = FCrc::StrCrc32(*PropertyScopedName);
    TArray<FPropertyOverrideId>& Ids = SharedPropertyIds;
    TArray<FPropertyOverrideRepl>& Entries = Repl->GetPropertyOverridesRepl();
    for (int32_t IdIndex = Ids.Num() - 1; IdIndex >= 0; --IdIndex)
    {
        const FPropertyOverrideId PropertyId = Ids[IdIndex];
        if (PropertyId.GetScopedNameHash() != ScopedNameHash)
        {
            continue;
        }
        Ids.RemoveAt(IdIndex);
        for (int32_t EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
        {
            if (Entries[EntryIndex].PropertyId == PropertyId)
            {
                Entries[EntryIndex].ReferenceObjs.Remove(ProviderKey);
                if (Entries[EntryIndex].ReferenceObjs.Num() == 0)
                {
                    Entries.RemoveAtSwap(EntryIndex);
                    Repl->MarkArrayDirty();
                    FlushPropertyOverrideRepl(Repl);
                }
                break;
            }
        }
    }
}

// The writers below are 9.21's (CL-6922310) bodies on 9.30's plain array, each override then joining the shared values
// (Core's: after every override the writer touches, so SharedPropertyIds stays in step with PropertyOverrides, as 9.21's
// fast array replicated every item).

// 9.21 0x150E840. The island settings' writer (UFortMutatorListComponent::SetPropertyOverrides, 9.30 0x1166850) and the
// device options' SetPropertyOverrideValues call it.
bool FPropertyOverrideData::SetPropertyOverrides(const TMap<FString, FString>& NewOptions, bool bClobberExisting)
{
    UObject* Target = GetMutableTarget(true);
    for (const TPair<FString, FString>& Option : NewOptions)
    {
        FString PropertyScope;
        FString PropertyName;
        if (!Option.Key.Split(L":", &PropertyScope, &PropertyName))
        {
            PropertyScope = FString();
            PropertyName = Option.Key;
        }
        FPropertyOverrideMk2* PropertyOverride = CreateOrFindPropertyOverride(PropertyName, PropertyScope);
        if (bClobberExisting || PropertyOverride->PropertyData.IsEmpty())
        {
            PropertyOverride->PropertyData = Option.Value;
            if (Target && PropertyScope.IsEmpty())
            {
                ApplyPropertyOverrideToObject(*PropertyOverride, Target);
            }
        }
        AddOrUpdateReplicatedOverride(*PropertyOverride);
    }
    return PropertyOverrides.Num() > 0;
}

// 9.21 0x150E6C0. A volume link's settings (UFortCreativeVolumeLinkComponent, 9.30 0x1482620) reach it through the
// mutator list (0x1166770).
bool FPropertyOverrideData::SetPropertyOverrides(const FPropertyOverrideData& Other, bool bClobberExisting)
{
    UObject* Target = GetMutableTarget(true);
    for (const FPropertyOverrideMk2& OtherOverride : Other.PropertyOverrides)
    {
        FPropertyOverrideMk2* PropertyOverride = CreateOrFindPropertyOverride(OtherOverride.PropertyName, OtherOverride.PropertyScope);
        if (bClobberExisting || PropertyOverride->PropertyData.IsEmpty())
        {
            PropertyOverride->PropertyData = OtherOverride.PropertyData;
            PropertyOverride->PropertyKnob = OtherOverride.PropertyKnob;
            if (Target && OtherOverride.PropertyScope.IsEmpty())
            {
                ApplyPropertyOverrideToObject(*PropertyOverride, Target);
            }
        }
        AddOrUpdateReplicatedOverride(*PropertyOverride);
    }
    return PropertyOverrides.Num() > 0;
}

// 9.21 0x150EFF0: every option of the knobs with its default. The device options' and the mutator list's BeginPlay
// (9.30 0x141D210, 0x114BB40) call it with false, so a loaded value stays. The default is empty ("no override") only
// where the knobs support that (#1051: 12.10's CreativeIslandUserKnobs don't, and ServerUpdateGameplayOptions refuses
// the whole My Island set when the clients send such a default back empty). 12.10's body is stripped; best guess that it
// asks GetDefaultOptionValue(bAllowNoOverride) the way the RPC's filter (0x1DD9E60) tests an empty value.
bool FPropertyOverrideData::SetPropertyOverrides(const UPlaylistUserOptions* UserOptions, bool bClobberExisting)
{
    if (!UserOptions)
    {
        UE_LOG(LogFortCreative, Warning, TEXT("PLAYER OPTIONS: Invalid user knobs provided"));
        return false;
    }
    UObject* Target = GetMutableTarget(true);
    for (UPlaylistUserOptionBase* Option : UserOptions->Options)
    {
        if (!Option)
        {
            continue;
        }
        FString PropertyScope;
        FString PropertyName;
        if (!Option->GetOptionKey(true).Split(L":", &PropertyScope, &PropertyName))
        {
            PropertyScope = FString();
            PropertyName = Option->OptionKey;
        }
        FPropertyOverrideMk2* PropertyOverride = CreateOrFindPropertyOverride(PropertyName, PropertyScope);
        PropertyOverride->DefaultPropertyData = Option->GetDefaultOptionValue(UserOptions->AllowsNoOverride(Option));
        PropertyOverride->PropertyKnob = Option;
        if (bClobberExisting || PropertyOverride->PropertyData.IsEmpty())
        {
            PropertyOverride->PropertyData = PropertyOverride->DefaultPropertyData;
            if (Target && PropertyScope.IsEmpty())
            {
                ApplyPropertyOverrideToObject(*PropertyOverride, Target);
            }
        }
        AddOrUpdateReplicatedOverride(*PropertyOverride);
    }
    return PropertyOverrides.Num() > 0;
}

void FPropertyOverrideData::CopyPropertyOverride(const FPropertyOverrideMk2& OtherOverride, UObject* Target, bool bClobberExisting)
{
    FPropertyOverrideMk2* PropertyOverride = CreateOrFindPropertyOverride(OtherOverride.PropertyName, OtherOverride.PropertyScope);
    if (bClobberExisting || PropertyOverride->PropertyData.IsEmpty())
    {
        PropertyOverride->PropertyData = OtherOverride.PropertyData;
        PropertyOverride->PropertyKnob = OtherOverride.PropertyKnob;
        if (Target && OtherOverride.PropertyScope.IsEmpty())
        {
            ApplyPropertyOverrideToObject(*PropertyOverride, Target);
        }
        AddOrUpdateReplicatedOverride(*PropertyOverride);
    }
}

// 9.21 0x150F5F0 (Epic's name: 21.40 has its lambda, capturing PropertyScope; the other parameters are a guess):
// Other's overrides of one scope, the ones not set here yet unless bClobberExisting. UFortActorOptionsComponent's
// IFortPropertyOverrideProvider::GetPropertyOverrideData (9.21 0x13C0A20, 10.40 0x1515440) calls it with false; the
// class and team settings mutators collect their devices' options through it
// (AFortAthenaMutator_PlayerClassSettings::AddDataSourceForPlayerClass, 10.40 0x12F2C40, then 0x12F38F0).
bool FPropertyOverrideData::SetPropertyOverridesForScope(const FString& PropertyScope, const FPropertyOverrideData& Other, bool bClobberExisting)
{
    UObject* Target = GetMutableTarget(true);
    for (const FPropertyOverrideMk2& OtherOverride : Other.PropertyOverrides)
    {
        if (OtherOverride.PropertyScope == PropertyScope)
        {
            CopyPropertyOverride(OtherOverride, Target, bClobberExisting);
        }
    }
    return PropertyOverrides.Num() > 0;
}

// 21.40's name and parameters (less its IFortUserOptionSettings; the body is stripped there too): PropertyData's overrides
// of the options in UserKnobs, the ones not set here yet unless bClobberExisting, as SetPropertyOverridesForScope.
bool FPropertyOverrideData::SetPropertyOverridesForUserKnobs(const UPlaylistUserOptions* UserKnobs, const FPropertyOverrideData& PropertyData, bool bClobberExisting)
{
    if (!UserKnobs)
    {
        return false;
    }
    UObject* Target = GetMutableTarget(true);
    for (const FPropertyOverrideMk2& OtherOverride : PropertyData.PropertyOverrides)
    {
        if (UserKnobs->GetOption(OtherOverride.GetScopedName()))
        {
            CopyPropertyOverride(OtherOverride, Target, bClobberExisting);
        }
    }
    return PropertyOverrides.Num() > 0;
}

// 9.21 0x150C1C0. Like 9.21's, it leaves the shared values to the writer that follows it.
void FPropertyOverrideData::RevertToDefaults()
{
    UObject* Target = MutableObject;
    for (FPropertyOverrideMk2& PropertyOverride : PropertyOverrides)
    {
        if (PropertyOverride.PropertyScope.IsEmpty() && Target)
        {
            ResetPropertyToObject(PropertyOverride, Target);
        }
        PropertyOverride.PropertyData = PropertyOverride.DefaultPropertyData;
    }
}

// 9.21 0x150BCF0, removing as 21.40's does (RemoveAtSwap, 0x14A02F69E). UFortActorOptionsComponent::
// RemovePropertyOverrides (9.30 0x143FE30) calls it per key.
bool FPropertyOverrideData::RemovePropertyOverride(const FString& PropertyName, const FString& PropertyScope)
{
    FPropertyOverrideMk2* PropertyOverride = FindPropertyOverride(PropertyName, PropertyScope);
    if (!PropertyOverride)
    {
        return false;
    }
    if (PropertyScope.IsEmpty() && MutableObject)
    {
        ResetPropertyToObject(*PropertyOverride, MutableObject);
    }
    RemoveReplicatedOverride(PropertyOverride->GetScopedName());
    PropertyOverrides.RemoveAtSwap(static_cast<int32_t>(PropertyOverride - &PropertyOverrides[0]));
    return true;
}

bool FPropertyOverrideData::ApplyPropertyOverridesToTarget()
{
    return Natives::FPropertyOverrideData_ApplyPropertyOverridesToTarget && Natives::FPropertyOverrideData_ApplyPropertyOverridesToTarget(this);
}

bool FPropertyOverrideData::SetBaseTarget(UObject* Target, uint8_t InOverrideMode)
{
    if (Natives::FPropertyOverrideData_SetBaseTarget)
    {
        return Natives::FPropertyOverrideData_SetBaseTarget(this, Target, InOverrideMode);
    }
    // 16.00 (CL-15685441) has it only inline in the two BeginPlays (0x4634AC3, 0x2F10F5F).
    OverrideMode = InOverrideMode;
    BaseObject = InOverrideMode != 0 ? Target : nullptr;
    MutableObject = nullptr;
    return ApplyPropertyOverridesToTarget();
}

bool FPropertyOverrideData::HasSetBaseTarget()
{
    return Natives::FPropertyOverrideData_SetBaseTarget || Natives::FPropertyOverrideData_ApplyPropertyOverridesToTarget;
}

bool FPropertyOverrideData::SetPropertyOverridesCall(void* This, const void* NewOptions, bool bClobberExisting)
{
    return SetPropertyOverridesFromMapCall(static_cast<FPropertyOverrideData*>(This), *static_cast<const TMap<FString, FString>*>(NewOptions), bClobberExisting);
}

bool FPropertyOverrideData::SetPropertyOverridesFromMapCall(FPropertyOverrideData* This, const TMap<FString, FString>& NewOptions, bool bClobberExisting)
{
    return This && This->SetPropertyOverrides(NewOptions, bClobberExisting);
}

// The island's own writer (UFortMutatorListComponent::SetPropertyOverrides: the My Island settings from
// AFortPlayerController::ServerUpdateGameplayOptions_Implementation and the saved ones from the volume link). Logged
// (#960): which island takes how many settings, so a live log shows whether a change reached the island's list.
bool FPropertyOverrideData::SetIslandPropertyOverridesFromMapCall(FPropertyOverrideData* This, const TMap<FString, FString>& NewOptions, bool bClobberExisting)
{
    const bool bResult = SetPropertyOverridesFromMapCall(This, NewOptions, bClobberExisting);
    const int32_t ListOffset = UFortMutatorListComponent::PropertyOverrideArrayOffset();
    const UActorComponent* const List = This && ListOffset >= 0 ? reinterpret_cast<const UActorComponent*>(reinterpret_cast<const uint8_t*>(This) - ListOffset) : nullptr;
    const AActor* const Owner = List ? List->GetOwner() : nullptr;
    UE_LOG(LogFortCreative, Log, TEXT("PLAYER OPTIONS: %s's island settings take %d value(s)"), Owner ? *Owner->GetName() : TEXT("an island"), NewOptions.Num());
    return bResult;
}

bool FPropertyOverrideData::SetPropertyOverridesFromDataCall(FPropertyOverrideData* This, const FPropertyOverrideData& Other, bool bClobberExisting)
{
    return This && This->SetPropertyOverrides(Other, bClobberExisting);
}

bool FPropertyOverrideData::SetPropertyOverridesFromOptionsCall(FPropertyOverrideData* This, const UPlaylistUserOptions* UserOptions, bool bClobberExisting)
{
    return This && This->SetPropertyOverrides(UserOptions, bClobberExisting);
}

void FPropertyOverrideData::RevertToDefaultsCall(FPropertyOverrideData* This)
{
    if (This)
    {
        This->RevertToDefaults();
    }
}

bool FPropertyOverrideData::RemovePropertyOverrideCall(FPropertyOverrideData* This, const FString& PropertyName, const FString& PropertyScope)
{
    return This && This->RemovePropertyOverride(PropertyName, PropertyScope);
}

// The UFunction's exec's call of its C++ function (the `call rel32` after P_FINISH's store of the advanced Code,
// mov [reg+20h], r64: r8 in the mutator list's, rdi in RemovePropertyOverrides' 0x1B9CC5B), or 0.
static uintptr_t ExecImplementation(const wchar_t* FunctionPath)
{
    UFunction* Function = FindObject<UFunction>(nullptr, FunctionPath);
    const uintptr_t Exec = Function ? reinterpret_cast<uintptr_t>(Function->GetNativeFunc()) : 0;
    if (!Exec || !Finder::IsReadable(reinterpret_cast<const void*>(Exec), 0x100))
    {
        return 0;
    }
    const uint8_t* Code = reinterpret_cast<const uint8_t*>(Exec);
    for (size_t Offset = 0; Offset + 9 <= 0x100; ++Offset)
    {
        if ((Code[Offset] == 0x48 || Code[Offset] == 0x4C) && Code[Offset + 1] == 0x89 && (Code[Offset + 2] & 0xC7) == 0x43 && Code[Offset + 3] == 0x20 && Code[Offset + 4] == 0xE8)
        {
            return Finder::RelativeTarget(Exec + Offset + 4, 1, 5);
        }
    }
    return 0;
}

// Whether the call puts the member at MemberOffset of the object in rcx: lea rcx, [r64+disp32] or add rcx, imm32
// within the 16 bytes before it.
static bool PassesMember(uintptr_t Site, int32_t MemberOffset, int32_t MaxBack = 16)
{
    const uint8_t* Code = reinterpret_cast<const uint8_t*>(Site);
    for (int32_t Back = 6; Back <= MaxBack; ++Back)
    {
        const uint8_t* At = Code - Back;
        const bool bLea = (At[0] == 0x48 || At[0] == 0x49) && At[1] == 0x8D && (At[2] & 0xF8) == 0x88 && (At[2] & 0x07) != 0x04;
        const bool bAdd = At[0] == 0x48 && At[1] == 0x81 && At[2] == 0xC1;
        if ((bLea || bAdd) && *reinterpret_cast<const int32_t*>(At + 3) == MemberOffset)
        {
            return true;
        }
    }
    return false;
}

// Whether the call puts the member at MemberOffset in rcx through a register that holds it: mov rcx, r64 within the 16
// bytes before it, after lea r64, [r64+MemberOffset] within the 0x40 bytes before that. 12.10 (CL-11883027)
// UFortMutatorListComponent::BeginPlay (0x1896E50) keeps its PropertyOverrideArray in r15 (lea r15, [r14+110h]
// 0x1896EC1) and passes it to SetPropertyOverrides and SetBaseTarget with mov rcx, r15 (0x1896ED0, 0x1896EDE).
static bool PassesMemberInRegister(uintptr_t Site, int32_t MemberOffset)
{
    const uint8_t* Code = reinterpret_cast<const uint8_t*>(Site);
    for (int32_t Back = 3; Back <= 16; ++Back)
    {
        const uint8_t* Mov = Code - Back;
        if ((Mov[0] != 0x48 && Mov[0] != 0x49) || Mov[1] != 0x8B || (Mov[2] & 0xF8) != 0xC8)
        {
            continue;
        }
        const int32_t Register = (Mov[2] & 0x07) | ((Mov[0] & 0x01) << 3);
        for (int32_t LeaBack = 7; LeaBack <= 0x40; ++LeaBack)
        {
            const uint8_t* Lea = Mov - LeaBack;
            if ((Lea[0] & 0xFA) == 0x48 && ((Lea[0] >> 2) & 0x01) == (Register >> 3) && Lea[1] == 0x8D && (Lea[2] & 0xC0) == 0x80
                && ((Lea[2] >> 3) & 0x07) == (Register & 0x07) && (Lea[2] & 0x07) != 0x04 && *reinterpret_cast<const int32_t*>(Lea + 3) == MemberOffset)
            {
                return true;
            }
        }
    }
    return false;
}

static bool IsVoidStub(uintptr_t Function)
{
    return Finder::BodyIs(Function, { 0xC3 }) || Finder::BodyIs(Function, { 0xC2, 0x00, 0x00 });
}

static bool IsFalseStub(uintptr_t Function)
{
    return Finder::BodyIs(Function, { 0x32, 0xC0, 0xC3 }) || Finder::BodyIs(Function, { 0x33, 0xC0, 0xC3 });
}
namespace
{

    struct FOverrideWriterSites
    {
        uintptr_t RevertToDefaults = 0;
        uintptr_t SetPropertyOverrides = 0;
        uintptr_t Next = 0;
    };
}

// A writer's RevertToDefaults (the shared empty function) then SetPropertyOverrides(..., true) (the shared
// return-false one) on the member at MemberOffset, and the call after them.
static FOverrideWriterSites FindOverrideWriterSites(uintptr_t Function, int32_t MemberOffset)
{
    FOverrideWriterSites Sites;
    const auto Calls = Function ? Finder::DecodedDirectCalls(Function) : std::vector<std::pair<uintptr_t, uintptr_t>>();
    for (size_t Index = 0; Index + 2 < Calls.size(); ++Index)
    {
        const auto& [RevertSite, RevertTarget] = Calls[Index];
        const auto& [SetSite, SetTarget] = Calls[Index + 1];
        if (IsVoidStub(RevertTarget) && IsFalseStub(SetTarget) && PassesMember(RevertSite, MemberOffset) && PassesMember(SetSite, MemberOffset))
        {
            Sites = { RevertSite, SetSite, Calls[Index + 2].second };
            break;
        }
        // 11.20 (CL-10297577 0x142F0E0) sorts the options into a map of its own between the two (0x1411AB0).
        if (Index + 3 < Calls.size() && IsVoidStub(RevertTarget) && !IsFalseStub(SetTarget) && IsFalseStub(Calls[Index + 2].second) && PassesMember(RevertSite, MemberOffset)
            && PassesMember(Calls[Index + 2].first, MemberOffset))
        {
            Sites = { RevertSite, Calls[Index + 2].first, Calls[Index + 3].second };
            break;
        }
    }
    return Sites;
}

// 12.10 (CL-11883027) UFortMutatorListComponent::SetPropertyOverrides(TMap) (0x18C97D0) is RevertToDefaults (add rcx,
// 110h; call the shared empty function 0x18C97E7) and a tail jump into AddOrUpdatePropertyOverrides (0x1893CA0), whose
// own calls set the values. The revert's call, or 0.
static uintptr_t FindRevertBeforeJump(uintptr_t Function, uintptr_t JumpTarget, int32_t MemberOffset)
{
    const auto Branches = Function && JumpTarget ? Finder::DecodedDirectBranches(Function) : std::vector<std::pair<uintptr_t, uintptr_t>>();
    for (size_t Index = 0; Index + 1 < Branches.size(); ++Index)
    {
        const auto& [RevertSite, RevertTarget] = Branches[Index];
        const auto& [JumpSite, Target] = Branches[Index + 1];
        if (*reinterpret_cast<const uint8_t*>(RevertSite) == 0xE8 && IsVoidStub(RevertTarget) && PassesMember(RevertSite, MemberOffset)
            && *reinterpret_cast<const uint8_t*>(JumpSite) == 0xE9 && Target == JumpTarget)
        {
            return RevertSite;
        }
    }
    return 0;
}

// The one call Function makes of the shared return-false function on the member at MemberOffset, or 0.
static uintptr_t FindFalseStubSite(uintptr_t Function, int32_t MemberOffset, int32_t MaxBack)
{
    uintptr_t Found = 0;
    for (const auto& [Site, Target] : Function ? Finder::DecodedDirectCalls(Function) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        if (IsFalseStub(Target) && PassesMember(Site, MemberOffset, MaxBack))
        {
            if (Found)
            {
                return 0;
            }
            Found = Site;
        }
    }
    return Found;
}

// Whether the 3-byte instruction Pattern sits within the MaxBack bytes before Site (the call's argument setup).
static bool SetsUpWith(uintptr_t Site, const uint8_t (&Pattern)[3], int32_t MaxBack = 16)
{
    const uint8_t* Code = reinterpret_cast<const uint8_t*>(Site);
    for (int32_t Back = 3; Back <= MaxBack; ++Back)
    {
        if (Code[-Back] == Pattern[0] && Code[-Back + 1] == Pattern[1] && Code[-Back + 2] == Pattern[2])
        {
            return true;
        }
    }
    return false;
}
namespace
{

    struct FAddOrUpdateSites
    {
        uintptr_t SetFromMap = 0;
        uintptr_t SetFromUserOptions = 0;
    };
}

// UFortMutatorListComponent::AddOrUpdatePropertyOverrides' calls of the shared return-false function on
// PropertyOverrideArray. 11.20 (CL-10297577 0x1402E20) has one, SetPropertyOverrides(TMap, true). 11.30 (CL-10708866
// 0x1595790) follows it with SetPropertyOverrides(UserOptions, false) when UserOptions is set (mov rdx, [rbx+0D8h];
// xor r8d, r8d), which fills the options the map doesn't name from the island's user options, as BeginPlay does.
static FAddOrUpdateSites FindAddOrUpdateSites(uintptr_t Function, int32_t MemberOffset)
{
    FAddOrUpdateSites Sites;
    Sites.SetFromMap = FindFalseStubSite(Function, MemberOffset, 16);
    if (Sites.SetFromMap)
    {
        return Sites;
    }
    static constexpr uint8_t MovR8bOne[3] = { 0x41, 0xB0, 0x01 };
    static constexpr uint8_t XorR8d[3] = { 0x45, 0x33, 0xC0 };
    TArray<uintptr_t> Calls;
    for (const auto& [Site, Target] : Function ? Finder::DecodedDirectCalls(Function) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        if (IsFalseStub(Target) && PassesMember(Site, MemberOffset, 16))
        {
            Calls.Add(Site);
        }
    }
    if (Calls.Num() == 2 && SetsUpWith(Calls[0], MovR8bOne) && SetsUpWith(Calls[1], XorR8d))
    {
        Sites.SetFromMap = Calls[0];
        Sites.SetFromUserOptions = Calls[1];
    }
    return Sites;
}
namespace
{

    struct FBeginPlaySites
    {
        uintptr_t SetPropertyOverrides = 0;
        uintptr_t SetBaseTarget = 0;
    };
}

// A class's BeginPlay: SetPropertyOverrides(UserOptions, false) (the shared return-false function) on the member at
// MemberOffset, then SetBaseTarget on it (xor eax, eax; mov [rcx+OverrideMode], r8b). 10.20 (CL-8456527) tail-jumps
// to SetBaseTarget (UFortActorOptionsComponent's BeginPlay 0x15624C0, slot 0x60: jmp 0x16BDEA0), so the jumps are
// looked at too where the calls alone don't have the pair.
static FBeginPlaySites FindBeginPlaySites(UClass* Class, int32_t MemberOffset, int32_t OverrideModeOffset)
{
    FBeginPlaySites Sites;
    UObject* Default = Class ? Class->GetDefaultObject(false) : nullptr;
    void** VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    for (int32_t Pass = 0; Pass < 3 && !Sites.SetBaseTarget; ++Pass)
    {
        // The tail jump comes after the epilogue's register restores: 10.20's lea is 0x19 bytes before it.
        const bool bTailJumps = Pass == 1;
        const bool bInRegister = Pass == 2;
        for (int32_t Slot = 0; VTable && Slot < 0x100 && !Sites.SetBaseTarget; ++Slot)
        {
            const uintptr_t Function = reinterpret_cast<uintptr_t>(VTable[Slot]);
            if (!Finder::IsReadable(&VTable[Slot], sizeof(void*)) || Function < Finder::TextBegin() || Function >= Finder::TextEnd())
            {
                break;
            }
            const auto Calls = bTailJumps ? Finder::DecodedDirectBranches(Function) : Finder::DecodedDirectCalls(Function);
            for (size_t Index = 0; Index + 1 < Calls.size(); ++Index)
            {
                const auto& [SetSite, SetTarget] = Calls[Index];
                const auto& [BaseSite, BaseTarget] = Calls[Index + 1];
                const bool bPasses = bInRegister ? PassesMemberInRegister(SetSite, MemberOffset) && PassesMemberInRegister(BaseSite, MemberOffset)
                    : PassesMember(SetSite, MemberOffset) && PassesMember(BaseSite, MemberOffset, bTailJumps ? 0x20 : 16);
                if (IsFalseStub(SetTarget) && bPasses
                    && Finder::BodyIs(BaseTarget, { 0x33, 0xC0, 0x44, 0x88, 0x41, static_cast<uint8_t>(OverrideModeOffset) }))
                {
                    Sites = { SetSite, BaseTarget };
                    break;
                }
            }
        }
    }
    return Sites;
}

// Where a small leaf function (no unwind data to decode it by) tail-jumps: the first instruction run outside it.
static uintptr_t TailJumpTarget(uintptr_t Function, size_t Size)
{
    return Function ? Finder::TraceFind(Function, 16, [&](uintptr_t Instruction) { return Instruction < Function || Instruction >= Function + Size; }) : 0;
}

static uintptr_t LastCallTarget(uintptr_t Function)
{
    const auto Calls = Function ? Finder::DecodedDirectCalls(Function) : std::vector<std::pair<uintptr_t, uintptr_t>>();
    return Calls.empty() ? 0 : Calls.back().second;
}

// 10.40 (CL-9380822) gives every island its own list (UFortPropertyOverrideReplComponent), which the providers'
// GetPropertyOverrideRepl returns (the device options' and the mutator list's: mov rcx, [rcx-<to the owner>];
// jmp 0x16527F0, the owner's island's list), and the clients read only that one. The writers then use the provider's,
// once the islands' holders are restored; 10.31 and older keep the game state's (their getters return only that).
void FPropertyOverrideData::HookReplProviders(UClass* OptionsClass, UClass* MutatorListClass)
{
#if WITH_SERVER_CODE
    if (!UFortPropertyOverrideReplComponent::StaticClass())
    {
        return;
    }
    UClass* Interface = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortPropertyOverrideReplProvider");
    if (!Natives::UObject_GetInterfaceAddress)
    {
        Finder::ResolveSpottingLive(FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortSpottableActorInterface"));
    }
    // The interface vtable's first getter: the thunk to the owner's (mov rcx, [rcx+disp8]; jmp rel32), the same target
    // for both providers (10.40: slots 2 and 3, the const and the non-const one, are both it).
    const auto Getter = [&](UClass* Class, int32_t& OutIndex) -> uintptr_t
    {
        UObject* Default = Class && Interface && Natives::UObject_GetInterfaceAddress ? Class->GetDefaultObject(false) : nullptr;
        void* Address = Default ? Natives::UObject_GetInterfaceAddress(Default, Interface) : nullptr;
        void** VTable = Address && Finder::IsReadable(Address, sizeof(void*)) ? *static_cast<void***>(Address) : nullptr;
        for (int32_t Index = 0; VTable && Index < 6 && Finder::IsReadable(&VTable[Index], sizeof(void*)); ++Index)
        {
            const uintptr_t Thunk = reinterpret_cast<uintptr_t>(VTable[Index]);
            if (Thunk >= Finder::TextBegin() && Thunk < Finder::TextEnd() && Finder::BodyIs(Thunk, { 0x48, 0x8B, 0x49 }) && reinterpret_cast<const uint8_t*>(Thunk)[4] == 0xE9)
            {
                OutIndex = Index;
                return Finder::RelativeTarget(Thunk + 4, 1, 5);
            }
        }
        return 0;
    };
    int32_t OptionsIndex = -1;
    int32_t MutatorListIndex = -1;
    const uintptr_t OptionsGetter = Getter(OptionsClass, OptionsIndex);
    const uintptr_t MutatorListGetter = Getter(MutatorListClass, MutatorListIndex);
    if (!OptionsGetter || OptionsGetter != MutatorListGetter || OptionsIndex != MutatorListIndex)
    {
        UE_LOG(LogFort, Error, TEXT("Finder: IFortPropertyOverrideReplProvider::GetPropertyOverrideRepl not found (device options %s, mutator list %s), so 10.40's island lists of ")
            TEXT("device and island settings stay empty and the clients don't see the values"), (OptionsGetter != 0) ? TEXT("true") : TEXT("false"), (MutatorListGetter != 0) ? TEXT("true") : TEXT("false"));
        return;
    }
    if (!UFortPropertyOverrideReplComponent::HookVTables())
    {
        return;
    }
    ReplProviderInterface = Interface;
    GetPropertyOverrideReplIndex = OptionsIndex;
    UE_LOG(LogFort, Log, TEXT("Finder: IFortPropertyOverrideReplProvider::GetPropertyOverrideRepl is slot %d (the owner's island's list, +0x%llX): the restored writers use it"),
        OptionsIndex, OptionsGetter - Finder::ImageBase());
#endif
}

// The device options' IFortPropertyOverrideProvider::GetPropertyOverrideData(Scope, Out) is still there (9.40 to 11.00:
// sub rsp, 28h; mov rax, r8; xor r9d, r9d; lea r8, [rcx+<PlayerOptionData>]; mov rcx, rax; call; mov al, 1), but its call
// of Out->SetPropertyOverridesForScope(Scope, PlayerOptionData, false) goes into the shared return-false function (10.40
// 0x1515454 -> 0x382E40). The class and team settings mutators then collect nothing from their devices.
// The island's mutator list has the same body for its PropertyOverrideArray (11.30 0x1FB9120, interface at +0xB0, lea r8,
// [rcx+60h]: a disp8): AFortAthenaMutator_PlayerZoneSettings pulls its UFortPlayerZoneSettingsComponent's values (time of
// day, light, fog, health and shield, infinite ammo and resources...) from it when the list applies its settings (#979).
// Restored by a swap of the Scope overload's slot, not at the call inside: the UserOptions overload (21.40 slot 2,
// GetPropertyOverrideData(const UPlaylistUserOptions*, ..., Out)) is stripped to the same bytes and the linker folded both
// slots into one function (11.31 list 0x15B0350 and options 0x1929AD0 in slots 2 and 3). The player settings' data source
// loop (11.31 0x16A4450) calls slot 2 with a null UserOptions, which a redirect of the shared call read as the Scope FString
// (#994: null+8 at the island's load). Slot 2 keeps the build's body, unless the build asks it for the ability set options
// (HookAbilitySetOptionCalls): it then gets a replacement of its own, which takes a null UserOptions.
void FPropertyOverrideData::HookPropertyOverrideProvider(UClass* ProviderClass, int32_t MemberOffset, const wchar_t* ProviderName, void* Replacement, int32_t& OutInterfaceOffset,
    void* UserOptionsReplacement)
{
#if WITH_SERVER_CODE
    UClass* Interface = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortPropertyOverrideProvider");
    if (!Interface || !ProviderClass || MemberOffset < 0)
    {
        return;
    }
    if (!Natives::UObject_GetInterfaceAddress)
    {
        Finder::ResolveSpottingLive(FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortSpottableActorInterface"));
    }
    UObject* Default = Natives::UObject_GetInterfaceAddress ? ProviderClass->GetDefaultObject(false) : nullptr;
    uint8_t* Address = Default ? static_cast<uint8_t*>(Natives::UObject_GetInterfaceAddress(Default, Interface)) : nullptr;
    void** VTable = Address && Finder::IsReadable(Address, sizeof(void*)) ? *reinterpret_cast<void***>(Address) : nullptr;
    const int32_t InterfaceOffset = Address ? MemberOffset - static_cast<int32_t>(Address - reinterpret_cast<uint8_t*>(Default)) : 0;
    const auto IsStrippedBody = [InterfaceOffset](uintptr_t Function)
    {
        // 16.00 (CL-15685441 0x11183D0) keeps only mov al, 1; ret.
        if (Finder::HasColdPieces() && Function >= Finder::TextBegin() && Function < Finder::TextEnd() && Finder::BodyIs(Function, { 0xB0, 0x01, 0xC3 }))
        {
            return true;
        }
        if (Function < Finder::TextBegin() || Function >= Finder::TextEnd() || !Finder::BodyIs(Function, { 0x48, 0x83, 0xEC, 0x28, 0x49, 0x8B, 0xC0, 0x45, 0x33, 0xC9, 0x4C, 0x8D }))
        {
            return false;
        }
        const uint8_t* Code = reinterpret_cast<const uint8_t*>(Function);
        // lea r8, [rcx+disp32] (4C 8D 81) or [rcx+disp8] (4C 8D 41).
        const bool bDisp32 = Code[12] == 0x81;
        const int32_t Disp = bDisp32 ? *reinterpret_cast<const int32_t*>(Code + 13) : Code[12] == 0x41 ? static_cast<int8_t>(Code[13]) : -1;
        const uintptr_t Call = Function + (bDisp32 ? 20 : 17);
        const uint8_t* After = reinterpret_cast<const uint8_t*>(Call);
        return Disp == InterfaceOffset && After[-3] == 0x48 && After[-2] == 0x8B && After[-1] == 0xC8 && After[0] == 0xE8 && After[5] == 0xB0 && After[6] == 0x01
            && IsFalseStub(Finder::RelativeTarget(Call, 1, 5));
    };
    // Slot 0 is the destructor and 1 _getUObject (21.40's IFortPropertyOverrideProvider_vtbl); the Scope overload is the
    // last stripped one of slots 2 and 3 (slot 3 where both are there, as in 21.40; the first one found before #994).
    int32_t ScopeIndex = -1;
    for (int32_t Index = 2; VTable && Index <= 3 && Finder::IsReadable(&VTable[Index], sizeof(void*)); ++Index)
    {
        if (IsStrippedBody(reinterpret_cast<uintptr_t>(VTable[Index])))
        {
            ScopeIndex = Index;
        }
    }
    if (ScopeIndex < 0)
    {
        UE_LOG(LogFort, Log, TEXT("Finder: %s::GetPropertyOverrideData has no stripped call in this build"), ProviderName);
        return;
    }
    const uintptr_t Stripped = reinterpret_cast<uintptr_t>(VTable[ScopeIndex]);
    const FString HookName = FString::Printf(L"%s::GetPropertyOverrideData", ProviderName);
    OutInterfaceOffset = InterfaceOffset;
    const bool bSharedUserOptionsBody = ScopeIndex == 3 && VTable[2] == reinterpret_cast<void*>(Stripped);
    if (!Hooks::SwapVTable(*HookName, VTable, ScopeIndex, Replacement))
    {
        return;
    }
    const FString UserOptionsHookName = FString::Printf(L"%s::GetPropertyOverrideData(UserOptions)", ProviderName);
    const bool bUserOptionsRestored = bSharedUserOptionsBody && UserOptionsReplacement && Hooks::SwapVTable(*UserOptionsHookName, VTable, 2, UserOptionsReplacement);
    UE_LOG(LogFort, Log, TEXT("Finder: %s::GetPropertyOverrideData(Scope)'s copy of its scoped options is stripped (+0x%llX), restored in slot %d (%s), so the mutators that read it ")
        TEXT("get its options"), ProviderName, Stripped - Finder::ImageBase(), ScopeIndex,
        bUserOptionsRestored ? L"slot 2, the UserOptions overload, too" : bSharedUserOptionsBody ? L"slot 2, the UserOptions overload, keeps the shared body" : L"one overload");
#endif
}

bool FPropertyOverrideData::ActorOptionsGetPropertyOverrideDataHK(uint8_t* Provider, const FString& PropertyScope, FPropertyOverrideData* OutPropertyData)
{
    if (OutPropertyData)
    {
        OutPropertyData->SetPropertyOverridesForScope(PropertyScope, *reinterpret_cast<const FPropertyOverrideData*>(Provider + ActorOptionsInterfaceOffset), false);
    }
    return true;
}

bool FPropertyOverrideData::MutatorListGetPropertyOverrideDataHK(uint8_t* Provider, const FString& PropertyScope, FPropertyOverrideData* OutPropertyData)
{
    if (!OutPropertyData)
    {
        return true;
    }
    const FPropertyOverrideData& Island = *reinterpret_cast<const FPropertyOverrideData*>(Provider + MutatorListInterfaceOffset);
    OutPropertyData->SetPropertyOverridesForScope(PropertyScope, Island, false);
    // Logged (#979): which island's scope gave its zone settings mutator how many values, for a live check of the pull.
    int32_t Values = 0;
    for (const FPropertyOverrideMk2& PropertyOverride : Island.PropertyOverrides)
    {
        Values += PropertyOverride.PropertyScope == PropertyScope && !PropertyOverride.PropertyData.IsEmpty() ? 1 : 0;
    }
    const UActorComponent* const List = reinterpret_cast<const UActorComponent*>(Provider + MutatorListInterfaceOffset - UFortMutatorListComponent::PropertyOverrideArrayOffset());
    const AActor* const Owner = List->GetOwner();
    UE_LOG(LogFortCreative, Log, TEXT("PLAYER OPTIONS: %s's island list gives scope %s %d value(s) (UFortMutatorListComponent::GetPropertyOverrideData)"),
        Owner ? *Owner->GetName() : TEXT("an island"), *PropertyScope, Values);
    return true;
}

// Both return true whatever UserOptions is, as the shared body does (mov al, 1 after its stripped call); a null one writes
// nothing. The settings' collector doesn't read the answer (12.00, 12.61, 13.00 to 13.30).
bool FPropertyOverrideData::ActorOptionsGetPropertyOverrideDataForUserOptionsHK(uint8_t* Provider, const UPlaylistUserOptions* UserOptions, FPropertyOverrideData* OutPropertyData)
{
    if (OutPropertyData)
    {
        OutPropertyData->SetPropertyOverridesForUserKnobs(UserOptions, *reinterpret_cast<const FPropertyOverrideData*>(Provider + ActorOptionsInterfaceOffset), false);
    }
    return true;
}

bool FPropertyOverrideData::MutatorListGetPropertyOverrideDataForUserOptionsHK(uint8_t* Provider, const UPlaylistUserOptions* UserOptions, FPropertyOverrideData* OutPropertyData)
{
    if (OutPropertyData)
    {
        OutPropertyData->SetPropertyOverridesForUserKnobs(UserOptions, *reinterpret_cast<const FPropertyOverrideData*>(Provider + MutatorListInterfaceOffset), false);
    }
    return true;
}

// Logged once per option and value: the settings are given again at every spawn and settings change, for each component.
// Knob_fMoveSpeedMultiplier's value is empty on an island with no class or team device, on 14.30 to 14.50 as on 15.00.
bool FPropertyOverrideData::SetAbilitySetOptionDataCall(FPropertyOverrideData* This, const FPropertyOverrideData& Other, bool bClobberExisting)
{
    const bool bResult = SetPropertyOverridesFromDataCall(This, Other, bClobberExisting);
    static TSet<FString> Logged;
    for (const FPropertyOverrideMk2& PropertyOverride : Other.PropertyOverrides)
    {
        const FString Option = FString::Printf(TEXT("%s = '%s'"), *PropertyOverride.PropertyName, *PropertyOverride.PropertyData);
        if (!Logged.Contains(Option))
        {
            Logged.Add(Option);
            UE_LOG(LogFortCreative, Log, TEXT("PLAYER OPTIONS: a class or team's ability set takes %s (logged once)"), *Option);
        }
    }
    return bResult;
}

// The class and team settings mutators grant an ability set at every spawn (AbilitySetToGrant, by
// UFortMutatorContextComponent, which revokes the last spawn's first: 12.61 0x23D2D40), and its abilities read their options
// from the settings component (UFortGameplayAbility::ApplySourcePropertyOverrides, then the component's
// ApplyPropertyOverridesToObject on its AbilitySetOptionData). The function that collects a class's or team's settings from
// its devices (12.61 0x1AE3E80; 13.00 to 13.30 have the same one) asks each device for the options in AbilitySetOptions
// (IFortPropertyOverrideProvider slot 2), then:
// - SetPropertyOverrides(AbilitySetOptions, false) on what it collected, for the ones no device sets (0x1AE4144),
// - AbilitySetOptionData emptied (intact) and SetPropertyOverrides(collected, true) on it (0x1AE41E0).
// All three are stripped, so the devices' Movement Multiplier (Ability_Mutators_UserKnobsList's one option) did nothing.
// 12.00 has the last part in a function of its own (0x194209F in 0x1941FB0, called from the collector right after
// 0x1941EF7). Found by the InventoryItems name that part notifies of.
bool FPropertyOverrideData::HookAbilitySetOptionCalls()
{
#if WITH_SERVER_CODE
    UClass* SettingsClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortPlayerSettingsComponentBase");
    UProperty* OptionData = SettingsClass ? SettingsClass->FindPropertyByName(FName(L"AbilitySetOptionData", FNAME_Find)) : nullptr;
    if (!OptionData)
    {
        return false;
    }
    static constexpr uint8_t MovR8bOne[3] = { 0x41, 0xB0, 0x01 };
    static constexpr uint8_t XorR8d[3] = { 0x45, 0x33, 0xC0 };
    uintptr_t SetOptionData = 0;
    uintptr_t SetFunction = 0;
    for (const uintptr_t Ref : Finder::StringRefs(L"InventoryItems"))
    {
        const uintptr_t Function = Finder::FunctionStart(Ref);
        const uintptr_t Site = Function ? FindFalseStubSite(Function, OptionData->GetOffset_ForInternal(), 16) : 0;
        if (Site && SetsUpWith(Site, MovR8bOne))
        {
            SetOptionData = Site;
            SetFunction = Function;
            break;
        }
    }
    if (!SetOptionData)
    {
        UE_LOG(LogFort, Log, TEXT("Finder: the class and team settings' AbilitySetOptionData has no stripped call in this build"));
        return false;
    }
    // The defaults' call: the shared return-false function on a local (lea rcx, [rsp+disp8]; xor r8d, r8d).
    const auto FindDefaultsSite = [](uintptr_t Function) -> uintptr_t
    {
        uintptr_t Found = 0;
        for (const auto& [Site, Target] : Function ? Finder::DecodedDirectCalls(Function) : std::vector<std::pair<uintptr_t, uintptr_t>>())
        {
            const uint8_t* Code = reinterpret_cast<const uint8_t*>(Site);
            if (IsFalseStub(Target) && SetsUpWith(Site, XorR8d, 3) && Code[-8] == 0x48 && Code[-7] == 0x8D && Code[-6] == 0x4C && Code[-5] == 0x24)
            {
                Found = Found ? UINTPTR_MAX : Site;
            }
        }
        return Found == UINTPTR_MAX ? 0 : Found;
    };
    uintptr_t SetDefaults = FindDefaultsSite(SetFunction);
    if (!SetDefaults)
    {
        for (const uintptr_t Call : Finder::CallsTo(SetFunction, false))
        {
            if ((SetDefaults = FindDefaultsSite(Finder::FunctionStart(Call))) != 0)
            {
                break;
            }
        }
    }
    if (!SetDefaults)
    {
        UE_LOG(LogFort, Error, TEXT("Finder: the class and team settings' ability set options: only one of the two stripped calls found (+0x%llX), so the Movement Multiplier does nothing"),
            SetOptionData - Finder::ImageBase());
        return false;
    }
    Hooks::RedirectCall(L"class and team settings -> FPropertyOverrideData::SetPropertyOverrides(AbilitySetOptions)", reinterpret_cast<uint8_t*>(SetDefaults),
        reinterpret_cast<void*>(&SetPropertyOverridesForAbilitySetCall));
    Hooks::RedirectCall(L"class and team settings -> AbilitySetOptionData.SetPropertyOverrides", reinterpret_cast<uint8_t*>(SetOptionData),
        reinterpret_cast<void*>(&SetAbilitySetOptionDataCall));
    UE_LOG(LogFort, Log, TEXT("Finder: the class and team settings' ability set options are stripped, restored at +0x%llX and +0x%llX"), SetDefaults - Finder::ImageBase(),
        SetOptionData - Finder::ImageBase());
    return true;
#else
    return false;
#endif
}

// A settings mutator with no AbilitySetOptions passes null.
bool FPropertyOverrideData::SetPropertyOverridesForAbilitySetCall(FPropertyOverrideData* This, const UPlaylistUserOptions* UserOptions, bool bClobberExisting)
{
    return UserOptions && SetPropertyOverridesFromOptionsCall(This, UserOptions, bClobberExisting);
}

// The defaults first, as BeginPlay's stripped SetPropertyOverrides(UserOptions, false) came before SetBaseTarget: while the
// mode is unset nothing goes into the target (GetMutableTarget).
bool FPropertyOverrideData::SetDefaultsAndApplyToTarget(const UPlaylistUserOptions* UserOptions)
{
    const uint8_t Mode = OverrideMode;
    OverrideMode = 0;
    SetPropertyOverrides(UserOptions, false);
    OverrideMode = Mode;
    return ApplyPropertyOverridesToTarget();
}

bool FPropertyOverrideData::ActorOptionsBeginPlayApplyCall(FPropertyOverrideData* This)
{
    const auto* const Component = reinterpret_cast<const UFortActorOptionsComponent*>(reinterpret_cast<const uint8_t*>(This) - UFortActorOptionsComponent::PlayerOptionDataOffset());
    return This->SetDefaultsAndApplyToTarget(Component->PlayerOptions);
}

bool FPropertyOverrideData::MutatorListBeginPlayApplyCall(FPropertyOverrideData* This)
{
    const auto* const List = reinterpret_cast<const UFortMutatorListComponent*>(reinterpret_cast<const uint8_t*>(This) - UFortMutatorListComponent::PropertyOverrideArrayOffset());
    const UPlaylistUserOptions* const Options = List->UserOptions;
    return Options ? This->SetDefaultsAndApplyToTarget(Options) : This->ApplyPropertyOverridesToTarget();
}

// Core's name for UFortMutatorListComponent::AddOrUpdatePropertyOverrides' first call (16.00 0x42EA658, 15.50 0x2379CD0): the
// Properties whose key is one of UserOptions' scoped keys. The two stripped calls came right after it.
void* FPropertyOverrideData::GetKnownPropertyOverridesCall(UFortMutatorListComponent* This, TMap<FString, FString>* OutProperties, const TMap<FString, FString>& Properties)
{
    void* const Result = GetKnownPropertyOverridesOG(This, OutProperties, Properties);
    FPropertyOverrideData& Island = This->GetMember_PropertyOverrideArray();
    SetIslandPropertyOverridesFromMapCall(&Island, *OutProperties, true);
    const UPlaylistUserOptions* const Options = This->UserOptions;
    if (Options && !(UPlaylistUserOptions::HasSupportNoOverride() && Options->bSupportNoOverride))
    {
        Island.SetPropertyOverrides(Options, false);
    }
    return Result;
}

// UFortMutatorListComponent::SetPropertyOverrides, which 16.00 folds into AddOrUpdatePropertyOverrides (16.30 has it again).
void FPropertyOverrideData::SetIslandPropertyOverridesCall(UFortMutatorListComponent* This, const TMap<FString, FString>& Properties)
{
    This->GetMember_PropertyOverrideArray().RevertToDefaults();
    SetIslandPropertyOverridesOG(This, Properties);
}

static void RemoveActorPropertyOverridesCall(UFortActorOptionsComponent* This, const TArray<FString>& Options)
{
    if (This)
    {
        This->RemovePropertyOverrides(Options);
    }
}

// A class's BeginPlay with SetBaseTarget inlined: mov byte ptr [rcx+OverrideMode], <mode> between the member's lea rcx and the
// call of ApplyPropertyOverridesToTarget. The call, or 0.
static uintptr_t FindInlinedSetBaseTargetCall(UClass* Class, int32_t MemberOffset, int32_t OverrideModeOffset)
{
    UObject* const Default = Class ? Class->GetDefaultObject(false) : nullptr;
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    for (int32_t Slot = 0; VTable && Slot < 0x100 && Finder::IsReadable(&VTable[Slot], sizeof(void*)); ++Slot)
    {
        const uintptr_t Function = reinterpret_cast<uintptr_t>(VTable[Slot]);
        if (Function < Finder::TextBegin() || Function >= Finder::TextEnd())
        {
            break;
        }
        for (const auto& [Site, Target] : Finder::DecodedDirectCalls(Function))
        {
            if (!PassesMember(Site, MemberOffset, 0x20))
            {
                continue;
            }
            const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Site);
            for (int32_t Back = 3; Back <= 0x18; ++Back)
            {
                // C6 41 disp8 imm8 (the options' 1), 44 88 /r disp8 (the mutator list's r13b, 0).
                if ((Code[-Back - 1] == 0xC6 || Code[-Back - 1] == 0x88) && (Code[-Back] & 0xC7) == 0x41 && Code[-Back + 1] == static_cast<uint8_t>(OverrideModeOffset))
                {
                    return Site;
                }
            }
        }
    }
    return 0;
}

// 16.00 (CL-15685441): the writers' bodies are as empty as before, but inlined, so none of the calls below is left. Restored at
// what stands around them:
// - UFortMutatorListComponent's SetPropertyOverrides and AddOrUpdatePropertyOverrides are one function now (0x42E5B24): its first
//   call (0x42E5B4E), whose result went into SetPropertyOverrides(TMap, true) and then (UserOptions, false); the revert at
//   AFortPlayerController::ServerUpdateGameplayOptions_Implementation's call (0x49BCF42) and in the UFunction's own native;
// - RemovePropertyOverride and UFortActorOptionsComponent::RemovePropertyOverrides, which only split the keys (0x42F0F9C,
//   0x46434E8): the first in the UFunction's own native, as its exec no longer passes the component; the second at its
//   exec's call, the only one;
// - both BeginPlays: SetBaseTarget, inlined, right after the stripped call: its call of ApplyPropertyOverridesToTarget
//   (0x4634AD6, 0x2F10F72).
void FPropertyOverrideData::HookInlinedCallSites(UClass* OptionsClass, UClass* MutatorListClass, int32_t GetOptionValueFromNameOffset)
{
#if WITH_SERVER_CODE
    const int32_t OverrideModeOffset = static_cast<int32_t>(Member_OverrideMode.GetOffsetChecked());
    const int32_t PlayerOptionDataOffset = UFortActorOptionsComponent::PlayerOptionDataOffset();
    const int32_t PropertyOverrideArrayOffset = UFortMutatorListComponent::PropertyOverrideArrayOffset();
    const auto ExecCall = [](const wchar_t* FunctionPath)
    {
        return reinterpret_cast<uintptr_t>(Finder::ImplementationCall(FindObject<UFunction>(nullptr, FunctionPath)));
    };
    const auto TargetOf = [](uintptr_t Call)
    {
        return Call ? Finder::RelativeTarget(Call, 1, 5) : 0;
    };

    uintptr_t IslandWriter = TargetOf(ExecCall(L"/Script/FortniteGame.FortMutatorListComponent:SetPropertyOverrides"));
    bool bOneWriter = IslandWriter && IslandWriter == TargetOf(ExecCall(L"/Script/FortniteGame.FortMutatorListComponent:AddOrUpdatePropertyOverrides"));
    // 16.30 (CL-16163563): SetPropertyOverrides (0x464048C, inlined into its exec 0x50A54D8) keeps a copy of the overrides, calls
    // AddOrUpdatePropertyOverrides (0x4633DA0) and tells what changed.
    const auto CallsFunction = [](uintptr_t Caller, uintptr_t Callee)
    {
        bool bCalls = false;
        for (const auto& [Site, Target] : Caller && Callee ? Finder::DecodedDirectCalls(Caller) : std::vector<std::pair<uintptr_t, uintptr_t>>())
        {
            bCalls |= Target == Callee;
        }
        return bCalls;
    };
    if (!bOneWriter && Finder::HasColdPieces())
    {
        UFunction* const SetFunction = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortMutatorListComponent:SetPropertyOverrides");
        const uintptr_t SetImplementation = IslandWriter;
        IslandWriter = TargetOf(ExecCall(L"/Script/FortniteGame.FortMutatorListComponent:AddOrUpdatePropertyOverrides"));
        // 16.40 (CL-16218553): its exec calls SetPropertyOverrides (0x45AB238) again, which calls the other (0x459DEC0).
        bOneWriter = SetFunction && (CallsFunction(reinterpret_cast<uintptr_t>(SetFunction->GetNativeFunc()), IslandWriter) || CallsFunction(SetImplementation, IslandWriter));
    }
    // (this, OutProperties, Properties): lea rdx, [rbp+disp8] right before the writer's first call.
    const auto WriterCalls = bOneWriter ? Finder::DecodedDirectCalls(IslandWriter) : std::vector<std::pair<uintptr_t, uintptr_t>>();
    const uintptr_t KnownCall = !WriterCalls.empty() && SetsUpWith(WriterCalls.front().first, { 0x48, 0x8D, 0x55 }, 4) ? WriterCalls.front().first : 0;

    UFunction* const UpdateGameplayOptions = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerController:ServerUpdateGameplayOptions");
    const int32_t UpdateIndex = UpdateGameplayOptions ? Finder::ImplementationIndex(UpdateGameplayOptions) : -1;
    UObject* const ControllerDefault = UpdateIndex >= 0 && AFortPlayerController::StaticClass() ? AFortPlayerController::StaticClass()->GetDefaultObject(false) : nullptr;
    const uintptr_t UpdateImplementation = ControllerDefault ? reinterpret_cast<uintptr_t>((*reinterpret_cast<void***>(ControllerDefault))[UpdateIndex]) : 0;
    uintptr_t UpdateCall = 0;
    for (const auto& [Site, Target] : UpdateImplementation ? Finder::DecodedDirectCalls(UpdateImplementation) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        // 16.20 (CL-15987165 0x4BC45B6) calls a jump to it (0x456E734): SetPropertyOverrides, which only calls the other.
        const bool bJump = Finder::IsReadable(reinterpret_cast<const void*>(Target), 5) && *reinterpret_cast<const uint8_t*>(Target) == 0xE9;
        const uintptr_t Callee = bJump ? Finder::RelativeTarget(Target, 1, 5) : Target;
        UpdateCall = (Callee == IslandWriter || (Finder::HasColdPieces() && CallsFunction(Callee, IslandWriter))) && !UpdateCall ? Site : UpdateCall;
    }

    const uintptr_t OptionsRemoveCall = ExecCall(L"/Script/FortniteGame.FortActorOptionsComponent:RemovePropertyOverrides");
    const uintptr_t OptionsApplyCall = FindInlinedSetBaseTargetCall(OptionsClass, PlayerOptionDataOffset, OverrideModeOffset);
    const uintptr_t ListApplyCall = FindInlinedSetBaseTargetCall(MutatorListClass, PropertyOverrideArrayOffset, OverrideModeOffset);
    const uintptr_t ApplyToTarget = TargetOf(OptionsApplyCall) == TargetOf(ListApplyCall) ? TargetOf(OptionsApplyCall) : 0;
    const uintptr_t ApplyToObject = LastCallTarget(ApplyToTarget);
    const uintptr_t ImportPropertyData = LastCallTarget(LastCallTarget(ApplyToObject));

    const uintptr_t Base = Finder::ImageBase();
    const auto At = [Base](uintptr_t Address)
    {
        return Address ? Address - Base : 0;
    };
    if (!KnownCall || !UpdateCall || !OptionsRemoveCall || !ApplyToTarget || !ApplyToObject || !ImportPropertyData || GetOptionValueFromNameOffset < 0)
    {
        UE_LOG(LogFort, Error, TEXT("Finder: FPropertyOverrideData's writers are inlined into nothing, but their restoration is missing a part (island writer +0x%llX, its first call +0x%llX, ")
            TEXT("ServerUpdateGameplayOptions' call +0x%llX, remove +0x%llX, BeginPlays' applies +0x%llX/+0x%llX, ApplyPropertyOverrideToObject +0x%llX, ImportPropertyData +0x%llX, ")
            TEXT("GetOptionValueFromName_Internal vtable +0x%X), so device and island settings don't save"),
            At(IslandWriter), At(KnownCall), At(UpdateCall), At(OptionsRemoveCall), At(OptionsApplyCall), At(ListApplyCall), At(ApplyToObject), At(ImportPropertyData),
            GetOptionValueFromNameOffset);
        return;
    }
    if (!UFortMutatorListComponent::HookSetPropertyOverridesNative() || !UFortMutatorListComponent::HookRemovePropertyOverrideNative())
    {
        UE_LOG(LogFort, Error, TEXT("Finder: UFortMutatorListComponent::SetPropertyOverrides or RemovePropertyOverride couldn't get its native, so device and island settings don't save"));
        return;
    }
    Natives::FPropertyOverrideData_ApplyPropertyOverridesToTarget = reinterpret_cast<decltype(Natives::FPropertyOverrideData_ApplyPropertyOverridesToTarget)>(ApplyToTarget);
    Natives::FPropertyOverrideData_ApplyPropertyOverrideToObject = reinterpret_cast<decltype(Natives::FPropertyOverrideData_ApplyPropertyOverrideToObject)>(ApplyToObject);
    Natives::FPropertyOverrideMk2_ImportPropertyData = reinterpret_cast<decltype(Natives::FPropertyOverrideMk2_ImportPropertyData)>(ImportPropertyData);
    Natives::UPlaylistUserOptionBase_GetDefaultOptionValueOffset = GetOptionValueFromNameOffset + 2 * static_cast<int32_t>(sizeof(void*));
    GetKnownPropertyOverridesOG = reinterpret_cast<decltype(GetKnownPropertyOverridesOG)>(TargetOf(KnownCall));
    SetIslandPropertyOverridesOG = reinterpret_cast<decltype(SetIslandPropertyOverridesOG)>(TargetOf(UpdateCall));

    Hooks::RedirectCall(L"UFortMutatorListComponent::AddOrUpdatePropertyOverrides -> FPropertyOverrideData::SetPropertyOverrides", reinterpret_cast<uint8_t*>(KnownCall),
        reinterpret_cast<void*>(&GetKnownPropertyOverridesCall));
    Hooks::RedirectCall(L"AFortPlayerController::ServerUpdateGameplayOptions_Implementation -> UFortMutatorListComponent::SetPropertyOverrides", reinterpret_cast<uint8_t*>(UpdateCall),
        reinterpret_cast<void*>(&SetIslandPropertyOverridesCall));
    Hooks::RedirectCall(L"UFortActorOptionsComponent::execRemovePropertyOverrides -> RemovePropertyOverrides", reinterpret_cast<uint8_t*>(OptionsRemoveCall),
        reinterpret_cast<void*>(&RemoveActorPropertyOverridesCall));
    Hooks::RedirectCall(L"UFortActorOptionsComponent::BeginPlay -> FPropertyOverrideData::SetPropertyOverrides", reinterpret_cast<uint8_t*>(OptionsApplyCall),
        reinterpret_cast<void*>(&ActorOptionsBeginPlayApplyCall));
    Hooks::RedirectCall(L"UFortMutatorListComponent::BeginPlay -> FPropertyOverrideData::SetPropertyOverrides", reinterpret_cast<uint8_t*>(ListApplyCall),
        reinterpret_cast<void*>(&MutatorListBeginPlayApplyCall));
    bRestored = true;
    HookReplProviders(OptionsClass, MutatorListClass);
    const bool bAbilitySetOptions = HookInlinedAbilitySetOptionCalls();
    HookPropertyOverrideProvider(OptionsClass, PlayerOptionDataOffset, L"UFortActorOptionsComponent", reinterpret_cast<void*>(&ActorOptionsGetPropertyOverrideDataHK),
        ActorOptionsInterfaceOffset, bAbilitySetOptions ? reinterpret_cast<void*>(&ActorOptionsGetPropertyOverrideDataForUserOptionsHK) : nullptr);
    HookPropertyOverrideProvider(MutatorListClass, PropertyOverrideArrayOffset, L"UFortMutatorListComponent", reinterpret_cast<void*>(&MutatorListGetPropertyOverrideDataHK),
        MutatorListInterfaceOffset, bAbilitySetOptions ? reinterpret_cast<void*>(&MutatorListGetPropertyOverrideDataForUserOptionsHK) : nullptr);
    UE_LOG(LogFort, Log, TEXT("Finder: FPropertyOverrideData's writers are inlined into nothing, restored around them (island writer +0x%llX at +0x%llX, ServerUpdateGameplayOptions +0x%llX, remove ")
        TEXT("+0x%llX, BeginPlays +0x%llX and +0x%llX); ApplyPropertyOverridesToTarget +0x%llX, ApplyPropertyOverrideToObject +0x%llX, ImportPropertyData +0x%llX, ")
        TEXT("GetDefaultOptionValue_Internal vtable +0x%X"),
        At(IslandWriter), At(KnownCall), At(UpdateCall), At(OptionsRemoveCall), At(ListApplyCall), At(OptionsApplyCall), At(ApplyToTarget), At(ApplyToObject),
        At(ImportPropertyData), Natives::UPlaylistUserOptionBase_GetDefaultOptionValueOffset);
#endif
}

// In place of the collecting function's call of the one that gives a settings component its values (16.00 0x43CAC4C: the scope's
// ones put in, AbilitySetOptionData emptied, InventoryItems). Both stripped calls stood around it, on the collecting function's
// local that the devices filled (IFortPropertyOverrideProvider slot 2).
bool FPropertyOverrideData::ApplyScopeSettingsCall(uint8_t* SettingsComponent, FPropertyOverrideData* ScopeData, void* Unused, const void* InventoryItems)
{
    CONTEXT Registers;
    const bool bRead = Hooks::CallerRegisters(_ReturnAddress(), Registers);
    const bool bResult = ApplyScopeSettingsOG(SettingsComponent, ScopeData, Unused, InventoryItems);
    static UClass* const SettingsClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortPlayerSettingsComponentBase");
    static UProperty* const OptionData = SettingsClass ? SettingsClass->FindPropertyByName(FName(L"AbilitySetOptionData", FNAME_Find)) : nullptr;
    if (!bRead || !OptionData)
    {
        UE_LOG(LogFortCreative, Error, TEXT("PLAYER OPTIONS: the class or team's ability set options can't be read"));
        return bResult;
    }
    FPropertyOverrideData* const Collected = reinterpret_cast<FPropertyOverrideData*>(Registers.Rbp + CollectedOptionDataFrameOffset);
    SetPropertyOverridesForAbilitySetCall(Collected, *reinterpret_cast<const UPlaylistUserOptions**>(Registers.Rbp + AbilitySetOptionsFrameOffset), false);
    SetAbilitySetOptionDataCall(reinterpret_cast<FPropertyOverrideData*>(SettingsComponent + OptionData->GetOffset_ForInternal()), *Collected, true);
    return bResult;
}

// 16.00's HookAbilitySetOptionCalls (CL-15685441): 0x43CA7F4 collects, 0x43CAC0E calls 0x43CAC4C, the one that names
// InventoryItems.
bool FPropertyOverrideData::HookInlinedAbilitySetOptionCalls()
{
#if WITH_SERVER_CODE
    UClass* const SettingsClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortPlayerSettingsComponentBase");
    if (!SettingsClass || !SettingsClass->FindPropertyByName(FName(L"AbilitySetOptionData", FNAME_Find)))
    {
        return false;
    }
    for (const uintptr_t Ref : Finder::StringRefs(L"InventoryItems"))
    {
        const uintptr_t SetFunction = Finder::FunctionStart(Ref);
        for (const uintptr_t Call : SetFunction ? Finder::CallsTo(SetFunction, false) : std::vector<uintptr_t>())
        {
            // The device asked for the options: mov rdx, [rbp+<AbilitySetOptions>]; lea r8, [rbp+<collected>]; call [rax+10h].
            const uintptr_t Collector = Finder::FunctionStart(Call);
            for (uintptr_t Address = Collector; Collector && Address + 11 <= Call; ++Address)
            {
                const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Address);
                if (Code[0] != 0x48 || Code[1] != 0x8B || Code[2] != 0x55 || Code[4] != 0x4C || Code[5] != 0x8D || Code[6] != 0x45 || Code[8] != 0xFF || Code[9] != 0x50 || Code[10] != 0x10)
                {
                    continue;
                }
                AbilitySetOptionsFrameOffset = static_cast<int8_t>(Code[3]);
                CollectedOptionDataFrameOffset = static_cast<int8_t>(Code[7]);
                ApplyScopeSettingsOG = reinterpret_cast<decltype(ApplyScopeSettingsOG)>(SetFunction);
                Hooks::RedirectCall(L"class and team settings -> AbilitySetOptionData.SetPropertyOverrides", reinterpret_cast<uint8_t*>(Call), reinterpret_cast<void*>(&ApplyScopeSettingsCall));
                UE_LOG(LogFort, Log, TEXT("Finder: the class and team settings' ability set options are inlined into nothing, restored at +0x%llX (options at rbp%+d, collected at rbp%+d)"),
                    Call - Finder::ImageBase(), AbilitySetOptionsFrameOffset, CollectedOptionDataFrameOffset);
                return true;
            }
        }
    }
    UE_LOG(LogFort, Error, TEXT("Finder: the class and team settings' ability set options: the function that collects them wasn't found, so the Movement Multiplier does nothing"));
#endif
    return false;
}

// 9.30 (CL-7095426) turns FPropertyOverrideData into a plain array whose values replicate through the world's shared list
// (SharedPropertyIds, FPropertyOverrideDataRepl) and strips every server writer of it: the calls go into the shared
// return-false function (0x3655E0) or the shared empty one (0x363610). Its options and island settings then never set,
// save or replicate. Restored at the game's own calls of them:
// - UFortMutatorListComponent::SetPropertyOverrides(TMap) (the island settings, 0x1166850): RevertToDefaults 0x1166B5A,
//   SetPropertyOverrides(TMap, true) 0x1166B6D;
// - its SetPropertyOverrides(FPropertyOverrideData) (a volume link's settings, 0x1166770): 0x116678C, 0x116679E;
// - the mutator list's and the device options' BeginPlay: SetPropertyOverrides(UserOptions, false) 0x114BBBD, 0x141D24D;
// - UFortActorOptionsComponent::RemovePropertyOverrides (0x143FE30): RemovePropertyOverride 0x144017E.
// The device options' SetPropertyOverrideValues (Core's restoration, UFortActorOptionsComponent::HookCallSites) calls
// SetPropertyOverrides(TMap) itself. 9.21 and older have their own intact writers and are left as they are.
void FPropertyOverrideData::HookCallSites(int32_t GetOptionValueFromNameOffset)
{
#if WITH_SERVER_CODE
    UScriptStruct* Struct = StaticStruct();
    UScriptStruct* Mk2 = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.PropertyOverrideMk2");
    UScriptStruct* Repl = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.PropertyOverrideRepl");
    if (!Struct || !Member_SharedPropertyIds.IsAvailable() || !Member_PendingPropertyIds.IsAvailable())
    {
        return;
    }
    UClass* OptionsClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortActorOptionsComponent");
    UClass* MutatorListClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortMutatorListComponent");
    if (Struct->GetStructureSize() != 0x50 || !Mk2 || Mk2->GetStructureSize() != sizeof(FPropertyOverrideMk2) || !Repl
        || Repl->GetStructureSize() != sizeof(FPropertyOverrideRepl) || !FPropertyOverrideDataRepl::HasPropertyOverridesRepl()
        || !AFortPropertyOverrideReplShared::StaticClass() || !OptionsClass || !MutatorListClass || !Member_PropertyOverrides.IsAvailable()
        || !Member_OverrideMode.IsAvailable() || !Member_MutableObject.IsAvailable() || Member_PendingPropertyIds.GetOffsetChecked() + 0x10 + 0x8 != Member_OverrideMode.GetOffsetChecked())
    {
        UE_LOG(LogFort, Error, TEXT("Finder: FPropertyOverrideData has 9.30's shared values but not its layout (0x50, FPropertyOverrideMk2 0x48, FPropertyOverrideRepl 0x88), so device and island settings aren't restored"));
        return;
    }
    if (Finder::HasColdPieces())
    {
        HookInlinedCallSites(OptionsClass, MutatorListClass, GetOptionValueFromNameOffset);
        return;
    }
    const int32_t OverrideModeOffset = static_cast<int32_t>(Member_OverrideMode.GetOffsetChecked());
    const int32_t PlayerOptionDataOffset = UFortActorOptionsComponent::PlayerOptionDataOffset();
    const int32_t PropertyOverrideArrayOffset = UFortMutatorListComponent::PropertyOverrideArrayOffset();

    const uintptr_t IslandWriter = ExecImplementation(L"/Script/FortniteGame.FortMutatorListComponent:SetPropertyOverrides");
    const FOverrideWriterSites IslandPair = FindOverrideWriterSites(IslandWriter, PropertyOverrideArrayOffset);
    // The mutator list's other writer: the caller of its ApplyToMutators (the call after the island writer's two) that
    // has the same two calls.
    FOverrideWriterSites Link;
    for (const uintptr_t Call : IslandPair.Next ? Finder::CallsTo(IslandPair.Next, false) : std::vector<uintptr_t>())
    {
        const uintptr_t Caller = Finder::FunctionStart(Call);
        if (Caller && Caller != IslandWriter && !Link.SetPropertyOverrides)
        {
            Link = FindOverrideWriterSites(Caller, PropertyOverrideArrayOffset);
        }
    }

    // 11.20 (CL-10297577) has no SetPropertyOverrides(FPropertyOverrideData) any more (the volume link's), and two new writers of
    // one option each: AddOrUpdatePropertyOverrides (0x1402E20, SetPropertyOverrides(TMap, true) without the revert) and
    // RemovePropertyOverride (0x1428570).
    const uintptr_t AddOrUpdate = ExecImplementation(L"/Script/FortniteGame.FortMutatorListComponent:AddOrUpdatePropertyOverrides");
    const FAddOrUpdateSites AddSites = FindAddOrUpdateSites(AddOrUpdate, PropertyOverrideArrayOffset);
    const uintptr_t AddSite = AddSites.SetFromMap;
    const uintptr_t ListRemoveSite = FindFalseStubSite(ExecImplementation(L"/Script/FortniteGame.FortMutatorListComponent:RemovePropertyOverride"), PropertyOverrideArrayOffset, 16);
    const bool bHasSingleWriters = AddSite && ListRemoveSite;
    // 12.10: the island writer's set is AddOrUpdatePropertyOverrides' own (restored below with the single writers).
    FOverrideWriterSites Island = FindOverrideWriterSites(IslandWriter, PropertyOverrideArrayOffset);
    const bool bIslandSetsThroughAddOrUpdate = !Island.SetPropertyOverrides && bHasSingleWriters;
    if (bIslandSetsThroughAddOrUpdate)
    {
        Island.RevertToDefaults = FindRevertBeforeJump(IslandWriter, AddOrUpdate, PropertyOverrideArrayOffset);
    }

    uintptr_t RemoveSite = 0;
    const uintptr_t RemoveOverrides = ExecImplementation(L"/Script/FortniteGame.FortActorOptionsComponent:RemovePropertyOverrides");
    for (const auto& [Site, Target] : RemoveOverrides ? Finder::DecodedDirectCalls(RemoveOverrides) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        if (IsFalseStub(Target))
        {
            RemoveSite = RemoveSite ? UINTPTR_MAX : Site;
        }
    }
    RemoveSite = RemoveSite == UINTPTR_MAX ? 0 : RemoveSite;

    const FBeginPlaySites OptionsBeginPlay = FindBeginPlaySites(OptionsClass, PlayerOptionDataOffset, OverrideModeOffset);
    const FBeginPlaySites MutatorListBeginPlay = FindBeginPlaySites(MutatorListClass, PropertyOverrideArrayOffset, OverrideModeOffset);

    // SetBaseTarget tail-jumps to ApplyPropertyOverridesToTarget, whose last call is ApplyPropertyOverrideToObject, whose
    // last is FPropertyOverrideMk2::ImportPropertyData, which calls its Impl last.
    const uintptr_t ApplyToTarget = TailJumpTarget(OptionsBeginPlay.SetBaseTarget, 0x20);
    const uintptr_t ApplyToObject = LastCallTarget(ApplyToTarget);
    const uintptr_t ImportPropertyData = LastCallTarget(LastCallTarget(ApplyToObject));

    if (!Island.RevertToDefaults || (!Island.SetPropertyOverrides && !bIslandSetsThroughAddOrUpdate) || (!Link.SetPropertyOverrides && !bHasSingleWriters) || !RemoveSite || !OptionsBeginPlay.SetPropertyOverrides || !MutatorListBeginPlay.SetPropertyOverrides
        || !ApplyToTarget || !ApplyToObject || !ImportPropertyData || GetOptionValueFromNameOffset < 0)
    {
        UE_LOG(LogFort, Error, TEXT("Finder: FPropertyOverrideData's writers are stripped, but their restoration is missing a part (island %s, volume link %s, remove %s, ")
            TEXT("options BeginPlay %s, mutator list BeginPlay %s, ApplyPropertyOverridesToTarget %s, ApplyPropertyOverrideToObject %s, ImportPropertyData %s, ")
            TEXT("GetOptionValueFromName_Internal %s), so device and island settings don't save"),
            (Island.SetPropertyOverrides != 0) ? TEXT("true") : TEXT("false"), (Link.SetPropertyOverrides != 0) ? TEXT("true") : TEXT("false"), (RemoveSite != 0) ? TEXT("true") : TEXT("false"), (OptionsBeginPlay.SetPropertyOverrides != 0) ? TEXT("true") : TEXT("false"),
            (MutatorListBeginPlay.SetPropertyOverrides != 0) ? TEXT("true") : TEXT("false"), (ApplyToTarget != 0) ? TEXT("true") : TEXT("false"), (ApplyToObject != 0) ? TEXT("true") : TEXT("false"), (ImportPropertyData != 0) ? TEXT("true") : TEXT("false"), (GetOptionValueFromNameOffset >= 0) ? TEXT("true") : TEXT("false"));
        return;
    }
    Natives::FPropertyOverrideData_ApplyPropertyOverridesToTarget = reinterpret_cast<decltype(Natives::FPropertyOverrideData_ApplyPropertyOverridesToTarget)>(ApplyToTarget);
    Natives::FPropertyOverrideData_SetBaseTarget = reinterpret_cast<decltype(Natives::FPropertyOverrideData_SetBaseTarget)>(OptionsBeginPlay.SetBaseTarget);
    Natives::FPropertyOverrideData_ApplyPropertyOverrideToObject = reinterpret_cast<decltype(Natives::FPropertyOverrideData_ApplyPropertyOverrideToObject)>(ApplyToObject);
    Natives::FPropertyOverrideMk2_ImportPropertyData = reinterpret_cast<decltype(Natives::FPropertyOverrideMk2_ImportPropertyData)>(ImportPropertyData);
    // GetOptionValueFromName_Internal, GetOptionValueNameFromValue_Internal, GetDefaultOptionValue_Internal (21.40's order).
    Natives::UPlaylistUserOptionBase_GetDefaultOptionValueOffset = GetOptionValueFromNameOffset + 2 * static_cast<int32_t>(sizeof(void*));

    Hooks::RedirectCall(L"UFortMutatorListComponent::SetPropertyOverrides -> FPropertyOverrideData::RevertToDefaults", reinterpret_cast<uint8_t*>(Island.RevertToDefaults),
        reinterpret_cast<void*>(&RevertToDefaultsCall));
    if (Island.SetPropertyOverrides)
    {
        Hooks::RedirectCall(L"UFortMutatorListComponent::SetPropertyOverrides -> FPropertyOverrideData::SetPropertyOverrides", reinterpret_cast<uint8_t*>(Island.SetPropertyOverrides),
            reinterpret_cast<void*>(&SetIslandPropertyOverridesFromMapCall));
    }
    if (Link.SetPropertyOverrides)
    {
        Hooks::RedirectCall(L"UFortMutatorListComponent::SetPropertyOverrides(FPropertyOverrideData) -> FPropertyOverrideData::RevertToDefaults",
            reinterpret_cast<uint8_t*>(Link.RevertToDefaults), reinterpret_cast<void*>(&RevertToDefaultsCall));
        Hooks::RedirectCall(L"UFortMutatorListComponent::SetPropertyOverrides(FPropertyOverrideData) -> FPropertyOverrideData::SetPropertyOverrides",
            reinterpret_cast<uint8_t*>(Link.SetPropertyOverrides), reinterpret_cast<void*>(&SetPropertyOverridesFromDataCall));
    }
    if (bHasSingleWriters)
    {
        Hooks::RedirectCall(L"UFortMutatorListComponent::AddOrUpdatePropertyOverrides -> FPropertyOverrideData::SetPropertyOverrides", reinterpret_cast<uint8_t*>(AddSite),
            reinterpret_cast<void*>(&SetPropertyOverridesFromMapCall));
        if (AddSites.SetFromUserOptions)
        {
            Hooks::RedirectCall(L"UFortMutatorListComponent::AddOrUpdatePropertyOverrides -> FPropertyOverrideData::SetPropertyOverrides(UserOptions)",
                reinterpret_cast<uint8_t*>(AddSites.SetFromUserOptions), reinterpret_cast<void*>(&SetPropertyOverridesFromOptionsCall));
        }
        Hooks::RedirectCall(L"UFortMutatorListComponent::RemovePropertyOverride -> FPropertyOverrideData::RemovePropertyOverride", reinterpret_cast<uint8_t*>(ListRemoveSite),
            reinterpret_cast<void*>(&RemovePropertyOverrideCall));
        UE_LOG(LogFort, Log, TEXT("Finder: UFortMutatorListComponent's writers of one option are stripped, restored (add or update +0x%llX, remove +0x%llX)"), AddSite - Finder::ImageBase(),
            ListRemoveSite - Finder::ImageBase());
    }
    Hooks::RedirectCall(L"UFortMutatorListComponent::BeginPlay -> FPropertyOverrideData::SetPropertyOverrides", reinterpret_cast<uint8_t*>(MutatorListBeginPlay.SetPropertyOverrides),
        reinterpret_cast<void*>(&SetPropertyOverridesFromOptionsCall));
    Hooks::RedirectCall(L"UFortActorOptionsComponent::BeginPlay -> FPropertyOverrideData::SetPropertyOverrides", reinterpret_cast<uint8_t*>(OptionsBeginPlay.SetPropertyOverrides),
        reinterpret_cast<void*>(&SetPropertyOverridesFromOptionsCall));
    Hooks::RedirectCall(L"UFortActorOptionsComponent::RemovePropertyOverrides -> FPropertyOverrideData::RemovePropertyOverride", reinterpret_cast<uint8_t*>(RemoveSite),
        reinterpret_cast<void*>(&RemovePropertyOverrideCall));
    bRestored = true;
    HookReplProviders(OptionsClass, MutatorListClass);
    const bool bAbilitySetOptions = HookAbilitySetOptionCalls();
    HookPropertyOverrideProvider(OptionsClass, PlayerOptionDataOffset, L"UFortActorOptionsComponent", reinterpret_cast<void*>(&ActorOptionsGetPropertyOverrideDataHK),
        ActorOptionsInterfaceOffset, bAbilitySetOptions ? reinterpret_cast<void*>(&ActorOptionsGetPropertyOverrideDataForUserOptionsHK) : nullptr);
    HookPropertyOverrideProvider(MutatorListClass, PropertyOverrideArrayOffset, L"UFortMutatorListComponent", reinterpret_cast<void*>(&MutatorListGetPropertyOverrideDataHK),
        MutatorListInterfaceOffset, bAbilitySetOptions ? reinterpret_cast<void*>(&MutatorListGetPropertyOverrideDataForUserOptionsHK) : nullptr);

    const uintptr_t Base = Finder::ImageBase();
    UE_LOG(LogFort, Log, TEXT("Finder: FPropertyOverrideData's writers are stripped, restored at 7 calls (island +0x%llX/+0x%llX, volume link +0x%llX/+0x%llX, BeginPlay +0x%llX and ")
        TEXT("+0x%llX, remove +0x%llX); SetBaseTarget +0x%llX, ApplyPropertyOverridesToTarget +0x%llX, ApplyPropertyOverrideToObject +0x%llX, ImportPropertyData +0x%llX, ")
        TEXT("GetDefaultOptionValue_Internal vtable +0x%X"),
        Island.RevertToDefaults - Base, Island.SetPropertyOverrides ? Island.SetPropertyOverrides - Base : 0, Link.RevertToDefaults ? Link.RevertToDefaults - Base : 0,
        Link.SetPropertyOverrides ? Link.SetPropertyOverrides - Base : 0,
        MutatorListBeginPlay.SetPropertyOverrides - Base, OptionsBeginPlay.SetPropertyOverrides - Base, RemoveSite - Base, OptionsBeginPlay.SetBaseTarget - Base,
        ApplyToTarget - Base, ApplyToObject - Base, ImportPropertyData - Base, Natives::UPlaylistUserOptionBase_GetDefaultOptionValueOffset);
#endif
}

// The island settings 11.20 gave a new name as well as a new scope (FModel, 12.00 CL-11556442: the knob's OptionKey against
// the saved key of an 11.11 island). The new scope is read from the knob; only the names can't be, the old mutators'
// properties having no link to the knobs that replaced them. Same values on both sides: MaximumResources is the count
// (Knob_Device_TeamSettings_MaxResources 0..2000), HarvestRateMutliplier the multiplier (0x..10x), NameplateDisplayMode
// 0 team only, 1 always show, 2 always hide, taken to be the byte enum AFortAthenaMutator_NamePlate::DisplayMode had (both
// are one byte in 21.40; 11.11's enum not checked).
// CreativeMutator_Minigame_BlockBuilding:bBlockBuilding has no row: 11.20's MinigameAllowBuilding_UserKnob (AllowBuilding)
// is a four-way enum, not the bool (MigrateBlockBuilding).
struct FRenamedIslandSetting
{
    const wchar_t* OldPropertyScope;
    const wchar_t* OldPropertyName;
    const wchar_t* NewPropertyName;
};

static constexpr FRenamedIslandSetting RenamedIslandSettings[] = {
    { L"CreativeMutator_MaxWorldResource", L"MaxWorldResources", L"MaximumResources" },
    { L"CreativeMutator_HarvestRate", L"ResourcesEarnedMultiplier", L"HarvestRateMutliplier" },
    { L"CreativeMutator_NamePlates", L"DisplayMode", L"NameplateDisplayMode" },
};

// Core's stand-in for the rows Epic's redirects asset held (21.40: PropertyOverrideRedirects, bucketed by
// ProcessPropertyOverrideRedirects): every knob's property under any older scope, then the renamed ones. A name two knobs
// share gets no row (Epic's ProcessPropertyOverrideRedirects refuses a doubled one too).
static TArray<FPropertyOverrideRedirect> MakeKnobRedirects(const FString& ClassName, const UPlaylistUserOptions* UserOptions, TSet<FString>& OutKnobKeys)
{
    TMap<FString, FPropertyOverrideRedirect> ByName;
    TSet<FString> Doubled;
    for (const UPlaylistUserOptionBase* const Option : UserOptions->Options)
    {
        FString NewPropertyScope;
        FString NewPropertyName;
        const FString KnobKey = Option ? Option->GetOptionKey(true) : FString();
        OutKnobKeys.Add(KnobKey);
        if (!KnobKey.Split(L":", &NewPropertyScope, &NewPropertyName) || NewPropertyName.IsEmpty())
        {
            continue;
        }
        if (ByName.Contains(NewPropertyName))
        {
            Doubled.Add(NewPropertyName);
            continue;
        }
        ByName.Add(NewPropertyName, FPropertyOverrideRedirect{ ClassName, FString(), NewPropertyName, NewPropertyScope, NewPropertyName });
    }
    for (const FString& Name : Doubled)
    {
        ByName.Remove(Name);
    }
    TArray<FPropertyOverrideRedirect> Redirects;
    for (const FRenamedIslandSetting& Renamed : RenamedIslandSettings)
    {
        if (const FPropertyOverrideRedirect* const Knob = ByName.Find(FString(Renamed.NewPropertyName)))
        {
            Redirects.Add(FPropertyOverrideRedirect{ ClassName, FString(Renamed.OldPropertyScope), FString(Renamed.OldPropertyName), Knob->NewPropertyScope, Knob->NewPropertyName });
        }
    }
    for (const TPair<FString, FPropertyOverrideRedirect>& Knob : ByName)
    {
        Redirects.Add(Knob.Value);
    }
    return Redirects;
}

// What the mutator's own MigrateBlockBuildingUserKnob does (15.00's CreativeMutator_Minigame_BlockBuilding, bytecode): a set
// bBlockBuilding over the default AllowBuilding (All) becomes TrapsOnly. The mutator never gets to it on a server, whose list
// drops the old key before it reaches the mutator (15.00 0x20DB1A0). Creative's hub (Hub_S11_01_Meshing) is saved with it.
static bool MigrateBlockBuilding(const TArray<FPropertyOverrideRedirect>& Redirects, const TSet<FString>& KnobKeys, TMap<FString, FString>& InOutPropertyOverrides, FString& OutNewKey)
{
    const FString OldKey = L"CreativeMutator_Minigame_BlockBuilding:bBlockBuilding";
    const FString* const Blocked = KnobKeys.Contains(OldKey) ? nullptr : InOutPropertyOverrides.Find(OldKey);
    if (!Blocked || Blocked->ToLower() != FString(L"true"))
    {
        return false;
    }
    for (const FPropertyOverrideRedirect& Redirect : Redirects)
    {
        if (Redirect.NewPropertyName != FString(L"AllowBuilding"))
        {
            continue;
        }
        OutNewKey = FString::Printf(L"%s:%s", *Redirect.NewPropertyScope, *Redirect.NewPropertyName);
        const FString* const Current = InOutPropertyOverrides.Find(OutNewKey);
        if (Current && *Current != FString(L"All"))
        {
            return false;
        }
        InOutPropertyOverrides.Remove(OldKey);
        InOutPropertyOverrides.Remove(OutNewKey);
        InOutPropertyOverrides.Add(OutNewKey, FString(L"TrapsOnly"));
        return true;
    }
    return false;
}

const UFortPropertyOverrideRedirects* UFortPropertyOverrideRedirects::Get()
{
    UClass* const Class = StaticClass();
    return Class ? static_cast<const UFortPropertyOverrideRedirects*>(Class->GetDefaultObject()) : nullptr;
}

void UFortPropertyOverrideRedirects::ApplyPropertyOverrideRedirect(const FString& ClassName, const UPlaylistUserOptions* UserOptions,
    TMap<FString, FString>& InOutPropertyOverrides, int32_t& OutNumRedirected, FString& OutRedirected) const
{
    OutNumRedirected = 0;
    if (!UserOptions)
    {
        return;
    }
    TSet<FString> KnobKeys;
    const TArray<FPropertyOverrideRedirect> Redirects = MakeKnobRedirects(ClassName, UserOptions, KnobKeys);
    FString AllowBuildingKey;
    if (MigrateBlockBuilding(Redirects, KnobKeys, InOutPropertyOverrides, AllowBuildingKey))
    {
        OutRedirected = FString::Printf(L"bBlockBuilding=True -> %s=TrapsOnly", *AllowBuildingKey);
        ++OutNumRedirected;
    }
    TArray<FString> OldKeys;
    for (const TPair<FString, FString>& PropertyOverride : InOutPropertyOverrides)
    {
        if (!KnobKeys.Contains(PropertyOverride.Key))
        {
            OldKeys.Add(PropertyOverride.Key);
        }
    }
    for (const FString& OldKey : OldKeys)
    {
        FString OldPropertyScope;
        FString OldPropertyName = OldKey;
        OldKey.Split(L":", &OldPropertyScope, &OldPropertyName);
        const FPropertyOverrideRedirect* Found = nullptr;
        for (const FPropertyOverrideRedirect& Redirect : Redirects)
        {
            // A row with no old scope takes the name from any scope the knobs don't use.
            if (Redirect.OldPropertyName == OldPropertyName && (Redirect.OldPropertyScope.IsEmpty() || Redirect.OldPropertyScope == OldPropertyScope))
            {
                Found = &Redirect;
                break;
            }
        }
        if (!Found)
        {
            continue;
        }
        const FString NewKey = FString::Printf(L"%s:%s", *Found->NewPropertyScope, *Found->NewPropertyName);
        // The island's own value under the new key (saved on 11.20+ after the old one) wins.
        if (InOutPropertyOverrides.Contains(NewKey))
        {
            continue;
        }
        const FString Value = *InOutPropertyOverrides.Find(OldKey);
        InOutPropertyOverrides.Remove(OldKey);
        InOutPropertyOverrides.Add(NewKey, Value);
        OutRedirected += FString::Printf(L"%s%s -> %s", OutNumRedirected == 0 ? L"" : L", ", *OldKey, *NewKey);
        ++OutNumRedirected;
    }
}
