#pragma once

#include "GameFramework/Info.h"
#include "GameplayEffect.h"
#include "UObject/AssetPtr.h"

class UClass;

// One kind of member of a Marauder squad: its spawner data (UFortAthenaAIBotSpawnerData's class) and how many come.
// ComposeSquad takes the whole part of a random number from QtyMin to QtyMax.
struct FFortAthenaGibsonSquadDataTableRow
{
    DefineUnrealStruct(FFortAthenaGibsonSquadDataTableRow, GibsonRuntime)
    DefineUProperty(UClass*, BotSpawnerData)
    DefineUProperty(float, QtyMin)
    DefineUProperty(float, QtyMax)
};

// The Marauders' mutator (from 13.00, the Gibson game feature's; GameplayMod_Gibson on the default playlists). Core
// declares no AFortAthenaMutator, so this derives from its AInfo. The build keeps all of its code; what it doesn't ship is
// the squads' tables.
class AFortAthenaMutator_Gibson : public AInfo
{
    DefineUnrealClass(AFortAthenaMutator_Gibson, GibsonRuntime)

public:
    DefineUProperty(TArray<FSoftObjectPtr>, SquadCompositionLibrary)
    DefineUStructProperty(FScalableFloat, SquadCompositionLibraryWeight)
    DefineUProperty(float, CachedSquadCompositionTotalWeight)

    // Whether SquadId is one the mutator reserves for its squads: 200 and up, 0xFF for none (13.00 SpawnSquadMember 0xACF100).
    static bool IsGibsonSquadId(uint8_t SquadId) { return SquadId >= 200 && SquadId != 0xFF; }

    // Makes the tables of SquadCompositionLibrary the build doesn't ship (Core's name; no function of Epic's, their server
    // loaded them).
    void MakeSquadCompositionLibrary();
};
