#pragma once

#include "Abilities/FortGameplayAbility.h"

class AFortWeaponRanged;
class UAbilitySystemComponent;

// A gun's shot: the client traces it and sends the server its hits.
class UFortGameplayAbility_RangedWeapon : public UFortGameplayAbility
{
    DefineUnrealClass(UFortGameplayAbility_RangedWeapon, FortniteGame)
    DefineUProperty(AFortWeaponRanged*, CurrentWeapon)

public:
    // Whether the build has the shot confirmation and Core found its parts (looked up once; InstallHooks logs it at boot).
    static bool CanConfirmTargetData();
    // From 8.30 (AFortPlayerController::ClientConfirmTargetData): binds the shot confirmation to a player's ability system,
    // once per ability system. Nothing on builds without it. Server only.
    static void BindConfirmTargetData(UAbilitySystemComponent* AbilitySystem);

private:
    // The server block of OnTargetDataReadyCallback: tells the shooter's client which of the shot's hits count.
    void ConfirmTargetData(UAbilitySystemComponent* AbilitySystem);
};
