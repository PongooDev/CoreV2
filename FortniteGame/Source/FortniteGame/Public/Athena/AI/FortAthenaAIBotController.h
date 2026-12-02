#pragma once

#include "AIController.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Reflection.h"

class AFortInventory;
class AFortPlayerPawnAthena;
class UFortAthenaAIBotInventoryItems;

// Epic's player bot controller (8.20+; Phoebe's BP_PhoebePlayerController_C from 10.40). The server bot manager's
// configure step (11.00 CL-9562734 0x13C6EC0) sets its behavior tree, skill, cosmetic loadout and startup inventory.
class AFortAthenaAIBotController : public AAIController
{
    DefineUnrealClass(AFortAthenaAIBotController, FortniteGame)

public:
    DefineUProperty(AFortInventory*, Inventory)
    DefineUProperty(UObject*, StartupInventory)
    DefineUStructProperty(FFortAthenaLoadout, CosmeticLoadoutBC)
    static bool HasStartupInventory() { return StaticClass() && Member_Inventory.IsAvailable() && Member_StartupInventory.IsAvailable() && Member_CosmeticLoadoutBC.IsAvailable(); }
    static int32_t StartupInventoryOffset() { return Member_StartupInventory.GetOffsetChecked(); }

    // 11.00 (CL-9562734 0x109D700, CL-9603448 0x109DDC0): keeps InStartupInventory, clears the bot's inventory and
    // SlotItems, then puts CosmeticLoadoutBC's pickaxe weapon in a local TArray and frees it: the items' grant is
    // compiled out, so a bot never had its pickaxe. Restored after the build's body: the pickaxe (or the startup
    // inventory's own harvesting tool without one) and the rest of StartupInventory go into Inventory, and the pawn
    // takes the pickaxe in hand.
    void SetStartupInventory(UFortAthenaAIBotInventoryItems* InStartupInventory);
    // Redirects the configure step's call (Finder::BotControllerSetStartupInventoryCall) to SetStartupInventory.
    static void HookCallSite(uint8_t* Call);

private:
    static void SetStartupInventoryCall(AFortAthenaAIBotController* This, UFortAthenaAIBotInventoryItems* InStartupInventory);
    static inline void (*SetStartupInventoryOG)(AFortAthenaAIBotController* This, UFortAthenaAIBotInventoryItems* InStartupInventory) = nullptr;
};
