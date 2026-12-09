#pragma once

#include "Player/FortPlayerControllerZone.h"
#include "StructArray.h"

class ADeployableBasePlot;
struct FItemAndCount;

class AFortPlayerControllerDeployableBase : public AFortPlayerControllerZone
{
    DefineUnrealClass(AFortPlayerControllerDeployableBase, FortniteGame)
    DefineUFunction(ServerMoveItemToDeployableBase)
    DefineUFunction(ServerMoveItemFromDeployableBase)
    DefineUFunction(ServerMoveAllItemsToDeployableBase)
    DefineUFunction(ServerMoveAllItemsFromDeployableBase)
    DefineUFunction(ClientOnHordeTierInitialized)
    DefineUFunction(ClientOnHordeWaveComplete)

public:
    // Challenge the Horde's HUD alerts (NetClient RPCs, 3.0+): the client's implementations (12.10 vtable +0x2338 0x2390B10,
    // +0x2328 0x2390BC0) broadcast the controller's native delegates, which UFortHUDContext forwards to HordeWaveAlertWidget
    // ("Starting Items Granted" / "Wave {X} Complete, New resources Added to Inventory!"). No build on hand sends them
    // (12.10 and 10.20: their FNames have no use); UFortDeployableBaseLibrary's stripped loot grants are the senders.
    static bool HasHordeAlerts();
    void ClientOnHordeTierInitialized(const TStructArray<FItemAndCount>& Items);
    void ClientOnHordeWaveComplete(int32_t Wave, const TStructArray<FItemAndCount>& Rewards);

    void ServerMoveItemToDeployableBase_Implementation(const FGuid& ItemOnPlayer, int32_t Count, const ADeployableBasePlot* ExpectedPlot);
    void ServerMoveItemFromDeployableBase_Implementation(const FGuid& ItemOnPlot, int32_t Count, const ADeployableBasePlot* ExpectedPlot);
    void ServerMoveAllItemsToDeployableBase_Implementation(const ADeployableBasePlot* ExpectedPlot);
    void ServerMoveAllItemsFromDeployableBase_Implementation(const ADeployableBasePlot* ExpectedPlot);

    static void HookVTables();

private:
    ADeployableBasePlot* GetPlotWithPermission(const ADeployableBasePlot* ExpectedPlot);
    bool MoveItemToPlot(ADeployableBasePlot* Plot, UFortWorldItem* WorldItem, int32_t Count);
    bool MoveItemFromPlot(ADeployableBasePlot* Plot, UFortWorldItem* PlotItem, int32_t Count);

    static void ServerMoveItemToDeployableBase_ImplementationHK(AFortPlayerControllerDeployableBase* This, const FGuid& ItemOnPlayer, int32_t Count, const ADeployableBasePlot* ExpectedPlot);
    static void ServerMoveItemFromDeployableBase_ImplementationHK(AFortPlayerControllerDeployableBase* This, const FGuid& ItemOnPlot, int32_t Count, const ADeployableBasePlot* ExpectedPlot);
    static void ServerMoveAllItemsToDeployableBase_ImplementationHK(AFortPlayerControllerDeployableBase* This, const ADeployableBasePlot* ExpectedPlot);
    static void ServerMoveAllItemsFromDeployableBase_ImplementationHK(AFortPlayerControllerDeployableBase* This, const ADeployableBasePlot* ExpectedPlot);
};
