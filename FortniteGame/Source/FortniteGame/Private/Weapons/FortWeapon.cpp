#include "pch.h"
#include "Weapons/FortWeapon.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Athena/FortGameModeAthena.h"
#include "Engine/World.h"
#include "FortKismetLibrary.h"
#include "Pawns/FortPawn.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "Weapons/FortProjectileAthena.h"
#include "Finder.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortWeapon, Log, All);

int32_t AFortWeapon::GetBulletsPerClip() const
{
    Reflection::FParams Params(StaticFunction_GetBulletsPerClip());
    return Params.Call(const_cast<AFortWeapon*>(this)) ? Params.Take<int32_t>(L"ReturnValue") : 0;
}

float AFortWeapon::GetProjectileSpeed(float ChargePercent) const
{
#if WITH_SERVER_CODE
    // Epic's AFortWeaponRanged keeps its projectile template's default object in a weak pointer (11.50 +0xC98, not
    // reflected); Core takes the template from the weapon's definition (its ProjectileTemplate) instead.
    UFortWeaponRangedItemDefinition* RangedDefinition = Cast<UFortWeaponRangedItemDefinition>(reinterpret_cast<UObject*>(static_cast<UFortWeaponItemDefinition*>(WeaponData)));
    UClass* ProjectileClass = RangedDefinition ? RangedDefinition->GetProjectileTemplate() : nullptr;
    const AFortProjectileBase* Projectile = ProjectileClass ? Cast<AFortProjectileBase>(ProjectileClass->GetDefaultObject()) : nullptr;
    return Projectile ? Projectile->GetDefaultSpeed(ChargePercent) : 0.0f;
#else
    (void)ChargePercent;
    return 0.0f;
#endif
}

int32_t AFortWeapon::GetLocalMagazineAmmoCount() const
{
    UFunction* Function = FindStaticFunction_GetLocalMagazineAmmoCount();
    if (!Function)
    {
        return -1;
    }
    Reflection::FParams Params(Function);
    return Params.Call(const_cast<AFortWeapon*>(this)) ? Params.Take<int32_t>(L"ReturnValue") : -1;
}

void AFortWeapon::ModAmmo(int32_t AmmoDelta)
{
    if (Finder::ResolveWeaponAmmoLive(Member_AmmoCount.GetOffsetChecked(), Member_ItemEntryGuid.GetOffsetChecked()))
    {
        CallVirtual<void>(this, Natives::AFortWeapon_ModAmmoIndex, AmmoDelta);
    }
}

bool AFortWeapon::TryReloadAmmo()
{
    return Natives::AFortWeapon_TryReloadAmmoIndex >= 0 && CallVirtual<bool>(this, Natives::AFortWeapon_TryReloadAmmoIndex);
}

bool AFortWeapon::TryReloadAmmoFromAbility()
{
#if WITH_SERVER_CODE
    // Best guess: every build has "return false" here (13.00 0x904B70, 13.20 0x908CE0, 21.40 0x14B341C60). Its one caller
    // on 13.00, GA_SpyTech_Passive_ReloadUnequippedWeapon (Spy Games' Bolt Action Sniper Rifle +, "can reload while not
    // being held"), calls it on the PrevWeapon of the pawn's OnWeaponEquippedDelegate and drops the answer. Epic's intact
    // TryReloadAmmo is the whole reload: reserve, reload type, inventory and the item's LoadedAmmo.
    const int32_t Before = AmmoCount;
    const bool bReloaded = Role == ROLE_Authority && TryReloadAmmo();
    UE_LOG(LogFortWeapon, Log, TEXT("TryReloadAmmoFromAbility: %s, magazine %d -> %d"), *GetName(), Before, static_cast<int32_t>(AmmoCount));
    return bReloaded;
#else
    return false;
#endif
}

DEFINE_FUNCTION(AFortWeapon::execTryReloadAmmoFromAbility)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<bool*>(RESULT_PARAM) = static_cast<AFortWeapon*>(Context)->TryReloadAmmoFromAbility();
    P_NATIVE_END;
}

#if WITH_SERVER_CODE
// The abilities behind the handles, through the build's own UAbilitySystemComponent::ClearAbility (14.10 0x9F4BE0): it runs
// for each ability a set gave, so the handles go in as a set's.
static void ClearAbilities(UAbilitySystemComponent* AbilitySystemComponent, const TArray<FGameplayAbilitySpecHandle>& Handles)
{
    // A weapon that goes with its pawn finds the pawn's component pending kill: the abilities go with it, and
    // UnequipAbilitySet (14.10 0x1BE7AC0) only warns that the handle is invalid.
    if (Handles.Num() == 0 || AbilitySystemComponent->IsPendingKill())
    {
        return;
    }
    UScriptStruct* const HandleStruct = FFortAbilitySetHandle::StaticStruct();
    TArray<uint8_t> Storage;
    Storage.AddZeroed(HandleStruct->GetStructureSize());
    HandleStruct->InitializeStruct(Storage.GetData());
    FFortAbilitySetHandle& SetHandle = *reinterpret_cast<FFortAbilitySetHandle*>(Storage.GetData());
    SetHandle.TargetAbilitySystemComponent = TWeakObjectPtr<UAbilitySystemComponent>(AbilitySystemComponent);
    SetHandle.GrantedAbilityHandles = Handles;
    UFortKismetLibrary::UnequipFortAbilitySet(SetHandle);
    HandleStruct->DestroyStruct(Storage.GetData());
}
#endif

bool AFortWeapon::ShouldRemoveGrantedAbilities(EFortWeaponAbilityRemovalReason Reason) const
{
    const EFortWeaponAbilityRemovalPolicy Policy = (&GetMember_GrantedAbilityRemovalPolicy())[Reason];
    if (Policy == EFortWeaponAbilityRemovalPolicy::GetRemove() || Policy == EFortWeaponAbilityRemovalPolicy::GetPersist())
    {
        return Policy == EFortWeaponAbilityRemovalPolicy::GetRemove();
    }
    // GameDefault: 14.00's rule (OnUnEquip 0x2D01DA0), all or nothing. A weapon put away in Battle Royale keeps everything
    // until it is destroyed, unless it has equipped abilities or sets: then its primary, secondary, reload and impact
    // abilities go with them, and OnEquip gives all of them again. Save the World takes everything each time.
    return !(Reason == EFortWeaponAbilityRemovalReason::GetUnequipped()) || !AFortGameModeAthena::GetCurrent(this)
        || EquippedAbilityHandles.Num() > 0 || EquippedAbilitySetHandles.Num() > 0;
}

void AFortWeapon::RemoveGrantedAbilities(EFortWeaponAbilityRemovalReason Reason)
{
#if WITH_SERVER_CODE
    // 14.00's body (CL-14211474 0x2D06E90).
    APawn* const Pawn = Instigator;
    if (Role != ROLE_Authority || !WeaponData || !Pawn || !Pawn->IsA(AFortPawn::StaticClass()) || !ShouldRemoveGrantedAbilities(Reason))
    {
        return;
    }
    UAbilitySystemComponent* const AbilitySystemComponent = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Pawn);
    if (!AbilitySystemComponent)
    {
        return;
    }
    TArray<FGameplayAbilitySpecHandle> Handles;
    for (FGameplayAbilitySpecHandle* const Handle : { &GetMember_PrimaryAbilitySpecHandle(), &GetMember_SecondaryAbilitySpecHandle(), &GetMember_ReloadAbilitySpecHandle(), &GetMember_ImpactAbilitySpecHandle() })
    {
        if (Handle->IsValid())
        {
            Handles.Add(*Handle);
            // OnEquip gives an ability again only where its handle is unset.
            *Handle = FGameplayAbilitySpecHandle();
        }
    }
    TArray<FGameplayAbilitySpecHandle>& EquippedHandles = EquippedAbilityHandles;
    for (const FGameplayAbilitySpecHandle& Handle : EquippedHandles)
    {
        if (Handle.IsValid())
        {
            Handles.Add(Handle);
        }
    }
    EquippedHandles.Empty();
    if (UFortAdvancedMeleeComponent::StaticClass() && UFortAdvancedMeleeComponent::HasFightListHandles())
    {
        for (UActorComponent* const Component : GetComponentsByClass(UFortAdvancedMeleeComponent::StaticClass()))
        {
            TArray<FGameplayAbilitySpecHandle>& FightListHandles = static_cast<UFortAdvancedMeleeComponent*>(Component)->FightListHandles;
            for (const FGameplayAbilitySpecHandle& Handle : FightListHandles)
            {
                Handles.Add(Handle);
            }
            FightListHandles.Empty();
        }
    }
    ClearAbilities(AbilitySystemComponent, Handles);
    TStructArray<FFortAbilitySetHandle>& SetHandles = EquippedAbilitySetHandles;
    const int32_t NumSets = SetHandles.Num();
    for (int32_t Index = 0; Index < NumSets; ++Index)
    {
        // 14.00 asks each handle this first (0x9706E0).
        const TWeakObjectPtr<UAbilitySystemComponent>& Target = SetHandles[Index].TargetAbilitySystemComponent;
        if (Target.IsValid())
        {
            UFortKismetLibrary::UnequipFortAbilitySet(SetHandles[Index]);
        }
    }
    SetHandles.Empty();
    if (Handles.Num() > 0 || NumSets > 0)
    {
        static bool bLogged = false;
        if (!bLogged)
        {
            bLogged = true;
            UE_LOG(LogFortWeapon, Log, TEXT("RemoveGrantedAbilities: %s (%s) takes %d abilities and %d ability sets from %s (logged once)"), *GetName(), *Reason.ToString(), Handles.Num(), NumSets, *Pawn->GetName());
        }
    }
#endif
}

void AFortWeapon::OnUnEquipRemoveAbilities(AFortWeapon* This)
{
    ClearMobileProjectileTrajectory(This);
    AFortPawn* const Pawn = Cast<AFortPawn>(static_cast<APawn*>(This->Instigator));
    if (!HandleOwnerWeaponUnEquippedFunction || !Pawn || This->Role != ROLE_Authority || This->bActorIsBeingDestroyed)
    {
        This->RemoveGrantedAbilities(EFortWeaponAbilityRemovalReason::GetUnequipped());
        return;
    }
    if (!This->ShouldRemoveGrantedAbilities(EFortWeaponAbilityRemovalReason::GetUnequipped()))
    {
        return;
    }
    // The pawn broadcasts OnWeaponUnEquippedDelegate right after this (14.60 CL-14786821, EquipWeapon 0x2AD4880 and
    // UnEquipWeapon 0x2AF2CA0), before the next weapon's OnEquip, and the abilities have to hear it first: one that isn't
    // active is pending kill once cleared (OnRemoveAbility 0xA5A6B0). Iron Man's repulsors end their hover there
    // (GA_HighTower_Tomato_Repulsors_Boost's UnEquippedRemoveGE); without it the low gravity stayed on after a swap
    // (#1310). Bound last, so it runs after theirs. Best guess: 21.40's RemoveGrantedAbilities (0x14B333790) has no
    // caller left that would show Epic's order.
    FMulticastScriptDelegate& Unequipped = Pawn->OnWeaponUnEquippedDelegate;
    Unequipped.RemoveDynamic(This, HandleOwnerWeaponUnEquippedFunction->GetFName());
    Unequipped.AddDynamic(This, HandleOwnerWeaponUnEquippedFunction->GetFName());
    // One way of putting a weapon away doesn't broadcast (14.60 0x2B2E000).
    const FWeakObjectPtr WeakWeapon(This);
    This->GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakWeapon]()
    {
        AFortWeapon* const Weapon = static_cast<AFortWeapon*>(WeakWeapon.Get());
        AFortPawn* const Owner = Weapon ? Cast<AFortPawn>(static_cast<APawn*>(Weapon->Instigator)) : nullptr;
        if (Owner && static_cast<FMulticastScriptDelegate&>(Owner->OnWeaponUnEquippedDelegate).IsAlreadyBound(Weapon, HandleOwnerWeaponUnEquippedFunction->GetFName()))
        {
            Weapon->HandleOwnerWeaponUnEquipped();
        }
    }));
}

DEFINE_FUNCTION(AFortWeapon::execHandleOwnerWeaponUnEquipped)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortWeapon*>(Context)->HandleOwnerWeaponUnEquipped();
    P_NATIVE_END;
}

void AFortWeapon::HandleOwnerWeaponUnEquipped()
{
#if WITH_SERVER_CODE
    if (AFortPawn* const Pawn = Cast<AFortPawn>(static_cast<APawn*>(Instigator)))
    {
        static_cast<FMulticastScriptDelegate&>(Pawn->OnWeaponUnEquippedDelegate).RemoveDynamic(this, HandleOwnerWeaponUnEquippedFunction->GetFName());
        // In hand again since (the next tick's call only): OnEquip kept the abilities it found.
        if (static_cast<AFortWeapon*>(Pawn->CurrentWeapon) == this)
        {
            return;
        }
    }
    RemoveGrantedAbilities(EFortWeaponAbilityRemovalReason::GetUnequipped());
#endif
}

void AFortWeapon::EndPlayRemoveAbilities(AFortWeapon* This)
{
    ClearMobileProjectileTrajectory(This);
    // 14.00 asks for EEndPlayReason::Destroyed, which this call isn't given.
    if (This->bActorIsBeingDestroyed)
    {
        This->RemoveGrantedAbilities(EFortWeaponAbilityRemovalReason::GetEndPlay());
    }
}

void AFortWeapon::HookAbilityRemoval()
{
#if WITH_SERVER_CODE
    // 14.10 (CL-14312695) compiled the removal of a weapon's abilities out of OnUnEquip (0x2DA8680, slot 0xF1) and EndPlay
    // (0x2D91520, slot 0x67) with no call left, while OnEquip (0x2DA5C50) still gives them: they stayed on the pawn after the
    // weapon was put away, dropped or destroyed, and each weapon added its own. 14.00 has one function in both places
    // (0x2D06E90), which clears the mobile trajectory first; 14.10 keeps that half (0x2D8C480), called from the same two
    // places and nowhere else, so the removal follows it there. What replaced bRemoveAbilitiesWhenRemovedFromInventory is
    // GrantedAbilityRemovalPolicy, which only PostLoad (0x2DABB60) touches. Its RemovedFromInventory has no place of its own
    // here: 14.00 had none either, the weapon is destroyed then.
    if (!StaticClass() || !Member_GrantedAbilityRemovalPolicy.IsAvailable() || ClearMobileProjectileTrajectory)
    {
        return;
    }
    if (!Member_PrimaryAbilitySpecHandle.IsAvailable() || !Member_SecondaryAbilitySpecHandle.IsAvailable() || !Member_ReloadAbilitySpecHandle.IsAvailable() || !Member_ImpactAbilitySpecHandle.IsAvailable()
        || !Member_EquippedAbilityHandles.IsAvailable() || !Member_EquippedAbilitySetHandles.IsAvailable() || !FFortAbilitySetHandle::StaticStruct() || !FFortAbilitySetHandle::HasGrantedAbilityHandles()
        || !UFortKismetLibrary::FindStaticFunction_UnequipFortAbilitySet() || !AActor::HasActorIsBeingDestroyed())
    {
        UE_LOG(LogFortWeapon, Error, TEXT("Finder: AFortWeapon's ability removal is stripped and not restored (a member is missing)"));
        return;
    }
    // EndPlay is the one AActor virtual AFortWeapon overrides that calls a function reading PrimaryAbilitySpecHandle. Where
    // that function reads EquippedAbilityHandles too, it is 14.00's and still does the work.
    void** const VTable = *reinterpret_cast<void***>(StaticClass()->GetDefaultObject());
    void** const ActorVTable = *reinterpret_cast<void***>(AActor::StaticClass()->GetDefaultObject());
    constexpr int32_t MaxActorSlots = 0xA0;
    TSet<uintptr_t> Seen;
    uintptr_t EndPlayCall = 0;
    uintptr_t Trajectory = 0;
    int32_t Matches = 0;
    for (int32_t Index = 0; Index < MaxActorSlots; ++Index)
    {
        const uintptr_t Function = reinterpret_cast<uintptr_t>(VTable[Index]);
        if (VTable[Index] == ActorVTable[Index] || Function < Finder::TextBegin() || Function >= Finder::TextEnd() || Seen.Contains(Function))
        {
            continue;
        }
        Seen.Add(Function);
        for (const auto& [Call, Target] : Finder::DecodedDirectCalls(Function))
        {
            if (Seen.Contains(Target))
            {
                continue;
            }
            Seen.Add(Target);
            if (Finder::ReadsMemberAt(Target, Member_PrimaryAbilitySpecHandle.GetOffsetChecked()))
            {
                EndPlayCall = Call;
                Trajectory = Target;
                ++Matches;
            }
        }
    }
    const auto Calls = Trajectory ? Finder::CallsTo(Trajectory, false) : decltype(Finder::CallsTo(0, false))();
    if (Matches != 1 || Calls.size() != 2 || (Calls[0] != EndPlayCall && Calls[1] != EndPlayCall))
    {
        UE_LOG(LogFortWeapon, Error, TEXT("Finder: AFortWeapon's ability removal is stripped and not restored (%d candidates, %d calls)"), Matches, static_cast<int32_t>(Calls.size()));
        return;
    }
    if (Finder::ReadsMemberAt(Trajectory, Member_EquippedAbilityHandles.GetOffsetChecked()))
    {
        return;
    }
    const uintptr_t OnUnEquipCall = Calls[0] == EndPlayCall ? Calls[1] : Calls[0];
    if (AFortPawn::HasOnWeaponUnEquippedDelegate())
    {
        HandleOwnerWeaponUnEquippedFunction = StaticClass()->AddNativeFunction(L"HandleOwnerWeaponUnEquipped", &execHandleOwnerWeaponUnEquipped);
    }
    ClearMobileProjectileTrajectory = reinterpret_cast<decltype(ClearMobileProjectileTrajectory)>(Trajectory);
    const bool bOnUnEquip = Hooks::RedirectCall(L"AFortWeapon::OnUnEquip RemoveGrantedAbilities", reinterpret_cast<uint8_t*>(OnUnEquipCall), reinterpret_cast<void*>(&OnUnEquipRemoveAbilities));
    const bool bEndPlay = Hooks::RedirectCall(L"AFortWeapon::EndPlay RemoveGrantedAbilities", reinterpret_cast<uint8_t*>(EndPlayCall), reinterpret_cast<void*>(&EndPlayRemoveAbilities));
    UE_LOG(LogFortWeapon, Log, TEXT("Finder: AFortWeapon's ability removal is stripped, restored in OnUnEquip (0x%llX: %s) and EndPlay (0x%llX: %s)"),
        static_cast<unsigned long long>(OnUnEquipCall - Finder::ImageBase()), bOnUnEquip ? TEXT("yes") : TEXT("no"), static_cast<unsigned long long>(EndPlayCall - Finder::ImageBase()), bEndPlay ? TEXT("yes") : TEXT("no"));
#endif
}

void AFortWeapon::InitAlterationAbilities()
{
#if WITH_SERVER_CODE
    // 13.00's body (CL-13649278 0x2ADE470): each perk's set, with the weapon as its source, kept with the sets OnEquip gave,
    // so they are taken back with them.
    APawn* const Pawn = Instigator;
    const TArray<UFortAlterationItemDefinition*>& Alterations = AppliedAlterations;
    if (Role != ROLE_Authority || !Pawn || !WeaponData || !bInitializedWeaponItem || Alterations.Num() == 0)
    {
        return;
    }
    // 13.00 keeps this in an unreflected bit beside bInitializedWeaponItem. A weapon that kept its sets while it was put away
    // has more of them than OnEquip gives, which is the definition's own one.
    TStructArray<FFortAbilitySetHandle>& SetHandles = EquippedAbilitySetHandles;
    UFortWeaponItemDefinition* const Definition = WeaponData;
    if (SetHandles.Num() > (Definition->EquippedAbilitySet.LoadSynchronous() ? 1 : 0))
    {
        return;
    }
    static UClass* const InterfaceClass = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilitySystemInterface");
    void* const Interface = InterfaceClass ? Natives::UObject_GetInterfaceAddress(Pawn, InterfaceClass) : nullptr;
    if (!Interface)
    {
        return;
    }
    int32_t NumGiven = 0;
    for (UFortAlterationItemDefinition* const Alteration : Alterations)
    {
        UFortAbilitySet* const AbilitySet = Alteration ? Alteration->AlterationAbilitySet.LoadSynchronous() : nullptr;
        if (!AbilitySet)
        {
            continue;
        }
        FFortAbilitySetHandle& Handle = SetHandles.AddDefaulted();
        UFortKismetLibrary::EquipFortAbilitySet(TScriptInterface<IAbilitySystemInterface>(Pawn, static_cast<IAbilitySystemInterface*>(Interface)), AbilitySet, this, Handle);
        ++NumGiven;
    }
    static int32_t NumLogged = 0;
    if (NumGiven > 0 && NumLogged < 10)
    {
        ++NumLogged;
        UE_LOG(LogFortWeapon, Log, TEXT("InitAlterationAbilities: %s gives %s the ability sets of %d of its %d perks (first 10 logged)"), *GetName(), *Pawn->GetName(), NumGiven, Alterations.Num());
    }
#endif
}

bool AFortWeapon::OnEquipInitAlterationAbilities(AFortWeapon* This)
{
    This->InitAlterationAbilities();
    return OnEquipAfterAlterations(This);
}

void* AFortWeapon::InitWeaponInitAlterationAbilities(AFortWeapon* This)
{
    // Equipped before it had its item, which it takes once its data is loaded. The build still asks for the pawn's
    // CurrentWeapon here (15.10 0x2F4ABB9), for a log line.
    AFortPawn* const Pawn = Cast<AFortPawn>(static_cast<APawn*>(This->Instigator));
    if (Pawn && Pawn->CurrentWeapon == This)
    {
        This->InitAlterationAbilities();
    }
    return InitWeaponAfterAlterations(This);
}

void AFortWeapon::HookInitAlterationAbilities()
{
#if WITH_SERVER_CODE
    // 13.40 (CL-14113327) to 15.10 compiled the perks' ability sets out of OnEquip (13.40 0x2C8D331, 15.10 0x2F51702) and
    // InitWeapon (13.00 0x2ADEFA9, 15.10 0x2F4AB92), whichever comes last: a weapon's perks were shown and did
    // nothing. The code around them is all still there, so the next call in each gives them first.
    // A placed trap's (15.10 0x23E18F0) and a defender's own are the game's.
    if (!StaticClass() || !UFortAlterationItemDefinition::StaticClass() || !Member_bInitializedWeaponItem.IsAvailable() || OnEquipAfterAlterations)
    {
        return;
    }
    uintptr_t OnEquipCall = 0;
    uintptr_t InitializeCall = 0;
    if (!Finder::FindStrippedWeaponAlterationsCalls(Member_bInitializedWeaponItem.GetOffsetChecked(), OnEquipCall, InitializeCall))
    {
        return;
    }
    if (!Natives::UObject_GetInterfaceAddress)
    {
        Finder::ResolveSpottingLive(FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortSpottableActorInterface"));
    }
    if (!Member_AppliedAlterations.IsAvailable() || !UFortWeaponItemDefinition::HasEquippedAbilitySet() || !Member_EquippedAbilitySetHandles.IsAvailable() || !UFortAlterationItemDefinition::HasAlterationAbilitySet() || !FFortAbilitySetHandle::StaticStruct()
        || !UFortKismetLibrary::FindStaticFunction_EquipFortAbilitySet() || !Natives::UObject_GetInterfaceAddress || !AFortPawn::HasCurrentWeapon())
    {
        UE_LOG(LogFortWeapon, Error, TEXT("Finder: AFortWeapon's perks are stripped and not restored (a member is missing)"));
        return;
    }
    OnEquipAfterAlterations = reinterpret_cast<decltype(OnEquipAfterAlterations)>(Finder::RelativeTarget(OnEquipCall, 1, 5));
    InitWeaponAfterAlterations = reinterpret_cast<decltype(InitWeaponAfterAlterations)>(Finder::RelativeTarget(InitializeCall, 1, 5));
    const bool bOnEquip = Hooks::RedirectCall(L"AFortWeapon::OnEquip InitAlterationAbilities", reinterpret_cast<uint8_t*>(OnEquipCall), reinterpret_cast<void*>(&OnEquipInitAlterationAbilities));
    const bool bInitialize = Hooks::RedirectCall(L"AFortWeapon::InitWeapon InitAlterationAbilities", reinterpret_cast<uint8_t*>(InitializeCall), reinterpret_cast<void*>(&InitWeaponInitAlterationAbilities));
    UE_LOG(LogFortWeapon, Log, TEXT("Finder: AFortWeapon's perks are stripped, restored in OnEquip (0x%llX: %s) and InitWeapon (0x%llX: %s)"),
        static_cast<unsigned long long>(OnEquipCall - Finder::ImageBase()), bOnEquip ? TEXT("yes") : TEXT("no"), static_cast<unsigned long long>(InitializeCall - Finder::ImageBase()), bInitialize ? TEXT("yes") : TEXT("no"));
#endif
}

void AFortWeapon::HookNatives()
{
#if WITH_SERVER_CODE
    HookAbilityRemoval();
    HookInitAlterationAbilities();
    // Its exec is shared with other stubs, so the UFunction gets its own native.
    UFunction* const Function = FindStaticFunction_TryReloadAmmoFromAbility();
    if (!Function || !Finder::ExecRunsStub(Function))
    {
        return;
    }
    if (!Member_AmmoCount.IsAvailable() || !Finder::ResolveTryReloadAmmo(FindStaticFunction_Reload(), Member_AmmoCount.GetOffsetChecked()) || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        UE_LOG(LogFortWeapon, Error, TEXT("Finder: AFortWeapon::TryReloadAmmoFromAbility is stripped and not restored"));
        return;
    }
    Function->SetNativeFunc(&execTryReloadAmmoFromAbility);
    UE_LOG(LogFortWeapon, Log, TEXT("Finder: AFortWeapon::TryReloadAmmoFromAbility is stripped, restored (native)"));
#endif
}

void AFortWeapon::DestroyedDueToDurability()
{
    if (Natives::AFortWeapon_DestroyedDueToDurabilityIndex >= 0)
    {
        CallVirtual<void>(this, Natives::AFortWeapon_DestroyedDueToDurabilityIndex);
    }
}

// 1.7.2 renamed bPendingDestroyDueToDurability to bPendingDestroyDueToDurabilityOrStackCount (same place and bit).
Reflection::FMemberInfo& AFortWeapon::PendingDestroyDueToDurabilityMember()
{
    return Member_bPendingDestroyDueToDurability.IsAvailable() ? Member_bPendingDestroyDueToDurability : Member_bPendingDestroyDueToDurabilityOrStackCount;
}

bool AFortWeapon::IsPendingDestroyDueToDurability() const
{
    return Reflection::GetBoolMember(this, PendingDestroyDueToDurabilityMember());
}

void AFortWeapon::SetPendingDestroyDueToDurability()
{
    Reflection::SetBoolMember(this, PendingDestroyDueToDurabilityMember(), true);
}

bool AFortWeapon::HandlePendingDestroy()
{
    return Natives::AFortWeapon_HandlePendingDestroy && Natives::AFortWeapon_HandlePendingDestroy(this);
}

ptrdiff_t AFortWeapon::ItemEntryGuidOffset()
{
    return Member_ItemEntryGuid.GetOffsetChecked();
}

ptrdiff_t AFortWeapon::PendingDestroyDueToDurabilityOffset()
{
    Reflection::FMemberInfo& Member = PendingDestroyDueToDurabilityMember();
    return Member.IsAvailable() ? Member.GetOffsetChecked() : -1;
}

uint8_t AFortWeapon::PendingDestroyDueToDurabilityMask()
{
    Reflection::FMemberInfo& Member = PendingDestroyDueToDurabilityMember();
    return Member.IsAvailable() ? Member.GetFieldMask() : 0;
}

void AFortWeap_EditingTool::SetEditActor(ABuildingSMActor* NewEditActor)
{
    // The edit tool's SetEditActor (1.8.1 0x943040, 1.8 0x939510): on the server, the piece it edits, then
    // OnRep_EditActor, the native its exec jumps to.
    if (Role == ROLE_Authority)
    {
        EditActor = NewEditActor;
        Reflection::FParams Params(StaticFunction_OnRep_EditActor());
        Params.Call(this);
    }
}
