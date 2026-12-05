#pragma once

#include "FortGameModeZone.h"
#include "Templates/SubclassOf.h"

class ABuildingContainer;

// Save the World's game modes with a primary mission (FortGameModePvE). 7.10's Frostnite mode derives from it.
class AFortGameModePvE : public AFortGameModeZone
{
    DefineUnrealClass(AFortGameModePvE, FortniteGame)

public:
    // The dungeons' (11.20, StarlightGameMode): only these classes of containers have loot (chests, ammo, safes, treasure).
    // Nothing in the client exe reads them but the constructor; the container code that did is Core's.
    // bSpawnLootForBuildingContainersThatStartAlreadySearched, which no game mode sets, is left out.
    DefineUProperty(bool, bBuildingContainersStartAlreadySearched)
    DefineUProperty(TArray<TSubclassOf<ABuildingContainer>>, BuildingContainersThatRequireSearching)
    static bool HasBuildingContainersStartAlreadySearched() { return StaticClass() && Member_bBuildingContainersStartAlreadySearched.IsAvailable() && Member_BuildingContainersThatRequireSearching.IsAvailable(); }
};
