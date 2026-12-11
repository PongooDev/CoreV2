#include "pch.h"
#include "Player/FortControllerComponent_PerkSystem.h"
#include "Abilities/FortAbilitySet.h"
#include "AbilitySystemComponent.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/Mutators/FortAthenaMutator.h"
#include "Athena/Mutators/FortAthenaMutator_PerkSystemMutator.h"
#include "Containers/Map.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "Hooks.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "Player/FortPlayerState.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPerkSystem, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPerkSystem)

// 21.40's AbilitySetHandles: 12.21's component (0x2B8) has no room for it, so the handles of the sets each component equipped
// are kept here (FFortAbilitySetHandle is opaque to Core: its bytes, sized by its UScriptStruct).
static TMap<const UFortControllerComponent_PerkSystem*, TArray<TArray<uint8_t>>> AbilitySetHandles;

static constexpr int32_t PerksPerRoll = 3;

bool UFortControllerComponent_PerkSystem::HasPerkMembers()
{
    return StaticClass() && FPerkMutatorData::StaticStruct() && UFortSpyTechItemDefinition::StaticClass() && Member_PerkSelection.IsAvailable()
        && Member_AllSelectedPerks.IsAvailable() && Member_DefaultPerks.IsAvailable() && Member_SpyTechArray.IsAvailable() && Member_RerollCount.IsAvailable()
        && Member_ServerTimeToRelease.IsAvailable() && Member_MutatorData.IsAvailable();
}

AFortPlayerControllerAthena* UFortControllerComponent_PerkSystem::GetOwningController() const
{
    return Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(GetOwner()));
}

UAbilitySystemComponent* UFortControllerComponent_PerkSystem::GetPlayerAbilitySystem() const
{
    AFortPlayerControllerAthena* const Controller = GetOwningController();
    AFortPlayerState* const PlayerState = Controller ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    return PlayerState ? static_cast<UAbilitySystemComponent*>(PlayerState->AbilitySystemComponent) : nullptr;
}

static UFunction* AbilitySystemFunction(const wchar_t* Name)
{
    UClass* const Class = UAbilitySystemComponent::StaticClass();
    return Class ? Class->FindFunctionByName(FName(Name, FNAME_Find)) : nullptr;
}

static bool ApplyGameplayEffectToSelf(UAbilitySystemComponent* AbilitySystem, UClass* EffectClass)
{
    if (!AbilitySystem || !EffectClass)
    {
        return false;
    }
    Reflection::FParams Context(AbilitySystemFunction(L"MakeEffectContext"), true);
    if (!Context.Call(AbilitySystem))
    {
        return false;
    }
    Reflection::FParams Apply(AbilitySystemFunction(L"BP_ApplyGameplayEffectToSelf"), true);
    return Apply.Set(L"GameplayEffectClass", EffectClass) && Apply.Set(L"Level", 1.0f) && Apply.CopyStruct(L"EffectContext", Context.GetAddress(L"ReturnValue"))
        && Apply.Call(AbilitySystem);
}

static UClass* AbilitySystemInterfaceClass()
{
    static UClass* Class = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilitySystemInterface");
    return Class;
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

void UFortControllerComponent_PerkSystem::CacheRoundStartInfo()
{
    // The faction's tech up to the player's faction level. The level and faction are in the player's athena profile
    // (PlayerTech:ptid_spyteam_01/_02), which the server doesn't read; Core's best guess is level 1 (PlayerPerkLevels[0],
    // the starter tech) and the faction by team (Ego for the first team, Alter for the second), from the faction items
    // the mutator's FactionItemMapping loaded, by name.
    TArray<UFortSpyTechItemDefinition*>& Tech = SpyTechArray;
    if (Tech.Num() > 0)
    {
        return;
    }
    UClass* const PerksClass = UFortPlayerPerksItemDefinition::HasPlayerPerkLevels() ? UFortPlayerPerksItemDefinition::StaticClass() : nullptr;
    TArray<UFortPlayerPerksItemDefinition*> Factions;
    for (TObjectIterator<UObject> It; PerksClass && It; ++It)
    {
        if (It->IsA(PerksClass) && !It->IsTemplate())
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
    }
    AFortPlayerControllerAthena* const Controller = GetOwningController();
    AFortPlayerStateAthena* const PlayerState = Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    UFortPlayerPerksItemDefinition* const Faction = Factions.Num() > 0 ? Factions[(PlayerState ? static_cast<int32_t>(PlayerState->TeamIndex) : 0) % Factions.Num()] : nullptr;
    const TArray<FPlayerPerkLevel>* const Levels = Faction ? &static_cast<TArray<FPlayerPerkLevel>&>(Faction->PlayerPerkLevels) : nullptr;
    if (!Levels || Levels->Num() == 0)
    {
        UE_LOG(LogFortPerkSystem, Warning, TEXT("CacheRoundStartInfo: no faction tech for %s"), Controller ? *Controller->GetName() : TEXT("?"));
        return;
    }
    for (UFortSpyTechItemDefinition* Item : (*Levels)[0].PlayerPerks)
    {
        if (Item)
        {
            Tech.AddUnique(Item);
        }
    }
    UE_LOG(LogFortPerkSystem, Log, TEXT("CacheRoundStartInfo: %s has %s's %d starter tech"), Controller ? *Controller->GetName() : TEXT("?"), *Faction->GetName(), Tech.Num());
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
    TArray<UFortSpyTechItemDefinition*> Candidates;
    TArray<UFortSpyTechItemDefinition*> FirstRoll;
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
        Candidates.Add(Item);
        const FGameplayTagContainer& Filters = Item->FilterTags;
        if (FirstRollTag.IsValid() && Filters.HasTag(FirstRollTag))
        {
            FirstRoll.Add(Item);
        }
    }
    TArray<UFortSpyTechItemDefinition*>& Pool = Selected.Num() == 0 && FirstRoll.Num() > 0 ? FirstRoll : Candidates;
    FPerkItemSet Offer;
    while (Offer.Items.Num() < PerksPerRoll && Pool.Num() > 0)
    {
        const int32_t Index = FMath::RandHelper(Pool.Num());
        Offer.Items.Add(Pool[Index]);
        Pool.RemoveAt(Index);
    }
    TArray<FPerkItemSet>& Selection = PerkSelection;
    Selection.Reset();
    Selection.Add(Offer);
    AFortPlayerControllerAthena* const Controller = GetOwningController();
    UE_LOG(LogFortPerkSystem, Log, TEXT("RollPerks: %s is offered %d tech (reroll %d, %d rerolls left)"), Controller ? *Controller->GetName() : TEXT("?"), Offer.Items.Num(),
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
    UAbilitySystemComponent* const AbilitySystem = GetPlayerAbilitySystem();
    const FPerkMutatorData& Data = MutatorData;
    UClass* const UnlockedEffect = Data.PerkUnlockedGameplayEffectClass;
    int32_t Applied = 0;
    for (int32_t Index = 0; Index < Count; ++Index)
    {
        Applied += ApplyGameplayEffectToSelf(AbilitySystem, UnlockedEffect) ? 1 : 0;
    }
    if (bShowSelectScreen)
    {
        ApplyGameplayEffectToSelf(AbilitySystem, Data.ShowPerkSelectGameplayEffectClass);
    }
    AFortPlayerControllerAthena* const Controller = GetOwningController();
    UE_LOG(LogFortPerkSystem, Log, TEXT("AddPerksToUnlock: %s unlocks %d of %d perks (%s)"), Controller ? *Controller->GetName() : TEXT("?"), Applied, Count,
        UnlockedEffect ? *UnlockedEffect->GetName() : TEXT("no PerkUnlockedGameplayEffectClass"));
}

void UFortControllerComponent_PerkSystem::SelectPerk(int32_t ItemIndex)
{
    TArray<FPerkItemSet>& Selection = PerkSelection;
    if (Selection.Num() == 0 || ItemIndex < 0 || ItemIndex >= Selection[0].Items.Num() || !Selection[0].Items[ItemIndex])
    {
        return;
    }
    UFortSpyTechItemDefinition* const Picked = Selection[0].Items[ItemIndex];
    TArray<UFortSpyTechItemDefinition*>& Selected = AllSelectedPerks;
    Selected.AddUnique(Picked);
    Selection.RemoveAt(0);
    AFortPlayerControllerAthena* const Controller = GetOwningController();
    UE_LOG(LogFortPerkSystem, Log, TEXT("SelectPerk: %s picked %s"), Controller ? *Controller->GetName() : TEXT("?"), *Picked->GetName());
}

void UFortControllerComponent_PerkSystem::ConsumePerkUnlock()
{
    UAbilitySystemComponent* const AbilitySystem = GetPlayerAbilitySystem();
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
    UAbilitySystemComponent* const AbilitySystem = GetPlayerAbilitySystem();
    for (UFortSpyTechItemDefinition* Item : Tech)
    {
        TArray<uint8_t> Handle;
        if (Item && Item->AbilitySet && EquipAbilitySet(PlayerState, Item->AbilitySet, Handle))
        {
            Handles.Add(Handle);
        }
        UClass* const PerkEffect = Item ? static_cast<UClass*>(Item->PerkGameplayEffect) : nullptr;
        if (AbilitySystem && PerkEffect && AbilitySystem->GetGameplayEffectCount(PerkEffect, nullptr, true) == 0)
        {
            ApplyGameplayEffectToSelf(AbilitySystem, PerkEffect);
        }
    }
    UE_LOG(LogFortPerkSystem, Log, TEXT("GrantAbilitiesFromSpyTech: %s has %d tech ability sets"), *Controller->GetName(), Handles.Num());
}

void UFortControllerComponent_PerkSystem::SetMutatorDataHK(UFortControllerComponent_PerkSystem* This, const FPerkMutatorData* InMutatorData)
{
    if (This && InMutatorData)
    {
        This->SetMutatorData(*InMutatorData);
    }
}

void UFortControllerComponent_PerkSystem::RollPerksHK(UFortControllerComponent_PerkSystem* This, bool bReroll)
{
    if (This)
    {
        This->RollPerks(bReroll);
    }
}

void UFortControllerComponent_PerkSystem::AddRerollsForPerkUnlockHK(UFortControllerComponent_PerkSystem* This)
{
    if (This)
    {
        This->AddRerollsForPerkUnlock();
    }
}

void UFortControllerComponent_PerkSystem::SetServerTimeToReleaseHK(UFortControllerComponent_PerkSystem* This, float InServerTimeToRelease)
{
    if (This)
    {
        This->SetServerTimeToRelease(InServerTimeToRelease);
    }
}

void UFortControllerComponent_PerkSystem::AddPerksToUnlockHK(UFortControllerComponent_PerkSystem* This, int32_t Count, bool bShowSelectScreen)
{
    if (This)
    {
        This->AddPerksToUnlock(Count, bShowSelectScreen);
    }
}

void UFortControllerComponent_PerkSystem::SelectPerkHK(UFortControllerComponent_PerkSystem* This, int32_t ItemIndex)
{
    if (This)
    {
        This->SelectPerk(ItemIndex);
    }
}

void UFortControllerComponent_PerkSystem::ConsumePerkUnlockHK(UFortControllerComponent_PerkSystem* This)
{
    if (This)
    {
        This->ConsumePerkUnlock();
    }
}

void UFortControllerComponent_PerkSystem::GrantAbilitiesFromSpyTechHK(UFortControllerComponent_PerkSystem* This)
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
    Redirect(L"UFortControllerComponent_PerkSystem::SelectPerk", SelectStubs.Num() > 0 && SelectStubs[0] < AliveLog ? SelectStubs[0] : 0, &SelectPerkHK);
    Redirect(L"UFortControllerComponent_PerkSystem::GrantAbilitiesFromSpyTech", AfterAlive.Num() >= 2 ? AfterAlive[0] : 0, &GrantAbilitiesFromSpyTechHK);
    Redirect(L"UFortControllerComponent_PerkSystem::ConsumePerkUnlock", AfterAlive.Num() >= 2 ? AfterAlive[1] : 0, &ConsumePerkUnlockHK);

    // FortGameStateAthena_OnClientPawnLoaded (0xFFFF80095F13AEA0): the pawn's tech, GrantAbilitiesFromSpyTech.
    const uintptr_t PawnLoaded = AFortAthenaMutator_PerkSystemMutator::OnClientPawnLoadedOverride();
    Redirect(L"UFortControllerComponent_PerkSystem::GrantAbilitiesFromSpyTech (pawn loaded)",
        PawnLoaded ? reinterpret_cast<uintptr_t>(Finder::StrippedCallIn(PawnLoaded, &Finder::IsStubFunction)) : 0, &GrantAbilitiesFromSpyTechHK);

    // Found here so a boot's log says whether a late joiner gets a component.
    AFortAthenaMutator_PerkSystemMutator::HandleInitNewPlayerIndex();
    UE_LOG(LogFortPerkSystem, Log, TEXT("Finder: UFortControllerComponent_PerkSystem's stripped bodies restored at %d calls (RollPerks 0x%llX at %d)"), Redirected,
        RollPerksBody ? RollPerksBody - Finder::ImageBase() : 0, RollSites);
#endif
}
