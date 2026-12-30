#include "pch.h"
#include "FortCheatManager_ArsenicInterface.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "Player/FortCheatManager.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"
#include "Templates/Tuple.h"

DEFINE_LOG_CATEGORY_STATIC(LogArsenicCheat, Log, All);

AFortPlayerController* UFortCheatManager_ArsenicInterface::GetPlayerController() const
{
    const UFortCheatManager* const CheatManager = Cast<UFortCheatManager>(GetOuter());
    return CheatManager ? CheatManager->GetPlayerController() : nullptr;
}

// To the player who typed the command, as UFortCheatManager's.
void UFortCheatManager_ArsenicInterface::Reply(const FString& Message) const
{
    AFortPlayerController* const PlayerController = UFortCheatManager::ReplyTo ? UFortCheatManager::ReplyTo : GetPlayerController();
    UE_LOG(LogArsenicCheat, Log, TEXT("%s: %s"), *GetNameSafe(PlayerController), *Message);
    if (PlayerController)
    {
        PlayerController->ClientMessage(Message);
    }
}

#if WITH_SERVER_CODE
static AFortPawn* LivingPawnOf(AController* Controller)
{
    AFortPawn* const Pawn = Controller ? Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
    return Pawn && !Pawn->IsDead() ? Pawn : nullptr;
}

// Everyone with a part in the mode, bots too.
static TArray<AController*> ParticipantsOf(const AFortPlayerController* PlayerController)
{
    TArray<AController*> Participants;
    UWorld* const World = PlayerController ? PlayerController->GetWorld() : nullptr;
    AGameStateBase* const GameState = World && UArsenicCorePlayerComponent::IsAvailable() ? World->GetGameState() : nullptr;
    if (!GameState)
    {
        return Participants;
    }
    for (APlayerState* const PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AController* const Controller = PlayerState ? Cast<AController>(reinterpret_cast<UObject*>(reinterpret_cast<AActor*>(PlayerState)->GetOwner())) : nullptr;
        if (UArsenicCorePlayerComponent::FindFor(Controller))
        {
            Participants.Add(Controller);
        }
    }
    return Participants;
}
#endif

// Eliminated, a living player comes back as a Shadow while the mode takes any (AFortAthenaMutator_ArsenicCore).
bool UFortCheatManager_ArsenicInterface::ConvertToGhost(AController* Controller) const
{
#if WITH_SERVER_CODE
    UArsenicCorePlayerComponent* const Component = Controller && UArsenicCorePlayerComponent::IsAvailable() ? UArsenicCorePlayerComponent::FindFor(Controller) : nullptr;
    AFortPawn* const Pawn = LivingPawnOf(Controller);
    if (!Component || !Pawn || Component->GetStatus() != EArsenicCorePlayerStatus::Human)
    {
        return false;
    }
    Pawn->ForceKillWithReason(FGameplayTag(), nullptr, nullptr);
    return true;
#else
    return false;
#endif
}

int32_t UFortCheatManager_ArsenicInterface::KillAll(EArsenicCorePlayerStatus Status) const
{
    int32_t Killed = 0;
#if WITH_SERVER_CODE
    for (AController* const Controller : ParticipantsOf(GetPlayerController()))
    {
        UArsenicCorePlayerComponent* const Component = UArsenicCorePlayerComponent::FindFor(Controller);
        AFortPawn* const Pawn = LivingPawnOf(Controller);
        // The one before may have ended the match.
        if (Component && Pawn && Component->GetStatus() == Status)
        {
            Pawn->ForceKillWithReason(FGameplayTag(), nullptr, nullptr);
            ++Killed;
        }
    }
#endif
    return Killed;
}

void UFortCheatManager_ArsenicInterface::ArsenicCoreConvertToGhost()
{
    Reply(ConvertToGhost(reinterpret_cast<AController*>(GetPlayerController())) ? TEXT("You are eliminated, to come back as a Shadow") : TEXT("You aren't alive in Midas' Revenge, or are a Shadow already"));
}

void UFortCheatManager_ArsenicInterface::ArsenicCoreConvertLookAtPawnToGhost()
{
#if WITH_SERVER_CODE
    const UFortCheatManager* const CheatManager = Cast<UFortCheatManager>(GetOuter());
    AFortPlayerController* const PlayerController = GetPlayerController();
    FVector Start;
    FRotator View;
    AController* Target = nullptr;
    if (CheatManager && CheatManager->GetPlayerViewPoint(Start, View))
    {
        // The one nearest the middle of the view, within Core's 5 degrees.
        const FVector Direction = View.Vector();
        float Best = 0.996f;
        for (AController* const Controller : ParticipantsOf(PlayerController))
        {
            AFortPawn* const Pawn = Controller != reinterpret_cast<AController*>(PlayerController) ? LivingPawnOf(Controller) : nullptr;
            const FVector ToPawn = Pawn ? Pawn->GetTransform().GetLocation() - Start : FVector();
            const float Distance = ToPawn.Size();
            const float Alignment = Distance > 0.0f ? (ToPawn | Direction) / Distance : 0.0f;
            if (Alignment > Best)
            {
                Best = Alignment;
                Target = Controller;
            }
        }
    }
    if (!Target)
    {
        Reply(TEXT("You look at no player or bot of Midas' Revenge"));
        return;
    }
    const APlayerState* const PlayerState = Target->PlayerState;
    const FString Name = PlayerState ? PlayerState->GetPlayerName() : GetNameSafe(Target);
    Reply(ConvertToGhost(Target) ? FString::Printf(TEXT("%s is eliminated, to come back as a Shadow"), *Name) : FString::Printf(TEXT("%s is a Shadow already"), *Name));
#endif
}

void UFortCheatManager_ArsenicInterface::ArsenicCoreKillAllGhosts()
{
    Reply(FString::Printf(TEXT("%d Shadows eliminated"), KillAll(EArsenicCorePlayerStatus::Ghost)));
}

void UFortCheatManager_ArsenicInterface::ArsenicCoreKillAllNonGhosts()
{
    Reply(FString::Printf(TEXT("%d of the living eliminated"), KillAll(EArsenicCorePlayerStatus::Human)));
}

DEFINE_FUNCTION(UFortCheatManager_ArsenicInterface::execArsenicCoreConvertToGhost)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager_ArsenicInterface*>(Context)->ArsenicCoreConvertToGhost();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager_ArsenicInterface::execArsenicCoreConvertLookAtPawnToGhost)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager_ArsenicInterface*>(Context)->ArsenicCoreConvertLookAtPawnToGhost();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager_ArsenicInterface::execArsenicCoreKillAllGhosts)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager_ArsenicInterface*>(Context)->ArsenicCoreKillAllGhosts();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager_ArsenicInterface::execArsenicCoreKillAllNonGhosts)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager_ArsenicInterface*>(Context)->ArsenicCoreKillAllNonGhosts();
    P_NATIVE_END;
}

void UFortCheatManager_ArsenicInterface::HookNatives()
{
    if (!StaticClass() || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    // Each UFunction gets its own native: the execs are shared.
    for (const auto& [Function, Native, Name] : {
             MakeTuple(FindStaticFunction_ArsenicCoreConvertToGhost(), &execArsenicCoreConvertToGhost, L"UFortCheatManager_ArsenicInterface::ArsenicCoreConvertToGhost"),
             MakeTuple(FindStaticFunction_ArsenicCoreConvertLookAtPawnToGhost(), &execArsenicCoreConvertLookAtPawnToGhost, L"UFortCheatManager_ArsenicInterface::ArsenicCoreConvertLookAtPawnToGhost"),
             MakeTuple(FindStaticFunction_ArsenicCoreKillAllGhosts(), &execArsenicCoreKillAllGhosts, L"UFortCheatManager_ArsenicInterface::ArsenicCoreKillAllGhosts"),
             MakeTuple(FindStaticFunction_ArsenicCoreKillAllNonGhosts(), &execArsenicCoreKillAllNonGhosts, L"UFortCheatManager_ArsenicInterface::ArsenicCoreKillAllNonGhosts"),
         })
    {
        if (Function)
        {
            Function->SetNativeFunc(Native);
            UE_LOG(LogArsenicCheat, Log, TEXT("Hook %s: native"), Name);
        }
    }
}
