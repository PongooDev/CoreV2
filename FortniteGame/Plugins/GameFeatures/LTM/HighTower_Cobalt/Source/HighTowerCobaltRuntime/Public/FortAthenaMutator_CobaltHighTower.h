#pragma once

#include "Athena/Mutators/FortAthenaMutator_Cobalt.h"
#include "GameplayEffect.h"
#include "Reflection.h"

class AController;
class UObject;

// 14.10's Marvel Knockout (Playlist_Cobalt_HT_Duos, _Trios, _Squads; the HighTower_Cobalt game feature): Operation: Knockout
// with a loadout of powers a round (AFortAthenaMutator_InventoryOverride_CobaltHighTower). The round flow is the base
// class's; its own server halves are stripped. HandlePawnStasisModeChanged (14.10 0x12C0E00, slot 0x1B9) is intact and the
// client's: leaving the stasis shows a player the powers' intro (ShowAbilityIntroTag), so the players of a round are held
// over their fight while the versus screen is up.
class AFortAthenaMutator_CobaltHighTower : public AFortAthenaMutator_Cobalt
{
    DefineUnrealClass(AFortAthenaMutator_CobaltHighTower, HighTowerCobaltRuntime)

public:
    DefineUStructProperty(FScalableFloat, bAllowBuildingDuringWarmup)
    DefineUProperty(UClass*, BlockBuildAbilityGameplayEffect)

    static bool IsAvailable();
    static AFortAthenaMutator_CobaltHighTower* GetCurrent(const UObject* WorldContextObject);

    // Nobody builds in the warmup (Warmup.AllowBuilding 0). By its place AFortAthenaMutator::HandleInitNewPlayer (14.10 slot
    // 0xD9, 0xE264A0: a jump to the shared empty function), whose caller is gone; the game mode calls it with each pawn
    // a player possesses.
    void HandleInitNewPlayer(AController* NewPlayer);
    // Core's: the block goes as the bracket starts.
    void AllowBuilding();

    static void HookVTables();
};
