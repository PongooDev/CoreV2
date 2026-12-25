#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_PlayerMarker.h"
#include "AbilitySystemComponent.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerState.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerMarker, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPlayerMarker)

static UFunction* CorePawnDiedFunction = nullptr;

AFortAthenaMutator_PlayerMarker* AFortAthenaMutator_PlayerMarker::GetCurrent(UWorld* World)
{
    AFortGameStateAthena* const GameState = World && StaticClass() && Member_PlayerMarkerMarkerEffectClass.IsAvailable() && Member_MaxTeamAliveCountForMarker.IsAvailable()
        ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const TArray<UObject*>* const Mutators = GameState ? GameState->GetGameplayMutatorList() : nullptr;
    for (int32_t Index = 0; Mutators && Index < Mutators->Num(); ++Index)
    {
        if (AFortAthenaMutator_PlayerMarker* const Mutator = Cast<AFortAthenaMutator_PlayerMarker>((*Mutators)[Index]))
        {
            return Mutator;
        }
    }
    return nullptr;
}

void AFortAthenaMutator_PlayerMarker::HandleInitNewPlayer(AController* NewPlayer)
{
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* const Pawn = NewPlayer ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(NewPlayer->Pawn))) : nullptr;
    AFortPlayerState* const PlayerState = NewPlayer ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(NewPlayer->PlayerState))) : nullptr;
    if (Role != ROLE_Authority || !Pawn || !PlayerState || !AFortPlayerPawnAthena::HasOnFortPlayerDied())
    {
        return;
    }
    static const bool bAdded = []
    {
        const UFunction* const Signature = AFortPlayerPawnAthena::StaticClass()->FindDelegateSignature(L"OnFortPlayerDied");
        CorePawnDiedFunction = Signature ? StaticClass()->AddNativeFunction(L"CoreOnPawnDied", &execCoreOnPawnDied, Signature) : nullptr;
        return CorePawnDiedFunction != nullptr;
    }();
    if (!bAdded)
    {
        return;
    }
    FMulticastScriptDelegate& OnFortPlayerDied = Pawn->OnFortPlayerDied;
    OnFortPlayerDied.AddUniqueDynamic(this, CorePawnDiedFunction->GetFName());
    // A marked player who came back: the effect's ability works on the pawn it was granted with.
    const TStructArray<FPlayerMarkerMutatorEffectData>& Marked = PlayerMarkerEffectDataArray;
    for (int32_t Index = 0; Index < Marked.Num(); ++Index)
    {
        if (static_cast<AFortPlayerState*>(Marked[Index].MarkedPlayerState) == PlayerState)
        {
            MarkPlayer(PlayerState);
            break;
        }
    }
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_PlayerMarker::execCoreOnPawnDied)
{
    P_GET_OBJECT(AFortPlayerPawnAthena, Z_Param_DeadPawn);
    P_FINISH;
    P_NATIVE_BEGIN;
#if WITH_SERVER_CODE
    AFortAthenaMutator_PlayerMarker* const This = static_cast<AFortAthenaMutator_PlayerMarker*>(Context);
    AFortPlayerStateAthena* const Dead = Z_Param_DeadPawn ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<APawn*>(Z_Param_DeadPawn)->PlayerState))) : nullptr;
    if (Dead)
    {
        This->UpdateMarkersOfTeamNextTick(static_cast<uint8_t>(Dead->TeamIndex));
    }
#endif
    P_NATIVE_END;
}

void AFortAthenaMutator_PlayerMarker::UpdateMarkersOfTeamNextTick(uint8_t Team)
{
#if WITH_SERVER_CODE
    if (UWorld* const World = GetWorld())
    {
        const FWeakObjectPtr WeakThis(reinterpret_cast<UObject*>(this));
        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis, Team]()
        {
            if (AFortAthenaMutator_PlayerMarker* const Mutator = reinterpret_cast<AFortAthenaMutator_PlayerMarker*>(WeakThis.Get()))
            {
                Mutator->UpdateMarkersOfTeam(Team);
            }
        }));
    }
#endif
}

bool AFortAthenaMutator_PlayerMarker::IsInMatch(AController* Controller)
{
    AFortPawn* const Pawn = Controller ? Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
    if (Pawn && !Pawn->IsDead())
    {
        return true;
    }
    AFortGameModeAthena* const GameMode = Controller ? AFortGameModeAthena::GetCurrent(Controller) : nullptr;
    AFortPlayerState* const PlayerState = Controller ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    return GameMode && PlayerState && GameMode->IsRespawningAllowed(PlayerState);
}

void AFortAthenaMutator_PlayerMarker::UpdateMarkersOfTeam(uint8_t Team)
{
#if WITH_SERVER_CODE
    AGameStateBase* const GameState = GetWorld() ? GetWorld()->GetGameState() : nullptr;
    if (!GameState)
    {
        return;
    }
    TArray<AFortPlayerState*> Alive;
    for (APlayerState* const State : static_cast<TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* const PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State));
        if (PlayerState && static_cast<uint8_t>(PlayerState->TeamIndex) == Team && IsInMatch(PlayerState->GetOwningController()))
        {
            Alive.Add(PlayerState);
        }
    }
    if (Alive.Num() == 0 || static_cast<float>(Alive.Num()) > static_cast<const FScalableFloat&>(MaxTeamAliveCountForMarker).GetValueAtLevel(0.0f))
    {
        return;
    }
    for (AFortPlayerState* const PlayerState : Alive)
    {
        bool bMarked = false;
        TStructArray<FPlayerMarkerMutatorEffectData>& Marked = PlayerMarkerEffectDataArray;
        for (int32_t Index = 0; Index < Marked.Num(); ++Index)
        {
            bMarked = bMarked || static_cast<AFortPlayerState*>(Marked[Index].MarkedPlayerState) == PlayerState;
        }
        if (!bMarked)
        {
            Marked.AddDefaulted().MarkedPlayerState = PlayerState;
            MarkPlayer(PlayerState);
        }
    }
    ForceNetUpdate();
    UE_LOG(LogFortPlayerMarker, Log, TEXT("Player markers: team %d has %d players left, all of them marked"), static_cast<int32_t>(Team), Alive.Num());
#endif
}

void AFortAthenaMutator_PlayerMarker::MarkPlayer(AFortPlayerState* PlayerState)
{
#if WITH_SERVER_CODE
    UAbilitySystemComponent* const AbilitySystem = PlayerState->AbilitySystemComponent;
    UClass* const Effect = PlayerMarkerMarkerEffectClass;
    if (AbilitySystem && Effect)
    {
        AbilitySystem->RemoveActiveGameplayEffectBySourceEffect(Effect);
        AbilitySystem->BP_ApplyGameplayEffectToSelf(Effect, 1.0f);
    }
#endif
}
