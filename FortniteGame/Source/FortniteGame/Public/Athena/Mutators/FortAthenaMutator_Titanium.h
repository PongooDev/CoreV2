#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Engine/DataTable.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"

class APlayerController;

class EFortWeaponUpgradeDirection
{
    DefineUnrealEnum(EFortWeaponUpgradeDirection, FortniteGame)
    DefineUEnumValue(Vertical)
};

// A row of the upgrade bench's table (AthenaWumbaData): Vertical is the next rarity, Horizontal the sidegrade.
struct FWeaponUpgradeItemRow
{
    DefineUnrealStruct(FWeaponUpgradeItemRow, FortniteGame)

public:
    DefineUProperty(UFortWeaponItemDefinition*, CurrentWeaponDef)
    DefineUProperty(UFortWeaponItemDefinition*, UpgradedWeaponDef)
    DefineUProperty(uint8_t, Direction)

    static bool IsAvailable() { return StaticStruct() && Member_CurrentWeaponDef.IsAvailable() && Member_UpgradedWeaponDef.IsAvailable() && Member_Direction.IsAvailable(); }
};

// The player controller's part of Rags to Riches: the client's HUD (Titanium_WeaponUpgradeNotify) finds it on the
// controller and shows the weapon of its OnPlayerEarnedElimination, which Client_PlayerEarnedElimination broadcasts.
class UTitaniumPlayerComponent : public UFortControllerComponent
{
    DefineUnrealClass(UTitaniumPlayerComponent, FortniteGame)
    DefineUFunction(Client_PlayerEarnedElimination)

public:
    // The game's own Client RPC. The client's half logs an error and does nothing without a weapon.
    void Client_PlayerEarnedElimination(UFortWeaponItemDefinition* UpgradedWeapon);
};

// Rags to Riches (Playlist_Titanium_*, 13.40; the class is there from 13.20): the map has Common weapons only and
// "eliminations upgrade one of them at random" (Mutator_Titanium_Messaging). 21.40 no longer has the class.
class AFortAthenaMutator_Titanium : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_Titanium, FortniteGame)

public:
    DefineUProperty(UDataTable*, UpgradeTable)
    DefineUProperty(FGameplayTagContainer, ValidWeaponTags)
    DefineUProperty(uint8_t, HighestUpgradeTier)
    DefineUProperty(UClass*, UpgradedGameplayEffect)

    // 21.40's AFortAthenaMutator::HandleInitNewPlayer override, stripped (13.40 CL-14113327 slot 0xD8, 0xDBF6F0, a jump to
    // the empty function): the new player gets its UTitaniumPlayerComponent, as AFortAthenaMutator_WarmupMovie's override
    // (0x20AA730) makes its own. Called as AFortAthenaMutator_ExternalEmote's is.
    void HandleInitNewPlayer(APlayerController* NewPlayer);
    static void HandleInitNewPlayerForAll(APlayerController* NewPlayer);

    // The player earned an elimination. Core's name, after the component's event.
    void OnPlayerEarnedElimination(AFortPlayerStateAthena* PlayerState);

private:
    // The weapon's Vertical row, up to HighestUpgradeTier; null for a weapon the mode doesn't upgrade.
    UFortWeaponItemDefinition* GetUpgradedWeapon(UFortWeaponItemDefinition* Weapon) const;
};
