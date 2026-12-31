#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Engine/NetSerialization.h"
#include "GameFramework/Info.h"
#include "Reflection.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtr.h"

#include <cstring>
#include <new>

class UFortMutatorListComponent;
class UObject;
class UPlaylistUserOptionBase;
class UPlaylistUserOptions;
class UProperty;
struct FPropertyOverrideDataRepl;

// 9.30+ (CL-7095426): a property override's id in the world's shared list of replicated values. The scoped name's
// FCrc::StrCrc32 in the high half and the value's in the low half (the two-string helper 0x1561830, which
// FPropertyOverrideRepl's constructor 0x1DCB800 and PostReplicatedAdd 0x157F6B0 use), so every override of one name has
// the same high half.
struct FPropertyOverrideId
{
    FPropertyOverrideId() = default;
    FPropertyOverrideId(const FString& PropertyScopedName, const FString& PropertyData);

    bool operator==(const FPropertyOverrideId& Other) const { return PropertyHashes == Other.PropertyHashes; }
    uint32_t GetScopedNameHash() const { return static_cast<uint32_t>(PropertyHashes >> 32); }

    uint64_t PropertyHashes = 0;
};

static_assert(sizeof(FPropertyOverrideId) == 0x8);

// 9.30's FPropertyOverrideData::PropertyOverrides element (0x48; 9.21 and older have a 0x58 fast array item instead).
struct FPropertyOverrideMk2
{
    FString PropertyScope;
    FString PropertyName;
    FString PropertyData;
    FString DefaultPropertyData;
    TWeakObjectPtr<const UPlaylistUserOptionBase> PropertyKnob;

    // PropertyName for an empty scope, else "<PropertyScope>:<PropertyName>" (9.30 0x1574580).
    FString GetScopedName() const;
};

static_assert(sizeof(FPropertyOverrideMk2) == 0x48);

// One value in the world's shared list (FPropertyOverrideDataRepl::PropertyOverridesRepl), which each object's
// FPropertyOverrideData names by id in SharedPropertyIds. ReferenceObjs, which isn't replicated, holds the objects whose
// overrides use it.
struct FPropertyOverrideRepl
{
    FPropertyOverrideRepl(const FPropertyOverrideId& InPropertyId, const FString& InPropertyScopedName, const FString& InPropertyData)
        : PropertyId(InPropertyId), PropertyScopedName(InPropertyScopedName), PropertyData(InPropertyData)
    {
    }

    // UE's containers relocate elements bitwise; the source is left empty.
    FPropertyOverrideRepl(FPropertyOverrideRepl&& Other) noexcept
    {
        FMemory::Memcpy(static_cast<void*>(this), &Other, sizeof(FPropertyOverrideRepl));
        new (&Other.PropertyScopedName) FString();
        new (&Other.PropertyData) FString();
        new (&Other.ReferenceObjs) TSet<FObjectKey>();
    }

    FPropertyOverrideRepl(const FPropertyOverrideRepl&) = delete;
    FPropertyOverrideRepl& operator=(const FPropertyOverrideRepl&) = delete;

    // FFastArraySerializerItem.
    int32_t ReplicationID = -1;
    int32_t ReplicationKey = -1;
    int32_t MostRecentArrayReplicationKey = -1;
    FPropertyOverrideId PropertyId;
    FString PropertyScopedName;
    FString PropertyData;
    TSet<FObjectKey> ReferenceObjs;
};

static_assert(sizeof(FPropertyOverrideRepl) == 0x88);
static_assert(offsetof(FPropertyOverrideRepl, PropertyId) == 0x10);
static_assert(offsetof(FPropertyOverrideRepl, ReferenceObjs) == 0x38);

// 9.30's shared list of override values, AFortPropertyOverrideReplShared::ReplOverrides (the game state's
// ReplOverrideData, which AFortGameStateAthena::InitializeCreativeManagers 0x115C720 spawns).
struct FPropertyOverrideDataRepl : FFastArraySerializer
{
    DefineUnrealStruct(FPropertyOverrideDataRepl, FortniteGame)

private:
    // DefineUProperty's setter would copy the elements, which can't be (their TSet).
    static inline Reflection::FMemberInfo Member_PropertyOverridesRepl{ &StaticReflectionOwner, TEXT("PropertyOverridesRepl"), sizeof(TArray<FPropertyOverrideRepl>),
        Reflection::EMemberKind::Value, nullptr, 0 };

public:
    TArray<FPropertyOverrideRepl>& GetPropertyOverridesRepl() const { return Reflection::AccessMember<TArray<FPropertyOverrideRepl>>(this, Member_PropertyOverridesRepl); }
    static bool HasPropertyOverridesRepl() { return Member_PropertyOverridesRepl.IsAvailable(); }

    static FPropertyOverrideDataRepl* GetGlobalPropertyOverrideRepl(const UObject* WorldContextObject);
};

// 9.30's holder of the world's shared override values (AFortGameStateAthena::ReplOverrideData). 9.40 (CL-7315705)
// makes it DORM_DormantAll (its constructor 0x1591E60 sets NetDormancy 2; 9.30's 0x15596C0 leaves it awake), so a change
// to ReplOverrides reaches the clients only through a dormancy flush.
class AFortPropertyOverrideReplShared : public AInfo
{
    DefineUnrealClass(AFortPropertyOverrideReplShared, FortniteGame)

public:
    DefineUStructProperty(FPropertyOverrideDataRepl, ReplOverrides)

    static AFortPropertyOverrideReplShared* Get(const UObject* WorldContextObject);
};

// The settings an object's options (a device's UFortActorOptionsComponent::PlayerOptionData, an island's
// UFortMutatorListComponent::PropertyOverrideArray) put into its properties, by property name (8.00+). 9.30 makes it a
// plain array whose values replicate through the world's FPropertyOverrideDataRepl: only SharedPropertyIds replicates,
// and each client resolves the ids (PostReplicate 0x157F450, ResolveRepOverrides 0x1582170).
struct FPropertyOverrideData
{
    DefineUnrealStruct(FPropertyOverrideData, FortniteGame)

public:
    DefineUProperty(TArray<FPropertyOverrideMk2>, PropertyOverrides)
    DefineUProperty(TArray<FPropertyOverrideId>, SharedPropertyIds)
    DefineUProperty(TArray<FPropertyOverrideId>, PendingPropertyIds)
    DefineUProperty(uint8_t, OverrideMode)
    DefineUProperty(UObject*, BaseObject)
    DefineUProperty(UObject*, MutableObject)

    // 9.30's server writers (see the .cpp). NewOptions by scoped key ("<scope>:<name>", or the name alone).
    bool SetPropertyOverrides(const TMap<FString, FString>& NewOptions, bool bClobberExisting);
    bool SetPropertyOverrides(const FPropertyOverrideData& Other, bool bClobberExisting);
    bool SetPropertyOverrides(const UPlaylistUserOptions* UserOptions, bool bClobberExisting);
    bool SetPropertyOverridesForScope(const FString& PropertyScope, const FPropertyOverrideData& Other, bool bClobberExisting);
    bool SetPropertyOverridesForUserKnobs(const UPlaylistUserOptions* UserKnobs, const FPropertyOverrideData& PropertyData, bool bClobberExisting);
    void RevertToDefaults();
    bool RemovePropertyOverride(const FString& PropertyName, const FString& PropertyScope);
    // The values put into the target (the game's 9.30 0x155DDB0: GetMutableTarget inline, then each unscoped override).
    bool ApplyPropertyOverridesToTarget();
    // The game's (see Natives::FPropertyOverrideData_SetBaseTarget): the object the values go into, then all of them put in.
    bool SetBaseTarget(UObject* Target, uint8_t InOverrideMode);
    static bool HasSetBaseTarget();

    // Whether 9.30's restoration is in (the device options' SetPropertyOverrideValues then calls it).
    static bool IsRestored() { return bRestored; }
    // Core's check for the server log (#822, #830): the ids in SharedPropertyIds that the provider's current list
    // doesn't hold, and that list's holder (nullptr for a pending island list). A client applies an object's values only
    // once it resolves every one of its ids (10.40 0x1660890), so one unlisted id leaves the whole object unapplied there.
    int32_t CountUnlistedSharedIds(const AFortPropertyOverrideReplShared*& OutHolder) const;
    static bool SetPropertyOverridesCall(void* This, const void* NewOptions, bool bClobberExisting);
    static void HookCallSites(int32_t GetOptionValueFromNameOffset);

protected:
    FPropertyOverrideMk2* FindPropertyOverride(const FString& PropertyName, const FString& PropertyScope);
    FPropertyOverrideMk2* CreateOrFindPropertyOverride(const FString& PropertyName, const FString& PropertyScope);
    UObject* GetMutableTarget(bool bCreateIfNeeded);
    void ApplyPropertyOverrideToObject(FPropertyOverrideMk2& PropertyOverride, UObject* Target);
    // Core's: the step SetPropertyOverridesForScope and SetPropertyOverridesForUserKnobs share, for one override of the other data.
    void CopyPropertyOverride(const FPropertyOverrideMk2& OtherOverride, UObject* Target, bool bClobberExisting);
    bool ResetPropertyToObject(const FPropertyOverrideMk2& PropertyOverride, UObject* Target) const;
    FPropertyOverrideDataRepl* GetPropertyOverrideRepl() const;
    void AddOrUpdateReplicatedOverride(const FPropertyOverrideMk2& PropertyOverride);
    void RemoveReplicatedOverride(const FString& PropertyScopedName);
    // After Repl changed: wakes its dormant holder (the game state's, or 10.40's island one) so the change replicates.
    void FlushPropertyOverrideRepl(const FPropertyOverrideDataRepl* Repl) const;

private:
    // The object this data belongs to (the component, set by its InitializeComponent: SetReplProvider 0x1585040), the
    // native TWeakObjectPtr after PendingPropertyIds.
    FWeakObjectPtr& GetReplProviderObj() const;

    static bool SetPropertyOverridesFromMapCall(FPropertyOverrideData* This, const TMap<FString, FString>& NewOptions, bool bClobberExisting);
    static bool SetIslandPropertyOverridesFromMapCall(FPropertyOverrideData* This, const TMap<FString, FString>& NewOptions, bool bClobberExisting);
    static bool SetPropertyOverridesFromDataCall(FPropertyOverrideData* This, const FPropertyOverrideData& Other, bool bClobberExisting);
    static bool SetPropertyOverridesFromOptionsCall(FPropertyOverrideData* This, const UPlaylistUserOptions* UserOptions, bool bClobberExisting);
    static void RevertToDefaultsCall(FPropertyOverrideData* This);
    static bool RemovePropertyOverrideCall(FPropertyOverrideData* This, const FString& PropertyName, const FString& PropertyScope);
    static void HookReplProviders(UClass* OptionsClass, UClass* MutatorListClass);
    // UserOptionsReplacement: for slot 2, the UserOptions overload, where it has the same stripped body; nullptr leaves it.
    static void HookPropertyOverrideProvider(UClass* ProviderClass, int32_t MemberOffset, const wchar_t* ProviderName, void* Replacement, int32_t& OutInterfaceOffset, void* UserOptionsReplacement);
    // The class and team settings' ability set options (UFortPlayerSettingsComponentBase::AbilitySetOptionData). False where
    // the build has no stripped calls for them.
    static bool HookAbilitySetOptionCalls();
    // 16.00 on (Finder::HasColdPieces), where the build inlines the writers' empty bodies and has none of the calls left: the
    // same restoration from the calls around them. See the .cpp.
    static void HookInlinedCallSites(UClass* OptionsClass, UClass* MutatorListClass, int32_t GetOptionValueFromNameOffset);
    static bool HookInlinedAbilitySetOptionCalls();
    // Both BeginPlays' inlined SetBaseTarget: its call of ApplyPropertyOverridesToTarget.
    static bool ActorOptionsBeginPlayApplyCall(FPropertyOverrideData* This);
    static bool MutatorListBeginPlayApplyCall(FPropertyOverrideData* This);
    bool SetDefaultsAndApplyToTarget(const UPlaylistUserOptions* UserOptions);
    static void* GetKnownPropertyOverridesCall(UFortMutatorListComponent* This, TMap<FString, FString>* OutProperties, const TMap<FString, FString>& Properties);
    static inline void* (*GetKnownPropertyOverridesOG)(UFortMutatorListComponent* This, TMap<FString, FString>* OutProperties, const TMap<FString, FString>& Properties) = nullptr;
    static void SetIslandPropertyOverridesCall(UFortMutatorListComponent* This, const TMap<FString, FString>& Properties);
    static inline void (*AddOrUpdatePropertyOverridesOG)(UFortMutatorListComponent* This, const TMap<FString, FString>& Properties) = nullptr;
    static bool ApplyScopeSettingsCall(uint8_t* SettingsComponent, FPropertyOverrideData* ScopeData, void* Unused, const void* InventoryItems);
    static inline bool (*ApplyScopeSettingsOG)(uint8_t* SettingsComponent, FPropertyOverrideData* ScopeData, void* Unused, const void* InventoryItems) = nullptr;
    // From the collecting function's rbp: what it collected for AbilitySetOptionData, and its AbilitySetOptions parameter.
    static inline int32_t CollectedOptionDataFrameOffset = 0;
    static inline int32_t AbilitySetOptionsFrameOffset = 0;
    static bool SetPropertyOverridesForAbilitySetCall(FPropertyOverrideData* This, const UPlaylistUserOptions* UserOptions, bool bClobberExisting);
    static bool SetAbilitySetOptionDataCall(FPropertyOverrideData* This, const FPropertyOverrideData& Other, bool bClobberExisting);
    // UFortActorOptionsComponent's and UFortMutatorListComponent's IFortPropertyOverrideProvider::GetPropertyOverrideData(
    // const FString& PropertyScope, FPropertyOverrideData* Out) (21.40 slot 3), called on the interface: each one's data is
    // at its InterfaceOffset from it.
    static bool ActorOptionsGetPropertyOverrideDataHK(uint8_t* Provider, const FString& PropertyScope, FPropertyOverrideData* OutPropertyData);
    static bool MutatorListGetPropertyOverrideDataHK(uint8_t* Provider, const FString& PropertyScope, FPropertyOverrideData* OutPropertyData);
    // The UserOptions overload (21.40 slot 2).
    static bool ActorOptionsGetPropertyOverrideDataForUserOptionsHK(uint8_t* Provider, const UPlaylistUserOptions* UserOptions, FPropertyOverrideData* OutPropertyData);
    static bool MutatorListGetPropertyOverrideDataForUserOptionsHK(uint8_t* Provider, const UPlaylistUserOptions* UserOptions, FPropertyOverrideData* OutPropertyData);
    static inline int32_t ActorOptionsInterfaceOffset = 0;
    static inline int32_t MutatorListInterfaceOffset = 0;

    static inline bool bRestored = false;
    // 10.40+: IFortPropertyOverrideReplProvider and its GetPropertyOverrideRepl's slot, which ReplProviderObj's list
    // comes from (its island's); -1 where the game state's list is everyone's.
    static inline UClass* ReplProviderInterface = nullptr;
    static inline int32_t GetPropertyOverrideReplIndex = -1;
};

// 21.40's UFortPropertyOverrideRedirects row (0x50): a property override saved under an older scope and name, and the
// ones it is read as now.
struct FPropertyOverrideRedirect
{
    FString ClassName;
    FString OldPropertyScope;
    FString OldPropertyName;
    FString NewPropertyScope;
    FString NewPropertyName;
};

// Epic's redirects for property overrides saved under older names (the class is in 11.21, 11.31 and 12.00's names). 11.20
// moved the island settings from the CreativeMutator_<X> mutators onto the player settings components
// (FortPlayerSettingsComponentBase:StartingShield for CreativeMutator_HealthAndShield:StartingShield), and the island
// list's SetPropertyOverrides drops every key that isn't one of its knobs'. Nothing in 12.00 or 12.10 reads a redirects
// object and no asset of one is in the paks (Epic's servers had it), so Core makes the rows from the island's own knobs.
class UFortPropertyOverrideRedirects : public UObject
{
    DefineUnrealClass(UFortPropertyOverrideRedirects, FortniteGame)

public:
    // Best guess of Epic's (21.40 vslot 86: ApplyPropertyOverrideRedirect(const FString&, const FString&,
    // FPropertyOverrideData&, FPropertyOverrideData&, int32&)), on the saved settings by scoped key instead of an
    // FPropertyOverrideData: each key UserOptions has no knob for is read under the knob its row names, unless the island
    // already has that one. OutRedirected names the moved keys ("old -> new"). Called on the class default object.
    void ApplyPropertyOverrideRedirect(const FString& ClassName, const UPlaylistUserOptions* UserOptions, TMap<FString, FString>& InOutPropertyOverrides,
        int32_t& OutNumRedirected, FString& OutRedirected) const;

    // The class default object, or nullptr on a build without the class (before 11.20).
    static const UFortPropertyOverrideRedirects* Get();
};
