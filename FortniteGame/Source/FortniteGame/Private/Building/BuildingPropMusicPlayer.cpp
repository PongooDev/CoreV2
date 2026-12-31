#include "pch.h"
#include "Building/BuildingPropMusicPlayer.h"
#include "Building/BuildingPropPlaygroundMusicPlayer.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortBuilding, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortBuilding)

DEFINE_LOG_CATEGORY_STATIC(LogFortMusic, Log, All);

static TWeakObjectPtr<UWorld> PlayingByDefaultWorld;

// A parameterless exec ("Code += !!Code", then "jmp Body") whose body is the shared empty function.
static bool ExecJumpsToStub(UFunction* Function)
{
    if (Finder::ExecHasNoBody(Function))
    {
        return true;
    }
    const uintptr_t Exec = Function ? reinterpret_cast<uintptr_t>(Function->GetNativeFunc()) : 0;
    if (!Exec)
    {
        return false;
    }
    static constexpr uint8_t TailJump[] = { 0x4C, 0x89, 0x42, 0x20, 0xE9 }; // mov [rdx+20h], r8; jmp rel32
    for (uintptr_t Address = Exec; Address < Exec + 0x20; ++Address)
    {
        if (FMemory::Memcmp(reinterpret_cast<const void*>(Address), TailJump, sizeof(TailJump)) == 0)
        {
            return Finder::IsStubFunction(Finder::RelativeTarget(Address + 4, 1, 5));
        }
    }
    return false;
}

// 7.40 to 9.01 strip the body: the exec (9.00 CL-6337466 0xA1E060, 8.51 0xA40010, 9.01 0xA1E5A0) is the shared
// parameterless one that jumps to the empty function, so a radio kept the track its BeginPlay gave it whatever its
// options said. The options themselves are applied by the intact ServerUpdateActorOptions_Implementation (9.00 0x17BB450)
// through UFortActorOptionsComponent::SetPropertyOverrides (0x12E02F0), which broadcasts OnAnyPropertyChanged.
// SavedTrackName is the track's asset name: the client's spinner writes it from the chosen row's MusicTrackPath
// (TrackNameToAssetName, 9.00 0x143D6B0), and MusicArray holds the enabled rows' MusicTrackPaths in order (BeginPlay
// 0x1196AA0), which SongIndex indexes on the clients.
void ABuildingPropMusicPlayer::StartSongForOptionsChange()
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return;
    }
    FMusicPlayerData& SongData = GetMember_PlayingSongData();
    int32_t NewSongIndex = INDEX_NONE;
    if (PlaybackType == EMusicTrackPlayback::Enabled)
    {
        const TArray<TAssetPtr<UObject>>& Songs = GetMember_MusicArray();
        // Core's: a track name that matches none of the tracks (none chosen yet) keeps the one playing, or the first.
        NewSongIndex = SongData.SongIndex >= 0 && SongData.SongIndex < Songs.Num() ? SongData.SongIndex : (Songs.Num() > 0 ? 0 : INDEX_NONE);
        const FString& TrackName = GetMember_SavedTrackName();
        for (int32_t Index = 0; TrackName.Len() > 0 && Index < Songs.Num(); ++Index)
        {
            if (_wcsicmp(*SoftElementAt(Songs, Index).ToStringReference().GetAssetName(), *TrackName) == 0)
            {
                NewSongIndex = Index;
                break;
            }
        }
    }
    // The same song keeps playing, unless it was never started: a radio's BeginPlay (10.40's
    // ABuildingPropPlaygroundMusicPlayer 0x131E0D0) picks song 0 without a start time, and the clients play from
    // ServerWorldTime - ServerTimeSongStarted (0x13CDB13), past the song's end for a start time of 0.
    if (NewSongIndex == SongData.SongIndex && (NewSongIndex == INDEX_NONE || SongData.ServerTimeSongStarted > 0.0f))
    {
        return;
    }
    FlushNetDormancy();
    SongData.SongIndex = NewSongIndex;
    UWorld* World = GetWorld();
    SongData.ServerTimeSongStarted = World ? World->GetTimeSeconds() : 0.0f;
    ForceNetUpdate();
    UE_LOG(LogFortMusic, Log, TEXT("StartSongForOptionsChange: %s plays song %d (%s)"), *GetName(), NewSongIndex, *GetMember_SavedTrackName());
#endif
}

// Epic's place is the server half of ABuildingPropMusicPlayer::BeginPlay, which every build from 7.40 strips: 10.40's
// (0x13B64B0) only fills MusicArray and plays on clients, the playground radio's (0x131E0D0) picks song 0, and nothing
// reads bPlayingByDefault (BP_CreativeRadio: true) any more. A placed radio then had song 0 with no start time and the
// clients played it from past its end, so it stayed silent until an option changed the song. A radio loaded with its
// island gets its song from its options (OnPropertiesLoaded -> StartSongForOptionsChange) and is left alone here.
void ABuildingPropMusicPlayer::StartPlayingByDefault()
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || IsPendingKill() || !Member_bPlayingByDefault.IsAvailable() || !bPlayingByDefault)
    {
        return;
    }
    FMusicPlayerData& SongData = GetMember_PlayingSongData();
    if (SongData.ServerTimeSongStarted > 0.0f || PlaybackType != EMusicTrackPlayback::Enabled)
    {
        return;
    }
    StartSongForOptionsChange();
#endif
}

void ABuildingPropMusicPlayer::BindWorld(UWorld* World)
{
#if WITH_SERVER_CODE
    if (!World || !StaticClass() || !FindStaticFunction_StartSongForOptionsChange() || PlayingByDefaultWorld.Get() == World)
    {
        return;
    }
    PlayingByDefaultWorld = World;
    // OnActorSpawned can come before a deferred spawn's BeginPlay, which picks the song: the next tick.
    const FDelegateHandle Handle = World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateLambda([](AActor* Actor)
    {
        ABuildingPropMusicPlayer* Radio = Actor ? Cast<ABuildingPropMusicPlayer>(reinterpret_cast<UObject*>(Actor)) : nullptr;
        UWorld* RadioWorld = Radio ? Radio->GetWorld() : nullptr;
        if (!RadioWorld || Radio->Role != ROLE_Authority)
        {
            return;
        }
        const TWeakObjectPtr<ABuildingPropMusicPlayer> WeakRadio(Radio);
        RadioWorld->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakRadio]
        {
            if (ABuildingPropMusicPlayer* Spawned = WeakRadio.Get())
            {
                Spawned->StartPlayingByDefault();
                if (ABuildingPropPlaygroundMusicPlayer* PlaygroundRadio = Cast<ABuildingPropPlaygroundMusicPlayer>(Spawned))
                {
                    PlaygroundRadio->BindPlaybackEvents();
                }
            }
        }));
    }));
    UE_LOG(LogFortBuilding, Log, TEXT("Creative: radios that play by default start their song as they are placed (UWorld::OnActorSpawned)%s"),
        Handle.IsValid() ? L"" : L": not bound, the world's OnActorSpawned wasn't found");
#endif
}

DEFINE_FUNCTION(ABuildingPropMusicPlayer::execStartSongForOptionsChange)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingPropMusicPlayer*>(Context)->StartSongForOptionsChange();
    P_NATIVE_END;
}

void ABuildingPropMusicPlayer::HookNatives()
{
#if WITH_SERVER_CODE
    // 7.40 adds the class.
    UFunction* Function = StaticClass() ? FindStaticFunction_StartSongForOptionsChange() : nullptr;
    if (!Function)
    {
        return;
    }
    if (!ExecJumpsToStub(Function))
    {
        UE_LOG(LogFortBuilding, Log, TEXT("Finder: ABuildingPropMusicPlayer::StartSongForOptionsChange is native in this build"));
        return;
    }
    Function->SetNativeFunc(&execStartSongForOptionsChange);
    UE_LOG(LogFortBuilding, Log, TEXT("Hook ABuildingPropMusicPlayer::StartSongForOptionsChange: native"));
#endif
}
