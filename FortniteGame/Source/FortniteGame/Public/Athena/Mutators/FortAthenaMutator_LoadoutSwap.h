#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "GameplayEffect.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/WeakObjectPtr.h"

class UFortWorldItemDefinition;
class FCoreAthenaBotController;

// One item of a swap loadout (Epic's spelling): NumberOfItemsToGrant of ItemToGrant, -1 for a weapon with infinite ammo.
struct FPlayerLoudoutEntry
{
    DefineUnrealStruct(FPlayerLoudoutEntry, FortniteGame)
    DefineUProperty(UFortWorldItemDefinition*, ItemToGrant)
    DefineUStructProperty(FScalableFloat, NumberOfItemsToGrant)
};

// 9.30's Swap Squads (Playlist_Swap_Squads_Respawn, SwapModifier's Mutator_Swap_C): every player's kit is replaced by
// the next of Loadouts each LoadoutDuration. The build keeps the rotation (9.30 CL-7095426): BeginPlay (slot 0x60,
// 0x1202DA0) fills NextItemsToGrant from Loadouts[0] and ItemstoAlwaysRemove from every entry whose RemoveItemOnNextSwap
// is set, and binds OnGamePhaseChanged (0x1217430), which at GamePhaseToStart calls SetLoadout(0). SetLoadout (0x1221240)
// stores CurrentLoadoutIndex and sets a next-tick timer for SetupNextSwap (0x1222780), which picks the next loadout,
// fills NextItemsToGrant with it (the HUD's preview; GetDesiredQuickbarSlot, 0x120C410, places its items by their
// DesiredSlot) and sets LoadoutSwapHandle to SetLoadout(next). Stripped from SetLoadout are its calls to RemoveItems and
// AddNextItems (21.40's names; both are a bare return there too), so no loadout was ever given (CoreV2 #731).
class AFortAthenaMutator_LoadoutSwap : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_LoadoutSwap, FortniteGame)

public:
    DefineUStructArrayProperty(FPlayerLoudoutEntry, NextItemsToGrant)
    DefineUProperty(TArray<UFortWorldItemDefinition*>, ItemstoAlwaysRemove)
    DefineUProperty(TArray<UFortWorldItemDefinition*>, ItemsWithInfiniteAmmo)
    static bool HasLoadoutMembers()
    {
        return StaticClass() && FPlayerLoudoutEntry::StaticStruct() && Member_NextItemsToGrant.IsAvailable() && Member_ItemstoAlwaysRemove.IsAvailable()
            && Member_ItemsWithInfiniteAmmo.IsAvailable();
    }

    // Finds SetLoadout and its callers and restores its stripped calls (9.30). Logged once at boot.
    static void HookNatives();

    // Core's: the loadout AddNextItems gave last, to a Core player bot whose inventory was emptied after it (boarding the
    // aircraft: the loadout of GamePhaseToStart Aircraft is given at the phase change, before the bots' manager boards
    // them on its next update, where a player's warmup items went in StartAircraftPhase, before the change).
    static void GiveCurrentLoadoutToBot(FCoreAthenaBotController* Bot);

private:
    // 21.40's unreflected CurrentLoadoutIndex, the int after ItemsWithInfiniteAmmo (9.30 +0x348).
    int32_t GetCurrentLoadoutIndex() const;

    // SetLoadout(int32 LoadoutIndex) with its stripped calls: the build's own body, then, once it took the index, the old
    // loadout's items removed and NextItemsToGrant (the loadout now current) given. Its three callers (BeginPlay,
    // OnGamePhaseChanged and SetupNextSwap's timer) reach this instead.
    void SetLoadout(int32_t LoadoutIndex);
    static void SetLoadoutHK(AFortAthenaMutator_LoadoutSwap* This, int32_t LoadoutIndex);

    // Each player's items of ItemstoAlwaysRemove, all of them.
    void RemoveItems();
    // NextItemsToGrant to each player.
    void AddNextItems();

    static inline void (*BuildSetLoadout)(AFortAthenaMutator_LoadoutSwap*, int32_t) = nullptr;

    struct FBotGrant
    {
        UFortWorldItemDefinition* ItemDefinition;
        int32_t Count;
        bool bInfiniteAmmo;
    };
    static inline TWeakObjectPtr<AFortAthenaMutator_LoadoutSwap> GrantingMutator;
    static inline TArray<FBotGrant> BotGrants;
};
