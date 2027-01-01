#include "pch.h"
#include "FortTeamInfo.h"
#include "Building/BuildingActor.h"
#include "Finder.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "Player/FortPlayerState.h"
#include "Pawns/FortPawn.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/ScriptDelegates.h"

static bool ResolveSetHealthAndShieldFor(AFortPlayerStateZone* PlayerState)
{
    if (!PlayerState || !AFortPlayerState::HasPlayerTeamPrivate() || !AFortPlayerStateZone::HasHealthAndShield())
    {
        return false;
    }
    const uint8_t* const State = reinterpret_cast<const uint8_t*>(PlayerState);
    return Finder::ResolveTeamPrivateHealthAndShieldLive(reinterpret_cast<const uint8_t*>(&PlayerState->PlayerTeamPrivate) - State,
        reinterpret_cast<const uint8_t*>(&PlayerState->MaxShield) - State);
}

bool AFortTeamPrivateInfo::ResolveSetHealthAndShield()
{
#if WITH_SERVER_CODE
    UClass* StateClass = AFortPlayerStateZone::StaticClass();
    return StateClass && ResolveSetHealthAndShieldFor(reinterpret_cast<AFortPlayerStateZone*>(StateClass->GetDefaultObject()));
#else
    return false;
#endif
}

bool AFortTeamPrivateInfo::SetHealthAndShield(AFortPlayerStateZone* PlayerState)
{
#if WITH_SERVER_CODE
    if (!ResolveSetHealthAndShieldFor(PlayerState))
    {
        return false;
    }
    Natives::AFortTeamPrivateInfo_SetHealthAndShield(this, PlayerState);
    return true;
#else
    return false;
#endif
}

bool AFortTeamPrivateInfo::ResolvePlayerStateEntries()
{
#if WITH_SERVER_CODE
    UClass* TeamClass = AFortTeamInfo::HasPrivateInfo() ? AFortTeamInfo::StaticClass() : nullptr;
    AFortTeamInfo* Team = TeamClass ? reinterpret_cast<AFortTeamInfo*>(TeamClass->GetDefaultObject()) : nullptr;
    return Team && Finder::ResolveTeamPrivatePlayerStateLive(reinterpret_cast<const uint8_t*>(&Team->PrivateInfo) - reinterpret_cast<const uint8_t*>(Team));
#else
    return false;
#endif
}

bool AFortTeamPrivateInfo::AddPlayerState(AFortPlayerStateZone* PlayerState)
{
#if WITH_SERVER_CODE
    if (!PlayerState || !ResolvePlayerStateEntries())
    {
        return false;
    }
    // Adds nothing for a player state it already has.
    Natives::AFortTeamPrivateInfo_AddPlayerState(this, PlayerState);
    return true;
#else
    return false;
#endif
}

bool AFortTeamPrivateInfo::RemovePlayerState(AFortPlayerStateZone* PlayerState)
{
#if WITH_SERVER_CODE
    if (!PlayerState || !ResolvePlayerStateEntries())
    {
        return false;
    }
    Natives::AFortTeamPrivateInfo_RemovePlayerState(this, PlayerState);
    return true;
#else
    return false;
#endif
}

bool AFortTeamInfo::IsActorSpotted(const AActor* Actor) const
{
    TStructArray<FTeamSpottedActorInfo>& Infos = TeamSpottedActors.SpottedActorInfo;
    for (int32_t Index = 0; Role == ROLE_Authority && Actor && Index < Infos.Num(); ++Index)
    {
        if (static_cast<AActor*>(Infos[Index].SpottedActor) == Actor)
        {
            return true;
        }
    }
    return false;
}

void AFortTeamInfo::AddSpottedActor(AFortPlayerController* Spotter, AActor* SpottedActor)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !SpottedActor)
    {
        return;
    }

    FTeamSpottedActorInfoArray& SpottedActors = TeamSpottedActors;
    TStructArray<FTeamSpottedActorInfo>& Infos = SpottedActors.SpottedActorInfo;
    for (int32_t Index = 0; Index < Infos.Num(); ++Index)
    {
        if (static_cast<AActor*>(Infos[Index].SpottedActor) == SpottedActor)
        {
            return;
        }
    }

    FTeamSpottedActorInfo& Info = Infos.AddDefaulted();
    Info.Spotter = Spotter;
    Info.SpottedActor = SpottedActor;
    SpottedActors.MarkItemDirty(Info);

    const FScriptDelegate OnDiedDelegate(this, StaticFunction_OnSpottedActorDied()->GetFName());
    if (AFortPawn* SpottedPawn = Cast<AFortPawn>(SpottedActor))
    {
        FMulticastScriptDelegate& OnDied = SpottedPawn->OnDied;
        OnDied.AddUnique(OnDiedDelegate);
    }
    else if (ABuildingActor* SpottedBuilding = Cast<ABuildingActor>(SpottedActor))
    {
        FMulticastScriptDelegate& OnDied = SpottedBuilding->OnDied;
        OnDied.AddUnique(OnDiedDelegate);
    }
#endif
}

bool AFortTeamInfoAthena::SetTeamIsDead()
{
    if (!Finder::ResolveTeamIsDeadLive())
    {
        return false;
    }
    uint8_t& bTeamIsDead = *(reinterpret_cast<uint8_t*>(this) + Natives::AFortTeamInfoAthena_bTeamIsDead);
    const bool bWasDead = bTeamIsDead != 0;
    bTeamIsDead = 1;
    return !bWasDead;
}

int32_t AFortTeamInfoAthena::GetTeamPlacement() const
{
    // The int after bTeamIsDead, as the finder has it (12.00 +0x380 after +0x37C, 13.00 +0x388 after +0x384).
    return Finder::ResolveTeamIsDeadLive() ? FMath::Max(*reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(this) + Natives::AFortTeamInfoAthena_bTeamIsDead + 4), 0) : 0;
}
