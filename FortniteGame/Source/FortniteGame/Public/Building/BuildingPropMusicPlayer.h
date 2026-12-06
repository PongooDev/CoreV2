#pragma once

#include "Building/BuildingSMActor.h"
#include "UObject/AssetPtr.h"
#include "UObject/Stack.h"

enum class EMusicTrackPlayback : uint8_t
{
    Disabled,
    Enabled,
};

struct FMusicPlayerData
{
    int32_t SongIndex = -1;
    float ServerTimeSongStarted = 0.0f;
};

static_assert(sizeof(FMusicPlayerData) == 0x8);

// A prop that plays a track from MusicTrackTable (7.40 on): Creative's radio, BP_CreativeRadio (an
// ABuildingPropPlaygroundMusicPlayer). BeginPlay (intact) fills MusicArray from the table's enabled rows; the clients play
// MusicArray[PlayingSongData.SongIndex] from OnRep_PlayingSongData (intact), and stop at INDEX_NONE. The radio's options
// write SavedTrackName (the track's asset name) and PlaybackType on the server, and the Blueprint's OnPropertyChanged
// (bound to its options component's OnAnyPropertyChanged and OnPropertiesLoaded) calls StartSongForOptionsChange.
class ABuildingPropMusicPlayer : public ABuildingSMActor
{
    DefineUnrealClass(ABuildingPropMusicPlayer, FortniteGame)
    DefineUFunction(StartSongForOptionsChange)

public:
    DefineUProperty(TArray<TAssetPtr<UObject>>, MusicArray)
    DefineUProperty(FMusicPlayerData, PlayingSongData)
    DefineUProperty(FString, SavedTrackName)
    DefineUProperty(EMusicTrackPlayback, PlaybackType)
    // A bool on 7.40, a bitfield from 8.00. BP_CreativeRadio sets it.
    DefineBitfieldUProperty(bPlayingByDefault)

    void StartSongForOptionsChange();
    // Core's name (21.40 names none) for BeginPlay's stripped server half (see the .cpp): a radio that plays by default
    // starts its song now.
    void StartPlayingByDefault();
    // The world's radios from now on (UWorld::OnActorSpawned), the next tick after each spawns.
    static void BindWorld(UWorld* World);

    DECLARE_FUNCTION(execStartSongForOptionsChange);

    static void HookNatives();
};
