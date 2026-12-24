#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_SynchronizedTeleport.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Internationalization/Text.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortSynchronizedTeleport, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortSynchronizedTeleport)

// The group teleport under way. 21.40 keeps InProgressTeleportPlayerIDs and TelportFailsafeTimerHandle on the mutator; the
// builds with this one don't reflect them.
struct FGroupTeleport
{
    FWeakObjectPtr Mutator;
    TArray<FWeakObjectPtr> InProgressTeleportPlayers;
    FTimerHandle TelportFailsafeTimerHandle;
    TFunction<void(AFortPlayerStateAthena*)> OnCompleteForPlayer;
    TFunction<void()> OnComplete;
};
static FGroupTeleport GroupTeleport;

static AFortPlayerPawnAthena* LivingPawnOf(AController* Controller)
{
    AFortPlayerPawnAthena* const Pawn = Controller ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
    return Pawn && !Pawn->IsDead() ? Pawn : nullptr;
}

// Whether the group teleport under way still waits for the player.
static bool IsTeleportInProgress(const AFortAthenaMutator_SynchronizedTeleport* Mutator, const AFortPlayerStateAthena* PlayerState)
{
    return PlayerState && GroupTeleport.Mutator.Get() == reinterpret_cast<const UObject*>(Mutator)
        && GroupTeleport.InProgressTeleportPlayers.ContainsByPredicate([PlayerState](const FWeakObjectPtr& Player) { return Player.Get() == reinterpret_cast<const UObject*>(PlayerState); });
}

// One player's pawn goes to its place, and with bHold is held there. False without a living pawn.
static bool TeleportPlayer(AFortAthenaMutator_SynchronizedTeleport* Mutator, AController* Controller, const FVector& Location, const FRotator& Rotation, bool bHold, bool bSkydive)
{
    AFortPlayerPawnAthena* const Pawn = LivingPawnOf(Controller);
    if (!Pawn)
    {
        return false;
    }
    // The hold comes first: NoMovementOrFalling keeps the pawn at the place the teleport gives it, in the air too.
    const uint8_t Hold = EFortPawnStasisMode::StaticEnum() ? static_cast<uint8_t>(EFortPawnStasisMode::GetNoMovementOrFalling()) : Reflection::InvalidEnumValue;
    const bool bHeld = bHold && Hold != Reflection::InvalidEnumValue && Pawn->SetStasisMode(Hold);
    TArray<AController*>& Held = Mutator->PlayersInStasis;
    if (bHeld && !Held.Contains(Controller))
    {
        Held.Add(Controller);
    }
    reinterpret_cast<AActor*>(Pawn)->TeleportTo(Location, Rotation);
    // The owning client learns of a server teleport only from its next move's correction; the reliable RPC puts its
    // pawn there at once (see AFortAthenaMutator_Cobalt::TeleportPlayersToStormShields, CoreV2 #1089).
    if (APlayerController* const PlayerController = Cast<APlayerController>(reinterpret_cast<UObject*>(Controller)))
    {
        PlayerController->ClientSetLocation(Location, Rotation);
    }
    if (!bHeld && bSkydive)
    {
        // Nothing holds the pawn up there (the build's SetStasisMode or the enum wasn't read): it skydives at once.
        Pawn->BeginSkydiving(true);
    }
    return true;
}

int32_t AFortAthenaMutator_SynchronizedTeleport::BeginGroupTeleport(TArray<FSynchronizedTeleportPlayer>& Players)
{
    int32_t Teleported = 0;
#if WITH_SERVER_CODE
    for (FSynchronizedTeleportPlayer& Player : Players)
    {
        AFortPlayerStateAthena* const PlayerState = Player.FortPlayerState;
        if (TeleportPlayer(this, PlayerState ? PlayerState->GetOwningController() : nullptr, Player.TeleportLocation, FRotator(0.0f, Player.TeleportYaw, 0.0f), true, true))
        {
            Player.bHasTeleported = true;
            ++Teleported;
        }
    }
#endif
    return Teleported;
}

void AFortAthenaMutator_SynchronizedTeleport::BeginGroupTeleport(const TArray<FSynchronizedTeleportPlayer>& Players, const FText& HudReasonText, TFunction<void(AFortPlayerStateAthena*)> OnCompleteForPlayer,
    TFunction<void()> OnComplete)
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    if (!World)
    {
        return;
    }
    EndGroupTeleport();
    SetTeleportComplete(false);
    GroupTeleport.Mutator = reinterpret_cast<const UObject*>(this);
    GroupTeleport.OnCompleteForPlayer = OnCompleteForPlayer;
    GroupTeleport.OnComplete = OnComplete;
    for (const FSynchronizedTeleportPlayer& Player : Players)
    {
        GroupTeleport.InProgressTeleportPlayers.Add(FWeakObjectPtr(reinterpret_cast<const UObject*>(Player.FortPlayerState)));
    }
    // Without a value (no row, or 0) 13.40's own 25 s: a player who leaves while the place streams in never completes, and
    // the others are held until the group does.
    const float FailsafeTimeout = Member_TeleportFailsafeTimeout.IsAvailable() ? TeleportFailsafeTimeout.GetValueAtLevel(0.0f) : 0.0f;
    World->GetTimerManager().SetTimer(GroupTeleport.TelportFailsafeTimerHandle, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_SynchronizedTeleport::OnTeleportFailsafeTimeout),
        FailsafeTimeout > 0.0f ? FailsafeTimeout : 25.0f, false);
    const FWeakObjectPtr WeakThis(reinterpret_cast<const UObject*>(this));
    for (const FSynchronizedTeleportPlayer& Player : Players)
    {
        AFortPlayerStateAthena* const PlayerState = Player.FortPlayerState;
        AController* const Controller = PlayerState ? PlayerState->GetOwningController() : nullptr;
        const FRotator Rotation(0.0f, Player.TeleportYaw, 0.0f);
        AFortPlayerControllerAthena* const PlayerController = LivingPawnOf(Controller) ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller)) : nullptr;
        if (PlayerController && PlayerController->StartDelayedTeleport(Player.TeleportLocation, Rotation, TEXT("SynchronizedTeleport"), &HudReasonText))
        {
            PlayerController->FinishDelayedTeleportWhenReady([WeakThis](AFortPlayerControllerAthena* ReadyController, const FVector& Location, const FRotator& ReadyRotation)
            {
                AFortAthenaMutator_SynchronizedTeleport* const Mutator = reinterpret_cast<AFortAthenaMutator_SynchronizedTeleport*>(WeakThis.Get());
                AController* const Ready = reinterpret_cast<AController*>(ReadyController);
                if (Mutator)
                {
                    // Held only while the group waits for it: afterwards nobody would let the player go.
                    AFortPlayerStateAthena* const ReadyState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Ready->PlayerState)));
                    TeleportPlayer(Mutator, Ready, Location, ReadyRotation, IsTeleportInProgress(Mutator, ReadyState), false);
                    Mutator->OnPlayerTeleported(ReadyState);
                }
            });
            continue;
        }
        TeleportPlayer(this, Controller, Player.TeleportLocation, Rotation, true, false);
        OnPlayerTeleported(PlayerState);
    }
    if (Players.Num() == 0)
    {
        CompleteGroupTeleport();
    }
#endif
}

void AFortAthenaMutator_SynchronizedTeleport::OnPlayerTeleported(AFortPlayerStateAthena* PlayerState)
{
    if (!IsTeleportInProgress(this, PlayerState))
    {
        return;
    }
    GroupTeleport.InProgressTeleportPlayers.RemoveAll([PlayerState](const FWeakObjectPtr& Player) { return Player.Get() == reinterpret_cast<const UObject*>(PlayerState); });
    if (GroupTeleport.OnCompleteForPlayer)
    {
        GroupTeleport.OnCompleteForPlayer(PlayerState);
    }
    if (GroupTeleport.InProgressTeleportPlayers.Num() == 0)
    {
        CompleteGroupTeleport();
    }
}

void AFortAthenaMutator_SynchronizedTeleport::OnTeleportFailsafeTimeout()
{
    UE_LOG(LogFortSynchronizedTeleport, Warning, TEXT("%s: %d player(s) of the group teleport weren't ready in time, it goes on without them"), *GetName(), GroupTeleport.InProgressTeleportPlayers.Num());
    GroupTeleport.InProgressTeleportPlayers.Empty();
    CompleteGroupTeleport();
}

void AFortAthenaMutator_SynchronizedTeleport::SetTeleportComplete(bool bComplete)
{
    if (Member_bTeleportComplete.IsAvailable() && bTeleportComplete != bComplete)
    {
        bTeleportComplete = bComplete;
        ForceNetUpdate();
    }
}

void AFortAthenaMutator_SynchronizedTeleport::EndGroupTeleport()
{
    if (GetWorld())
    {
        GetWorld()->GetTimerManager().ClearTimer(GroupTeleport.TelportFailsafeTimerHandle);
    }
    GroupTeleport = FGroupTeleport();
    SetTeleportComplete(true);
}

void AFortAthenaMutator_SynchronizedTeleport::CompleteGroupTeleport()
{
#if WITH_SERVER_CODE
    const TFunction<void()> OnComplete = GroupTeleport.OnComplete;
    EndGroupTeleport();
    if (OnComplete)
    {
        OnComplete();
    }
#endif
}

int32_t AFortAthenaMutator_SynchronizedTeleport::ReleasePlayersInStasis(bool bSkydive)
{
    int32_t Released = 0;
#if WITH_SERVER_CODE
    // A group teleport still under way ends here: a player it moves later isn't held.
    if (GroupTeleport.Mutator.Get() == reinterpret_cast<const UObject*>(this))
    {
        EndGroupTeleport();
    }
    TArray<AController*>& Held = PlayersInStasis;
    for (AController* const Controller : Held)
    {
        AFortPlayerPawnAthena* const Pawn = LivingPawnOf(Controller);
        if (!Pawn || !Pawn->SetStasisMode(EFortPawnStasisMode::GetNone()))
        {
            continue;
        }
        // Held in the air, the pawn's movement is still the mode it had on the ground: the skydive starts the fall.
        if (bSkydive)
        {
            Pawn->BeginSkydiving(true);
        }
        ++Released;
    }
    Held.Empty();
#endif
    return Released;
}
