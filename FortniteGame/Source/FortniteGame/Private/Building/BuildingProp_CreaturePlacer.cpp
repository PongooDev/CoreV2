#include "pch.h"
#include "Building/BuildingProp_CreaturePlacer.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "UObject/Class.h"

void ABuildingProp_CreaturePlacer::MinigameStateChanged_Implementation(uint8_t NewMinigameState)
{
#if WITH_SERVER_CODE
    // 10.40 0x13C8300: "if (NewMinigameState == Setup && bEnableCreativeCreatureSpawners) SpawnRift();" (the call goes to
    // nullsub_2), then a placer not enabled on the game's state turns its rift off (AAthenaCreativeRift 0xF8A430) until
    // its Turn On receiver. The spawn is Core's restored SpawnRift, before the build's own body runs the rest. Core's: one
    // rift at a time, as MinigameEnded destroys only the one it has (DestroyRift).
    if (NewMinigameState == SpawnRiftState && bEnableCreativeCreatureSpawners && Role == ROLE_Authority && !CreativeRift)
    {
        SpawnRift();
    }
#endif
    MinigameStateChangedOriginal(this, NewMinigameState);
}

void ABuildingProp_CreaturePlacer::MinigameStateChangedHK(ABuildingProp_CreaturePlacer* This, uint8_t NewMinigameState)
{
    This->MinigameStateChanged_Implementation(NewMinigameState);
}

bool ABuildingProp_CreaturePlacer::FindStrippedSpawnRift(uintptr_t Function, uint8_t& OutSpawnState)
{
    // 10.40 at +9: "cmp dl, 1; jnz; cmp byte ptr [rcx+bEnableCreativeCreatureSpawners], 0; jz; call nullsub_2".
    if (!Function || !Member_bEnableCreativeCreatureSpawners.IsAvailable())
    {
        return false;
    }
    const uint8_t* Code = reinterpret_cast<const uint8_t*>(Function);
    for (int32_t Offset = 0; Offset < 0x20; ++Offset)
    {
        const uint8_t* Site = Code + Offset;
        if (Site[0] == 0x80 && Site[1] == 0xFA && Site[3] == 0x75 && Site[5] == 0x80 && Site[6] == 0xB9
            && *reinterpret_cast<const int32_t*>(Site + 7) == Member_bEnableCreativeCreatureSpawners.GetOffsetChecked() && Site[11] == 0x00 && Site[12] == 0x74
            && Site[14] == 0xE8 && Finder::IsStubFunction(Finder::RelativeTarget(Function + Offset + 14, 1, 5)))
        {
            OutSpawnState = Site[2];
            return true;
        }
    }
    return false;
}

void ABuildingProp_CreaturePlacer::HookVTables()
{
#if WITH_SERVER_CODE
    UClass* Class = StaticClass();
    UFunction* StateChanged = Class ? FindStaticFunction_MinigameStateChanged() : nullptr;
    if (!StateChanged || !Member_bEnableCreativeCreatureSpawners.IsAvailable() || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    UObject* Default = Class->GetDefaultObject(false);
    void** VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const int32_t Index = Finder::ImplementationIndex(StateChanged);
    if (!VTable || Index < 0)
    {
        Log::Error(L"Finder: ABuildingProp_CreaturePlacer::MinigameStateChanged_Implementation slot not found");
        return;
    }
    if (!FindStrippedSpawnRift(reinterpret_cast<uintptr_t>(VTable[Index]), SpawnRiftState))
    {
        Log::Info(L"Finder: ABuildingProp_CreaturePlacer::MinigameStateChanged_Implementation (slot 0x{:X}) spawns no rift in this build", Index);
        return;
    }
    if (!ABuildingProp_AISpawner::HookNatives())
    {
        Log::Info(L"Hook ABuildingProp_CreaturePlacer::MinigameStateChanged: not restored, ABuildingProp_AISpawner::SpawnRift isn't restored in this build");
        return;
    }
    Hooks::SwapVTable(L"ABuildingProp_CreaturePlacer::MinigameStateChanged", VTable, Index, reinterpret_cast<void*>(&MinigameStateChangedHK),
        reinterpret_cast<void**>(&MinigameStateChangedOriginal));
    Log::Info(L"Finder: ABuildingProp_CreaturePlacer::MinigameStateChanged_Implementation (slot 0x{:X}) lost its SpawnRift call (state {}), restored through ABuildingProp_AISpawner::SpawnRift",
        Index, SpawnRiftState);
#endif
}
