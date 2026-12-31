#include "pch.h"
#include "Abilities/FortGameplayAbility.h"
#include "Athena/FortAthenaVehicle.h"
#include "Finder.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "Vehicles/FortVehicleSeatWeaponComponent.h"
#include "Weapons/FortWeapon.h"

#include <format>
#include <string>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortAbility, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortAbility)

// Epic's GetActivatingPawn is native C++ (Cast<AFortPawn>(CurrentActorInfo->AvatarActor)), so it's called directly
// where the Finder found it (Natives::UFortGameplayAbility_GetActivatingPawn, HookNatives). The UFunction is only the
// fallback: UObject::ProcessEvent returns without running anything on a pending-kill object (7.00 0x19A25C0 tests the
// FUObjectItem's PendingKill bit first), and an ability can be that by the time its EndAbility cleanup runs
// (UAbilitySystemComponent::NotifyAbilityEnded, inside Super::EndAbility, marks an InstancedPerExecution instance
// pending kill; the cleanup comes after it, 7.00 0x9E8312). Then RemoveAbilityWeapon found no pawn when the turret or
// the X-4 Stormwing was left, and the player kept the turret camera with nothing put back in their hands.
AFortPawn* UFortGameplayAbility::GetActivatingPawn() const
{
    if (Natives::UFortGameplayAbility_GetActivatingPawn)
    {
        return Natives::UFortGameplayAbility_GetActivatingPawn(reinterpret_cast<const UGameplayAbility*>(this));
    }
    Reflection::FParams Params(StaticFunction_GetActivatingPawn());
    return Params.Call(const_cast<UFortGameplayAbility*>(this)) ? Params.Take<AFortPawn*>(L"ReturnValue") : nullptr;
}

bool UFortGameplayAbility::BP_GetGameplayEffectContainer(const FGameplayTag& ApplicationTag, void* OutContainer) const
{
    UFunction* Function = FindStaticFunction_BP_GetGameplayEffectContainer();
    UScriptStruct* ContainerStruct = FFortGameplayEffectContainer::StaticStruct();
    if (!Function || !ContainerStruct || !OutContainer)
    {
        return false;
    }
    Reflection::FParams Params(Function, true);
    if (!Params.Set(L"ApplicationTag", ApplicationTag) || !Params.Call(const_cast<UFortGameplayAbility*>(this)))
    {
        return false;
    }
    const void* Found = Params.GetAddress(L"ReturnValue");
    if (!Found)
    {
        return false;
    }
    ContainerStruct->CopyScriptStruct(OutContainer, Found);
    return true;
}

bool FFortGameplayEffectContainer::HasEffectClasses()
{
    UScriptStruct* const Struct = StaticStruct();
    const UProperty* const Tag = Struct ? Struct->FindPropertyByName(FName(L"ApplicationTag", FNAME_Find)) : nullptr;
    UProperty* const Classes = Struct ? Struct->FindPropertyByName(FName(L"TargetGameplayEffectClasses", FNAME_Find)) : nullptr;
    const UProperty* const Inner = Classes && Classes->GetClass()->HasAnyCastFlag(CASTCLASS_UArrayProperty) ? static_cast<UArrayProperty*>(Classes)->Inner : nullptr;
    // 8.51 and 10.40: +0x0 the tag, +0x28 the array, its inner a UClassProperty.
    return Tag && Tag->ElementSize == sizeof(FGameplayTag) && Inner && Inner->ElementSize == sizeof(UClass*) && Inner->GetClass()->HasAnyCastFlag(CASTCLASS_UClassProperty);
}

FName UFortGameplayAbility::FindExplosionDamageTag() const
{
    // GA_Athena_Grenade_WithTrajectory (10.40): Abilities.generic.GenericProjectile.Explode (its EC_DefaultExplosion) with
    // GE_Damage_Explosive_LineOfSight and GE_Impulse, then ...Explode.Additional. An impulse or shockwave grenade's has
    // the impulse alone, a boogie bomb's the dance.
    const UProperty* Property = StaticClass()->FindPropertyByName(FName(L"EffectContainers", FNAME_Find));
    if (!Property || !FFortGameplayEffectContainer::HasEffectClasses())
    {
        return FName();
    }
    for (int32_t ContainerIndex = 0; ContainerIndex < Property->ArrayDim; ++ContainerIndex)
    {
        const FFortGameplayEffectContainer& Container = *Property->ContainerPtrToValuePtr<FFortGameplayEffectContainer>(this, ContainerIndex);
        const FGameplayTag& Tag = Container.ApplicationTag;
        if (!Tag.IsValid() || !Tag.TagName.ToString().Contains(L"Explode") || Tag.TagName.ToString().EndsWith(L"Additional") || Container.TargetSelection.List.Num() == 0)
        {
            continue;
        }
        for (UClass* EffectClass : static_cast<const TArray<UClass*>&>(Container.TargetGameplayEffectClasses))
        {
            if (EffectClass && EffectClass->GetName().Contains(L"Damage"))
            {
                return Tag.TagName;
            }
        }
    }
    return FName();
}

int32_t UFortGameplayAbility::IncludeEnemyTargets()
{
    // EffectContainers is a fixed array: its property says how many there are and how far apart.
    const UProperty* Property = StaticClass()->FindPropertyByName(FName(L"EffectContainers", FNAME_Find));
    if (!Property)
    {
        return 0;
    }

    int32_t Changed = 0;
    for (int32_t ContainerIndex = 0; ContainerIndex < Property->ArrayDim; ++ContainerIndex)
    {
        FFortGameplayEffectContainer& Container = *Property->ContainerPtrToValuePtr<FFortGameplayEffectContainer>(this, ContainerIndex);
        TStructArray<FFortAbilityTargetSelection>& Selections = Container.TargetSelection.List;
        for (int32_t SelectionIndex = 0; SelectionIndex < Selections.Num(); ++SelectionIndex)
        {
            FFortTargetFilter& Filter = Selections[SelectionIndex].TargetFilter;
            if (Filter.bExcludePawnEnemies)
            {
                Filter.bExcludePawnEnemies = false;
                ++Changed;
            }
        }
    }
    return Changed;
}

TWeakObjectPtr<UFortWorldItem>& UFortGameplayAbility::GetAbilityGrantedWeaponItem() const
{
    const ptrdiff_t Offset = Member_SmallPreviewImageOverride.GetOffsetChecked() + sizeof(UTexture2D*);
    return *reinterpret_cast<TWeakObjectPtr<UFortWorldItem>*>(reinterpret_cast<uintptr_t>(this) + Offset);
}

TWeakObjectPtr<AFortWeapon>* UFortGameplayAbility::GetAbilityGrantedWeapon() const
{
    const ptrdiff_t Offset = Natives::UFortGameplayAbility_AbilityGrantedWeapon;
    return Offset > 0 ? reinterpret_cast<TWeakObjectPtr<AFortWeapon>*>(reinterpret_cast<uintptr_t>(this) + Offset) : nullptr;
}

void UFortGameplayAbility::EquipAbilityWeapon(UFortWeaponItemDefinition* WeaponDefinition, int32_t ItemLevel)
{
#if WITH_SERVER_CODE
    AFortPawn* Pawn = GetActivatingPawn();
    if (!Pawn || Pawn->Role != ROLE_Authority || !WeaponDefinition)
    {
        return;
    }

    AFortPlayerController* PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(Pawn->Controller)));
    AFortInventory* Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    if (!Inventory)
    {
        return;
    }

    UFortWorldItem* WorldItem = Cast<UFortWorldItem>(WeaponDefinition->CreateTemporaryItemInstanceBP(1, ItemLevel));
    if (!WorldItem)
    {
        return;
    }

    WorldItem->SetOwningControllerForTemporaryItem(PlayerController);

    // A player in a mounted turret couldn't fire it (#461). The weapon gets its magazine from its item: on the server,
    // AFortWeapon sets AmmoCount (+0x794) to the world item's GetLoadedAmmo (6.31 0x1457650, the item's slot 0x67). A
    // new item's magazine is empty (#85), so this item came with none. MountedTurret_Weapon is meant to stay loaded:
    // ClipSize 1,000,000, InitialClips 1, no ReloadAbility, and AmmoInfinite as its AmmoData, which no player carries.
    // So it could neither fire nor reload. The item is loaded before it goes into the inventory, so the replicated
    // entry has the rounds too. Melee and other non-ranged ability weapons are left as they are.
    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    ItemEntry.LoadFullClip();
    Inventory->AddWorldItem(WorldItem);
    GetAbilityGrantedWeaponItem() = TWeakObjectPtr<UFortWorldItem>(WorldItem);

    const FGuid ItemGuid = ItemEntry.ItemGuid;
    AFortWeapon* Weapon = Pawn->EquipWeaponDefinition(WeaponDefinition, ItemGuid);
    // The weapon too (AbilityGrantedWeapon), which the build's EndAbility cleanup gives its lifespan when the ability ends.
    if (TWeakObjectPtr<AFortWeapon>* GrantedWeapon = Weapon ? GetAbilityGrantedWeapon() : nullptr)
    {
        *GrantedWeapon = TWeakObjectPtr<AFortWeapon>(Weapon);
    }
    UE_LOG(LogFortAbility, Log, TEXT("Ability weapon: %s gives %s %s (%d rounds loaded)%s"), *GetName(), *Pawn->GetName(), *WeaponDefinition->GetName(),
        static_cast<int32_t>(ItemEntry.LoadedAmmo), Weapon ? L"" : L", but the pawn equipped nothing");
#endif
}

// The X-4 Stormwing's guns stayed in the player's view after they got out (#480: the camera stayed the plane gun's,
// B_Ranged_Dual_Generic_FerretVehicle's CameraBase3PClass Athena_PlayerCameraModeMountedTurret). GA_FerretVehicleWeapon
// gives them with EquipAbilityWeapon and its EndAbility takes them back, as the mounted turret's ability does (#461).
// The game's own EndAbility cleanup (7.00 0x9ECFE0, 7.10 0x9FE9D0, run right after this) shows Epic's order: the held
// weapon goes through the pawn's RemoveAbilityWeapon (7.00 slot 0x1CF: out of CurrentWeaponList, UnEquip, CurrentWeapon
// cleared), a server-only step that is stripped (a return-zero stub, 7.00 0x2A0730 / 7.10 0x2A7140, called with the
// player controller), the item leaves the inventory (the controller's RemoveInventoryItem, bForceRemoval), and then the
// weapon in AbilityGrantedWeapon gets SetLifeSpan(3.0) (vtable +0x358): it isn't destroyed there and then. Core used to
// destroy it at once, before the client had swapped to the weapon put back in its hands, and never set
// AbilityGrantedWeapon. Where the cleanup reads AbilityGrantedWeapon (Natives::UFortGameplayAbility_AbilityGrantedWeapon,
// HookNatives), the weapon is now left to that lifespan; elsewhere it is destroyed as before.
void UFortGameplayAbility::RemoveAbilityWeapon()
{
#if WITH_SERVER_CODE
    UFortWorldItem* WorldItem = GetAbilityGrantedWeaponItem().Get();
    AFortPawn* Pawn = WorldItem ? GetActivatingPawn() : nullptr;
    if (!Pawn || Pawn->Role != ROLE_Authority)
    {
        if (WorldItem)
        {
            UE_LOG(LogFortAbility, Warning, TEXT("Ability weapon: %s ends with %s granted but no pawn with authority to take it from (%s; the ability is %spending kill, GetActivatingPawn %s)"),
                *GetName(), *WorldItem->GetName(), Pawn ? L"the pawn isn't the authority" : L"no pawn", IsPendingKill() ? L"" : L"not ",
                Natives::UFortGameplayAbility_GetActivatingPawn ? L"called directly" : L"through ProcessEvent");
        }
        return;
    }

    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    const FGuid ItemGuid = ItemEntry.ItemGuid;
    const bool bLifespanByCleanup = GetAbilityGrantedWeapon() != nullptr;
    TArray<AFortWeapon*>& Weapons = Pawn->CurrentWeaponList;
    for (int32_t Index = 0; Index < Weapons.Num(); ++Index)
    {
        AFortWeapon* Weapon = Weapons[Index];
        if (Weapon && Weapon->ItemEntryGuid == ItemGuid)
        {
            const bool bHeld = static_cast<AFortWeapon*>(Pawn->CurrentWeapon) == Weapon;
            Pawn->RemoveAbilityWeapon(Weapon, !bLifespanByCleanup);
            AFortWeapon* Held = static_cast<AFortWeapon*>(Pawn->CurrentWeapon);
            UE_LOG(LogFortAbility, Log, TEXT("Ability weapon: %s takes %s from %s (%s; %s)"), *GetName(), *Weapon->GetName(), *Pawn->GetName(),
                bHeld ? *FString::Printf(TEXT("it was in hand, %s is now"), Held ? *Held->GetName() : TEXT("nothing")) : TEXT("it wasn't in hand"),
                bLifespanByCleanup ? L"EndAbility gives it its lifespan" : L"destroyed");
            return;
        }
    }
    UE_LOG(LogFortAbility, Warning, TEXT("Ability weapon: %s ends but %s has no weapon of its item %s (%d in its weapon list)"), *GetName(), *Pawn->GetName(),
        *WorldItem->GetName(), Weapons.Num());
#endif
}

DEFINE_FUNCTION(UFortGameplayAbility::execEquipAbilityWeapon)
{
    P_GET_OBJECT(UFortWeaponItemDefinition, Z_Param_WeaponDefinition);
    P_GET_PROPERTY(UIntProperty, Z_Param_ItemLevel);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortGameplayAbility*>(Context)->EquipAbilityWeapon(Z_Param_WeaponDefinition, Z_Param_ItemLevel);
    P_NATIVE_END;
}

// Save the World's R.O.S.I.E. (MountedTurret_STW_C) with War R.O.S.I.E.'s commander perk: its seat gives the normal gun
// (MountedTurret_Weapon_STW, the seat weapon component's), and GA_Trap_EnergyMountedTurret_STW, 0.1 s after the gunner got
// in, asks this for MountedTurret_EnergyWeapon_STW in seat 0. The only Blueprint caller on 11.01. The exec (11.01
// CL-9728272 0x1F30350) calls the shared empty function. Best guess: Epic's body hands the three parameters to the
// vehicle's SetVehicleSeatWeaponOverride, which takes the same three (IFortVehicleInterface slot 52);
// OnPawnExitSeat then takes the energy gun back as it does the normal one.
void UFortGameplayAbility::EquipVehicleWeapon(UFortWeaponItemDefinition* WeaponDefinition, int32_t SeatIndex, int32_t ItemLevel)
{
#if WITH_SERVER_CODE
    AFortPlayerPawn* const Pawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(GetActivatingPawn()));
    if (!Pawn || Pawn->Role != ROLE_Authority || !WeaponDefinition)
    {
        return;
    }
    AFortAthenaVehicle* const Vehicle = Cast<AFortAthenaVehicle>(reinterpret_cast<UObject*>(Pawn->GetVehicleActor()));
    UE_LOG(LogFortAbility, Log, TEXT("Vehicle weapon: %s asks for %s in seat %d of %s for %s"), *GetName(), *WeaponDefinition->GetName(), SeatIndex,
        Vehicle ? *Vehicle->GetName() : TEXT("no vehicle"), *Pawn->GetName());
    if (Vehicle)
    {
        Vehicle->SetVehicleSeatWeaponOverride(WeaponDefinition, SeatIndex, ItemLevel);
    }
#endif
}

DEFINE_FUNCTION(UFortGameplayAbility::execEquipVehicleWeapon)
{
    P_GET_OBJECT(UFortWeaponItemDefinition, Z_Param_WeaponDefinition);
    P_GET_PROPERTY(UIntProperty, Z_Param_SeatIndex);
    P_GET_PROPERTY(UIntProperty, Z_Param_ItemLevel);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortGameplayAbility*>(Context)->EquipVehicleWeapon(Z_Param_WeaponDefinition, Z_Param_SeatIndex, Z_Param_ItemLevel);
    P_NATIVE_END;
}

void UFortGameplayAbility::HookVehicleWeaponNative()
{
#if WITH_SERVER_CODE
    UFunction* const Function = FindStaticFunction_EquipVehicleWeapon();
    const uintptr_t Exec = Function ? reinterpret_cast<uintptr_t>(Function->GetNativeFunc()) : 0;
    bool bExecCallsStub = Finder::ExecHasNoBody(Function);
    for (const auto& [Site, Target] : Exec ? Finder::DecodedDirectCalls(Exec) : std::vector<std::pair<uintptr_t, uintptr_t>>{})
    {
        bExecCallsStub = bExecCallsStub || Finder::IsStubFunction(Target);
    }
    if (!bExecCallsStub)
    {
        return;
    }
    if (!UFortVehicleSeatWeaponComponent::HasSetVehicleSeatWeaponOverride() || AFortAthenaVehicle::OnExitVehicleSlot() < 0 || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        UE_LOG(LogFortAbility, Error, TEXT("Finder: UFortGameplayAbility::EquipVehicleWeapon is stripped and the seat weapon's SetVehicleSeatWeaponOverride wasn't found, so War R.O.S.I.E.'s turret keeps its normal gun"));
        return;
    }
    Function->SetNativeFunc(&execEquipVehicleWeapon);
    UE_LOG(LogFortAbility, Log, TEXT("Hook UFortGameplayAbility::EquipVehicleWeapon: native"));
#endif
}

void UFortGameplayAbility::HookNatives()
{
    if (UFunction* Function = StaticFunction_EquipAbilityWeapon(); Function && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        Function->SetNativeFunc(&execEquipAbilityWeapon);
        UE_LOG(LogFortAbility, Log, TEXT("Hook UFortGameplayAbility::EquipAbilityWeapon: native"));
    }

    // GetActivatingPawn's exec thunk (P_FINISH, then one call) calls the C++ function, which starts by reading the
    // ability's CurrentActorInfo (push rbx; sub rsp, 20h; mov rcx, [rcx+378h] on 6.31, 7.00, 7.10 and 7.20). A thunk
    // with no single such call keeps the ProcessEvent path.
    if (UFunction* Function = StaticFunction_GetActivatingPawn())
    {
        const uintptr_t Exec = reinterpret_cast<uintptr_t>(Function->GetNativeFunc());
        const uintptr_t ExecEnd = Exec && Finder::IsReadable(reinterpret_cast<const void*>(Exec), 0x10) ? Finder::FunctionEnd(Exec) : 0;
        const auto Calls = ExecEnd > Exec && ExecEnd - Exec < 0x80 ? Finder::DirectCalls(Exec, ExecEnd) : std::vector<std::pair<uintptr_t, uintptr_t>>{};
        const uintptr_t Target = Calls.size() == 1 ? Calls[0].second : 0;
        const uintptr_t TargetEnd = Target && Finder::FunctionStart(Target) == Target ? Finder::FunctionEnd(Target) : 0;
        bool bReadsActorInfo = false;
        for (uintptr_t Site = Target; TargetEnd > Target && TargetEnd - Target < 0x100 && Site + 7 <= Target + 0x10 && !bReadsActorInfo; ++Site)
        {
            const uint8_t* Bytes = reinterpret_cast<const uint8_t*>(Site);
            bReadsActorInfo = Bytes[0] == 0x48 && Bytes[1] == 0x8B && (Bytes[2] & 0xC7) == 0x81;
        }
        if (bReadsActorInfo)
        {
            Natives::UFortGameplayAbility_GetActivatingPawn = reinterpret_cast<decltype(Natives::UFortGameplayAbility_GetActivatingPawn)>(Target);
            UE_LOG(LogFortAbility, Log, TEXT("Finder: UFortGameplayAbility::GetActivatingPawn at 0x%llX, called directly"), Target - Finder::ImageBase());
        }
        else
        {
            UE_LOG(LogFortAbility, Log, TEXT("Finder: UFortGameplayAbility::GetActivatingPawn's thunk calls no getter Core knows (%llu calls); it goes through ProcessEvent"), Calls.size());
        }
    }

    const ptrdiff_t AbilityGrantedWeaponItemOffset = Member_SmallPreviewImageOverride.GetOffsetChecked() + sizeof(UTexture2D*);
    if (uint8_t* Call = Finder::AbilityEndCleanupCall(AbilityGrantedWeaponItemOffset))
    {
        EndAbilityCleanupOG = reinterpret_cast<decltype(EndAbilityCleanupOG)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Call), 1, 5));
        Hooks::RedirectCall(L"UFortGameplayAbility::EndAbility -> RemoveAbilityWeapon", Call, reinterpret_cast<void*>(&EndAbilityCleanupCall));

        // AbilityGrantedWeapon follows AbilityGrantedWeaponItem (21.40's layout). A build whose cleanup hands both weak
        // pointers to their helpers (lea rcx, [rdi+8E8h] and lea rsi, [rdi+8F0h] on 7.00 to 8.00; add rdi, 8F0h on 8.20) gives the weapon its
        // lifespan (RemoveAbilityWeapon above); one whose cleanup doesn't keeps Core's destroy.
        const ptrdiff_t AbilityGrantedWeaponOffset = AbilityGrantedWeaponItemOffset + static_cast<ptrdiff_t>(sizeof(FWeakObjectPtr));
        const uintptr_t Cleanup = reinterpret_cast<uintptr_t>(EndAbilityCleanupOG);
        if (Finder::TakesMemberAddressAt(Cleanup, static_cast<int32_t>(AbilityGrantedWeaponItemOffset))
            && Finder::TakesMemberAddressAt(Cleanup, static_cast<int32_t>(AbilityGrantedWeaponOffset)))
        {
            Natives::UFortGameplayAbility_AbilityGrantedWeapon = AbilityGrantedWeaponOffset;
            UE_LOG(LogFortAbility, Log, TEXT("Finder: UFortGameplayAbility::AbilityGrantedWeapon +0x%llX, given its lifespan by the EndAbility cleanup"), AbilityGrantedWeaponOffset);
        }
        else
        {
            UE_LOG(LogFortAbility, Log, TEXT("Finder: the EndAbility cleanup reads no AbilityGrantedWeapon (+0x%llX); ability weapons are destroyed when taken"), AbilityGrantedWeaponOffset);
        }
    }
}

void UFortGameplayAbility::EndAbilityCleanupCall(UFortGameplayAbility* This)
{
    This->RemoveAbilityWeapon();
    EndAbilityCleanupOG(This);
}
