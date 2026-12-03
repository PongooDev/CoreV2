#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

// Core's copy of the bot name table Phoebe's name data asset (UFortAthenaAIBotNameDataAsset) points its
// DefaultNameDataTable at. UFortServerBotManagerAthena::GetBotName reads the build's table first (it comes from the
// server-assets pak) and this copy only when that table doesn't load or has no names.
namespace FortAthenaAIBotNameData
{
    const TArray<FString>& GetBakedDefaultNameDataTable();
}
