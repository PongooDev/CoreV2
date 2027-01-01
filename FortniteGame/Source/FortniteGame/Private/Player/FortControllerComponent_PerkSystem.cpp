#include "pch.h"
#include "Player/FortControllerComponent_PerkSystem.h"
#include "Abilities/FortAbilitySet.h"
#include "AbilitySystemComponent.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/Mutators/FortAthenaMutator.h"
#include "Athena/Mutators/FortAthenaMutator_PerkSystemMutator.h"
#include "Containers/Map.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "Hooks.h"
#include "Math/UnrealMathUtility.h"
#include "McpProfile.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Player/FortPlayerState.h"
#include "Quests/FortQuestManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/ObjectKey.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Engine/World.h"
#include "Logging/LogMacros.h"

#include <intrin.h>

DEFINE_LOG_CATEGORY_STATIC(LogFortPerkSystem, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPerkSystem)

// 21.40's AbilitySetHandles: 12.21's component (0x2B8) has no room for it, so the handles of the sets each component equipped
// are kept here (FFortAbilitySetHandle is opaque to Core: its bytes, sized by its UScriptStruct).
static TMap<FObjectKey, TArray<TArray<uint8_t>>> AbilitySetHandles;

// The perk screen's three entry widgets (InfiltrationPerkSelectUI_Ver3's PerkWidget_0-2), two tech each.
static constexpr int32_t BundlesPerRoll = 3;
static constexpr int32_t TechPerBundle = 2;

// Whether a tech's ItemTag is under Kind (Tech.Spy.Item.TacSMG under Tech.Spy.Item).
static bool IsTechOfKind(const FGameplayTag& TechTag, const FGameplayTag& Kind)
{
    if (!TechTag.IsValid() || !Kind.IsValid())
    {
        return false;
    }
    const FString Tag = TechTag.TagName.ToString();
    const FString Parent = Kind.TagName.ToString();
    return Tag.Len() > Parent.Len() && Tag.StartsWith(*Parent) && Tag[Parent.Len()] == TEXT('.');
}

static UFortSpyTechItemDefinition* TakeRandom(TArray<UFortSpyTechItemDefinition*>& Pool)
{
    const int32_t Index = FMath::RandHelper(Pool.Num());
    UFortSpyTechItemDefinition* const Item = Pool[Index];
    Pool.RemoveAt(Index);
    return Item;
}

bool UFortControllerComponent_PerkSystem::HasPerkMembers()
{
    return StaticClass() && FPerkMutatorData::StaticStruct() && UFortSpyTechItemDefinition::StaticClass() && FPerkItemSet::StaticStruct() && Member_PerkSelection.IsAvailable()
        && Member_AllSelectedPerks.IsAvailable() && Member_DefaultPerks.IsAvailable() && Member_SpyTechArray.IsAvailable() && Member_RerollCount.IsAvailable()
        && Member_ServerTimeToRelease.IsAvailable() && Member_MutatorData.IsAvailable();
}

AFortPlayerControllerAthena* UFortControllerComponent_PerkSystem::GetOwningController() const
{
    return Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(GetOwner()));
}

static UAbilitySystemComponent* GetPlayerAbilitySystem(const UFortControllerComponent_PerkSystem* PerkSystem)
{
    AFortPlayerControllerAthena* const Controller = PerkSystem->GetOwningController();
    AFortPlayerState* const PlayerState = Controller ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    return PlayerState ? static_cast<UAbilitySystemComponent*>(PlayerState->AbilitySystemComponent) : nullptr;
}

static UClass* AbilitySystemInterfaceClass()
{
    static UClass* Class = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilitySystemInterface");
    return Class;
}

// The soft references are read in place: an optional member's getter returns a copy in Core's 4.16 layout, which drops
// 4.19+'s FSoftObjectPath (its FName) and so loads nothing unless the asset was already resolved (#1138).
UFortAbilitySet* UFortSpyTechItemDefinition::LoadAbilitySet() const
{
    UFortAbilitySet* const Loaded = AbilitySet;
    if (Loaded || !Member_AbilitySetSoftRef.IsAvailable())
    {
        return Loaded;
    }
    return Reflection::AccessMember<TAssetPtr<UFortAbilitySet>>(this, Member_AbilitySetSoftRef).LoadSynchronous();
}

UClass* UFortSpyTechItemDefinition::LoadPerkGameplayEffect() const
{
    UClass* const Loaded = PerkGameplayEffect;
    if (Loaded || !Member_PerkGameplayEffectSoftRef.IsAvailable())
    {
        return Loaded;
    }
    return Reflection::AccessMember<TAssetSubclassOf<UObject>>(this, Member_PerkGameplayEffectSoftRef).LoadSynchronous();
}

// UFortKismetLibrary::EquipFortAbilitySet on the player state, keeping the handle's bytes.
static bool EquipAbilitySet(AFortPlayerState* PlayerState, UFortAbilitySet* AbilitySet, TArray<uint8_t>& OutHandle)
{
    UFunction* const Equip = UFortKismetLibrary::FindStaticFunction_EquipFortAbilitySet();
    UScriptStruct* const HandleStruct = FFortAbilitySetHandle::StaticStruct();
    UClass* const InterfaceClass = AbilitySystemInterfaceClass();
    void* const Interface = InterfaceClass && Natives::UObject_GetInterfaceAddress ? Natives::UObject_GetInterfaceAddress(PlayerState, InterfaceClass) : nullptr;
    if (!Equip || !HandleStruct || !Interface || !AbilitySet)
    {
        return false;
    }
    Reflection::FParams Params(Equip, true);
    Params.Set(L"AbilitySystemInterfaceActor", FScriptInterface(PlayerState, Interface));
    Params.Set(L"AbilitySet", AbilitySet);
    Params.Set(L"OverrideSourceObject", static_cast<UObject*>(nullptr));
    if (!Params.Call(UFortKismetLibrary::StaticClass()->GetDefaultObject()))
    {
        return false;
    }
    OutHandle.Reset();
    OutHandle.AddZeroed(HandleStruct->GetStructureSize());
    HandleStruct->InitializeStruct(OutHandle.GetData());
    if (const void* Returned = Params.GetAddress(L"ReturnValue"))
    {
        HandleStruct->CopyScriptStruct(OutHandle.GetData(), Returned);
    }
    return true;
}

static void UnequipAbilitySet(TArray<uint8_t>& Handle)
{
    UScriptStruct* const HandleStruct = FFortAbilitySetHandle::StaticStruct();
    if (Handle.Num() == 0 || !HandleStruct)
    {
        return;
    }
    if (UFunction* const Unequip = UFortKismetLibrary::FindStaticFunction_UnequipFortAbilitySet())
    {
        Reflection::FParams Params(Unequip, true);
        if (Params.CopyStruct(L"AbilitySetHandle", Handle.GetData()))
        {
            Params.Call(UFortKismetLibrary::StaticClass()->GetDefaultObject());
        }
    }
    HandleStruct->DestroyStruct(Handle.GetData());
    Handle.Reset();
}

void UFortControllerComponent_PerkSystem::SetMutatorData(const FPerkMutatorData& InMutatorData)
{
    UScriptStruct* const DataStruct = FPerkMutatorData::StaticStruct();
    FPerkMutatorData& Data = MutatorData;
    DataStruct->CopyScriptStruct(&Data, &InMutatorData);
    const FScalableFloat& StartingRerolls = Data.StartingRerollCount;
    RerollCount = FMath::Max(0, static_cast<int32_t>(StartingRerolls.GetValueAtLevel(0.0f)));
    CacheRoundStartInfo();
}

// 12.21's GetAndCacheFactionTag, found by HookCallSites: FGameplayTag returned through the hidden pointer (a member function).
static FGameplayTag* (*GetAndCacheFactionTagNative)(UFortControllerComponent_PerkSystem* This, FGameplayTag* OutTag) = nullptr;

FGameplayTag UFortControllerComponent_PerkSystem::GetAndCacheFactionTag()
{
    FGameplayTag Tag;
    if (GetAndCacheFactionTagNative)
    {
        GetAndCacheFactionTagNative(this, &Tag);
    }
    return Tag;
}

// The controller's athena profile; bOutReady when its whole answer is in (no full query in flight), what
// 12.21's client half waits for before it reads the faction items. AFortPlayerController::AthenaProfile is reflected on
// 12.21-12.41 (12.40/12.41 +0x1AC8) and is what Epic reads (12.41 CacheRoundStartInfo 0x7FF7BF03A740, GetAndCacheFactionTag
// 0x7FF7BF042CB0). AFortPlayerController::ReinitializeAllMcpProfiles (12.41 0x7FF7BF873810, virtual) sets
// MyPlayerInfo and copies its UFortRegisteredPlayerInfo::AthenaProfile (+0x110) there, but returns before the copy when the
// registration lacks its other profiles (+0xD8/+0xE0); the registration's is read then (#1138).
static UMcpProfile* AthenaProfileOf(AFortPlayerControllerAthena* Controller, bool& bOutReady)
{
    UObject* Object = Controller && AFortPlayerController::HasAthenaProfile() ? static_cast<UObject*>(Controller->AthenaProfile) : nullptr;
    UFortRegisteredPlayerInfo* const PlayerInfo = !Object && Controller && UFortRegisteredPlayerInfo::HasAthenaProfile()
        ? static_cast<UFortRegisteredPlayerInfo*>(reinterpret_cast<AFortPlayerController*>(Controller)->MyPlayerInfo) : nullptr;
    if (PlayerInfo)
    {
        Object = PlayerInfo->AthenaProfile;
    }
    UMcpProfile* const Profile = Object && UMcpProfile::StaticClass() && Object->IsA(UMcpProfile::StaticClass()) ? static_cast<UMcpProfile*>(Object) : nullptr;
    // As 12.41's 0x7FF7BF03A740: no full query still in flight (#1145: the round started 0.6 s before the answer came, at
    // ProfileRevision 0, so the faction items weren't there yet).
    bOutReady = Profile && Profile->ProfileRevision >= 0 && Profile->FullProfileQueryQueued <= 0;
    return Profile;
}

static bool IsItemOfProfile(UFortItem* Item, UMcpProfile* Profile, AFortPlayerControllerAthena* Controller)
{
    for (UObject* Outer = Item->GetOuter(); Outer; Outer = Outer->GetOuter())
    {
        if (Outer == Profile)
        {
            return true;
        }
    }
    return reinterpret_cast<UObject*>(Item->GetOwningController()) == reinterpret_cast<UObject*>(Controller);
}

// CacheRoundStartInfo's body. bWaitForProfile: as 12.21 does, wait for the profile (a roll that can't wait takes the guess).
static void CacheRoundStartTech(UFortControllerComponent_PerkSystem* Component, bool bWaitForProfile)
{
    // Epic's flow (12.21's client half of this function and GetAndCacheFactionTag, the server half being stripped): the
    // faction is the favorite of the two PlayerTech items in the player's athena profile (the lobby's faction choice), and
    // its level is the faction level; PlayerPerkLevels[N] is what level N + 1 adds (GetPerksAtLevel 0xFFFF80095F633E00).
    // While the profile isn't in, 12.21 waits a tick and tries again ("not ready to cache round start data - waiting").
    // Without a chosen faction (Fort.LTM.Inf.OnlyUseFavorites, whose reader went with the server code) Core keeps its
    // guess: the faction by team, level 1.
    TArray<UFortSpyTechItemDefinition*>& Tech = Component->SpyTechArray;
    if (Tech.Num() > 0)
    {
        return;
    }
    AFortPlayerControllerAthena* const Controller = Component->GetOwningController();
    bool bProfileReady = false;
    UMcpProfile* const AthenaProfile = AthenaProfileOf(Controller, bProfileReady);
    UMcpProfile* const Profile = bProfileReady ? AthenaProfile : nullptr;
    // As 12.41's client half (0x7FF7BF03A740): no profile yet, or one not in yet, waits a tick ("not ready to cache round
    // start data - waiting"). The mutator gives the component its data (SetMutatorData) before the player's InitializeMcpProfile
    // makes their profiles (12.40 log, #1138: CacheRoundStartInfo 11 ms before it), so a missing profile is waited for on builds
    // whose controller has one. A roll takes the guess (RollPerks), which ends the wait.
    const bool bProfileComing = AthenaProfile || (Controller && AFortPlayerController::HasAthenaProfile());
    if (bProfileComing && !bProfileReady && bWaitForProfile)
    {
        if (UWorld* const World = Controller->GetWorld())
        {
            const TWeakObjectPtr<UFortControllerComponent_PerkSystem> WeakThis(Component);
            World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis]()
            {
                if (UFortControllerComponent_PerkSystem* const Component = WeakThis.Get())
                {
                    Component->CacheRoundStartInfo();
                }
            }));
            return;
        }
    }
    UClass* const PerksClass = UFortPlayerPerksItemDefinition::HasPlayerPerkLevels() ? UFortPlayerPerksItemDefinition::StaticClass() : nullptr;
    UClass* const PerksItemClass = Profile ? UFortPlayerPerksItem::StaticClass() : nullptr;
    TArray<UFortPlayerPerksItemDefinition*> Factions;
    UFortPlayerPerksItem* FavoriteItem = nullptr;
    // Every object there is, once a player: the class first, since IsTemplate walks an object's outers.
    const UClass* OtherClass = nullptr;
    for (TObjectIterator<UObject> It; PerksClass && It; ++It)
    {
        const UClass* const Class = It->GetClass();
        if (Class == OtherClass)
        {
            continue;
        }
        const bool bFaction = It->IsA(PerksClass);
        if (!bFaction && !(PerksItemClass && It->IsA(PerksItemClass)))
        {
            OtherClass = Class;
            continue;
        }
        if (It->IsTemplate())
        {
            continue;
        }
        if (bFaction)
        {
            UFortPlayerPerksItemDefinition* const Faction = static_cast<UFortPlayerPerksItemDefinition*>(*It);
            int32_t Index = 0;
            const FString Name = Faction->GetName();
            while (Index < Factions.Num() && wcscmp(*Factions[Index]->GetName(), *Name) < 0)
            {
                ++Index;
            }
            Factions.Insert(Faction, Index);
        }
        else if (!FavoriteItem)
        {
            UFortPlayerPerksItem* const Item = static_cast<UFortPlayerPerksItem*>(*It);
            if (IsItemOfProfile(Item, Profile, Controller) && Item->IsFavorite())
            {
                FavoriteItem = Item;
            }
        }
    }
    const FGameplayTag FactionTag = FavoriteItem ? Component->GetAndCacheFactionTag() : FGameplayTag();
    UFortItemDefinition* const FavoriteDefinition = FavoriteItem ? FavoriteItem->GetItemDefinitionBP() : nullptr;
    UFortPlayerPerksItemDefinition* Faction = FavoriteDefinition && PerksClass && reinterpret_cast<UObject*>(FavoriteDefinition)->IsA(PerksClass)
        ? reinterpret_cast<UFortPlayerPerksItemDefinition*>(FavoriteDefinition) : nullptr;
    int32_t Level = Faction ? FavoriteItem->GetLevel() : 1;
    const bool bFromProfile = Faction != nullptr;
    if (!Faction)
    {
        AFortPlayerStateAthena* const PlayerState = Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
        Faction = Factions.Num() > 0 ? Factions[(PlayerState ? static_cast<int32_t>(PlayerState->TeamIndex) : 0) % Factions.Num()] : nullptr;
    }
    const TArray<FPlayerPerkLevel>* const Levels = Faction ? &static_cast<TArray<FPlayerPerkLevel>&>(Faction->PlayerPerkLevels) : nullptr;
    if (!Levels || Levels->Num() == 0)
    {
        UE_LOG(LogFortPerkSystem, Warning, TEXT("CacheRoundStartInfo: no faction tech for %s"), Controller ? *Controller->GetName() : TEXT("?"));
        return;
    }
    Level = FMath::Clamp(Level, 1, Levels->Num());
    for (int32_t Index = 0; Index < Level; ++Index)
    {
        for (UFortSpyTechItemDefinition* Item : (*Levels)[Index].PlayerPerks)
        {
            if (Item)
            {
                Tech.AddUnique(Item);
            }
        }
    }
    UE_LOG(LogFortPerkSystem, Log, TEXT("CacheRoundStartInfo: %s has %s's %d tech at faction level %d (%s%s)"), Controller ? *Controller->GetName() : TEXT("?"), *Faction->GetName(),
        Tech.Num(), Level, bFromProfile ? TEXT("their athena profile's chosen faction") : Profile ? TEXT("no faction chosen in their athena profile: by team") : TEXT("no athena profile: by team"),
        bFromProfile ? *FString::Printf(TEXT(", tag %s"), FactionTag.IsValid() ? *FactionTag.TagName.ToString() : TEXT("not found")) : TEXT(""));
}

void UFortControllerComponent_PerkSystem::CacheRoundStartInfo()
{
    CacheRoundStartTech(this, true);
}

void UFortControllerComponent_PerkSystem::RollPerks(bool bReroll)
{
    int32_t& Rerolls = RerollCount;
    if (bReroll)
    {
        if (Rerolls <= 0)
        {
            return;
        }
        --Rerolls;
    }
    CacheRoundStartInfo();
    CacheRoundStartTech(this, false);
    const TArray<UFortSpyTechItemDefinition*>& Selected = AllSelectedPerks;
    const TArray<UFortSpyTechItemDefinition*>& Tech = SpyTechArray;
    const FPerkMutatorData& Data = MutatorData;
    const FGameplayTag FirstRollTag = Data.FirstRollTag;

    // The tech's IsEnabledAsFloat is read only when some of it evaluates above 0 (a row this build's curve table lacks
    // reads 0 for every tech).
    bool bEnabledReadable = false;
    for (UFortSpyTechItemDefinition* Item : Tech)
    {
        const FScalableFloat& Enabled = Item->IsEnabledAsFloat;
        bEnabledReadable |= Enabled.GetValueAtLevel(0.0f) > 0.0f;
    }
    // Epic's roll (its body is stripped on 12.21) offers bundles of one item and one passive: the client's panel shows
    // PerkSelection[i].Items[0] and [1] on entry widget i and leaves an entry with fewer as a placeholder.
    const FGameplayTag ItemTag = Data.ItemPerkTag;
    const FGameplayTag PassiveTag = Data.PassivePerkTag;
    TArray<UFortSpyTechItemDefinition*> Items;
    TArray<UFortSpyTechItemDefinition*> FirstRollItems;
    TArray<UFortSpyTechItemDefinition*> Passives;
    TArray<UFortSpyTechItemDefinition*> Others;
    for (UFortSpyTechItemDefinition* Item : Tech)
    {
        const FScalableFloat& Enabled = Item->IsEnabledAsFloat;
        if (Selected.Contains(Item) || (bEnabledReadable && Enabled.GetValueAtLevel(0.0f) <= 0.0f))
        {
            continue;
        }
        bool bExcluded = false;
        const FGameplayTagContainer& Exclusions = Item->ExclusionTags;
        for (UFortSpyTechItemDefinition* Picked : Selected)
        {
            const FGameplayTag PickedTag = Picked ? Picked->ItemTag : FGameplayTag();
            bExcluded |= PickedTag.IsValid() && (PickedTag == static_cast<FGameplayTag>(Item->ItemTag) || Exclusions.HasTag(PickedTag));
        }
        if (bExcluded)
        {
            continue;
        }
        const FGameplayTag TechTag = Item->ItemTag;
        if (IsTechOfKind(TechTag, ItemTag))
        {
            Items.Add(Item);
            const FGameplayTagContainer& Filters = Item->FilterTags;
            if (FirstRollTag.IsValid() && Filters.HasTag(FirstRollTag))
            {
                FirstRollItems.Add(Item);
            }
        }
        else if (IsTechOfKind(TechTag, PassiveTag))
        {
            Passives.Add(Item);
        }
        else
        {
            Others.Add(Item);
        }
    }
    TArray<UFortSpyTechItemDefinition*>& ItemPool = Selected.Num() == 0 && FirstRollItems.Num() > 0 ? FirstRollItems : Items;
    // A build or playlist without both kinds pairs any two of its tech.
    if (ItemPool.Num() == 0 || Passives.Num() == 0)
    {
        Others.Append(ItemPool);
        Others.Append(Passives);
        ItemPool.Reset();
        Passives.Reset();
    }
    TStructArray<FPerkItemSet>& Selection = PerkSelection;
    Selection.Empty();
    while (Selection.Num() < BundlesPerRoll)
    {
        UFortSpyTechItemDefinition* First = nullptr;
        UFortSpyTechItemDefinition* Second = nullptr;
        if (ItemPool.Num() > 0 && Passives.Num() > 0)
        {
            First = TakeRandom(ItemPool);
            Second = TakeRandom(Passives);
        }
        else if (Others.Num() >= TechPerBundle)
        {
            First = TakeRandom(Others);
            Second = TakeRandom(Others);
        }
        else
        {
            break;
        }
        // 12.30's FPerkItemSet::Time is left 0: the perk panel times the pick from ServerTimeToRelease
        // (UInfiltrationPerkSelectionPanel::OnServerTimeToReleaseEvent, 12.30 0x4ADB140), and no reader of Time was found.
        TArray<UFortSpyTechItemDefinition*>& Bundle = Selection.AddDefaulted().Items;
        Bundle.Add(First);
        Bundle.Add(Second);
    }
    AFortPlayerControllerAthena* const Controller = GetOwningController();
    UE_LOG(LogFortPerkSystem, Log, TEXT("RollPerks: %s is offered %d tech bundles (reroll %d, %d rerolls left)"), Controller ? *Controller->GetName() : TEXT("?"), Selection.Num(),
        bReroll ? 1 : 0, Rerolls);
}

void UFortControllerComponent_PerkSystem::AddRerollsForPerkUnlock()
{
    const FPerkMutatorData& Data = MutatorData;
    const FScalableFloat& PerUnlock = Data.RerollsToGivePerPerkUnlock;
    RerollCount = RerollCount + FMath::Max(0, static_cast<int32_t>(PerUnlock.GetValueAtLevel(0.0f)));
}

void UFortControllerComponent_PerkSystem::SetServerTimeToRelease(float InServerTimeToRelease)
{
    ServerTimeToRelease = InServerTimeToRelease;
}

void UFortControllerComponent_PerkSystem::AddPerksToUnlock(int32_t Count, bool bShowSelectScreen)
{
    UAbilitySystemComponent* const AbilitySystem = GetPlayerAbilitySystem(this);
    const FPerkMutatorData& Data = MutatorData;
    UClass* const UnlockedEffect = Data.PerkUnlockedGameplayEffectClass;
    int32_t Applied = 0;
    for (int32_t Index = 0; Index < Count; ++Index)
    {
        Applied += AbilitySystem && AbilitySystem->BP_ApplyGameplayEffectToSelf(UnlockedEffect, 1.0f).IsSet() ? 1 : 0;
    }
    if (bShowSelectScreen && AbilitySystem)
    {
        AbilitySystem->BP_ApplyGameplayEffectToSelf(Data.ShowPerkSelectGameplayEffectClass, 1.0f);
    }
    AFortPlayerControllerAthena* const Controller = GetOwningController();
    UE_LOG(LogFortPerkSystem, Log, TEXT("AddPerksToUnlock: %s unlocks %d of %d perks (%s)"), Controller ? *Controller->GetName() : TEXT("?"), Applied, Count,
        UnlockedEffect ? *UnlockedEffect->GetName() : TEXT("no PerkUnlockedGameplayEffectClass"));
}

void UFortControllerComponent_PerkSystem::SelectPerk(int32_t ItemIndex)
{
    // ItemIndex is the bundle's (the panel's entry widget index, 0-2); OnMutatorItemSelected passes a random one for a
    // closed or timed-out screen.
    TStructArray<FPerkItemSet>& Selection = PerkSelection;
    if (Selection.Num() == 0)
    {
        return;
    }
    if (ItemIndex < 0 || ItemIndex >= Selection.Num())
    {
        ItemIndex = FMath::RandHelper(Selection.Num());
    }
    TArray<UFortSpyTechItemDefinition*>& Selected = AllSelectedPerks;
    FString Picked;
    for (UFortSpyTechItemDefinition* Item : Selection[ItemIndex].Items)
    {
        if (Item)
        {
            Selected.AddUnique(Item);
            Picked += Picked.IsEmpty() ? Item->GetName() : FString(TEXT(" + ")) + Item->GetName();
        }
    }
    Selection.Empty();
    AFortPlayerControllerAthena* const Controller = GetOwningController();
    UE_LOG(LogFortPerkSystem, Log, TEXT("SelectPerk: %s picked bundle %d, %s"), Controller ? *Controller->GetName() : TEXT("?"), ItemIndex, *Picked);
}

void UFortControllerComponent_PerkSystem::ConsumePerkUnlock()
{
    UAbilitySystemComponent* const AbilitySystem = GetPlayerAbilitySystem(this);
    const FPerkMutatorData& Data = MutatorData;
    if (AbilitySystem && Data.PerkUnlockedGameplayEffectClass)
    {
        AbilitySystem->RemoveActiveGameplayEffectBySourceEffect(Data.PerkUnlockedGameplayEffectClass, nullptr, 1);
    }
}

void UFortControllerComponent_PerkSystem::GrantAbilitiesFromSpyTech()
{
    AFortPlayerControllerAthena* const Controller = GetOwningController();
    AFortPlayerState* const PlayerState = Controller ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    if (!PlayerState)
    {
        return;
    }
    TArray<TArray<uint8_t>>& Handles = AbilitySetHandles.FindOrAdd(this);
    for (TArray<uint8_t>& Handle : Handles)
    {
        UnequipAbilitySet(Handle);
    }
    Handles.Reset();
    TArray<UFortSpyTechItemDefinition*> Tech = DefaultPerks;
    const TArray<UFortSpyTechItemDefinition*>& Selected = AllSelectedPerks;
    for (UFortSpyTechItemDefinition* Item : Selected)
    {
        Tech.AddUnique(Item);
    }
    // The passives' effects go on first: a weapon tech's grant reads Gunsmith's tag (GE_SpyTech_UpgradedWeapons) when it runs.
    UAbilitySystemComponent* const AbilitySystem = GetPlayerAbilitySystem(this);
    for (UFortSpyTechItemDefinition* Item : Tech)
    {
        UClass* const PerkEffect = Item ? Item->LoadPerkGameplayEffect() : nullptr;
        if (AbilitySystem && PerkEffect && AbilitySystem->GetGameplayEffectCount(PerkEffect, nullptr, true) == 0)
        {
            AbilitySystem->BP_ApplyGameplayEffectToSelf(PerkEffect, 1.0f);
        }
    }
    for (UFortSpyTechItemDefinition* Item : Tech)
    {
        TArray<uint8_t> Handle;
        UFortAbilitySet* const Set = Item ? Item->LoadAbilitySet() : nullptr;
        if (Set && EquipAbilitySet(PlayerState, Set, Handle))
        {
            Handles.Add(Handle);
        }
    }
    UE_LOG(LogFortPerkSystem, Log, TEXT("GrantAbilitiesFromSpyTech: %s has %d tech ability sets"), *Controller->GetName(), Handles.Num());
}

// What PickSpyTechForBot gave a bot, and the handles of the sets GrantSpyTechToBot equipped.
struct FBotSpyTech
{
    TArray<UFortSpyTechItemDefinition*> Tech;
    TArray<TArray<uint8_t>> Handles;
};
static TMap<TWeakObjectPtr<AFortAthenaAIBotController>, FBotSpyTech> SpyTechOfBots;

// The factions by name, as CacheRoundStartTech has them for a player without a profile.
static TArray<UFortPlayerPerksItemDefinition*> FindFactions()
{
    static TArray<TWeakObjectPtr<UFortPlayerPerksItemDefinition>> Found;
    TArray<UFortPlayerPerksItemDefinition*> Factions;
    for (const TWeakObjectPtr<UFortPlayerPerksItemDefinition>& Weak : Found)
    {
        if (UFortPlayerPerksItemDefinition* const Faction = Weak.Get())
        {
            Factions.Add(Faction);
        }
    }
    if ((Factions.Num() > 0 && Factions.Num() == Found.Num()) || !UFortPlayerPerksItemDefinition::HasPlayerPerkLevels())
    {
        return Factions;
    }
    Factions.Reset();
    Found.Reset();
    for (TObjectIterator<UObject> It; It; ++It)
    {
        if (!It->IsA(UFortPlayerPerksItemDefinition::StaticClass()) || It->IsTemplate())
        {
            continue;
        }
        UFortPlayerPerksItemDefinition* const Faction = static_cast<UFortPlayerPerksItemDefinition*>(*It);
        int32_t Index = 0;
        const FString Name = Faction->GetName();
        while (Index < Factions.Num() && wcscmp(*Factions[Index]->GetName(), *Name) < 0)
        {
            ++Index;
        }
        Factions.Insert(Faction, Index);
    }
    for (UFortPlayerPerksItemDefinition* const Faction : Factions)
    {
        Found.Add(TWeakObjectPtr<UFortPlayerPerksItemDefinition>(Faction));
    }
    return Factions;
}

void UFortControllerComponent_PerkSystem::PickSpyTechForBot(AFortAthenaAIBotController* Bot, AFortAthenaMutator_PerkSystemMutator* Mutator)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const PlayerState = Bot ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<AController*>(Bot)->PlayerState))) : nullptr;
    if (!PlayerState || !Mutator || !AFortAthenaMutator_PerkSystemMutator::HasPerkSettings())
    {
        return;
    }
    for (auto It = SpyTechOfBots.CreateIterator(); It; ++It)
    {
        if (!It.Key().IsValid())
        {
            for (TArray<uint8_t>& Handle : It.Value().Handles)
            {
                UnequipAbilitySet(Handle);
            }
            It.RemoveCurrent();
        }
    }
    FBotSpyTech& Held = SpyTechOfBots.FindOrAdd(TWeakObjectPtr<AFortAthenaAIBotController>(Bot));
    for (UFortSpyTechItemDefinition* const Item : static_cast<const TArray<UFortSpyTechItemDefinition*>&>(Mutator->DefaultPerks))
    {
        if (Item)
        {
            Held.Tech.AddUnique(Item);
        }
    }
    const FPerkMutatorData& Data = Mutator->MutatorData;
    const FGameplayTag FirstRollTag = Data.FirstRollTag;
    const TArray<UFortPlayerPerksItemDefinition*> Factions = FindFactions();
    UFortPlayerPerksItemDefinition* const Faction = Factions.Num() > 0 ? Factions[static_cast<int32_t>(PlayerState->TeamIndex) % Factions.Num()] : nullptr;
    TArray<UFortSpyTechItemDefinition*> Pool;
    if (const TArray<FPlayerPerkLevel>* const Levels = Faction ? &static_cast<TArray<FPlayerPerkLevel>&>(Faction->PlayerPerkLevels) : nullptr; Levels && Levels->Num() > 0)
    {
        for (UFortSpyTechItemDefinition* const Item : (*Levels)[0].PlayerPerks)
        {
            if (Item && FirstRollTag.IsValid() && static_cast<const FGameplayTagContainer&>(Item->FilterTags).HasTag(FirstRollTag) && !Held.Tech.Contains(Item)
                && static_cast<const FScalableFloat&>(Item->IsEnabledAsFloat).GetValueAtLevel(0.0f) > 0.0f)
            {
                Pool.Add(Item);
            }
        }
    }
    UFortSpyTechItemDefinition* const Picked = Pool.Num() > 0 ? TakeRandom(Pool) : nullptr;
    if (Picked)
    {
        Held.Tech.Add(Picked);
    }
    GrantSpyTechToBot(Bot);
    static int32_t Logged = 0;
    if (Logged < 12)
    {
        ++Logged;
        UE_LOG(LogFortPerkSystem, Log, TEXT("PickSpyTechForBot: %s picked %s, %d tech, %d ability sets"), *Bot->GetName(), Picked ? *Picked->GetName() : TEXT("nothing"), Held.Tech.Num(), Held.Handles.Num());
    }
#endif
}

void UFortControllerComponent_PerkSystem::GrantSpyTechToBot(AFortAthenaAIBotController* Bot)
{
#if WITH_SERVER_CODE
    FBotSpyTech* const Held = SpyTechOfBots.Num() > 0 ? SpyTechOfBots.Find(TWeakObjectPtr<AFortAthenaAIBotController>(Bot)) : nullptr;
    AFortPlayerState* const PlayerState = Held ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<AController*>(Bot)->PlayerState))) : nullptr;
    if (!PlayerState)
    {
        return;
    }
    for (TArray<uint8_t>& Handle : Held->Handles)
    {
        UnequipAbilitySet(Handle);
    }
    Held->Handles.Reset();
    for (UFortSpyTechItemDefinition* const Item : Held->Tech)
    {
        TArray<uint8_t> Handle;
        UFortAbilitySet* const Set = Item->LoadAbilitySet();
        if (Set && EquipAbilitySet(PlayerState, Set, Handle))
        {
            Held->Handles.Add(Handle);
        }
    }
#endif
}

static void SetMutatorDataHK(UFortControllerComponent_PerkSystem* This, const FPerkMutatorData* InMutatorData)
{
    if (This && InMutatorData)
    {
        This->SetMutatorData(*InMutatorData);
    }
}

static void RollPerksHK(UFortControllerComponent_PerkSystem* This, bool bReroll)
{
    if (This)
    {
        This->RollPerks(bReroll);
    }
}

static void AddRerollsForPerkUnlockHK(UFortControllerComponent_PerkSystem* This)
{
    if (This)
    {
        This->AddRerollsForPerkUnlock();
    }
}

static void SetServerTimeToReleaseHK(UFortControllerComponent_PerkSystem* This, float InServerTimeToRelease)
{
    if (This)
    {
        This->SetServerTimeToRelease(InServerTimeToRelease);
    }
}

static void AddPerksToUnlockHK(UFortControllerComponent_PerkSystem* This, int32_t Count, bool bShowSelectScreen)
{
    if (This)
    {
        This->AddPerksToUnlock(Count, bShowSelectScreen);
    }
}

static void SelectPerkHK(UFortControllerComponent_PerkSystem* This, int32_t ItemIndex)
{
    if (This)
    {
        This->SelectPerk(ItemIndex);
    }
}

static void ConsumePerkUnlockHK(UFortControllerComponent_PerkSystem* This)
{
    if (This)
    {
        This->ConsumePerkUnlock();
    }
}

static void GrantAbilitiesFromSpyTechHK(UFortControllerComponent_PerkSystem* This)
{
    if (This)
    {
        This->GrantAbilitiesFromSpyTech();
    }
}

// The stub calls of the function's pieces, in code order.
static TArray<uintptr_t> StubCalls(uintptr_t Function)
{
    TArray<uintptr_t> Sites;
    for (const auto& [Site, Target] : Finder::DecodedDirectCalls(Function))
    {
        if (Finder::IsStubFunction(Target))
        {
            int32_t Index = 0;
            while (Index < Sites.Num() && Sites[Index] < Site)
            {
                ++Index;
            }
            Sites.Insert(Site, Index);
        }
    }
    return Sites;
}

// Whether one of the few instructions ahead of the call at Site moves a register into edx (`mov edx, r32`, 8B D0+r or
// 89 C2+(r<<3), with or without a REX prefix): the call's second argument is set right there.
static bool LoadsEdxBefore(uintptr_t Site)
{
    const uint8_t* const Bytes = reinterpret_cast<const uint8_t*>(Site);
    for (int32_t Back = 2; Back <= 8; ++Back)
    {
        const uint8_t Opcode = Bytes[-Back];
        const uint8_t ModRM = Bytes[-Back + 1];
        if ((Opcode == 0x8B && (ModRM & 0xF8) == 0xD0) || (Opcode == 0x89 && (ModRM & 0xC7) == 0xC2))
        {
            return true;
        }
    }
    return false;
}

static uintptr_t FunctionWithString(const wchar_t* Text, uintptr_t* OutReference = nullptr)
{
    for (const uintptr_t Reference : Finder::StringRefs(Text))
    {
        if (const uintptr_t Start = Finder::FunctionStart(Reference))
        {
            if (OutReference)
            {
                *OutReference = Reference;
            }
            return Start;
        }
    }
    return 0;
}

void UFortControllerComponent_PerkSystem::FindFactionTagNative()
{
    // GetAndCacheFactionTag (12.21 0xFFFF80095F1670F0, intact; its log text names AFortAthenaMutator_Infiltration's
    // OnRep_MutatorData). Taken only where it works on CachedFactionTag (12.21 `lea r12, [rcx+288h]` at +0x12).
    const uintptr_t FactionTag = Member_CachedFactionTag.IsAvailable()
        ? FunctionWithString(L"[AFortAthenaMutator_Infiltration::OnRep_MutatorData()] No Player Perk Items Founds?! No Faction Tag!!") : 0;
    const int32_t CachedFactionTagOffset = FactionTag ? Member_CachedFactionTag.GetOffsetChecked() : -1;
    bool bReadsCachedFactionTag = false;
    for (uintptr_t Address = FactionTag; Address && Address + 4 <= FactionTag + 0x40 && !bReadsCachedFactionTag; ++Address)
    {
        bReadsCachedFactionTag = *reinterpret_cast<const int32_t*>(Address) == CachedFactionTagOffset;
    }
    GetAndCacheFactionTagNative = bReadsCachedFactionTag ? reinterpret_cast<decltype(GetAndCacheFactionTagNative)>(FactionTag) : nullptr;
    if (Member_CachedFactionTag.IsAvailable())
    {
        UE_LOG(LogFortPerkSystem, Log, TEXT("Finder: UFortControllerComponent_PerkSystem::GetAndCacheFactionTag %s"),
            GetAndCacheFactionTagNative ? *FString::Printf(TEXT("0x%llX"), FactionTag - Finder::ImageBase()) : TEXT("not found: the faction tag isn't cached on the server"));
    }
}

// 16.00 (CL 15685441) inlined the empty bodies away: each of their calls is left out. The calls beside them stand in.
// The component maker's (0x43DE6AC) last call, SetDefaultPerks(&Mutator->DefaultPerks) (0x442F578); SetMutatorData came after it.
static void (*SetDefaultPerksNative)(UFortControllerComponent_PerkSystem* This, const TArray<UFortSpyTechItemDefinition*>* InDefaultPerks) = nullptr;

static void SetDefaultPerksHK(UFortControllerComponent_PerkSystem* This, const TArray<UFortSpyTechItemDefinition*>* InDefaultPerks)
{
    SetDefaultPerksNative(This, InDefaultPerks);
    AFortAthenaMutator_PerkSystemMutator* const Mutator =
        reinterpret_cast<AFortAthenaMutator_PerkSystemMutator*>(reinterpret_cast<uintptr_t>(InDefaultPerks) - AFortAthenaMutator_PerkSystemMutator::DefaultPerksOffset());
    const FPerkMutatorData& Data = Mutator->MutatorData;
    SetMutatorDataHK(This, &Data);
}

// AFortAthenaMutator_PerkSystemMutator::UnlockPerkForPlayer (0x43E5F60): its select screen parameter is gone from its frame by the
// time it rolls, so its one caller's call keeps it.
static void (*UnlockPerkForPlayerNative)(AFortAthenaMutator_PerkSystemMutator* This, APlayerController* Player, int32_t NumPerksToUnlock, bool bShowPerkSelectScreen) = nullptr;
static bool bUnlockShowsSelectScreen = false;
// Where its frame has the clamped count and the release time, from rbp (the references its log takes: 0x43E604B rbp+20h, 0x43E604F rbp+10h).
static int8_t UnlockCountOffset = 0;
static int8_t UnlockReleaseTimeOffset = 0;

static void UnlockPerkForPlayerHK(AFortAthenaMutator_PerkSystemMutator* This, APlayerController* Player, int32_t NumPerksToUnlock, bool bShowPerkSelectScreen)
{
    bUnlockShowsSelectScreen = bShowPerkSelectScreen;
    UnlockPerkForPlayerNative(This, Player, NumPerksToUnlock, bShowPerkSelectScreen);
    bUnlockShowsSelectScreen = false;
}

// Its RollPerks(false) (0x43E609C), and the three that came after.
static void RollPerksOfUnlock(UFortControllerComponent_PerkSystem* This, bool bReroll, const CONTEXT* Registers)
{
    RollPerksHK(This, bReroll);
    if (This && Registers)
    {
        const float ReleaseTime = *reinterpret_cast<const float*>(Registers->Rbp + UnlockReleaseTimeOffset);
        const int32_t Count = *reinterpret_cast<const int32_t*>(Registers->Rbp + UnlockCountOffset);
        This->AddRerollsForPerkUnlock();
        This->SetServerTimeToRelease(ReleaseTime);
        This->AddPerksToUnlock(Count, bUnlockShowsSelectScreen);
    }
}

static void RollPerksOfUnlockHK(UFortControllerComponent_PerkSystem* This, bool bReroll)
{
    CONTEXT Registers;
    const bool bRead = Hooks::CallerRegisters(_ReturnAddress(), Registers);
    RollPerksOfUnlock(This, bReroll, bRead ? &Registers : nullptr);
}

// 16.10 (CL 15913292, 0x44DE9F8) inlines what is left of RollPerks there, so the call before it, which gets the player's component
// (0x44DEB4C), stands in.
static UFortControllerComponent_PerkSystem* (*GetComponentForUnlockNative)(APlayerController* Player) = nullptr;

static UFortControllerComponent_PerkSystem* GetComponentForUnlockHK(APlayerController* Player)
{
    CONTEXT Registers;
    const bool bRead = Hooks::CallerRegisters(_ReturnAddress(), Registers);
    UFortControllerComponent_PerkSystem* const Component = GetComponentForUnlockNative(Player);
    RollPerksOfUnlock(Component, false, bRead ? &Registers : nullptr);
    return Component;
}

// OnMutatorItemSelected (0x43DFD24) asks twice how many unlocks are left (0x4426B0C): right after SelectPerk(ItemIndex)
// (0x43E0037; the index is in the frame, 0x43DFF1C rbp+40h), and right after GrantAbilitiesFromSpyTech, for a player who is
// alive (the controller's virtual 0x43E005B), and ConsumePerkUnlock (0x43E00A1).
static int32_t (*GetNumPerkUnlocksNative)(UFortControllerComponent_PerkSystem* This) = nullptr;
static int8_t SelectedIndexOffset = 0;
static int32_t PlayerIsAliveIndex = -1;

static int32_t SelectPerkThenCountHK(UFortControllerComponent_PerkSystem* This)
{
    CONTEXT Registers;
    if (This && Hooks::CallerRegisters(_ReturnAddress(), Registers))
    {
        This->SelectPerk(*reinterpret_cast<const int32_t*>(Registers.Rbp + SelectedIndexOffset));
    }
    return GetNumPerkUnlocksNative(This);
}

static int32_t ConsumeUnlockThenCountHK(UFortControllerComponent_PerkSystem* This)
{
    AFortPlayerControllerAthena* const Controller = This ? This->GetOwningController() : nullptr;
    if (Controller)
    {
        if (CallVirtual<bool>(Controller, PlayerIsAliveIndex))
        {
            This->GrantAbilitiesFromSpyTech();
        }
        This->ConsumePerkUnlock();
    }
    return GetNumPerkUnlocksNative(This);
}

// FortGameStateAthena_OnClientPawnLoaded (0x43D2B18): GrantAbilitiesFromSpyTech from the bus on; its log is all that is left there.
static bool (*OnClientPawnLoadedNative)(AFortAthenaMutator_PerkSystemMutator* This, AFortPlayerController* PlayerController) = nullptr;

static bool OnClientPawnLoadedHK(AFortAthenaMutator_PerkSystemMutator* This, AFortPlayerController* PlayerController)
{
    AFortGameStateAthena* const GameState = This->GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(This->GetWorld()->GetGameState())) : nullptr;
    if (PlayerController && GameState && static_cast<uint8_t>(GameState->GamePhase) >= EAthenaGamePhase::GetAircraft())
    {
        for (UActorComponent* const Component : reinterpret_cast<AActor*>(PlayerController)->GetComponentsByClass(UFortControllerComponent_PerkSystem::StaticClass()))
        {
            GrantAbilitiesFromSpyTechHK(reinterpret_cast<UFortControllerComponent_PerkSystem*>(Component));
        }
    }
    return OnClientPawnLoadedNative(This, PlayerController);
}

// The bytes of Pattern (-1 for any) from Begin on, the last place before End; 0 for none.
static uintptr_t LastBytesBefore(uintptr_t Begin, uintptr_t End, std::initializer_list<int32_t> Pattern)
{
    for (uintptr_t Address = End - Pattern.size(); Address >= Begin; --Address)
    {
        const uint8_t* Byte = reinterpret_cast<const uint8_t*>(Address);
        bool bSame = true;
        for (const int32_t Expected : Pattern)
        {
            bSame = bSame && (Expected < 0 || *Byte == Expected);
            ++Byte;
        }
        if (bSame)
        {
            return Address;
        }
    }
    return 0;
}

// 16.00's places for the above. The number of calls written.
int32_t UFortControllerComponent_PerkSystem::HookInlinedCallSites(uintptr_t Maker, uintptr_t UnlockForPlayer, uintptr_t UnlockLog, uintptr_t ItemSelected, uintptr_t AliveLog)
{
    int32_t Redirected = 0;
    auto Redirect = [&Redirected](const wchar_t* Name, uintptr_t Site, auto Destination)
    {
        if (Site && Hooks::RedirectCall(Name, reinterpret_cast<uint8_t*>(Site), reinterpret_cast<void*>(Destination)))
        {
            ++Redirected;
        }
        else
        {
            UE_LOG(LogFortPerkSystem, Warning, TEXT("Finder: %s's place isn't found, not restored"), Name);
        }
    };

    // The maker's call that is given &DefaultPerks.
    uintptr_t DefaultPerksSite = 0;
    for (const auto& [Site, Target] : Maker ? Finder::DecodedDirectCalls(Maker) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        const uintptr_t Lea = LastBytesBefore(Site - 0x10, Site, { 0x48, 0x8D, -1, -1, -1, 0x00, 0x00 });
        if (Lea && *reinterpret_cast<const int32_t*>(Lea + 3) == AFortAthenaMutator_PerkSystemMutator::DefaultPerksOffset())
        {
            DefaultPerksSite = Site;
            SetDefaultPerksNative = reinterpret_cast<decltype(SetDefaultPerksNative)>(Target);
        }
    }
    Redirect(L"UFortControllerComponent_PerkSystem::SetMutatorData", DefaultPerksSite, &SetDefaultPerksHK);

    // RollPerks: the unlock's callee that reads the component's RerollCount.
    uintptr_t RollPerksBody = 0;
    uintptr_t UnlockRollSite = 0;
    for (const auto& [Site, Target] : UnlockForPlayer ? Finder::DecodedDirectCalls(UnlockForPlayer) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        if (Site > UnlockLog && Finder::ReadsMemberAt(Target, Member_RerollCount.GetOffsetChecked()))
        {
            RollPerksBody = Target;
            UnlockRollSite = Site;
        }
    }
    // 16.10: call the getter; test rax, rax; jz; cmp qword ptr [rax+disp32], 0; jz; call. OnMutatorItemSelected (0x44D8D60) still
    // calls RollPerks (0x452EDE4).
    uintptr_t UnlockComponentSite = 0;
    if (!UnlockRollSite && UnlockForPlayer)
    {
        for (const auto& [Site, Target] : Finder::DecodedDirectCalls(UnlockForPlayer))
        {
            if (Site > UnlockLog && LastBytesBefore(Site, Site + 24, { 0xE8, -1, -1, -1, -1, 0x48, 0x85, 0xC0, 0x74, -1, 0x48, 0x83, 0xB8, -1, -1, 0x00, 0x00, 0x00, 0x74, 0x05, 0xE8 }) == Site)
            {
                UnlockComponentSite = Site;
                GetComponentForUnlockNative = reinterpret_cast<decltype(GetComponentForUnlockNative)>(Target);
            }
        }
        for (const auto& [Site, Target] : UnlockComponentSite && ItemSelected ? Finder::DecodedDirectCalls(ItemSelected) : std::vector<std::pair<uintptr_t, uintptr_t>>())
        {
            RollPerksBody = Site > AliveLog && !RollPerksBody && Finder::ReadsMemberAt(Target, Member_RerollCount.GetOffsetChecked()) && Finder::FunctionEnd(Target) - Target < 0x40 ? Target : RollPerksBody;
        }
    }
    const uintptr_t LogArguments = UnlockLog ? LastBytesBefore(UnlockLog - 0x30, UnlockLog, { 0x4C, 0x8D, 0x4D, -1, 0x48, 0x8D, 0x45, -1, 0x48, 0x89, 0x44, 0x24, 0x28 }) : 0;
    const std::vector<uintptr_t> UnlockCalls = UnlockForPlayer ? Finder::CallsTo(UnlockForPlayer, false) : std::vector<uintptr_t>();
    if (LogArguments && (UnlockRollSite || UnlockComponentSite) && UnlockCalls.size() == 1)
    {
        UnlockCountOffset = *reinterpret_cast<const int8_t*>(LogArguments + 3);
        UnlockReleaseTimeOffset = *reinterpret_cast<const int8_t*>(LogArguments + 7);
        UnlockPerkForPlayerNative = reinterpret_cast<decltype(UnlockPerkForPlayerNative)>(UnlockForPlayer);
        Redirect(L"AFortAthenaMutator_PerkSystemMutator::UnlockPerkForPlayer", UnlockCalls[0], &UnlockPerkForPlayerHK);
        if (UnlockRollSite)
        {
            Redirect(L"UFortControllerComponent_PerkSystem::RollPerks (unlock)", UnlockRollSite, &RollPerksOfUnlockHK);
        }
        else
        {
            Redirect(L"UFortControllerComponent_PerkSystem::RollPerks (unlock, inlined away)", UnlockComponentSite, &GetComponentForUnlockHK);
        }
    }
    else
    {
        Redirect(L"AFortAthenaMutator_PerkSystemMutator::UnlockPerkForPlayer", 0, &UnlockPerkForPlayerHK);
    }
    for (const uintptr_t Site : RollPerksBody ? Finder::CallsTo(RollPerksBody, false) : std::vector<uintptr_t>())
    {
        if (Site != UnlockRollSite)
        {
            Redirect(L"UFortControllerComponent_PerkSystem::RollPerks", Site, &RollPerksHK);
        }
    }

    // The count of unlocks: the first call after the "is alive" log whose answer is tested, and the same one's before it.
    uintptr_t CountSite = 0;
    uintptr_t SelectSite = 0;
    uintptr_t Count = 0;
    const std::vector<std::pair<uintptr_t, uintptr_t>> ItemSelectedCalls = ItemSelected ? Finder::DecodedDirectCalls(ItemSelected) : std::vector<std::pair<uintptr_t, uintptr_t>>();
    for (const auto& [Site, Target] : ItemSelectedCalls)
    {
        const uint8_t* const Next = reinterpret_cast<const uint8_t*>(Site + 5);
        if (Site > AliveLog && Next[0] == 0x85 && Next[1] == 0xC0 && (!CountSite || Site < CountSite))
        {
            CountSite = Site;
            Count = Target;
        }
    }
    int32_t SelectSites = 0;
    for (const auto& [Site, Target] : ItemSelectedCalls)
    {
        if (Count && Target == Count && Site < AliveLog)
        {
            SelectSite = Site;
            ++SelectSites;
        }
    }
    const uintptr_t IndexStore = SelectSites == 1 ? LastBytesBefore(ItemSelected, SelectSite, { 0x44, 0x89, 0x75, -1 }) : 0;
    const uintptr_t AliveCall = SelectSites == 1 ? LastBytesBefore(SelectSite, AliveLog, { 0xFF, 0x90, -1, -1, 0x00, 0x00, 0x84, 0xC0 }) : 0;
    if (IndexStore && AliveCall)
    {
        SelectedIndexOffset = *reinterpret_cast<const int8_t*>(IndexStore + 3);
        PlayerIsAliveIndex = *reinterpret_cast<const int32_t*>(AliveCall + 2) / 8;
        GetNumPerkUnlocksNative = reinterpret_cast<decltype(GetNumPerkUnlocksNative)>(Count);
    }
    Redirect(L"UFortControllerComponent_PerkSystem::SelectPerk", IndexStore && AliveCall ? SelectSite : 0, &SelectPerkThenCountHK);
    Redirect(L"UFortControllerComponent_PerkSystem::ConsumePerkUnlock", IndexStore && AliveCall ? CountSite : 0, &ConsumeUnlockThenCountHK);

    const uintptr_t PawnLoaded = AFortAthenaMutator_PerkSystemMutator::OnClientPawnLoadedOverride();
    void** const VTable = *reinterpret_cast<void***>(AFortAthenaMutator_PerkSystemMutator::StaticClass()->GetDefaultObject());
    int32_t PawnLoadedIndex = -1;
    for (int32_t Index = 0; PawnLoaded && Index < 0x200 && PawnLoadedIndex < 0; ++Index)
    {
        PawnLoadedIndex = reinterpret_cast<uintptr_t>(VTable[Index]) == PawnLoaded ? Index : -1;
    }
    if (PawnLoadedIndex >= 0 && Hooks::SwapVTable(L"AFortAthenaMutator_PerkSystemMutator::FortGameStateAthena_OnClientPawnLoaded", VTable, PawnLoadedIndex, reinterpret_cast<void*>(&OnClientPawnLoadedHK),
        reinterpret_cast<void**>(&OnClientPawnLoadedNative)))
    {
        ++Redirected;
    }
    UE_LOG(LogFortPerkSystem, Log, TEXT("Finder: UFortControllerComponent_PerkSystem's inlined calls: RollPerks 0x%llX, the unlock's count rbp+0x%X and release time rbp+0x%X, unlocks left 0x%llX (index rbp+0x%X, alive slot 0x%X), pawn loaded slot 0x%X"),
        RollPerksBody ? RollPerksBody - Finder::ImageBase() : 0, UnlockCountOffset, UnlockReleaseTimeOffset, Count ? Count - Finder::ImageBase() : 0, SelectedIndexOffset, PlayerIsAliveIndex, PawnLoadedIndex);
    return Redirected;
}

void UFortControllerComponent_PerkSystem::HookCallSites()
{
#if WITH_SERVER_CODE
    UClass* const MutatorClass = AFortAthenaMutator_PerkSystemMutator::StaticClass();
    if (!MutatorClass || !HasPerkMembers())
    {
        return;
    }
    int32_t Redirected = 0;
    auto Redirect = [&Redirected](const wchar_t* Name, uintptr_t Site, auto Destination)
    {
        if (Site && Hooks::RedirectCall(Name, reinterpret_cast<uint8_t*>(Site), reinterpret_cast<void*>(Destination)))
        {
            ++Redirected;
        }
        else
        {
            UE_LOG(LogFortPerkSystem, Warning, TEXT("Finder: %s's call isn't found, not restored"), Name);
        }
    };

    // The component maker's one stub call: SetMutatorData(&Mutator->MutatorData).
    const uintptr_t Maker = AFortAthenaMutator_PerkSystemMutator::PerkSystemComponentMaker();
    if (Finder::HasColdPieces())
    {
        uintptr_t UnlockLog = 0;
        uintptr_t AliveLogCall = 0;
        const uintptr_t Unlock = FunctionWithString(L"[AFortAthenaMutator_PerkSystemMutator::UnlockPerkForPlayer()] Unlocking [%d] perks for player [%s], ReleaseTime = %f", &UnlockLog);
        const uintptr_t Selected = FunctionWithString(L"[AFortAthenaMutator_Infiltration::OnMutatorItemSelected()] Player [%s] is alive, giving them perks immediately", &AliveLogCall);
        Redirected = HookInlinedCallSites(Maker, Unlock, UnlockLog, Selected, AliveLogCall);
        FindFactionTagNative();
        AFortAthenaMutator_PerkSystemMutator::HandleInitNewPlayerIndex();
        UE_LOG(LogFortPerkSystem, Log, TEXT("Finder: UFortControllerComponent_PerkSystem's inlined bodies restored at %d places"), Redirected);
        return;
    }
    Redirect(L"UFortControllerComponent_PerkSystem::SetMutatorData", Maker ? reinterpret_cast<uintptr_t>(Finder::StrippedCallIn(Maker, &Finder::IsStubFunction)) : 0,
        &SetMutatorDataHK);

    // UnlockPerkForPlayer (0xFFFF80095F14FBE0): RollPerks(false) (0xFFFF80095F171860, its body stripped to its guards), then three stubs.
    const uintptr_t UnlockForPlayer = FunctionWithString(L"[AFortAthenaMutator_PerkSystemMutator::UnlockPerkForPlayer()] Unlocking [%d] perks for player [%s], ReleaseTime = %f");
    const TArray<uintptr_t> UnlockStubs = UnlockForPlayer ? StubCalls(UnlockForPlayer) : TArray<uintptr_t>();
    uintptr_t RollPerksBody = 0;
    if (UnlockStubs.Num() >= 3)
    {
        const uintptr_t First = UnlockStubs[UnlockStubs.Num() - 3];
        for (const auto& [Site, Target] : Finder::DecodedDirectCalls(UnlockForPlayer))
        {
            if (Site < First && Site + 0x10 >= First)
            {
                RollPerksBody = Target;
            }
        }
        Redirect(L"UFortControllerComponent_PerkSystem::AddRerollsForPerkUnlock", First, &AddRerollsForPerkUnlockHK);
        Redirect(L"UFortControllerComponent_PerkSystem::SetServerTimeToRelease", UnlockStubs[UnlockStubs.Num() - 2], &SetServerTimeToReleaseHK);
        Redirect(L"UFortControllerComponent_PerkSystem::AddPerksToUnlock", UnlockStubs[UnlockStubs.Num() - 1], &AddPerksToUnlockHK);
    }
    int32_t RollSites = 0;
    for (const uintptr_t Site : RollPerksBody ? Finder::CallsTo(RollPerksBody, false) : std::vector<uintptr_t>())
    {
        RollSites += Hooks::RedirectCall(L"UFortControllerComponent_PerkSystem::RollPerks", reinterpret_cast<uint8_t*>(Site), reinterpret_cast<void*>(&RollPerksHK)) ? 1 : 0;
    }
    Redirected += RollSites;

    // OnMutatorItemSelected (0xFFFF80095F1430B0): SelectPerk(ItemIndex) is its first stub call; after "giving them perks
    // immediately" come GrantAbilitiesFromSpyTech (only while the player is alive) and ConsumePerkUnlock.
    uintptr_t AliveLog = 0;
    const uintptr_t ItemSelected = FunctionWithString(L"[AFortAthenaMutator_Infiltration::OnMutatorItemSelected()] Player [%s] is alive, giving them perks immediately", &AliveLog);
    const TArray<uintptr_t> SelectStubs = ItemSelected ? StubCalls(ItemSelected) : TArray<uintptr_t>();
    TArray<uintptr_t> AfterAlive;
    for (const uintptr_t Site : SelectStubs)
    {
        if (Site > AliveLog)
        {
            AfterAlive.Add(Site);
        }
    }
    // SelectPerk is the stub before the alive check that is passed the index in edx. 12.30 (0x1A5E210) added two stubs
    // ahead of it that take only the component (the "Perk selected after the end of the game" branch 0x1A5E299 and the
    // TimeoutError case 0x1A5E40D), so the first stub is no longer SelectPerk there (0x1A5E5AB, `mov edx, esi`).
    uintptr_t SelectSite = 0;
    for (const uintptr_t Site : SelectStubs)
    {
        if (Site < AliveLog && LoadsEdxBefore(Site))
        {
            SelectSite = Site;
        }
    }
    if (!SelectSite && SelectStubs.Num() > 0 && SelectStubs[0] < AliveLog)
    {
        SelectSite = SelectStubs[0];
    }
    Redirect(L"UFortControllerComponent_PerkSystem::SelectPerk", SelectSite, &SelectPerkHK);
    Redirect(L"UFortControllerComponent_PerkSystem::GrantAbilitiesFromSpyTech", AfterAlive.Num() >= 2 ? AfterAlive[0] : 0, &GrantAbilitiesFromSpyTechHK);
    Redirect(L"UFortControllerComponent_PerkSystem::ConsumePerkUnlock", AfterAlive.Num() >= 2 ? AfterAlive[1] : 0, &ConsumePerkUnlockHK);

    // FortGameStateAthena_OnClientPawnLoaded (0xFFFF80095F13AEA0): the pawn's tech, GrantAbilitiesFromSpyTech.
    const uintptr_t PawnLoaded = AFortAthenaMutator_PerkSystemMutator::OnClientPawnLoadedOverride();
    Redirect(L"UFortControllerComponent_PerkSystem::GrantAbilitiesFromSpyTech (pawn loaded)",
        PawnLoaded ? reinterpret_cast<uintptr_t>(Finder::StrippedCallIn(PawnLoaded, &Finder::IsStubFunction)) : 0, &GrantAbilitiesFromSpyTechHK);

    FindFactionTagNative();

    // Found here so a boot's log says whether a late joiner gets a component.
    AFortAthenaMutator_PerkSystemMutator::HandleInitNewPlayerIndex();
    UE_LOG(LogFortPerkSystem, Log, TEXT("Finder: UFortControllerComponent_PerkSystem's stripped bodies restored at %d calls (RollPerks 0x%llX at %d)"), Redirected,
        RollPerksBody ? RollPerksBody - Finder::ImageBase() : 0, RollSites);
#endif
}
