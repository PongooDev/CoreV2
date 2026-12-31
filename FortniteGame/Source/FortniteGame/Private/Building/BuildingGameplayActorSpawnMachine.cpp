#include "pch.h"
#include "Building/BuildingGameplayActorSpawnMachine.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerControllerAthenaXPComponent.h"
#include "Athena/FortPlayerStateAthena.h"
#include "AthenaPlayerMatchReport.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "Player/FortPlayerController.h"
#include "Quests/FortQuestManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "Kismet/GameplayStatics.h"
#include "UObject/WeakObjectPtr.h"
#include "Templates/UnrealTemplate.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortBuilding, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortBuilding)

// An object pointer member of Object, by its reflected name (Blueprint members Core has no wrapper for).
static UObject* ObjectProperty(UObject* Object, const wchar_t* Name)
{
    UProperty* Property = Object ? Object->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    return Property && Property->ElementSize == sizeof(UObject*) ? *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(Object) + Property->GetOffset_ForInternal()) : nullptr;
}

// The controller of the game state's player whose UniqueId is Id (compared as strings, as AFortMinigame::
// PlayerStateOf does).
static AFortPlayerControllerAthena* ControllerOf(UWorld* World, const FUniqueNetIdRepl& Id)
{
    AGameStateBase* GameState = World ? static_cast<AGameStateBase*>(World->GetGameState()) : nullptr;
    if (!GameState || !Id.IsValid())
    {
        return nullptr;
    }
    const FString Wanted = Id.ToString();
    for (APlayerState* Candidate : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        const FUniqueNetIdRepl* CandidateId = Candidate ? &static_cast<const FUniqueNetIdRepl&>(Candidate->UniqueId) : nullptr;
        if (CandidateId && CandidateId->IsValid() && CandidateId->ToString().Equals(Wanted))
        {
            return Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Candidate->GetOwner()));
        }
    }
    return nullptr;
}

// The player who rebooted a teammate gets a RevivePlayer event with Athena.Quests.SecondChanceMachineRevive in its
// target, which 11.00's XP table asks for (Popup_RebootedTeammate, AccoladeId_RebootPlayer, up to 10 a match). No build
// keeps the sender (the reboot is stripped, ResurrectPlayer); Core sends it for each player the van brings back. The
// tag is no native one: it is the XP row's own, so it exists wherever a row asks for it.
static void SendRebootStatEvent(AFortPlayerController* Rebooter, APawn* RebootedPawn)
{
#if WITH_SERVER_CODE
    static const FName RebootTag(L"Athena.Quests.SecondChanceMachineRevive", FNAME_Find);
    UFortRegisteredPlayerInfo* PlayerInfo = Rebooter && !RebootTag.IsNone() ? static_cast<UFortRegisteredPlayerInfo*>(Rebooter->MyPlayerInfo) : nullptr;
    UFortQuestManager* QuestManager = PlayerInfo ? PlayerInfo->GetAthenaQuestManager() : nullptr;
    if (!QuestManager)
    {
        return;
    }
    FGameplayTagContainer TargetTags;
    TargetTags.AddTag(FGameplayTag{ RebootTag });
    QuestManager->SendNamedStatEvent(L"RevivePlayer", reinterpret_cast<UObject*>(RebootedPawn), TargetTags, FGameplayTagContainer(), 1, false);
#endif
}

// Core's: the players a van reboots whose respawn still waits for their client (ResurrectPlayer), with who used the van.
struct FWaitingReboot
{
    FWeakObjectPtr SpawnMachine;
    FWeakObjectPtr Controller;
    FWeakObjectPtr Rebooter;
};
static TArray<FWaitingReboot> WaitingReboots;

// No pawn came of a reboot. The game waits for a player with bResurrectingNow: their squad isn't out while they have it.
static void GiveUpReboot(AFortPlayerControllerAthena* Controller)
{
    UE_LOG(LogFortBuilding, Warning, TEXT("Reboot Van: couldn't reboot %s (no pawn after RespawnPlayerAfterDeath)"), *Controller->GetName());
    if (AFortPlayerStateAthena* const PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))))
    {
        PlayerState->bResurrectingNow = false;
    }
}

bool ABuildingGameplayActorSpawnMachine::CanBotsReboot()
{
    return StaticClass() && ABuildingGameplayActorSpawnChip::StaticClass() && HasResurrection() && HasInstigatorPC() && Member_SpawnMachineState.IsAvailable() && ABuildingGameplayActorSpawnChip::HasOwner()
        && UAthenaResurrectionComponent::HasResurrection() && AFortPlayerStateAthena::HasResurrection() && AFortPlayerControllerAthena::ResurrectionComponentOffset() > 0;
}

bool ABuildingGameplayActorSpawnMachine::RebootByBot(AFortPawn* BotPawn, AFortPlayerControllerAthena* Player)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const PlayerState = Player ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Player->PlayerState))) : nullptr;
    UAthenaResurrectionComponent* const Component = Player ? static_cast<UAthenaResurrectionComponent*>(static_cast<UObject*>(Player->ResurrectionComponent)) : nullptr;
    if (!PlayerState || !Component || !ServerOnAttemptInteract(BotPawn, true, nullptr, nullptr, Player))
    {
        return false;
    }
    // 8.51 0x1098C80 and the two writes after it, which the van makes for each eliminated squadmate it took the id of.
    PlayerState->bResurrectingNow = true;
    PlayerState->ForceNetUpdate();
    if (AActor* const Location = ResurrectLocation)
    {
        Component->ResurrectionLocation = FWeakObjectPtr(reinterpret_cast<UObject*>(Location));
        if (AFortPlayerStateAthena::HasRespawnData())
        {
            PlayerState->RespawnData.bServerIsReady = true;
        }
    }
    // Player rebooted nobody: no reboot is credited to them (SendRebootStatEvent).
    InstigatorPC = FWeakObjectPtr();
    return true;
#else
    return false;
#endif
}

void ABuildingGameplayActorSpawnMachine::ResurrectPlayer()
{
#if WITH_SERVER_CODE
    static bool bLogged = false;
    if (!Exchange(bLogged, true))
    {
        UE_LOG(LogFortBuilding, Log, TEXT("Reboot Van: %s reboots %d player(s)"), *GetName(), PlayerIdsForResurrection.Num());
    }
    // From 8.51 the interaction binds the van to the game mode's OnTeamWipedOutEvent: HandleOnTeamWipedOut (21.40 0x14957FC50,
    // 14.20 0x229BF40, 8.51 0x10F0310; intact) calls off a reboot whose team, ActiveTeam, goes out before this timer, with
    // OnResurrectionCompleted. It takes the binding off only then: the end of a reboot is server code, where Epic most likely
    // takes it off too. Left on, the van went into its cooldown for every squad when that team was wiped out later in the
    // match (the Blueprint's OnResurrectionCompleted asks no state). The delegate isn't reflected, so the van forgets the team.
    if (HasActiveTeam())
    {
        ActiveTeam = 0;
    }
    ResurrectPlayer(0);
#endif
}

void ABuildingGameplayActorSpawnMachine::ResurrectPlayer(int32_t Index)
{
#if WITH_SERVER_CODE
    UWorld* World = GetWorld();
    TStructArray<FUniqueNetIdRepl>& Ids = PlayerIdsForResurrection;
    if (!World || Index >= Ids.Num())
    {
        OnResurrectionCompleted();
        return;
    }

    AFortPlayerControllerAthena* Controller = ControllerOf(World, Ids[Index]);
    AFortPlayerStateAthena* PlayerState = Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    // The team went out between two of its players (those already back died too): it has its place, so the rest stay out, as
    // HandleOnTeamWipedOut has it before the first.
    if (Index > 0 && PlayerState && PlayerState->Place > 0)
    {
        UE_LOG(LogFortBuilding, Log, TEXT("Reboot Van: %s stops, the team of %s is out of the match"), *GetName(), *Controller->GetName());
        OnResurrectionCompleted();
        return;
    }
    // Only a player the interaction marked: a teammate who left, or one already back, stays as they are.
    if (PlayerState && PlayerState->bResurrectingNow)
    {
        // Core's: the engine's ServerRestartPlayer restarts a Spectating controller (SpectateOnDeath put the dead player
        // there) only while bPlayerIsWaiting; RespawnPlayerAfterDeath clears it after the restart.
        if (APlayerController::HasPlayerIsWaiting())
        {
            Controller->bPlayerIsWaiting = true;
        }
        // Epic's own respawn of resurrected players (12.21 0x...F0F4870, a mutator's team respawn) sends this between
        // the waiting flag and RespawnPlayerAfterDeath(true): without it the client keeps the death's HUD, spectating
        // itself once its new pawn is the view target (#1082). Best guess for the van's lambda, which 21.40 leaves unnamed.
        Controller->ClientClearDeathNotification();
        Reflection::FParams Respawn(AFortPlayerControllerAthena::StaticFunction_RespawnPlayerAfterDeath(), true);
        if (Respawn.Set(L"bEnterSkydiving", RebootPlayersInAir()))
        {
            Respawn.Call(Controller);
        }
        AFortPlayerController* const Rebooter = HasInstigatorPC() ? Cast<AFortPlayerController>(static_cast<FWeakObjectPtr&>(InstigatorPC).Get()) : nullptr;
        if (Controller->GetPawn())
        {
            OnPlayerResurrected(Controller, Rebooter);
        }
        // The interaction had the client load the van's place (ClientStartRespawnPreparation). Until it answers with
        // ServerClientIsReadyToRespawn, RespawnPlayerAfterDeath (15.21 0x218B630) only sets bServerIsReady and runs itself
        // again on a timer of the controller's, so the pawn comes later: NotifyPlayerRestarted.
        else if (AFortPlayerStateAthena::HasRespawnData() && PlayerState->RespawnData.bRespawnDataAvailable && !PlayerState->RespawnData.bClientIsReady)
        {
            WaitingReboots.RemoveAll([Controller](const FWaitingReboot& Waiting) { return !Waiting.Controller.Get() || Waiting.Controller.Get() == reinterpret_cast<UObject*>(Controller); });
            WaitingReboots.Add({ FWeakObjectPtr(reinterpret_cast<UObject*>(this)), FWeakObjectPtr(reinterpret_cast<UObject*>(Controller)), FWeakObjectPtr(reinterpret_cast<UObject*>(Rebooter)) });
            UE_LOG(LogFortBuilding, Log, TEXT("Reboot Van: %s's client isn't ready yet, %s reboots them once it is"), *Controller->GetName(), *GetName());
        }
        else
        {
            GiveUpReboot(Controller);
        }
    }

    if (Index + 1 >= Ids.Num())
    {
        OnResurrectionCompleted();
        return;
    }
    const FWeakObjectPtr WeakThis(this);
    const int32_t Next = Index + 1;
    FTimerHandle Handle;
    World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakThis, Next]()
    {
        if (ABuildingGameplayActorSpawnMachine* SpawnMachine = static_cast<ABuildingGameplayActorSpawnMachine*>(WeakThis.Get()))
        {
            SpawnMachine->ResurrectPlayer(Next);
        }
    }), ResurrectionNextPlayerDelay.GetValueAtLevel(0.0f), false);
#endif
}

void ABuildingGameplayActorSpawnMachine::NotifyPlayerRestarted(AFortPlayerControllerAthena* Controller)
{
#if WITH_SERVER_CODE
    const int32_t Index = WaitingReboots.IndexOfByPredicate([Controller](const FWaitingReboot& Waiting) { return Controller && Waiting.Controller.Get() == reinterpret_cast<UObject*>(Controller); });
    UWorld* const World = Index != INDEX_NONE ? Controller->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    const FWaitingReboot Waiting = WaitingReboots[Index];
    WaitingReboots.RemoveAt(Index);
    // The pawn is being spawned: the rest follows once RespawnPlayerAfterDeath has given it to the player, as in ResurrectPlayer.
    FTimerHandle Handle;
    World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([Waiting]()
    {
        ABuildingGameplayActorSpawnMachine* const SpawnMachine = static_cast<ABuildingGameplayActorSpawnMachine*>(Waiting.SpawnMachine.Get());
        AFortPlayerControllerAthena* const Player = Cast<AFortPlayerControllerAthena>(Waiting.Controller.Get());
        if (Player && !Player->GetPawn())
        {
            GiveUpReboot(Player);
        }
        else if (SpawnMachine && Player)
        {
            SpawnMachine->OnPlayerResurrected(Player, Cast<AFortPlayerController>(Waiting.Rebooter.Get()));
        }
    }), 0.01f, false);
#endif
}

void ABuildingGameplayActorSpawnMachine::CancelWaitingReboots(uint8_t Team)
{
#if WITH_SERVER_CODE
    // As HandleOnTeamWipedOut calls off a reboot whose team goes out before the van's timer.
    for (int32_t Index = WaitingReboots.Num() - 1; Index >= 0; --Index)
    {
        AFortPlayerControllerAthena* const Controller = Cast<AFortPlayerControllerAthena>(WaitingReboots[Index].Controller.Get());
        AFortPlayerStateAthena* const PlayerState = Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
        if (PlayerState && static_cast<uint8_t>(PlayerState->TeamIndex) != Team)
        {
            continue;
        }
        WaitingReboots.RemoveAt(Index);
        if (PlayerState)
        {
            // Without them ServerRestartPlayer and PlayerCanRestart give no pawn when the client is ready after all.
            PlayerState->bResurrectingNow = false;
            if (APlayerController::HasPlayerIsWaiting())
            {
                Controller->bPlayerIsWaiting = false;
            }
            UE_LOG(LogFortBuilding, Log, TEXT("Reboot Van: %s isn't rebooted any more, their team is out of the match"), *Controller->GetName());
        }
    }
#endif
}

void ABuildingGameplayActorSpawnMachine::OnPlayerResurrected(AFortPlayerControllerAthena* Controller, AFortPlayerController* Rebooter)
{
#if WITH_SERVER_CODE
    APawn* const Pawn = Controller->GetPawn();
    AFortPlayerStateAthena* const PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState)));
    if (!Pawn || !PlayerState)
    {
        return;
    }
    // Back among the alive players (RemoveFromAlivePlayers took them out at the death); the game's restart
    // path has no AddToAlivePlayers of its own (8.30 calls it from the starting player's and the team change's
    // slots only).
    AFortGameModeAthena* GameMode = AFortGameModeAthena::GetCurrent(this);
    if (GameMode && !Controller->bMarkedAlive && Finder::ResolveAddToAlivePlayersLive())
    {
        Natives::AFortGameModeAthena_AddToAlivePlayers(GameMode, Controller);
    }
    // 11.00+: their match isn't over any more, for its report and the quest progress held in it.
    if (UFortPlayerControllerAthenaXPComponent* XPComponent = Controller->bMarkedAlive && UFortPlayerControllerAthenaXPComponent::HoldsMatchQuestProgress()
        ? static_cast<UFortPlayerControllerAthenaXPComponent*>(Controller->XPComponent) : nullptr)
    {
        UFortRegisteredPlayerInfo* PlayerInfo = static_cast<UFortRegisteredPlayerInfo*>(Controller->MyPlayerInfo);
        XPComponent->ResumeMatchAfterReboot(PlayerInfo ? PlayerInfo->GetAthenaQuestManager() : nullptr);
    }
    // Core's: their elimination sent their end-of-match stats (SendMatchStatsForPlayer, once a match). The next end
    // sends them again, or the screen kept the first life's. The client takes them each time (UAthenaPlayerMatchReport::
    // AttachStats, 13.30 0x203F180, 21.40 0x148D1D2E0). No build shows where Epic's server cleared its own flag.
    if (UAthenaPlayerMatchReport* const Report = UAthenaPlayerMatchReport::HasStats() ? Controller->GetMatchReport() : nullptr)
    {
        Report->SetStatsSent(false);
    }
    // Core's: the rebooted player's count; no code left in the build writes it.
    PlayerState->RebootCounter = PlayerState->RebootCounter + 1;
    OnPlayerPawnResurrected(Pawn);
    SendRebootStatEvent(Rebooter, Pawn);
    UE_LOG(LogFortBuilding, Log, TEXT("Reboot Van: %s rebooted %s as %s"), *GetName(), *Controller->GetName(), *Pawn->GetName());
#endif
}

void ABuildingGameplayActorSpawnMachine::OnPlayerPawnResurrected(APawn* PlayerPawn)
{
    // A Blueprint event: the Blueprint's own function (BGA_Athena_SCMachine_C's), not the native one.
    UFunction* Function = FindFunction(FName(L"OnPlayerPawnResurrected", FNAME_Find));
    Reflection::FParams Params(Function, true);
    if (Params.Set(L"PlayerPawn", reinterpret_cast<UObject*>(PlayerPawn)))
    {
        Params.Call(this);
    }
}

void ABuildingGameplayActorSpawnMachine::OnResurrectionCompleted()
{
    UFunction* Function = FindFunction(FName(L"OnResurrectionCompleted", FNAME_Find));
    Reflection::FParams Params(Function, true);
    Params.Call(this);
}

bool ABuildingGameplayActorSpawnMachine::RebootPlayersInAir()
{
    // The game's Athena.bEnterSkyDivingOnReboot (8.30 0xFF0750).
    Reflection::FParams Params(FindFunction(FName(L"RebootPlayersInAir", FNAME_Find)), true);
    return Params.Call(this) && Params.Take<bool>(L"ReturnValue");
}

void ABuildingGameplayActorSpawnMachine::SetUpSpawnMachines(UWorld* World)
{
#if WITH_SERVER_CODE
    UClass* Class = StaticClass();
    UClass* PlayerStartClass = Class ? FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortPlayerStart") : nullptr;
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (!GameState || !PlayerStartClass || !HasResurrection())
    {
        return;
    }
    // The match has Reboot: the game state's IsResurrectionEnabled without a pawn (8.30 0xF4ECF0: the
    // Athena.bResurrectionFunctionalityEnabled console variable and the playlist's ResurrectionEnabledRow).
    bool bRebootEnabled = false;
    Reflection::FParams Enabled(GameState->FindFunction(FName(L"IsResurrectionEnabled", FNAME_Find)), true);
    if (Enabled.Set(L"PlayerPawn", static_cast<UObject*>(nullptr)) && Enabled.Call(reinterpret_cast<UObject*>(GameState)))
    {
        bRebootEnabled = Enabled.Take<bool>(L"ReturnValue");
    }
    // 10.00 renamed the van's IndexIntoGameState to HandleIntoGameState (and gave the item a SpawnMachineRepDataHandle):
    // without either link no item was listed there, and the card carrier's map showed no van (CoreV2 #988).
    const bool bRepData = bRebootEnabled && AFortGameStateAthena::HasSpawnMachineRepData() && Member_SpawnMachineState.IsAvailable() && (HasRepDataIndex() || HasRepDataHandle());
    // 8.00 and older have no SpawnMachineRepData (#939): the member is read only where it exists.
    FSpawnMachineRepDataArray* RepData = bRepData ? &static_cast<FSpawnMachineRepDataArray&>(GameState->SpawnMachineRepData) : nullptr;
    TStructArray<FSpawnMachineRepData>* Items = RepData ? &static_cast<TStructArray<FSpawnMachineRepData>&>(RepData->SpawnMachineRepDataArray) : nullptr;
    // Once a match: only this fills the array. IndexIntoGameState starts at 0 (the van's constructor, 0x1046BF0, leaves it),
    // so an empty array is what says no van has an item yet.
    const bool bList = Items && Items->Num() == 0;

    const TArray<AActor*> Vans = UGameplayStatics::GetAllActorsOfClass(World, Class);
    int32_t Set = 0;
    int32_t Listed = 0;
    for (AActor* Actor : Vans)
    {
        ABuildingGameplayActorSpawnMachine* SpawnMachine = static_cast<ABuildingGameplayActorSpawnMachine*>(Actor);
        if (!SpawnMachine || reinterpret_cast<UObject*>(SpawnMachine)->IsPendingKill())
        {
            continue;
        }
        // The Blueprint's ResurrectionLocation, a UChildActorComponent with a FortPlayerStart child.
        AActor* Start = reinterpret_cast<AActor*>(ObjectProperty(ObjectProperty(reinterpret_cast<UObject*>(SpawnMachine), L"ResurrectionLocation"), L"ChildActor"));
        if (!SpawnMachine->ResurrectLocation && Start && reinterpret_cast<UObject*>(Start)->IsA(PlayerStartClass))
        {
            SpawnMachine->ResurrectLocation = Start;
            ++Set;
        }
        if (bList)
        {
            const int32_t Index = Items->Num();
            FSpawnMachineRepData& Item = Items->AddDefaulted();
            Item.Location = SpawnMachine->GetTransform().GetLocation();
            Item.SpawnMachineState = SpawnMachine->SpawnMachineState;
            // Epic's handle source is stripped with the rest of the server's listing; the item's index is unique for the
            // match, as a handle has to be. The clients draw every item and mark the closest by its index (11.50's
            // resurrection component, image +0x179F600) and need no handle.
            if (HasRepDataIndex())
            {
                SpawnMachine->IndexIntoGameState = Index;
            }
            else
            {
                Item.SpawnMachineRepDataHandle = Index;
                SpawnMachine->HandleIntoGameState = Index;
            }
            RepData->MarkItemDirty(Item);
            ++Listed;
        }
    }
    if (Listed > 0)
    {
        GameState->ForceNetUpdate();
    }
    if (Vans.Num() > 0)
    {
        UE_LOG(LogFortBuilding, Log, TEXT("Reboot Van: %d of the world's %d vans reboot at their ResurrectionLocation; %d on the game state's SpawnMachineRepData for the map (the match %s Reboot)"), Set,
            Vans.Num(), Listed, bRebootEnabled ? L"has" : L"has no");
    }
#endif
}

// SetSpawnMachineState (8.30 exec 0x18359F0, body 0x1073F20) keeps the build's part (the state, OnSpawnMachineStateChanged,
// ForceNetUpdate); the server's update of the van's SpawnMachineRepData item is stripped. Core's native runs the
// build's and then that update: the item's state and, on cooldown, its start and end (GetCooldownLength).
static void UpdateSpawnMachineRepData(ABuildingGameplayActorSpawnMachine* SpawnMachine)
{
#if WITH_SERVER_CODE
    UWorld* const World = SpawnMachine->GetWorld();
    AFortGameStateAthena* GameState = World && (ABuildingGameplayActorSpawnMachine::HasRepDataIndex() || ABuildingGameplayActorSpawnMachine::HasRepDataHandle()) ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    FSpawnMachineRepDataArray* RepData = GameState ? &static_cast<FSpawnMachineRepDataArray&>(GameState->SpawnMachineRepData) : nullptr;
    TStructArray<FSpawnMachineRepData>* Items = RepData ? &static_cast<TStructArray<FSpawnMachineRepData>&>(RepData->SpawnMachineRepDataArray) : nullptr;
    if (!Items)
    {
        return;
    }
    int32_t Index = -1;
    if (ABuildingGameplayActorSpawnMachine::HasRepDataIndex())
    {
        Index = SpawnMachine->IndexIntoGameState;
    }
    else
    {
        const int32_t Handle = SpawnMachine->HandleIntoGameState;
        for (int32_t Candidate = 0; Candidate < Items->Num(); ++Candidate)
        {
            if ((*Items)[Candidate].SpawnMachineRepDataHandle == Handle)
            {
                Index = Candidate;
                break;
            }
        }
    }
    if (Index < 0 || Index >= Items->Num())
    {
        return;
    }
    FSpawnMachineRepData& Item = (*Items)[Index];
    const uint8_t State = SpawnMachine->SpawnMachineState;
    Item.SpawnMachineState = State;
    static const uint8_t OnCooldown = ESpawnMachineState::GetOnCooldown();
    if (State == OnCooldown)
    {
        float CooldownLength = 0.0f;
        Reflection::FParams Length(SpawnMachine->FindFunction(FName(L"GetCooldownLength", FNAME_Find)), true);
        if (Length.Call(SpawnMachine))
        {
            CooldownLength = Length.Take<float>(L"ReturnValue");
        }
        const float Now = World->GetTimeSeconds();
        Item.SpawnMachineCooldownStartTime = Now;
        Item.SpawnMachineCooldownEndTime = Now + CooldownLength;
    }
    RepData->MarkItemDirty(Item);
    GameState->ForceNetUpdate();
#endif
}

DEFINE_FUNCTION(ABuildingGameplayActorSpawnMachine::execSetSpawnMachineState)
{
    SetSpawnMachineStateNative(Context, TheStack, RESULT_PARAM);
#if WITH_SERVER_CODE
    UpdateSpawnMachineRepData(static_cast<ABuildingGameplayActorSpawnMachine*>(Context));
#endif
}

void ABuildingGameplayActorSpawnMachine::HookNatives()
{
#if WITH_SERVER_CODE
    UClass* Class = StaticClass();
    UObject* SpawnMachineDefault = Class ? Class->GetDefaultObject(false) : nullptr;
    UClass* InteractInterface = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortInteractInterface");
    UProperty* StartDelay = Class ? Class->FindPropertyByName(FName(L"ResurrectionStartDelay", FNAME_Find)) : nullptr;
    if (!SpawnMachineDefault || !InteractInterface || !StartDelay || !HasResurrection() || !AFortPlayerStateAthena::HasResurrection()
        || !AFortPlayerControllerAthena::FindStaticFunction_RespawnPlayerAfterDeath() || !FTimerManager::ResolveNatives())
    {
        return;
    }
    uint8_t* Bind = Finder::SpawnMachineResurrectionTimerBind(SpawnMachineDefault, InteractInterface, StartDelay->GetOffset_ForInternal());
    if (!Bind)
    {
        UE_LOG(LogFortBuilding, Error, TEXT("Reboot Van: the van's reboot timer wasn't found, so nobody is rebooted"));
        return;
    }
    Hooks::RedirectAddress(L"ABuildingGameplayActorSpawnMachine::ResurrectPlayer (ServerOnAttemptInteract's timer)", Bind, reinterpret_cast<void*>(&ResurrectPlayerHK));
    UE_LOG(LogFortBuilding, Log, TEXT("Finder: ABuildingGameplayActorSpawnMachine's reboot is stripped, restored (ResurrectPlayer on the interaction's timer)"));

    UFunction* SetState = AFortGameStateAthena::HasSpawnMachineRepData() && (HasRepDataIndex() || HasRepDataHandle()) ? FindStaticFunction_SetSpawnMachineState() : nullptr;
    if (SetState && SetState->GetNativeFunc() && SetState->GetNativeFunc() != &execSetSpawnMachineState)
    {
        SetSpawnMachineStateNative = SetState->GetNativeFunc();
        SetState->SetNativeFunc(&execSetSpawnMachineState);
        UE_LOG(LogFortBuilding, Log, TEXT("Reboot Van: SetSpawnMachineState's native keeps the van's SpawnMachineRepData item in step (its server update is stripped)"));
    }
#endif
}

void ABuildingGameplayActorSpawnMachine::ResurrectPlayerHK(ABuildingGameplayActorSpawnMachine* This)
{
    This->ResurrectPlayer();
}
