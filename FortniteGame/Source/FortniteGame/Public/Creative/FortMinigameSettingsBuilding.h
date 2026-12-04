#pragma once

#include "Creative/FortVolume.h"
#include "GameFramework/Info.h"
#include "Reflection.h"

// The island's minigame settings machine (MinigameSettingsMachine_C): the GAME tab's options. From 8.50 an AInfo kept in
// the island record's VolumeInfoActorRecords.
class AFortMinigameSettingsBuilding : public AInfo
{
    DefineUnrealClass(AFortMinigameSettingsBuilding, FortniteGame)
    DefineUFunction(OnRep_SettingsVolume)

public:
    DefineUProperty(UFortCreativeVolumeLinkComponent*, CreativeLinkComponent)
    // 9.00 and later: the machine's volume, replicated (OnRep_SettingsVolume).
    DefineUProperty(AFortVolume*, SettingsVolume)
    static bool HasSettingsVolume() { return Member_SettingsVolume.IsAvailable(); }

    // The island's machine on the server, whose UFortMinigameVolumeComponent::CurrentMinigameSettingsMachine only clients
    // set (see HookVTables). Null when the island has none.
    static AFortMinigameSettingsBuilding* GetForVolume(AFortVolume* Volume);
    // Core's: a machine with the default settings for an island whose record has none (UFortLevelSaveComponent::
    // RestoreSettingsMachine), where the playsets' own records have theirs, at the island's origin.
    static AFortMinigameSettingsBuilding* SpawnForVolume(AFortVolume* Volume);

    static void HookVTables();

private:
    static void BeginPlayHK(AFortMinigameSettingsBuilding* This);
    static inline void (*BeginPlayOG)(AFortMinigameSettingsBuilding*) = nullptr;
};
