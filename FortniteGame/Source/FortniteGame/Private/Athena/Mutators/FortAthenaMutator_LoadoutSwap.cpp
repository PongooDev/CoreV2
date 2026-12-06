#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_LoadoutSwap.h"
#include "Athena/AI/CoreAthenaBotController.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "Hooks.h"
#include "Items/FortInventoryOwnerInterface.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"

namespace
{
    // The loadout curves are playlist game data (AthenaCompositeGD_Swap), read at level 0 as the build's own reads of
    // them in BeginPlay and GetAllItemsToGrant are.
    constexpr float LoadoutCurveLevel = 0.0f;

    bool bLoggedFirstSwap = false;
}

int32_t AFortAthenaMutator_LoadoutSwap::GetCurrentLoadoutIndex() const
{
    const ptrdiff_t Offset = Member_ItemsWithInfiniteAmmo.GetOffsetChecked() + static_cast<ptrdiff_t>(sizeof(FScriptArray));
    return *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(this) + Offset);
}

void AFortAthenaMutator_LoadoutSwap::SetLoadout(int32_t LoadoutIndex)
{
#if WITH_SERVER_CODE
    const int32_t PreviousIndex = GetCurrentLoadoutIndex();
    BuildSetLoadout(this, LoadoutIndex);
    // The build's body returns without a world, for the index already current and for one outside Loadouts.
    if (GetCurrentLoadoutIndex() != LoadoutIndex || PreviousIndex == LoadoutIndex)
    {
        return;
    }
    // 🟡 Inferred (21.40 keeps only the names, as bare returns): the old kit goes first, then NextItemsToGrant, which
    // still holds this loadout (BeginPlay's fill for loadout 0, SetupNextSwap's for each later one) until the next-tick
    // SetupNextSwap the build's body has just set refills it.
    RemoveItems();
    AddNextItems();
    if (!bLoggedFirstSwap)
    {
        bLoggedFirstSwap = true;
        Log::Info(L"Battle Royale: {} gives loadout {} ({} items, {} removed first)", GetName().ToStdString(), LoadoutIndex, NextItemsToGrant.Num(), ItemstoAlwaysRemove.Num());
    }
#endif
}

void AFortAthenaMutator_LoadoutSwap::SetLoadoutHK(AFortAthenaMutator_LoadoutSwap* This, int32_t LoadoutIndex)
{
    if (This)
    {
        This->SetLoadout(LoadoutIndex);
    }
}

void AFortAthenaMutator_LoadoutSwap::RemoveItems()
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* GameMode = AFortGameModeAthena::GetCurrent(this);
    if (!GameMode)
    {
        return;
    }
    // ItemstoAlwaysRemove is BeginPlay's list of every loadout entry with RemoveItemOnNextSwap set.
    const TArray<UFortWorldItemDefinition*>& ToRemove = ItemstoAlwaysRemove;
    const TArray<AFortPlayerControllerAthena*>& Alive = GameMode->AlivePlayers;
    for (int32_t PlayerIndex = 0; PlayerIndex < Alive.Num(); ++PlayerIndex)
    {
        AFortPlayerControllerAthena* PlayerController = Alive[PlayerIndex];
        if (!PlayerController || PlayerController->IsPendingKill())
        {
            continue;
        }
        for (int32_t Index = 0; Index < ToRemove.Num(); ++Index)
        {
            if (ToRemove[Index])
            {
                UFortKismetLibrary::K2_RemoveItemFromPlayer(PlayerController, ToRemove[Index], -1, true);
            }
        }
    }
    // Core's player bots (8.30 to 10.40) aren't in AlivePlayers (their controllers are stock AAIControllers), so they lose
    // the old kit here, as each player does (CoreV2 #964).
    if (FCoreAthenaBotManager* Bots = FCoreAthenaBotManager::Get())
    {
        for (int32_t Index = 0; Index < ToRemove.Num(); ++Index)
        {
            Bots->RemoveItemFromBots(ToRemove[Index]);
        }
    }
#endif
}

void AFortAthenaMutator_LoadoutSwap::AddNextItems()
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* GameMode = AFortGameModeAthena::GetCurrent(this);
    if (!GameMode)
    {
        return;
    }
    const TStructArray<FPlayerLoudoutEntry>& Items = NextItemsToGrant;
    const TArray<AFortPlayerControllerAthena*>& Alive = GameMode->AlivePlayers;
    for (int32_t PlayerIndex = 0; PlayerIndex < Alive.Num(); ++PlayerIndex)
    {
        AFortPlayerControllerAthena* PlayerController = Alive[PlayerIndex];
        if (!PlayerController || PlayerController->IsPendingKill())
        {
            continue;
        }
        for (int32_t Index = 0; Index < Items.Num(); ++Index)
        {
            const FPlayerLoudoutEntry& Entry = Items[Index];
            UFortWorldItemDefinition* ItemDefinition = Entry.ItemToGrant;
            // GetAllItemsToGrant keeps only entries of -1 (a weapon in ItemsWithInfiniteAmmo) or more than 0.
            const int32_t Count = static_cast<int32_t>(Entry.NumberOfItemsToGrant.GetValueAtLevel(LoadoutCurveLevel));
            if (!ItemDefinition || (Count <= 0 && Count != -1))
            {
                continue;
            }
            // Core's: a weapon comes loaded, one of it for -1; the game's GetDesiredQuickbarSlot override puts it in its
            // DesiredSlot.
            UFortKismetLibrary::GiveItemToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface>(PlayerController, nullptr), ItemDefinition, Count == -1 ? 1 : Count, false, 1, true);
        }
    }
    // Core's player bots get the same kit (CoreV2 #964: they kept only their pickaxes). Their brain holds one gun of each
    // kind, three at most (FCoreAthenaBotController::WeaponSlotFor), so a loadout's extra guns stay out. A weapon of
    // ItemsWithInfiniteAmmo reloads without ammo, as the build's FortGameStateAthena_ShouldHaveInfiniteAmmo override
    // answers for a player's. Kept for a bot that boards the aircraft after this (GiveCurrentLoadoutToBot).
    const TArray<UFortWorldItemDefinition*>& InfiniteAmmo = ItemsWithInfiniteAmmo;
    GrantingMutator = TWeakObjectPtr<AFortAthenaMutator_LoadoutSwap>(this);
    BotGrants.Empty();
    for (int32_t Index = 0; Index < Items.Num(); ++Index)
    {
        const FPlayerLoudoutEntry& Entry = Items[Index];
        UFortWorldItemDefinition* ItemDefinition = Entry.ItemToGrant;
        const int32_t Count = static_cast<int32_t>(Entry.NumberOfItemsToGrant.GetValueAtLevel(LoadoutCurveLevel));
        if (ItemDefinition && (Count > 0 || Count == -1))
        {
            BotGrants.Add({ ItemDefinition, Count == -1 ? 1 : Count, InfiniteAmmo.Contains(ItemDefinition) });
        }
    }
    if (FCoreAthenaBotManager* Bots = FCoreAthenaBotManager::Get())
    {
        for (const FBotGrant& Grant : BotGrants)
        {
            Bots->GiveItemToBots(Grant.ItemDefinition, Grant.Count, Grant.bInfiniteAmmo);
        }
    }
#endif
}

void AFortAthenaMutator_LoadoutSwap::GiveCurrentLoadoutToBot(FCoreAthenaBotController* Bot)
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_LoadoutSwap* Mutator = GrantingMutator.Get();
    if (!Bot || !Mutator || Mutator->IsPendingKill())
    {
        return;
    }
    for (const FBotGrant& Grant : BotGrants)
    {
        Bot->GiveGrantedItem(Grant.ItemDefinition, Grant.Count, Grant.bInfiniteAmmo);
    }
#endif
}

void AFortAthenaMutator_LoadoutSwap::HookNatives()
{
#if WITH_SERVER_CODE
    // 9.20 and 9.21 have the class without ItemstoAlwaysRemove, NextItemsToGrant's entries or the timer pair; untouched.
    if (!HasLoadoutMembers())
    {
        return;
    }
    Finder::FLoadoutSwapSites Sites;
    const ptrdiff_t CurrentLoadoutIndex = Member_ItemsWithInfiniteAmmo.GetOffsetChecked() + static_cast<ptrdiff_t>(sizeof(FScriptArray));
    if (!Finder::ResolveLoadoutSwapMutatorLive(CurrentLoadoutIndex, Sites))
    {
        Log::Info(L"Battle Royale: the Swap mutator's loadout grants are not restored");
        return;
    }
    BuildSetLoadout = reinterpret_cast<void (*)(AFortAthenaMutator_LoadoutSwap*, int32_t)>(Sites.SetLoadout);
    for (int32_t Index = 0; Index < Sites.NumSetLoadoutCalls; ++Index)
    {
        Hooks::RedirectCall(L"AFortAthenaMutator_LoadoutSwap -> SetLoadout", Sites.SetLoadoutCalls[Index], reinterpret_cast<void*>(&SetLoadoutHK));
    }
    Hooks::RedirectAddress(L"AFortAthenaMutator_LoadoutSwap::SetupNextSwap's SetLoadout timer (LoadoutSwapHandle)", Sites.SetLoadoutLea, reinterpret_cast<void*>(&SetLoadoutHK));
    Log::Info(L"Finder: AFortAthenaMutator_LoadoutSwap::SetLoadout's RemoveItems and AddNextItems are stripped, restored at {} calls and its timer", Sites.NumSetLoadoutCalls);
#endif
}
