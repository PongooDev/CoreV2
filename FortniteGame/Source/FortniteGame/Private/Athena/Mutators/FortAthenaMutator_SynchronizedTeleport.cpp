#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_SynchronizedTeleport.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Math/Rotator.h"
#include "Templates/Casts.h"

static AFortPlayerPawnAthena* LivingPawnOf(AController* Controller)
{
    AFortPlayerPawnAthena* const Pawn = Controller ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
    return Pawn && !Pawn->IsDead() ? Pawn : nullptr;
}

int32_t AFortAthenaMutator_SynchronizedTeleport::BeginGroupTeleport(TArray<FSynchronizedTeleportPlayer>& Players)
{
    int32_t Teleported = 0;
#if WITH_SERVER_CODE
    const uint8_t Hold = EFortPawnStasisMode::StaticEnum() ? static_cast<uint8_t>(EFortPawnStasisMode::GetNoMovementOrFalling()) : Reflection::InvalidEnumValue;
    const bool bCanHold = Hold != Reflection::InvalidEnumValue;
    TArray<AController*>& Held = PlayersInStasis;
    for (FSynchronizedTeleportPlayer& Player : Players)
    {
        APlayerState* const State = reinterpret_cast<APlayerState*>(Player.FortPlayerState);
        AController* const Controller = State ? Cast<AController>(reinterpret_cast<UObject*>(reinterpret_cast<AActor*>(State)->GetOwner())) : nullptr;
        AFortPlayerPawnAthena* const Pawn = LivingPawnOf(Controller);
        if (!Pawn)
        {
            continue;
        }
        // The hold comes first: NoMovementOrFalling keeps the pawn at the place the teleport gives it, in the air too.
        const bool bHeld = bCanHold && Pawn->SetStasisMode(Hold);
        if (bHeld && !Held.Contains(Controller))
        {
            Held.Add(Controller);
        }
        const FRotator Rotation(0.0f, Player.TeleportYaw, 0.0f);
        reinterpret_cast<AActor*>(Pawn)->TeleportTo(Player.TeleportLocation, Rotation);
        // The owning client learns of a server teleport only from its next move's correction; the reliable RPC puts its
        // pawn there at once (see AFortAthenaMutator_Cobalt::TeleportPlayersToStormShields, CoreV2 #1089).
        if (APlayerController* const PlayerController = Cast<APlayerController>(reinterpret_cast<UObject*>(Controller)))
        {
            PlayerController->ClientSetLocation(Player.TeleportLocation, Rotation);
        }
        if (!bHeld)
        {
            // Nothing holds the pawn up there (the build's SetStasisMode or the enum wasn't read): it skydives at once.
            Pawn->BeginSkydiving(true);
        }
        Player.bHasTeleported = true;
        ++Teleported;
    }
#endif
    return Teleported;
}

int32_t AFortAthenaMutator_SynchronizedTeleport::ReleasePlayersInStasis()
{
    int32_t Released = 0;
#if WITH_SERVER_CODE
    TArray<AController*>& Held = PlayersInStasis;
    for (AController* const Controller : Held)
    {
        AFortPlayerPawnAthena* const Pawn = LivingPawnOf(Controller);
        if (!Pawn || !Pawn->SetStasisMode(EFortPawnStasisMode::GetNone()))
        {
            continue;
        }
        // Held in the air, the pawn's movement is still the mode it had on the ground: the skydive starts the fall.
        Pawn->BeginSkydiving(true);
        ++Released;
    }
    Held.Empty();
#endif
    return Released;
}
