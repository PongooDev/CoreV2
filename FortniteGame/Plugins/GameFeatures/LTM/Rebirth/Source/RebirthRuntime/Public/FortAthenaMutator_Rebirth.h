#pragma once

#include "Athena/Mutators/FortAthenaMutator_GameModeBase.h"
#include "Reflection.h"
#include "StructArray.h"

class AController;
class AFortAthenaMutator_ItemPromotion;
class AFortPlayerController;
class AFortPlayerControllerAthena;
class AFortPlayerStateAthena;
class UFortWorldItem;

struct FRebirthPlayerRarity
{
    DefineUnrealStruct(FRebirthPlayerRarity, RebirthRuntime)
    DefineUProperty(AFortPlayerStateAthena*, PlayerState)
    DefineUProperty(uint8_t, Rarity)

    static bool IsAvailable() { return StaticStruct() && Member_PlayerState.IsAvailable() && Member_Rarity.IsAvailable(); }
};

// 15.50's and 16.20's Comeback (Playlist_Rebirth_Solo, _Duos, _Trios, _Squads): everything is Common at first and one rarity better for a
// player with each respawn. 21.40 doesn't have it.
//
// What the build keeps (CL-15987165's vtable 0x6FD5D98): HandleInitNewPlayer (slot 0xDD, 0x3C289F4: the player's entry in
// PlayerRarities, and OnInventoryChanged bound to their inventory), and the client's half, which shows each item at the viewed
// player's rarity (slots 0x156 and 0x157) and the kill feed's (0x1CF). What it doesn't, and Core restores: HandleInitNewPlayer's
// caller, ItemPromotionMutator (replicated, written nowhere), the rarity going up, the items' change in OnInventoryChanged.
// 15.50 (CL-15526472, vtable 0x6D7BDF8, HandleInitNewPlayer slot 0xDC) still has all of OnInventoryChanged (0x11A8040) but the
// function it calls for each changed item, AFortAthenaMutator_ItemPromotion's, which is empty.
class AFortAthenaMutator_Rebirth : public AFortAthenaMutator_GameModeBase
{
    DefineUnrealClass(AFortAthenaMutator_Rebirth, RebirthRuntime)

public:
    DefineUProperty(AFortAthenaMutator_ItemPromotion*, ItemPromotionMutator)
    DefineUStructArrayProperty(FRebirthPlayerRarity, PlayerRarities)
    DefineUProperty(uint8_t, MaxItemRarity)
    DefineUProperty(uint8_t, StartingItemRarity)

    static bool IsAvailable();
    static void HookVTables();
    static void HandleInitNewPlayerForAll(AFortPlayerController* NewPlayer);

    void SetupMutatorDependencies();

private:
    FRebirthPlayerRarity* FindPlayerRarity(AFortPlayerControllerAthena* PlayerController);
    void SetItemsToRarity(AFortPlayerControllerAthena* PlayerController);

    static uint8_t FortGameModeAthena_HandleRespawnPlayerAfterDeathHK(AFortAthenaMutator_Rebirth* This, bool* bOutHandled, AController* Controller, bool bEnterSkydiving);
    // In OnInventoryChanged, in place of the class the cast of the player's state asks for, whose result nothing uses.
    static UClass* InventoryChangedCall();
    // 15.50's, in OnInventoryChanged for each changed item, in place of the empty function of the item promotion mutator's.
    static void SetItemToTierCall(AFortAthenaMutator_ItemPromotion* ItemPromotion, AFortPlayerControllerAthena* PlayerController, UFortWorldItem* Item, uint8_t Tier, bool);
};
