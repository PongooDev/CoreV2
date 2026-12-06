#include "pch.h"
#include "Missions/FortMissionInfo.h"
#include "Finder.h"
#include "Natives.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

#include <new>
#include <vector>

namespace
{
    constexpr size_t Align(size_t Value, size_t Alignment)
    {
        return (Value + Alignment - 1) & ~(Alignment - 1);
    }
}

void UFortMissionInfo::GenerateMissionDifficultyOptions(FFortGeneratedDifficultyOptions& OutOptions, void* RandomStream, float GameDifficulty, AGameModeBase* GameMode, UObject* GenerationData)
{
    if (!Natives::UFortMissionInfo_GenerateMissionDifficultyOptions && !Finder::ResolveMissionGenerationLive())
    {
        return;
    }

    UScriptStruct* OptionsStruct = FFortGeneratedDifficultyOptions::StaticStruct();
    const size_t OptionsSize = static_cast<size_t>(OptionsStruct->GetStructureSize());
    const size_t DifficultyOffset = Align(OptionsSize, alignof(float));
    const size_t ForceOffset = DifficultyOffset + sizeof(float);
    const size_t GameModeOffset = Align(ForceOffset + sizeof(bool), alignof(FWeakObjectPtr));
    const size_t DataOffset = Align(GameModeOffset + sizeof(FWeakObjectPtr), alignof(UObject*));

    TArray<uint8_t> Params;
    Params.AddZeroed(static_cast<int32_t>(DataOffset + sizeof(UObject*)));
    *reinterpret_cast<float*>(Params.GetData() + DifficultyOffset) = GameDifficulty;
    *reinterpret_cast<bool*>(Params.GetData() + ForceOffset) = true;
    new (Params.GetData() + GameModeOffset) FWeakObjectPtr(reinterpret_cast<UObject*>(GameMode));
    *reinterpret_cast<UObject**>(Params.GetData() + DataOffset) = GenerationData;

    TArray<uint8_t> Result;
    Result.AddZeroed(static_cast<int32_t>(OptionsSize));
    Natives::UFortMissionInfo_GenerateMissionDifficultyOptions(this, Result.GetData(), RandomStream, Params.GetData());
    OptionsStruct->CopyScriptStruct(&OutOptions, Result.GetData());
    OptionsStruct->DestroyStruct(Result.GetData());
    OptionsStruct->DestroyStruct(Params.GetData());
}
