#include "pch.h"
#include "Weapons/FortWeapon.h"
#include "Items/FortItemDefinition.h"
#include "Templates/Casts.h"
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

void AFortWeapon::HookNatives()
{
#if WITH_SERVER_CODE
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
