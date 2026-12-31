#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class AFortGameStateAthena;
class AFortPlayerStateAthena;
class UAbilitySystemComponent;

// One mark (PaybackEffectDataArray's element, 13.30 and 13.20 0x30): KillerPlayerState is shown to VictimTeam from StartTime
// to EndTime (GetServerWorldTimeSeconds) for eliminating VictimPlayerStates. The first 8 bytes aren't reflected; the
// constructor (13.30 0x2D74BF0: -1, then 0) and the copy make them an FActiveGameplayEffectHandle, the mark's effect.
struct FPaybackMutatorEffectData
{
    DefineUnrealStruct(FPaybackMutatorEffectData, FortniteGame)

    FActiveGameplayEffectHandle EffectHandle;
    AFortPlayerStateAthena* KillerPlayerState = nullptr;
    uint8_t VictimTeam = 0xFF;
    TArray<AFortPlayerStateAthena*> VictimPlayerStates;
    float StartTime = 0.0f;
    float EndTime = 0.0f;
};
static_assert(sizeof(FPaybackMutatorEffectData) == 0x30);

// 13.30's Payback! (Playlist_RespawnPB_Duos and Playlist_Respawn_Squads, RespawnPBMutator_C): whoever eliminates a player is
// marked for that player's team, and eliminating them while marked is worth ExtraPointsPerPaybackKill more. The class is
// also in 13.20, whose playlists with it were never offered.
//
// The build keeps the clients' half: the replicated PaybackEffectDataArray and its getters (13.30 0x1FE51C0: an entry
// counts while now <= EndTime), and NetMulticast_OnPaybackKill (slot 0x1A0). OnDeadStateChanged, the server's half, is
// the empty function (13.30 exec 0x2D35EF0, 13.20 0x2CBB990), and its binding is gone from BeginPlay (0x1F7DA60).
class AFortAthenaMutator_Payback : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_Payback, FortniteGame)
    DefineUFunction(OnDeadStateChanged)
    DefineUFunction(NetMulticast_OnPaybackKill)

public:
    DefineUProperty(UClass*, PaybackMarkerEffectClass)
    DefineUStructProperty(FScalableFloat, bEffectLastsUntilRespawn)
    DefineUStructProperty(FScalableFloat, DefaultEffectDuration)
    DefineUProperty(FGameplayTag, SetByCallerDurationTag)
    DefineUStructProperty(FScalableFloat, bNewEffectPerKill)
    DefineUStructProperty(FScalableFloat, ExtraPointsPerPaybackKill)

private:
    using FEffectDataArray = TArray<FPaybackMutatorEffectData>;
    static inline Reflection::FMemberInfo Member_PaybackEffectDataArray{ &StaticReflectionOwner, TEXT("PaybackEffectDataArray"), sizeof(FEffectDataArray), Reflection::EMemberKind::Value };
    FEffectDataArray& GetPaybackEffectDataArray() const { return Reflection::AccessMember<FEffectDataArray>(this, Member_PaybackEffectDataArray); }

public:
    // Best guess of the body: 21.40 has the class, but this empty (0x14934EC70) and nothing that writes a mark but
    // FindOrAddPaybackEffectData. The data, the getters and GA_ApplyPBMarker are the evidence.
    void OnDeadStateChanged(AFortPlayerStateAthena* VictimPlayerState, bool bDead);
    DECLARE_FUNCTION(execOnDeadStateChanged);

    // Core's name: a player died or is back, for the match's Payback mutator. Nothing outside Payback.
    static void NotifyDeadStateChanged(AFortGameStateAthena* GameState, AFortPlayerStateAthena* PlayerState, bool bDead);

    // Restores OnDeadStateChanged where the build has the class and stripped it.
    static void HookNatives();

private:
    // Epic's (21.40 0x1493356A0): the mark of KillerPlayerState for VictimTeam, or a new one.
    FPaybackMutatorEffectData& FindOrAddPaybackEffectData(AFortPlayerStateAthena* KillerPlayerState, uint8_t VictimTeam);
    // Core's: a new mark, whatever there is (bNewEffectPerKill).
    FPaybackMutatorEffectData& AddPaybackEffectData(AFortPlayerStateAthena* KillerPlayerState, uint8_t VictimTeam);
    // Marks KillerPlayerState for the victim's team until EndTime. Core's names, as ClearMark's.
    void MarkKiller(AFortPlayerStateAthena* KillerPlayerState, AFortPlayerStateAthena* VictimPlayerState, float Now, float Duration);

    static inline bool bNativesRestored = false;
};
