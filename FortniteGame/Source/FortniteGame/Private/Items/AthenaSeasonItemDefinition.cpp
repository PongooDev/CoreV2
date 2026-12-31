#include "pch.h"
#include "Items/AthenaSeasonItemDefinition.h"
#include "Engine/AssetManager.h"
#include "Engine/Engine.h"
#include "UObject/UObjectGlobals.h"

UAthenaSeasonItemDefinition* UAthenaSeasonItemDefinition::GetBuildSeason()
{
    const UAssetManager* const Manager = StaticClass() && Member_SeasonNumber.IsAvailable() && GEngine ? static_cast<UAssetManager*>(GEngine->AssetManager) : nullptr;
    UAthenaSeasonItemDefinition* BuildSeason = nullptr;
    TArray<FAssetData> Seasons;
    // The battle pass's plugin has it (16.00: /BattlepassS16/SeasonData), beside the game's AthenaSeason0.
    if (!Manager || !Manager->GetPrimaryAssetDataList(FName(L"AthenaSeason"), Seasons))
    {
        return nullptr;
    }
    for (int32_t Index = 0; Index < Seasons.Num(); ++Index)
    {
        UAthenaSeasonItemDefinition* const Season = LoadObject<UAthenaSeasonItemDefinition>(nullptr, *Seasons[Index].ObjectPath.ToString());
        if (Season && (!BuildSeason || Season->SeasonNumber > BuildSeason->SeasonNumber))
        {
            BuildSeason = Season;
        }
    }
    if (BuildSeason)
    {
        // Asked for by every character, it would be loaded again after each garbage collection.
        BuildSeason->AddToRoot();
    }
    return BuildSeason;
}
