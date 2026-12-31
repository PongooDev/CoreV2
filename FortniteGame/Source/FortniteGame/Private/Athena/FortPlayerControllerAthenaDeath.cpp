#include "pch.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortTeamInfo.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameplayTagContainer.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Logging/LogMacros.h"
#include "Minigame/FortMinigame.h"
#include "Minigame/FortMinigameManager.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Packed.h"
#include "Pawns/FortPawn.h"
#include "Player/FortControllerComponent_InventoryService.h"
#include "Player/FortControllerComponent_TransientQuests.h"
#include "Player/FortPlayerControllerZone.h"
#include "Quests/FortQuestManager.h"
#include "Athena/FortPlayerControllerAthenaXPComponent.h"
#include "Athena/Mutators/FortAthenaMutator_Heist.h"
#include "Athena/Mutators/FortAthenaMutator_Payback.h"
#include "Building/BuildingGameplayActorSpawnMachine.h"
#include "ReflectionParams.h"
#include "RemoteControlledPawn/FortRemoteControlledPawnAthena.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "Weapons/FortWeapon.h"
#include "UObject/WeakObjectPtr.h"
#include "Templates/UnrealTemplate.h"

#include <cstring>

#if WITH_SERVER_CODE
#include "FortPlayerConversationComponent.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerController, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPlayerController)

// 1.9.1 (CL-3775276) strips AFortPlayerControllerAthena's pawn-death handler, which the pawn calls when it dies (1.9
// 0x42DB20, slot 0x305): its slot (0x308, 0x42DA80) is a jump to AFortPlayerControllerZone's handler. A player who
// dies stays among the alive players (AFortGameModeAthena::RemoveFromAlivePlayers is intact but only Logout calls it),
// PlayersLeft and TeamsLeft never fall, nobody wins, and the dead player gets no death report, time alive or place
// (Core's match results read Place). This restores 1.9's body where the slot is stripped, calling 1.9.1's own pieces
// (Finder::ResolveAthenaPawnDiedLive), which its wins (0x438B50, 0x438DD0) and its DBNO handling (0x438640) still call.
// It leaves out what 1.9.1 took out of those too: the eliminator's list of kill distances (1.9's player state +0xDE0,
// gone from 1.9.1's layout and its DBNO handling) and the "Combat.PlayerDeath" analytics event (1.9 0x38D6B0; 1.9.1's
// wins call a stub for theirs).

DEFINE_LOG_CATEGORY_STATIC(LogFortDeath, Log, All);

// 7.20 (Release-7.20, CL-4727874): a bleed-out's elimination distance is the knock's (OnPawnDied).
static constexpr uint32_t BleedOutKeepsKnockDistanceChangelist = 4727874;

// 8.20's island games (#583): AFortMinigame::AddMinigamePlayer (0x13185B0) moves a player who joins a game under way
// to spectate by killing their pawn as SilentSwitchingToSpectate, then sends ClientClearDeathNotification; the kill
// feed calls it switching to spectate (KillFeedSwitchingToSpectate). Only 8.20's EDeathCause has the value.
static bool IsSwitchingToSpectate(uint8_t DeathCause)
{
    static const uint8_t SilentSwitchingToSpectate = EDeathCause::StaticEnumInfo().FindValue(L"SilentSwitchingToSpectate");
    return SilentSwitchingToSpectate != Reflection::InvalidEnumValue && DeathCause == SilentSwitchingToSpectate;
}

// A team game: the game mode's bSquadPlay up to 4.2. 4.4 drops it and reads the playlist instead: its team win
// (4.4.2 0xA74DB0, RemoveFromAlivePlayers' last call) checks "cmp [CurrentPlaylistData + MaxTeamSize], 1; jle".
bool AFortGameModeAthena::IsSquadPlay(AFortGameStateAthena* GameState)
{
    if (HasSquadPlay())
    {
        return bSquadPlay;
    }
    UFortPlaylist* Playlist = AFortGameStateAthena::HasCurrentPlaylist() && UFortPlaylist::HasMaxTeamSize() ? static_cast<UFortPlaylist*>(GameState->GetCurrentPlaylist()) : nullptr;
    return Playlist && Playlist->MaxTeamSize > 1;
}

// 1.9's spectate timer: SpectateOnDeath five seconds after the death, then every two (FTimerManager::SetTimer with
// the controller's native handle +0x32B0, rate 2, looping, first delay 5).
static constexpr float SpectateFirstDelay = 5.0f;
static constexpr float SpectateRate = 2.0f;
namespace
{

    // The spectate timer's handle for each controller that died: 1.9 keeps it on the controller (+0x32B0, a native
    // FTimerHandle no build reflects), so a later death's timer replaces the last one's.
    struct FSpectateOnDeathTimer
    {
        TWeakObjectPtr<AFortPlayerControllerAthena> Owner;
        FTimerHandle Handle;
    };
}

static TArray<FSpectateOnDeathTimer> SpectateOnDeathTimerHandles;

static FTimerHandle* FindSpectateOnDeathTimerHandle(AFortPlayerControllerAthena* Controller)
{
    for (int32_t Index = SpectateOnDeathTimerHandles.Num() - 1; Index >= 0; --Index)
    {
        if (!SpectateOnDeathTimerHandles[Index].Owner.Get(true))
        {
            SpectateOnDeathTimerHandles.RemoveAt(Index);
        }
    }
    const TWeakObjectPtr<AFortPlayerControllerAthena> WeakController(Controller);
    for (FSpectateOnDeathTimer& Entry : SpectateOnDeathTimerHandles)
    {
        if (Entry.Owner == WeakController)
        {
            return &Entry.Handle;
        }
    }
    return nullptr;
}

static FTimerHandle& SpectateOnDeathTimerHandleOf(AFortPlayerControllerAthena* Controller)
{
    FTimerHandle* Found = FindSpectateOnDeathTimerHandle(Controller);
    return Found ? *Found : SpectateOnDeathTimerHandles[SpectateOnDeathTimerHandles.Add({ TWeakObjectPtr<AFortPlayerControllerAthena>(Controller), FTimerHandle() })].Handle;
}

static AFortPlayerStateAthena* AthenaStateOf(AController* Controller)
{
    return Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
}
namespace
{

    // The members of FGameplayEventData the earned elimination's event fills in, in place in SendGameplayEventToActor's
    // parameter (the engine owns the struct's handles).
    struct FEarnedEliminationEventData
    {
        DefineUnrealStruct(FGameplayEventData, GameplayAbilities)
        DefineUProperty(AActor*, Instigator)
        DefineUProperty(AActor*, Target)
        DefineUProperty(FGameplayTagContainer, InstigatorTags)
        DefineUProperty(FGameplayTagContainer, TargetTags)
    };
}

void AFortPlayerControllerAthena::SendEarnedEliminationEvent(AFortPlayerStateAthena* KillerPlayerState, AFortPawn* EliminatedPawn)
{
#if WITH_SERVER_CODE
    // Core's: no build has the sender left (7.40, 8.00 and 8.20 register Event.EarnedElimination in FFortGameplayTags,
    // +0xA0/+0xA8, and nothing reads it), so it went with the stripped death code. GAS_DefaultPlayer's
    // GA_SiphonEffect_OnKillGrant (from 7.40) triggers on it: the eliminator from the event's Instigator
    // (GetFortPlayerControllerFromActor, then its pawn), and on 7.40 the TargetRequiredTags Class.IsCommando, which an
    // event's activation checks against the payload's TargetTags. AthenaGameData's Default.Siphon rows decide what it
    // gives (50 health or shield, the 50 of each material), the hotfix's on the builds Epic turned them on by hotfix.
    static const FName EarnedEliminationTag(L"Event.EarnedElimination", FNAME_Find);
    AFortPlayerControllerAthena* KillerController = KillerPlayerState ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(KillerPlayerState->GetOwner())) : nullptr;
    AFortPawn* KillerPawn = KillerController ? static_cast<AFortPawn*>(KillerController->MyFortPawn) : nullptr;
    if (EarnedEliminationTag.IsNone() || !KillerPawn || KillerPawn->bTearOff)
    {
        return;
    }
    static UFunction* Send = FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary:SendGameplayEventToActor");
    UObject* Library = UAbilitySystemBlueprintLibrary::StaticClass() ? UAbilitySystemBlueprintLibrary::StaticClass()->GetDefaultObject() : nullptr;
    Reflection::FParams Event(Send, true);
    FEarnedEliminationEventData* Payload = Send ? static_cast<FEarnedEliminationEventData*>(Event.GetAddress(L"Payload")) : nullptr;
    if (!Library || !Payload || !Event.Set(L"Actor", static_cast<AActor*>(KillerPawn)) || !Event.Set(L"EventTag", FGameplayTag{ EarnedEliminationTag }))
    {
        static bool bWarned = false;
        if (!Exchange(bWarned, true))
        {
            UE_LOG(LogFortDeath, Warning, TEXT("SendEarnedEliminationEvent: SendGameplayEventToActor isn't usable, so eliminations don't trigger Event.EarnedElimination (siphon)"));
        }
        return;
    }
    Payload->Instigator = KillerController;
    Payload->Target = EliminatedPawn;
    if (UAbilitySystemComponent* KillerAbilitySystem = KillerPawn->AbilitySystemComponent)
    {
        KillerAbilitySystem->GetOwnedGameplayTags(Payload->InstigatorTags);
    }
    if (UAbilitySystemComponent* EliminatedAbilitySystem = EliminatedPawn ? static_cast<UAbilitySystemComponent*>(EliminatedPawn->AbilitySystemComponent) : nullptr)
    {
        EliminatedAbilitySystem->GetOwnedGameplayTags(Payload->TargetTags);
    }
    Event.Call(Library);
    static bool bLogged = false;
    if (!Exchange(bLogged, true))
    {
        UE_LOG(LogFortDeath, Log, TEXT("SendEarnedEliminationEvent: %s earned an elimination (Event.EarnedElimination on its pawn)"), *KillerController->GetName());
    }
#endif
}

bool FDeathInfo::FinisherOrDownerIsAnyActor()
{
    static const bool bAnyActor = []
    {
        UScriptStruct* const Struct = FDeathInfo::StaticStruct();
        const UProperty* const Property = Struct ? Struct->FindPropertyByName(FName(L"FinisherOrDowner", FNAME_Find)) : nullptr;
        return Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UObjectProperty)
            && static_cast<const UObjectProperty*>(Property)->PropertyClass == AActor::StaticClass();
    }();
    return bAnyActor;
}

void FDeathInfo::GetPawnTags(AFortPawn* Pawn, FGameplayTagContainer& OutTags)
{
    FGameplayTagContainer Tags;
    if (UAbilitySystemComponent* const AbilitySystem = Pawn ? static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent) : nullptr)
    {
        AbilitySystem->GetOwnedGameplayTags(Tags);
    }
    OutTags = Tags;
}

void AFortPlayerControllerAthena::SpectateOnDeath()
{
    Reflection::FParams Params(StaticFunction_SpectateOnDeath());
    Params.Call(this);
}

void AFortPlayerControllerAthena::ClearSpectateAfterDeathTimer()
{
#if WITH_SERVER_CODE
    // The handle isn't reflected (15.10 +0x2A10). SpectateOnDeath's UFunction jumps to its virtual (jmp [rax+2200h]), whose body
    // (0x2181FB0) has one lea rdi, [rbx+disp32]: the handle it clears and then empties (mov qword ptr [rdi], 0).
    static const int32_t HandleOffset = [this]() -> int32_t
    {
        const UFunction* const Function = FindStaticFunction_SpectateOnDeath();
        const uint8_t* const Exec = Function ? reinterpret_cast<const uint8_t*>(Function->GetNativeFunc()) : nullptr;
        uintptr_t Body = 0;
        for (int32_t Index = 0; Exec && Index < 0x30 && !Body; ++Index)
        {
            if (Exec[Index] == 0x48 && Exec[Index + 1] == 0xFF && Exec[Index + 2] == 0xA0)
            {
                Body = Finder::Unthunk(*reinterpret_cast<const uintptr_t*>(*reinterpret_cast<const uintptr_t*>(this) + *reinterpret_cast<const int32_t*>(Exec + Index + 3)));
            }
        }
        const uintptr_t End = Body && Finder::FunctionStart(Body) == Body ? Finder::FunctionEnd(Body) : 0;
        int32_t Offset = 0;
        int32_t Leas = 0;
        bool bEmptied = false;
        for (uintptr_t Site = Body; End && Site + 7 <= End; ++Site)
        {
            const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Site);
            if (Code[0] == 0x48 && Code[1] == 0x8D && Code[2] == 0xBB)
            {
                Offset = *reinterpret_cast<const int32_t*>(Code + 3);
                ++Leas;
            }
            bEmptied |= Leas == 1 && Code[0] == 0x48 && Code[1] == 0xC7 && Code[2] == 0x07 && *reinterpret_cast<const int32_t*>(Code + 3) == 0;
        }
        const int32_t Found = Leas == 1 && bEmptied && Offset > 0 && Offset + 8 <= StaticClass()->GetPropertiesSize() ? Offset : 0;
        UE_LOG(LogFortDeath, Log, TEXT("Finder: the spectate after death timer's handle is at 0x%X"), Found);
        return Found;
    }();
    UWorld* const World = HandleOffset ? GetWorld() : nullptr;
    FTimerHandle* const Handle = World ? reinterpret_cast<FTimerHandle*>(reinterpret_cast<uintptr_t>(this) + HandleOffset) : nullptr;
    if (Handle && Handle->IsValid())
    {
        World->GetTimerManager().ClearTimer(*Handle);
    }
#endif
}

void AFortPlayerControllerAthena::ClientClearDeathNotification()
{
    if (UFunction* Function = FindStaticFunction_ClientClearDeathNotification())
    {
        Reflection::FParams Params(Function);
        Params.Call(this);
    }
}

void AFortPlayerControllerAthena::StopSpectatingOnDeath()
{
#if WITH_SERVER_CODE
    // The death's timer loops (rate 2) until the controller goes: once the player is back, each run would only find a
    // view target that is alive (4.5 0xAAC400 returns there unless that pawn drives a remote-controlled one).
    UWorld* World = GetWorld();
    FTimerHandle* Handle = World ? FindSpectateOnDeathTimerHandle(this) : nullptr;
    if (Handle && Handle->IsValid())
    {
        World->GetTimerManager().ClearTimer(*Handle);
    }
    // SpectateOnDeath's BeginSpectating (4.5 0xAC1630, with bEnableSpectatorUpdates) put the player among the watched
    // player's spectators, the HUD's "N spectating"; nothing in the respawn takes them out (the game's only other
    // EndSpectating caller, 4.5 0xA7CC40, is the game mode's logout).
    AFortPlayerStateAthena* AthenaState = AthenaStateOf(this);
    if (AthenaState && AFortPlayerStateAthena::HasSpectators() && static_cast<AFortPlayerStateAthena*>(AthenaState->SpectatingTarget))
    {
        UE_LOG(LogFortDeath, Log, TEXT("StopSpectatingOnDeath: %s is back and stops spectating %s"), *GetName(), *static_cast<AFortPlayerStateAthena*>(AthenaState->SpectatingTarget)->GetPlayerName());
        AthenaState->EndSpectating();
    }
#endif
}

// Every player still in the match outlived the one who is out: an EFortQuestObjectiveStatEvent::AthenaOutlive event
// for each, unflushed, which the "Outlive opponents" challenges count (3.0's outlive_athena, "Outlive 1000 opponents";
// 1.8's dailies). 1.8 sends one for every other player's death (0x599DA0); 3.0 has no sender of the event left: its
// native stat event senders (the 11 calls to the stripped typed SendStatEvent) send Interact, Visit, Land, Damage,
// kills, team events (Build, Destroy) and WaveComplete only (Core-Backend #214). Sent here, with the player taken off
// the alive players, which only Core's handler does on the builds that strip the native one. A player bot's elimination
// sends them too (FCoreAthenaBotManager::RemoveFromAliveBots, CoreV2 #233).
void AFortGameModeAthena::SendOutliveStatEvents(AFortPawn* DeadPawn)
{
    const EFortQuestObjectiveStatEvent AthenaOutlive{ EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"AthenaOutlive") };
    if (static_cast<uint8_t>(AthenaOutlive) == Reflection::InvalidEnumValue)
    {
        return;
    }
    const FGameplayTagContainer NoTargetTags;
    const TArray<AFortPlayerControllerAthena*>& Alive = AlivePlayers;
    for (int32_t Index = 0; Index < Alive.Num(); ++Index)
    {
        AFortPlayerControllerAthena* Survivor = Alive[Index];
        UFortRegisteredPlayerInfo* PlayerInfo = Survivor ? static_cast<UFortRegisteredPlayerInfo*>(Survivor->MyPlayerInfo) : nullptr;
        UFortQuestManager* QuestManager = PlayerInfo ? PlayerInfo->GetAthenaQuestManager() : nullptr;
        if (!QuestManager)
        {
            continue;
        }
        FGameplayTagContainer SourceTags;
        FGameplayTagContainer ContextTags;
        QuestManager->GetSourceAndContextTags(SourceTags, ContextTags);
        QuestManager->SendStatEvent(AthenaOutlive, DeadPawn, NoTargetTags, SourceTags, ContextTags, 1, false);
    }
}

// 11.00's XP table has rows for the players left (Medal_SurvivorMedal*: a PlacementUpdate event, "Athena.PlayersLeft ==
// 50 && Athena.MaxTeamSize < 5", and 25 and 10), and no build keeps a sender of PlacementUpdate (none of 11.00
// CL-9603448's 20 calls to the stripped SendStatEventWithTags passes it, 0x24). 🟡 Core's reading: every player still in
// the match gets one whenever the count of players left changes, so the Survivor medals come as the count reaches 50,
// 25 and 10. The count is final by now (the match's alive players and its player bots: the game's RemoveFromAlivePlayers
// and Core's bot manager have taken the player out).
void AFortGameModeAthena::SendPlacementUpdateStatEvents()
{
    const TArray<AFortPlayerControllerAthena*>& Alive = AlivePlayers;
    const FGameplayTagContainer NoTags;
    for (int32_t Index = 0; Index < Alive.Num(); ++Index)
    {
        AFortPlayerControllerAthena* Survivor = Alive[Index];
        UFortRegisteredPlayerInfo* PlayerInfo = Survivor ? static_cast<UFortRegisteredPlayerInfo*>(Survivor->MyPlayerInfo) : nullptr;
        if (UFortQuestManager* QuestManager = PlayerInfo ? PlayerInfo->GetAthenaQuestManager() : nullptr)
        {
            QuestManager->SendNamedStatEvent(L"PlacementUpdate", nullptr, NoTags, NoTags, 1, false);
        }
    }
    ReportTournamentPlacement();
}

void AFortGameModeAthena::SendRankStatEvent(AFortPlayerControllerAthena* Controller)
{
#if WITH_SERVER_CODE
    UFortRegisteredPlayerInfo* PlayerInfo = Controller ? static_cast<UFortRegisteredPlayerInfo*>(reinterpret_cast<AFortPlayerController*>(Controller)->MyPlayerInfo) : nullptr;
    if (UFortQuestManager* QuestManager = PlayerInfo ? PlayerInfo->GetAthenaQuestManager() : nullptr)
    {
        const FGameplayTagContainer NoTags;
        FGameplayTagContainer SourceTags;
        // 14.00's punch card asks for a win with a friend (quest_s14_punchcard_winwithfriend: source tag
        // Quest.Metadata.PlayedWithSquadFriend). The build only registers the tag, so its sender was this event's: the friends
        // are those the player's client named (ServerSendSquadFriend), as for SquadFriend.Count.
        const FGameplayTag PlayedWithSquadFriend{ FName(L"Quest.Metadata.PlayedWithSquadFriend", FNAME_Find) };
        AFortPlayerStateAthena* const PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState)));
        if (!PlayedWithSquadFriend.TagName.IsNone() && PlayerState && AFortPlayerStateAthena::HasFriendsInSquad() && PlayerState->FriendsInSquad.Num() > 0)
        {
            SourceTags.AddTag(PlayedWithSquadFriend);
        }
        // 9.30's 14 Days of Summer ask for a top 20 with the bus driver thanked (quest_br_fds_thankbusdriver_and_top20:
        // "Source.Tags HasTag Gameplay.Action.Player.ThankBusDriver" on an AthenaRank row). Natively only the thanks' own
        // event carries the tag (9.41 0x11C5E80), so this event's stripped sender added it, from the player state.
        const FGameplayTag ThankedBusDriver{ FName(L"Gameplay.Action.Player.ThankBusDriver", FNAME_Find) };
        if (!ThankedBusDriver.TagName.IsNone() && PlayerState && AFortPlayerStateAthena::HasThankedBusDriver() && PlayerState->bThankedBusDriver)
        {
            SourceTags.AddTag(ThankedBusDriver);
        }
        QuestManager->SendNamedStatEvent(L"AthenaRank", nullptr, NoTags, SourceTags, 1, true);
    }
#endif
}

void AFortGameModeAthena::SendTimeElapsedStatEvents()
{
#if WITH_SERVER_CODE
    const TArray<AFortPlayerControllerAthena*>& Alive = AlivePlayers;
    const FGameplayTagContainer NoTags;
    for (int32_t Index = 0; Index < Alive.Num(); ++Index)
    {
        AFortPlayerControllerAthena* Player = Alive[Index];
        UFortRegisteredPlayerInfo* PlayerInfo = Player ? static_cast<UFortRegisteredPlayerInfo*>(reinterpret_cast<AFortPlayerController*>(Player)->MyPlayerInfo) : nullptr;
        if (UFortQuestManager* QuestManager = PlayerInfo ? PlayerInfo->GetAthenaQuestManager() : nullptr)
        {
            QuestManager->SendNamedStatEvent(L"TimeElapsed", nullptr, NoTags, NoTags, 1, false);
        }
    }
#endif
}

// The player's own death: a Death event to their quest manager, which 11.00's XP table (Splash_First_QuickExit,
// AccoladeID_First_Death) and the death_player_* challenges count, and no build keeps a sender of (0x22 isn't among
// 11.00's stripped sender calls). 🟡 Its tags as the challenges ask for them: the target is the killer's pawn with its
// own tags (death_player_explosive: Homebase.Class), none for a death to the storm or a fall
// (death_player_falldamage: "Target.Tags MissingTag Homebase.Class"); the damage's tags go with both target and source
// (Gameplay.Damage.Physical.Explosive in one row's target, Gameplay.Damage.Environment.Falling in another's source).
void AFortPlayerControllerAthena::SendDeathStatEvent(AFortPawn* DeadPawn, APawn* KillerPawn, const FGameplayTagContainer& DamageTags)
{
#if WITH_SERVER_CODE
    UFortRegisteredPlayerInfo* PlayerInfo = static_cast<UFortRegisteredPlayerInfo*>(reinterpret_cast<AFortPlayerController*>(this)->MyPlayerInfo);
    UFortQuestManager* QuestManager = PlayerInfo ? PlayerInfo->GetAthenaQuestManager() : nullptr;
    if (!QuestManager)
    {
        return;
    }
    FGameplayTagContainer TargetTags;
    FGameplayTagContainer SourceTags = DamageTags;
    if (KillerPawn && reinterpret_cast<UObject*>(KillerPawn) != reinterpret_cast<UObject*>(DeadPawn))
    {
        UFortQuestManager::AppendOwnedGameplayTags(reinterpret_cast<UObject*>(KillerPawn), TargetTags);
        // 13.00's quest_s13_feat_death_marauder asks for the killer among the source tags (Pawn.Athena.NPC.Gibson) and a
        // player as the target (Homebase.Class), as a Kill event has them. Not for a fall or the storm, whose rows ask for no
        // class on the target.
        const FGameplayTag NPCTag{ FName(L"Pawn.Athena.NPC", FNAME_Find) };
        const FGameplayTag EnvironmentTag{ FName(L"Gameplay.Damage.Environment", FNAME_Find) };
        if (!NPCTag.TagName.IsNone() && TargetTags.HasTag(NPCTag) && (EnvironmentTag.TagName.IsNone() || !DamageTags.HasTag(EnvironmentTag)))
        {
            SourceTags.AppendTags(TargetTags);
            FGameplayTagContainer PlayerTags;
            FGameplayTagContainer ContextTags;
            QuestManager->GetSourceAndContextTags(PlayerTags, ContextTags);
            TargetTags.AppendTags(PlayerTags);
        }
    }
    TargetTags.AppendTags(DamageTags);
    QuestManager->SendNamedStatEvent(L"Death", reinterpret_cast<UObject*>(KillerPawn), TargetTags, SourceTags, 1, false);
#endif
}

// The player's death in their island game: a MinigameDynamicEvent with Minigame.Stat.Deaths to their minigame manager,
// which its NotifyStatEvent counts for MinigameStat_PlayerDeaths (StatEvent MinigameDynamicEvent, target tags
// ALL(Minigame.Stat.Deaths), source tags NONE(Gameplay.Damage.MinigameClassSlotSwitchSuicide): the damage's tags go with
// the source). That count, the game's PlayerDeathsStatFilter in RoundStats, is what AFortMinigame::IsPlayerOutOfLives
// (10.40 0x17354A0) holds against GetMaxLivesForPlayer (the settings machine's Spawns), and the scoreboard's
// "Eliminated". No code left in 10.40 or 11.00 sends it: their global tag (10.40's +0x1978) is only ever initialised, and
// no SendStatEventWithTags caller passes it. 8.51's 11 callers have none for a death either (its Killed, 0x12E1170, tells
// the contributors' minigame managers of the assist and the score). 🟡 Core's: the stripped handler is taken to be the
// sender, the one stripped step of the pawn's death before both respawn checks, with the minigame manager's own source and
// context tags.
// The death in the player's island game (Minigame.Stat.Deaths), from OnPawnDied.
static void SendMinigameDeathStatEvent(AFortPlayerControllerAthena* PlayerController, APawn* KillerPawn, const FGameplayTagContainer& DamageTags)
{
#if WITH_SERVER_CODE
    static const uint8_t MinigameDynamicEvent = EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"MinigameDynamicEvent");
    static const FName DeathsTagName(L"Minigame.Stat.Deaths", FNAME_Find);
    if (MinigameDynamicEvent == Reflection::InvalidEnumValue || DeathsTagName.IsNone() || !UFortMinigameManager::HasStatEvents())
    {
        return;
    }
    UFortMinigameManager* const MinigameManager = PlayerController->GetMinigameManager(ESubGame::GetAthena());
    if (!MinigameManager)
    {
        return;
    }
    FGameplayTagContainer SourceTags;
    FGameplayTagContainer ContextTags;
    MinigameManager->GetSourceAndContextTags(SourceTags, ContextTags);
    SourceTags.AppendTags(DamageTags);
    FGameplayTagContainer TargetTags;
    TargetTags.AddTag(FGameplayTag{ DeathsTagName });
    MinigameManager->SendStatEventWithTags(MinigameDynamicEvent, reinterpret_cast<UObject*>(KillerPawn), TargetTags, SourceTags, ContextTags, 1);
#endif
}

// 7.00+ Creative's "Start or join a Creative server" (7.10's quest_br_fdf_play_creative_mode) counts
// complete_athena_creative_mode: an AthenaRank row whose context is Athena.Creative, Playlist_PlaygroundV2's
// GameplayTagContainer. AthenaRank is the event of a player's finished match, and 7.10 keeps no sender of it: none of
// its 16 SendStatEventWithTags call sites (each a call of the stripped nullsub) passes AthenaRank (0x1A). Battle
// Royale's are counted by Core-Backend from the match's results, which a Creative match never has (no place), so the
// event is sent as the player's match ends by their leaving the server.
// It has to go before the game mode's Logout: 7.10's AFortGameMode unregisters the player there (0xEFCFE0 ->
// 0xEE4100 -> UFortRegisteredPlayerInfo::StartUnregistration 0xFC2ED0), whose UnbindFromPlayerController (0xFC80A0)
// clears the controller's MyPlayerInfo (+0x1618) before the player state is destroyed, and the last player's Logout
// restarts the session, which unloads the Creative playlist (#696). The leave's first step is
// APlayerController::Destroyed (0x29B9E40) calling PawnLeavingGame (slot 0xC70, 0x12E2150), which kills the pawn while
// the player is still registered; AFortPlayerController's Destroyed (0x12B8B90) has set bIsDisconnecting just before.
void AFortGameModeAthena::SendCreativeRankStatEvent(AFortPlayerControllerAthena* Controller)
{
#if WITH_SERVER_CODE
    if (!Controller || !AFortPlayerControllerAthena::IsCreativeMatch(this))
    {
        return;
    }
    const EFortQuestObjectiveStatEvent AthenaRank{ EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"AthenaRank") };
    if (static_cast<uint8_t>(AthenaRank) == Reflection::InvalidEnumValue)
    {
        return;
    }
    UFortRegisteredPlayerInfo* PlayerInfo = static_cast<UFortRegisteredPlayerInfo*>(reinterpret_cast<AFortPlayerController*>(Controller)->MyPlayerInfo);
    UFortQuestManager* QuestManager = PlayerInfo ? PlayerInfo->GetAthenaQuestManager() : nullptr;
    if (!QuestManager)
    {
        UE_LOG(LogFortPlayerController, Log, TEXT("Quests: %s left Creative without a quest manager, no AthenaRank event"), *Controller->GetName());
        return;
    }
    UE_LOG(LogFortPlayerController, Log, TEXT("Quests: %s leaves Creative, their match's AthenaRank event goes to %s"), *Controller->GetName(), *QuestManager->GetName());
    const FGameplayTagContainer NoTargetTags;
    FGameplayTagContainer SourceTags;
    FGameplayTagContainer ContextTags;
    QuestManager->GetSourceAndContextTags(SourceTags, ContextTags);
    QuestManager->SendStatEvent(AthenaRank, nullptr, NoTargetTags, SourceTags, ContextTags, 1, true);
#endif
}

#if WITH_SERVER_CODE
static void (*FixupInvalidRespawnStatsOG)(AFortPlayerControllerAthena* This) = nullptr;

// 16.00 (CL-15685441 0x430AB50) has nothing left of the clean-up, which stood before the player state's respawn data is
// cleared: done before the whole function, on its own condition (no MyFortPawn, slot 0x2A7).
static void FixupInvalidRespawnStatsHK(AFortPlayerControllerAthena* This)
{
    if (!static_cast<AFortPawn*>(This->MyFortPawn))
    {
        AFortGameModeAthena::CleanupLatePlayerRespawnAttemptCall(AFortGameModeAthena::GetCurrent(This), This);
    }
    FixupInvalidRespawnStatsOG(This);
}
#endif

void AFortPlayerControllerAthena::HookVTables()
{
#if WITH_SERVER_CODE
    HookQuickChatVTables();
    HookSuicideVTables();
    HookPlayerStateRpcVTables();

    // Only the slots that hold the stripped function: the class's own vtable and its Blueprint subclasses', which share it.
    const auto SwapStripped = [](const wchar_t* Name, int32_t Index, void* Replacement)
    {
        UObject* AthenaDefault = StaticClass()->GetDefaultObject(false);
        void* const Stripped = AthenaDefault ? (*reinterpret_cast<void***>(AthenaDefault))[Index] : nullptr;
        int32_t Swapped = 0;
        for (TObjectIterator<UClass> It; It && Stripped; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[Index] == Stripped)
            {
                Swapped += Hooks::SwapVTable(Name, VTable, Index, Replacement) ? 1 : 0;
            }
        }
        return Swapped;
    };

    // 9.20 to 9.30 override both AFortPlayerController::AddDelayedQuickBarAction overloads in this class with the empty
    // function, so nothing the server queues for the client's quickbars reaches DelayedQuickBarActions on a Battle Royale
    // or Creative controller: AddItemToQuickBars (9.30 0x18F50F0), RemoveItemFromQuickBars (0x192CDF0), the inventory
    // owner's update (0x19103E0) and a weapon's pending destroy all call them. Its super, AFortPlayerControllerZone, and
    // the other controller classes keep the bodies. Core's: this class gets those; what Athena's own override added is
    // compiled out (21.40's names only AFortPlayerController's).
    if (UObject* ZoneDefault = AFortPlayerControllerZone::StaticClass() ? AFortPlayerControllerZone::StaticClass()->GetDefaultObject(false) : nullptr)
    {
        const int32_t QuickBarIndex = Finder::StrippedAthenaAddDelayedQuickBarActionIndex(AFortPlayerController::DelayedQuickBarActionsOffset());
        void** ZoneVTable = *reinterpret_cast<void***>(ZoneDefault);
        if (QuickBarIndex >= 0)
        {
            const int32_t Restored = SwapStripped(L"AFortPlayerController::AddDelayedQuickBarAction(const FDelayedQuickBarAction&)", QuickBarIndex, ZoneVTable[QuickBarIndex]);
            SwapStripped(L"AFortPlayerController::AddDelayedQuickBarAction(EFortDelayedQuickBarAction, const UFortItem*, EFortQuickBars, int32)", QuickBarIndex + 1, ZoneVTable[QuickBarIndex + 1]);
            UE_LOG(LogFortPlayerController, Log, TEXT("Finder: AFortPlayerControllerAthena::AddDelayedQuickBarAction (slots 0x%X, 0x%X) is stripped, restored in %d classes with AFortPlayerControllerZone's 0x%llX and 0x%llX"),
                QuickBarIndex, QuickBarIndex + 1, Restored, reinterpret_cast<uintptr_t>(ZoneVTable[QuickBarIndex]) - Finder::ImageBase(),
                reinterpret_cast<uintptr_t>(ZoneVTable[QuickBarIndex + 1]) - Finder::ImageBase());
        }
    }

    // 11.00 (CL-9603448) overrides APlayerController::ServerRestartPlayer_Implementation in this class with the empty
    // function (slot 0x101; 10.40's 0x13D3090 logged a "PlayerRespawn" replay event, then called its super's), so a
    // restart the client asks for (or Core's respawns, which go through the RPC) did nothing. AFortPlayerControllerZone's
    // (0x1B69050) restarts the player. Core's: the replay event isn't restored, there is no replay on a Core server.
    if (UObject* ZoneDefault = AFortPlayerControllerZone::StaticClass() ? AFortPlayerControllerZone::StaticClass()->GetDefaultObject(false) : nullptr)
    {
        UFunction* const RestartFunction = APlayerController::FindStaticFunction_ServerRestartPlayer();
        const int32_t RestartIndex = RestartFunction ? Finder::ImplementationIndex(RestartFunction) : -1;
        void** ZoneVTable = *reinterpret_cast<void***>(ZoneDefault);
        UObject* AthenaDefault = StaticClass()->GetDefaultObject(false);
        if (RestartIndex >= 0 && AthenaDefault && (*reinterpret_cast<void***>(AthenaDefault))[RestartIndex] == Natives::SharedEmptyFunction
            && ZoneVTable[RestartIndex] != Natives::SharedEmptyFunction)
        {
            const int32_t Restored = SwapStripped(L"AFortPlayerControllerAthena::ServerRestartPlayer_Implementation", RestartIndex, ZoneVTable[RestartIndex]);
            UE_LOG(LogFortPlayerController, Log, TEXT("Finder: AFortPlayerControllerAthena::ServerRestartPlayer_Implementation (slot 0x%X) is stripped, restored in %d classes with AFortPlayerControllerZone's 0x%llX"),
                RestartIndex, Restored, reinterpret_cast<uintptr_t>(ZoneVTable[RestartIndex]) - Finder::ImageBase());
        }
    }

    if (Member_PlayerDeathReport.IsAvailable() && FFortPlayerDeathReport::StaticStruct())
    {
        const int32_t ReportIndex = Finder::StrippedAthenaPrepareDeathReportIndex(PlayerDeathReportOffset() + FFortPlayerDeathReport::KillerPlayerStateOffset());
        if (ReportIndex >= 0)
        {
            SwapStripped(L"AFortPlayerControllerAthena::PrepareDeathReport", ReportIndex, reinterpret_cast<void*>(&PrepareDeathReportHK));
        }
    }

    const int32_t Index = Finder::StrippedAthenaPawnDiedIndex(MarkerComponentOffset(), ResurrectionComponentOffset());
    if (Index < 0)
    {
        // The build's own handler takes a player out of the match and checks its win (1.8's RemoveFromAlivePlayers,
        // 0x403060). Its StartEndGamePhase is still what the player bots' win ends the match with (CoreV2 #486).
        Finder::ResolveStartEndGamePhaseLive();
        return;
    }
    if (!Finder::ResolveAthenaPawnDiedLive(AFortPlayerStateAthena::PlaceOffset(), AFortPlayerStateAthena::SecondsAliveOffset(),
        AFortPlayerStateAthena::DeathInfoOffset() + FDeathInfo::DeathCauseOffset(), AFortPlayerStateAthena::DeathInfoOffset() + FDeathInfo::DBNOOffset(), TeamMembersOffset()))
    {
        UE_LOG(LogFortPlayerController, Error, TEXT("Battle Royale: this build strips the pawn-death handler and its pieces were not found, so nobody who dies is out of the match"));
        return;
    }
    SwapStripped(L"AFortPlayerControllerAthena::OnPawnDied", Index, Natives::AFortPlayerControllerZone_OnPawnDiedWithPawn ? reinterpret_cast<void*>(&OnPawnDiedWithPawnHK) : reinterpret_cast<void*>(&OnPawnDiedHK));
    // The respawn invalidation watcher the restored handler starts (8.40+) ends in FixupInvalidRespawnStats once a waiting
    // player's respawn is no longer allowed (died in the storm on InfiniteRespawnExceptStorm, a mutator's no): it clears
    // the respawn's timers and has the game mode take the player out, the same stripped call as PawnPendingDestroy's
    // (21.40 FixupInvalidRespawnStats 0x1490F39C0 -> CleanupLatePlayerRespawnAttempt 0x148FAFFA0). Its other callers,
    // HandleGamePhaseChanged at EndGame and ClientNotifyAbortRespawn, reach the same call.
    if (uint8_t* const FixupCall = Finder::FixupInvalidRespawnStatsRemovalCall())
    {
        Hooks::RedirectCall(L"AFortPlayerControllerAthena::FixupInvalidRespawnStats -> AFortGameModeAthena::CleanupLatePlayerRespawnAttempt", FixupCall,
            reinterpret_cast<void*>(&AFortGameModeAthena::CleanupLatePlayerRespawnAttemptCall));
    }
    else
    {
        void* Fixup = nullptr;
        const std::vector<uint8_t*> FixupCalls = Finder::FixupInvalidRespawnStatsCalls(Fixup);
        FixupInvalidRespawnStatsOG = reinterpret_cast<decltype(FixupInvalidRespawnStatsOG)>(Fixup);
        for (uint8_t* const Call : FixupCalls)
        {
            Hooks::RedirectCall(L"AFortPlayerControllerAthena::FixupInvalidRespawnStats (CleanupLatePlayerRespawnAttempt)", Call, reinterpret_cast<void*>(&FixupInvalidRespawnStatsHK));
        }
    }
    AFortPlayerStateAthena::HookSecondsAliveCalls();
    // The player state's own store of a death, which the restored handler hands its FDeathInfo to (OnPawnDied). From
    // 5.41 only: every reader of a stored death was read in 5.41's, 6.01's and 6.02's images (in 6.00's the store, the
    // respawn rule, its clear and the squad bar's), no older build's, and bInitialized (from 4.4) changes what each of them
    // does. Older builds keep the report written field by field. 6.01 to 6.22 are
    // the builds whose game state reflects bAllowRespawning; 6.30 (CL-4573096) drops it and reflects the game state's
    // IsRespawningAllowed instead (AFortGameModeAthena::IsRespawningAllowed), and keeps every reader. Gated on the
    // first alone, 6.30 to 7.20 stored no death the game's way, so the volume manager's respawn place for a player
    // (7.10 0xDBAD80: the minigame of the volume the death is in, AFortMinigame::OverridePlayerSpawnLocation, whose
    // ChoosePlayerStart takes the player's latest Creative checkpoint, a spawn pad or the air) was never asked, and the
    // game mode's FinishRestartPlayer (7.10 0xC2AB10) never moved the respawned pawn (PongooDev/CoreV2#492).
    // 6.00 reflects neither, but has the same store (0xFFFF80091AE9A900, the knock's at 0xFFFF80091AEAC7C7), the same
    // IsRespawningAllowed (AFortGameModeAthena::HookVTables found its slot) and the same clear in RespawnPlayerAfterDeath
    // (0xFFFF80091AE77460); the pawn's death handler asks the rule right after this handler (0xFFFF80091AE98E10).
    // 5.41 (CL-4363240) has them all too: the store 0xC57200 (the knock's at 0xC69827), the rule 0xBF1BF0, the clear in
    // RespawnPlayerAfterDeath (0xC31300) and the same readers.
    if ((AFortGameStateAthena::HasAllowRespawning() || AFortGameStateZone::HasIsRespawningAllowed() || Natives::AFortGameModeAthena_IsRespawningAllowedIndex >= 0)
        && FDeathInfo::HasInitialized() && Natives::AFortPlayerStateAthena_ToDeathCause)
    {
        const ptrdiff_t DeathInfoOffset = AFortPlayerStateAthena::DeathInfoOffset();
        const ptrdiff_t DeathCircumstanceOffset = FDeathInfo::DeathCircumstanceOffset();
        Finder::ResolveSetDeathInfoLive(DeathInfoOffset, DeathInfoOffset + FDeathInfo::DeathCauseOffset(), DeathInfoOffset + FDeathInfo::InitializedOffset(),
            DeathCircumstanceOffset >= 0 ? DeathInfoOffset + DeathCircumstanceOffset : -1);
    }
#endif
}

void AFortPlayerControllerAthena::HookSuicideVTables()
{
#if WITH_SERVER_CODE
    // ServerSuicide is Suicide's RPC: AFortPlayerController::Suicide (an exec, BlueprintCallable; 7.40 0x1435A90) sends it
    // while the controller is in the Playing state. 7.40 (CL-5046157) gives this class its own _Implementation (slot
    // 0x26A), and it is the shared empty function (0x2B5120), so the self-destruct did nothing. 7.30 (CL-4834550) has no
    // override here: the class inherits AFortPlayerControllerZone's (0x144FF60), which runs AFortPlayerController's
    // (0x1417210: a pawn more than a second old suicides through AFortPawn's virtual) and then clears the death report's
    // respawn times. 7.40 keeps both (Zone's 0x1464AE0, which this class's parent AFortPlayerControllerPvP inherits, and
    // 0x142A750). Only where this class's slot is a stub and its parent's isn't.
    UFunction* const Function = AFortPlayerController::FindStaticFunction_ServerSuicide();
    const int32_t Index = Function ? Finder::ImplementationIndex(Function) : -1;
    UClass* const SuperClass = Index >= 0 ? StaticClass()->GetSuperClass() : nullptr;
    UObject* const SuperDefault = SuperClass ? SuperClass->GetDefaultObject(false) : nullptr;
    void* const Super = SuperDefault ? (*reinterpret_cast<void***>(SuperDefault))[Index] : nullptr;
    if (!Super || Finder::IsStubFunction(reinterpret_cast<uintptr_t>(Super)))
    {
        return;
    }

    int32_t Restored = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])))
        {
            ServerSuicide_ImplementationSuper = reinterpret_cast<decltype(ServerSuicide_ImplementationSuper)>(Super);
            Hooks::SwapVTable(L"AFortPlayerControllerAthena::ServerSuicide_Implementation", VTable, Index, reinterpret_cast<void*>(&ServerSuicide_ImplementationHK));
            ++Restored;
        }
    }
    if (Restored > 0)
    {
        UE_LOG(LogFortPlayerController, Log, TEXT("Finder: AFortPlayerControllerAthena::ServerSuicide_Implementation (slot 0x%X) is stripped, restored in %d vtables"), Index, Restored);
    }
#endif
}

void AFortPlayerControllerAthena::ServerSuicide_ImplementationHK(AFortPlayerControllerAthena* This)
{
    This->ServerSuicide_Implementation();
}

void AFortPlayerControllerAthena::ServerSuicide_Implementation()
{
#if WITH_SERVER_CODE
    // Core's: the parent's, as 7.30's class inherited it; 7.40's own body is compiled out, so what it added is unknown.
    // The pawn's death then goes the way of any other (OnPawnDied, the death report, the respawn where the mode has one).
    static bool bLoggedOnce = false;
    if (!bLoggedOnce)
    {
        bLoggedOnce = true;
        UE_LOG(LogFortDeath, Log, TEXT("ServerSuicide: %s self-destructs (pawn %s)"), *GetName(), *GetNameSafe(static_cast<AFortPawn*>(MyFortPawn)));
    }
    ServerSuicide_ImplementationSuper(this);
#endif
}

void AFortPlayerControllerAthena::PrepareDeathReportHK(AFortPlayerControllerAthena* This, float LethalDamage, const FGameplayTagContainer& DamageTags, const FVector& Momentum, AController* KillerController, AActor* DamageCauser, bool bDroppedBackpack)
{
    This->PrepareDeathReport(LethalDamage, DamageTags, Momentum, KillerController, DamageCauser, bDroppedBackpack);
}

void AFortPlayerControllerAthena::PrepareDeathReport(float LethalDamage, const FGameplayTagContainer& DamageTags, const FVector& Momentum, AController* KillerController, AActor* DamageCauser, bool bDroppedBackpack)
{
    // 1.10 0x449F80 (1.9 0x431D90 the same): AFortPlayerControllerZone's report, then the Athena game mode's part, of
    // which only the Cast<AFortGameModeAthena> of the world's AuthorityGameMode is left (Core swaps 1.9 to 3.1). 1.7.2's
    // (0x4473D0) is Zone's alone. The intact ones: 3.2 0x9F79C0 (Zone's 0xEB9FF0, the cast, then a no-argument game mode
    // call, 0x23954C0, whose server body is stripped to "return false": "and dword ptr [rbx+2550h], 0FFFFFFFDh" when it
    // says yes) and 12.30 0x1946FF0 (Zone's 0x22F73D0, the cast, then GameMode->IsRespawningAllowed(Cast<
    // AFortPlayerStateAthena>(PlayerState)), slot 0x13C 0x18ABAA0, which forwards to the game state's: a yes clears the
    // report's bNotifyUI, "and dword ptr [rdi+2800h], 0FFFFFFFDh"). A player the game brings back gets no death UI.
    Natives::AFortPlayerControllerZone_PrepareDeathReport(this, LethalDamage, DamageTags, Momentum, KillerController, DamageCauser, bDroppedBackpack);
#if WITH_SERVER_CODE
    if (AFortGameModeAthena* GameMode = AFortGameModeAthena::GetCurrent(this))
    {
        if (FFortPlayerDeathReport::HasNotifyUI() && GameMode->IsRespawningAllowed(Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)))))
        {
            PlayerDeathReport.bNotifyUI = false;
        }
        GameMode->ModifyDeathReport(this, PlayerDeathReport);
    }
#endif
}

void AFortPlayerControllerAthena::OnPawnDiedHK(AFortPlayerControllerAthena* This, float Damage, const FGameplayTagContainer& DamageTags, const FVector& Momentum, AController* Instigator, AActor* DamageCauser, AController* Downer)
{
    This->OnPawnDied(nullptr, Damage, DamageTags, Momentum, Instigator, DamageCauser, Downer);
}

void AFortPlayerControllerAthena::OnPawnDiedWithPawnHK(AFortPlayerControllerAthena* This, AFortPlayerPawn* DiedPawn, float Damage, const FGameplayTagContainer& DamageTags, const FVector& Momentum, AController* Instigator, AActor* DamageCauser, AController* Downer)
{
    This->OnPawnDied(DiedPawn, Damage, DamageTags, Momentum, Instigator, DamageCauser, Downer);
}

float AFortPlayerPawnAthena::GetDeathInfoDistance(AFortPawn* Victim, APawn* FinisherPawn, const FGameplayTagContainer& DamageTags)
{
    // 5.10 0xC11510: 0, the eliminator's pawn's distance when someone else did it, then the pawn's LastFallDistance when
    // the damage tags hold FortGlobals' falling damage tag (the one ToDeathCause, 0xC5F0D0, turns into FallDamage). The
    // client's kill feed always shows the distance for a fall ("didn't stick the landing (N m)", OnRep_DeathInfo 0xC492D0).
    float Distance = FinisherPawn && Victim ? FinisherPawn->GetDistanceTo(Victim) : 0.0f;
    if (HasLastFallDistance())
    {
        static const FName FallingTag(L"Gameplay.Damage.Environment.Falling", FNAME_Find);
        AFortPlayerPawnAthena* AthenaVictim = Victim ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(Victim)) : nullptr;
        if (AthenaVictim && !FallingTag.IsNone() && DamageTags.HasTag(FGameplayTag{ FallingTag }))
        {
            Distance = AthenaVictim->LastFallDistance;
        }
    }
    return Distance;
}

// Whether a teammate without a pawn comes back: in a mode that brings some of its players back (the playlist's respawn except
// in the storm, a mutator's lives), one who died to respawn stays among the alive players until they do.
static bool IsWaitingToRespawn(AFortPlayerControllerAthena* PlayerController, AFortPlayerStateAthena* Member)
{
    AFortPlayerControllerAthena* const Controller = Member ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Member->GetOwner())) : nullptr;
    AFortGameModeAthena* const GameMode = Controller && Controller != PlayerController ? AFortGameModeAthena::GetCurrent(PlayerController) : nullptr;
    return GameMode && AFortGameModeAthena::HasAlivePlayers() && static_cast<const TArray<AFortPlayerControllerAthena*>&>(GameMode->AlivePlayers).Contains(Controller)
        && GameMode->IsRespawningAllowed(Member);
}

static bool IsTeamOut(AFortPlayerControllerAthena* PlayerController)
{
    // 1.9 0x42A310: not before the aircraft has gone (below), then once none of TeamMembers has a pawn that is still in play (a
    // dead pawn is torn off before its controller hears of the death, 1.9.1 0x426B90). 1.11 moved only the HUD's list to
    // SquadMembers: TeamMembers is still the team the place and the wins are for (OnPawnDied fills it), and the team is
    // out as the game counts it, when no one on the team stands (2.1's count of the team's standing players, 0x43BC30,
    // reads TeamMembers; its DBNO handling, 0x48F2E0, looks for a teammate standing on the team, not the squad).
    UWorld* World = PlayerController->GetWorld();
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (GameState && GameState->GamePhase <= EAthenaGamePhase::GetWarmup())
    {
        return false;
    }
    // While the bus flies a teammate still aboard has no pawn, so there the game mode's alive players and bots say who is
    // in. Nothing places a team later, and one that was out by then had no place, results or XP (14.10: the phase lasts up
    // to 39 s, the first players land after 25 s).
    if (GameState && GameState->GamePhase == EAthenaGamePhase::GetAircraft())
    {
        AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(PlayerController);
        if (!GameMode || GameMode->HasTeammateInMatch(PlayerController))
        {
            return false;
        }
    }
    // Battle Royale's player bots in the team's empty places ("Fill players' teams with bots", CoreV2 #233) keep it in:
    // its place is the bots' manager's to give once the last of them is out (FCoreAthenaBotManager::RemoveFromAliveBots).
    const FCoreAthenaBotManager* BotManager = FCoreAthenaBotManager::Get();
    const AFortPlayerStateAthena* AthenaState = AthenaStateOf(PlayerController);
    if (BotManager && AthenaState && BotManager->HasPlayersTeamBotsLeft(static_cast<uint8_t>(AthenaState->TeamIndex)))
    {
        return false;
    }
    // 7.40 (CL-5046157) drops the controller's TeamMembers: the team is then its player state's AFortTeamInfo, whose
    // TeamMembers are the team's controllers (AddToTeam adds each), read through their player states the same way.
    if (!AFortPlayerControllerAthena::HasTeamMembers())
    {
        AFortTeamInfo* Team = AthenaState && AFortTeamInfo::HasTeamMembers() ? static_cast<AFortTeamInfo*>(AthenaState->PlayerTeam) : nullptr;
        const TArray<AController*>* Controllers = Team ? &Team->GetMember_TeamMembers() : nullptr;
        for (int32_t MemberIndex = 0; Controllers && MemberIndex < Controllers->Num(); ++MemberIndex)
        {
            AController* Controller = (*Controllers)[MemberIndex];
            // A Decoy Grenade's copy is on its thrower's team (JoinTeam): the team is out while it still stands.
            // Only a player's own death asks this (OnPawnDied), so never for a team of Marauders or henchmen alone.
            if (UFortServerBotManagerAthena::IsNonParticipant(reinterpret_cast<const UObject*>(Controller)))
            {
                continue;
            }
            AFortPlayerStateAthena* Member = Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
            AFortPlayerPawn* MemberPawn = Member ? Member->GetCurrentPawn() : nullptr;
            if ((MemberPawn && !MemberPawn->bTearOff) || IsWaitingToRespawn(PlayerController, Member))
            {
                return false;
            }
        }
        return true;
    }
    const TArray<AFortPlayerStateAthena*>& Members = PlayerController->TeamMembers;
    for (int32_t MemberIndex = 0; MemberIndex < Members.Num(); ++MemberIndex)
    {
        AFortPlayerStateAthena* Member = Members[MemberIndex];
        AFortPlayerPawn* MemberPawn = Member ? Member->GetCurrentPawn() : nullptr;
        if ((MemberPawn && !MemberPawn->bTearOff) || IsWaitingToRespawn(PlayerController, Member))
        {
            return false;
        }
    }
    return true;
}

void AFortPlayerControllerAthena::PlaceTeamOut(AFortGameStateAthena* GameState, int32_t Place)
{
    AFortPlayerStateAthena* AthenaState = AthenaStateOf(this);
    if (!AthenaState || !GameState || !Natives::AFortPlayerControllerAthena_SetTeamPlace)
    {
        return;
    }
#if WITH_SERVER_CODE
    // A Getaway team that escaped keeps its place 1: before 10.40 its player's pawn is killed as they leave.
    if (AFortAthenaMutator_Heist::HasEscaped(AFortGameModeAthena::GetCurrent(this), AthenaState))
    {
        return;
    }
#endif
    Natives::AFortPlayerControllerAthena_SetTeamPlace(this, Place);
#if WITH_SERVER_CODE
    ABuildingGameplayActorSpawnMachine::CancelWaitingReboots(static_cast<uint8_t>(AthenaState->TeamIndex));
#endif
    // The team info's bTeamIsDead (CoreV2 #1022): from 11.00 the bots' win, the end once no player is left (12.00
    // 0x17AF9C0, from the RemoveFromAlivePlayers that follows), places every AFortTeamInfoAthena with members that has neither
    // TeamPlacement 1 nor bTeamIsDead, the first ones as winners: with it unset, the last players' own team (the
    // lowest team index) won the Victory Royale after both were out. No 12.00 code sets it (its server writer is
    // stripped: 12.00's writes at the member's offset are other classes', and 21.40's PDB names no setter); best
    // guess at Epic's place, as the team goes out. Not for a deferred place, which the end of the
    // match still gives (its placing, 12.00 0x17AF740, can skip teams with bTeamIsDead).
    AFortTeamInfo* const PlayerTeam = AFortPlayerState::HasPlayerTeam() ? static_cast<AFortTeamInfo*>(AthenaState->PlayerTeam) : nullptr;
    AFortTeamInfoAthena* const Team = PlayerTeam ? Cast<AFortTeamInfoAthena>(reinterpret_cast<UObject*>(PlayerTeam)) : nullptr;
    if (Team && Team->SetTeamIsDead())
    {
        UE_LOG(LogFortDeath, Log, TEXT("PlaceTeamOut: %s's team %s is dead (bTeamIsDead)"), *GetName(), *Team->GetName());
    }
}

void AFortPlayerControllerAthena::OnPawnDied(AFortPlayerPawn* DiedPawn, float Damage, const FGameplayTagContainer& DamageTags, const FVector& Momentum, AController* Instigator, AActor* DamageCauser, AController* Downer)
{
    // 9.10 (0x10F49EE) ends every death with it: a controller standing in for a disconnected player goes with its pawn.
    struct FDestroyStandInController
    {
        AFortPlayerControllerAthena* Controller;
        ~FDestroyStandInController()
        {
            const ptrdiff_t Offset = Natives::AFortPlayerControllerAthena_DestroyOnPawnDiedOffset;
            if (Offset >= 0 && Natives::AActor_Destroy && *(reinterpret_cast<const uint8_t*>(Controller) + Offset) != 0)
            {
                Natives::AActor_Destroy(reinterpret_cast<AActor*>(Controller), false, true);
            }
        }
    } DestroyStandInController{ this };
    // 9.00 (0x1085440) first clears the dead pawn's timer (+0xC40) on the world's timer manager.
    if (UWorld* TimerWorld = DiedPawn && Natives::AFortPlayerPawn_PawnDiedTimerHandleOffset >= 0 ? GetWorld() : nullptr)
    {
        TimerWorld->GetTimerManager().ClearTimer(*reinterpret_cast<FTimerHandle*>(reinterpret_cast<uint8_t*>(DiedPawn) + Natives::AFortPlayerPawn_PawnDiedTimerHandleOffset));
    }
#if WITH_SERVER_CODE
    // The death in the player's island game (#886), before anything asks whether the player comes back: the Zone's
    // handler below (its PrepareDeathReport gives the death report's respawn time only when the game mode's
    // IsRespawningAllowed says yes, 10.40 0x19F9560), then the pawn's death handler right after this one
    // (AFortPlayerPawnAthena slot 0x21D, 0x1271640: slot 0x24D, which calls this handler, then OnDeathServer, slot 0x141,
    // 0x1271C70). The island game's answer counts this death among the spawns spent. A switch to spectating isn't one.
    if (AFortPawn* const DyingPawn = MyFortPawn; !DyingPawn || !AFortPlayerStateAthena::HasToDeathCause()
        || !IsSwitchingToSpectate(AFortPlayerStateAthena::ToDeathCause(DyingPawn, DamageTags, DyingPawn->bIsDBNO)))
    {
        SendMinigameDeathStatEvent(this, Instigator && Instigator != this ? Instigator->GetPawn() : nullptr, DamageTags);
    }
    // Best guess: the component's own tick only looks at a player who has a pawn (15.00 CL-14835335 0x9E8220).
    UFortPlayerConversationComponent::ServerAbortConversation(this);
#endif
    // 1.9 0x42DB20. Zone's handler first: the death report and ClientOnPawnDied, the inventory drop and where the
    // controller stands (Core's, PawnDiedInventoryDropCall).
    if (Natives::AFortPlayerControllerZone_OnPawnDiedWithPawn)
    {
        Natives::AFortPlayerControllerZone_OnPawnDiedWithPawn(this, DiedPawn, Damage, DamageTags, Momentum, Instigator, DamageCauser, Downer);
    }
    else
    {
        Natives::AFortPlayerControllerZone_OnPawnDied(this, Damage, DamageTags, Momentum, Instigator, DamageCauser, Downer);
    }
#if WITH_SERVER_CODE
    // What the game's own code changed in the inventory without an update of Core's: from 15.00 it keeps the dead pawn
    // possessed (AFortInventory::HandleInventoryLocalUpdate).
    if (AFortInventory* const DeadInventory = WorldInventory; DeadInventory && AFortInventory::HasPendingLocalUpdate(DeadInventory))
    {
        DeadInventory->HandleInventoryLocalUpdate();
    }
#endif
    // 3.5 keeps this much of its own body (3.5.1 0xA27A00): the player's map marker goes on the server.
    if (Natives::AFortPlayerControllerAthena_RemoveMapCursor && Role == ROLE_Authority)
    {
        Natives::AFortPlayerControllerAthena_RemoveMapCursor(this);
    }
    // 7.00 (0xC5C980) makes the same two steps one by one: the ServerRemoveMapCursor RPC, then the player state's marker.
    else if (Natives::AFortPlayerControllerAthena_ServerRemoveMapCursor && Natives::AFortPlayerStateAthena_SetMapIndicatorPos && Role == ROLE_Authority)
    {
        Natives::AFortPlayerControllerAthena_ServerRemoveMapCursor(this);
        if (AFortPlayerStateAthena* MarkerState = AthenaStateOf(this))
        {
            Natives::AFortPlayerStateAthena_SetMapIndicatorPos(MarkerState, FVector2D(0.0f, 0.0f));
        }
    }
    // 8.00 (0xDBDEF0) asks the controller's MarkerComponent to take the player's map marker away.
    else if (Natives::UAthenaMarkerComponent_LocalRemoveMapMarker && Role == ROLE_Authority)
    {
        if (UAthenaMarkerComponent* Markers = MarkerComponent)
        {
            Natives::UAthenaMarkerComponent_LocalRemoveMapMarker(Markers);
        }
    }

#if WITH_SERVER_CODE
    AFortPawn* DeadPawn = MyFortPawn;
    AFortPlayerStateAthena* AthenaState = AthenaStateOf(this);
    uint8_t DeathCause = EDeathCause::GetUnspecified();
    if (AthenaState)
    {
        // The death report the death screen shows (OnRep_DeathInfo): how the player died, and who downed them, else who
        // eliminated them, else themselves. The eliminator's client gets its kill feed line.
        // From 5.41 it is stored as the game stores one (HasSetDeathInfo): built apart, as the pawn's DBNO handling
        // builds a knock's on its stack (6.02 0xC5BE12), and handed whole to the player state's own store (0xC4A090),
        // which sets bInitialized. The stripped handler was that store's other caller: its kill feed line prints bDBNO
        // as true or false, and the knock, the one caller left, only ever stores true. Without bInitialized the death is
        // none to the code that brings a player back (the playlists that do have no DBNO, so nothing else set it):
        // IsRespawningAllowed's storm rule (6.02 0xBD08A0), which the pawn's death handler asks right after this one
        // (0xC486D0), FinishRestartPlayer's move of the new pawn to the respawn place (0xBC7430: the place the death
        // handler worked out and sent the client to load, a mutator's in Disco Domination, 0xC77900), the playspace
        // manager's (0x1262560, 0x1280EC0), and to IsPlayerDead (0xC4AC80: the squad bar, spectating's next teammate).
        // The fields start from the player state's, so one this handler leaves alone is stored as it was.
        const bool bSetDeathInfo = AFortPlayerStateAthena::HasSetDeathInfo();
        FDeathInfo& StoredDeathInfo = AthenaState->DeathInfo;
        TArray<uint8_t> NewDeathInfo;
        if (bSetDeathInfo)
        {
            const int32_t Size = FDeathInfo::StaticStruct()->GetStructureSize();
            NewDeathInfo.AddUninitialized(Size);
            FMemory::Memcpy(NewDeathInfo.GetData(), &StoredDeathInfo, Size);
        }
        FDeathInfo& DeathInfo = bSetDeathInfo ? *reinterpret_cast<FDeathInfo*>(NewDeathInfo.GetData()) : StoredDeathInfo;
        if (DeadPawn && AFortPlayerStateAthena::HasToDeathCause())
        {
            DeathCause = AFortPlayerStateAthena::ToDeathCause(DeadPawn, DamageTags, DeadPawn->bIsDBNO);
            DeathInfo.DeathCause = DeathCause;
        }
        // How far away the eliminator was, or how far the player fell, as the DBNO handling has it (4.1 0xAAE559,
        // 0xAAE619; 5.10 0xC11510). From 7.20 (CL-4727874) a player who bleeds out keeps the knock's distance: "When a
        // player dies from Down-But-Not-Out bleed-out damage, the elimination distance is calculated from the original
        // down location rather than the distance when they are fully eliminated" (v7.20 notes). The knock (7.20's DBNO
        // handling 0xD986D0) stores it with bDBNO: the downer's pawn's GetDistanceTo the player (0xD98D41), or their
        // LastFallDistance (0xD98DE4), handed to the player state's store (0xD98DEA), which the fields here start from.
        // Before 7.20 the elimination took the distance at that moment, as this handler always did.
        const bool bBledOut = bSetDeathInfo && Packed::Changelist() >= BleedOutKeepsKnockDistanceChangelist && DeathCause == EDeathCause::GetDBNOTimeout()
            && FDeathInfo::HasInitialized() && StoredDeathInfo.bDBNO && StoredDeathInfo.bInitialized;
        if (FDeathInfo::HasDistance() && !bBledOut)
        {
            AController* Finisher = Downer ? Downer : Instigator;
            APawn* FinisherPawn = Finisher && Finisher != this ? Finisher->GetPawn() : nullptr;
            DeathInfo.Distance = AFortPlayerPawnAthena::GetDeathInfoDistance(DeadPawn, FinisherPawn, DamageTags);
        }
        if (Instigator)
        {
            AController* const Finisher = Downer ? Downer : Instigator;
            DeathInfo.FinisherOrDowner = AthenaStateOf(Finisher);
            // From 6.20 (an AActor there) the game stores the finisher's player state, else its pawn, else the player's
            // own (the DBNO handling's knock, 0xCE8D20), so an AI without a player state, a Cube monster, is named too.
            if (FDeathInfo::FinisherOrDownerIsAnyActor())
            {
                APlayerState* const FinisherState = Finisher->PlayerState;
                APawn* const FinisherPawn = Finisher->GetPawn();
                DeathInfo.FinisherOrDowner = FinisherState ? reinterpret_cast<AActor*>(FinisherState) : FinisherPawn ? reinterpret_cast<AActor*>(FinisherPawn) : AthenaState;
            }
            DeathInfo.bDBNO = false;
            if (AFortPlayerStateAthena* KillerState = AthenaStateOf(Instigator))
            {
                KillerState->ClientReportKill(AthenaState);
            }
        }
        else
        {
            DeathInfo.FinisherOrDowner = AthenaState;
        }
        // The downer (from 9.00), which only the knock stores (9.01's DBNO handling, 0x10BA540: the downer's player state, as
        // FinisherOrDowner). Wick's Bounty's CommonDeadPawn pays the dead player's tokens to it as the pawn's death is
        // broadcast, after this handler (0x10A9E30); without one it drops them as a pickup. Core's: an elimination stores
        // its eliminator there as the knock stores its downer (a knocked player's, the knock's: Instigator, see below), and
        // a death nobody caused none.
        if (FDeathInfo::HasDowner())
        {
            if (Instigator)
            {
                DeathInfo.Downer = reinterpret_cast<AActor*>(AthenaStateOf(Instigator));
            }
            else if (!DeadPawn || !DeadPawn->bIsDBNO)
            {
                DeathInfo.Downer = nullptr;
            }
        }
        if (FDeathInfo::HasDeathLocation() && DeadPawn)
        {
            DeathInfo.DeathLocation = DeadPawn->GetTransform().GetLocation();
        }
        if (bSetDeathInfo)
        {
            // A death, whoever caused it: IsPlayerDead is bInitialized && !bDBNO, and a player who went down first has
            // the knock's bDBNO in what the fields started from.
            DeathInfo.bDBNO = false;
            if (FDeathInfo::HasDeathCircumstance() && Natives::AFortPlayerPawnAthena_GetDeathCircumstance)
            {
                DeathInfo.DeathCircumstance = Natives::AFortPlayerPawnAthena_GetDeathCircumstance(Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(DeadPawn)));
            }
            if (FDeathInfo::HasDeathTags())
            {
                // The stored info's tags are the damage's, which the store (8.30 0xF9DB30) copies into the player
                // state's; this raw copy only points at them for that copy and is never destroyed.
                FMemory::Memcpy(&static_cast<FGameplayTagContainer&>(DeathInfo.DeathTags), &DamageTags, sizeof(FGameplayTagContainer));
            }
            FGameplayTagContainer FinisherTags;
            FGameplayTagContainer VictimTags;
            if (FDeathInfo::HasPawnTags())
            {
                AController* const Finisher = Downer ? Downer : Instigator;
                FDeathInfo::GetPawnTags(Finisher && Finisher != this ? Cast<AFortPawn>(reinterpret_cast<UObject*>(Finisher->GetPawn())) : nullptr, FinisherTags);
                FDeathInfo::GetPawnTags(DeadPawn, VictimTags);
                FMemory::Memcpy(&static_cast<FGameplayTagContainer&>(DeathInfo.FinisherOrDownerTags), &FinisherTags, sizeof(FGameplayTagContainer));
                FMemory::Memcpy(&static_cast<FGameplayTagContainer&>(DeathInfo.VictimTags), &VictimTags, sizeof(FGameplayTagContainer));
            }
            AthenaState->SetDeathInfo(DeathInfo);
            const FVector DeathLocation = FDeathInfo::HasDeathLocation() ? static_cast<FVector>(DeathInfo.DeathLocation) : FVector(0.0f, 0.0f, 0.0f);
            UE_LOG(LogFortDeath, Log, TEXT("OnPawnDied: %s's death is stored by the player state's own store (cause %d, at (%.0f, %.0f, %.0f), circumstance %d)"), *GetName(),
                static_cast<int32_t>(DeathCause), DeathLocation.X, DeathLocation.Y, DeathLocation.Z, FDeathInfo::HasDeathCircumstance() ? static_cast<int32_t>(DeathInfo.DeathCircumstance) : 0);
        }
    }

    // An elimination by one of Epic's player bots: its DanceOnKill keys (AFortAthenaAIBotController::OnPawnKilledByBot).
    // Not a death to the storm or a fall, which names whoever hurt the player last.
    AController* const BotEliminator = Downer ? Downer : Instigator;
    if (AFortAthenaAIBotController* const KillerBot = DeathCause != EDeathCause::GetOutsideSafeZone() && DeathCause != EDeathCause::GetFallDamage()
            ? Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(BotEliminator)) : nullptr)
    {
        KillerBot->OnPawnKilledByBot(DeadPawn, false);
    }

    UWorld* World = GetWorld();
    // 8.40 (0xF88F12) ends the handler with the respawn invalidation: when the game state lets the player respawn
    // (AFortGameStateZone::IsRespawningAllowed, which asks its mutators and the player's stored death), the controller's
    // timer (0xF97C10) that later checks whether the respawn is still allowed.
    if (Natives::AFortPlayerControllerAthena_StartRespawnInvalidationTimer && Natives::AFortGameStateZone_IsRespawningAllowedIndex >= 0 && World)
    {
        AFortGameStateAthena* InvalidationGameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
        AFortPlayerState* InvalidationPlayerState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
        if (InvalidationGameState && CallVirtual<bool>(InvalidationGameState, Natives::AFortGameStateZone_IsRespawningAllowedIndex, InvalidationPlayerState))
        {
            Natives::AFortPlayerControllerAthena_StartRespawnInvalidationTimer(this);
        }
    }
    if (Role != ROLE_Authority || !World)
    {
        return;
    }
    AFortGameModeAthena* GameMode = AFortGameModeAthena::GetCurrent(this);
    // A playlist that brings its players back (4.2's Playground, #308): the pawn's death handler (4.2 0xA81B50, 4.5
    // 0xA9B930, after this one) asks the game mode the same, with the death cause set above, and has
    // RespawnPlayerAfterDeath run once the death penalty's respawn countdown is over. The player stays in the match.
    const bool bRespawning = GameMode && AthenaState && GameMode->IsRespawningAllowed(AthenaState);
    APawn* KillerPawn = Instigator ? Instigator->GetPawn() : nullptr;
    // Who the player spectates: a Guided Missile's shooter, not the missile. It does its damage the tick after it is
    // triggered (5.41 0x12584F0, 7.40 0x14E2220), while its shooter still possesses it, gives them their pawn back a second
    // later and is gone after two, so SpectateOnDeath, five seconds after the death, found its eliminator dead and took
    // any pawn alive.
    APawn* const PawnToSpectate = AFortRemoteControlledPawnAthena::ToPlayersOwnPawn(KillerPawn);
    // A player who will respawn spectates meanwhile too, as one who is out does (#426: on Epic's 4.5 Playground the
    // camera went to another player until the respawn). The game's respawn is built for it: before its timer the pawn's
    // death handler (4.5 0xA9B930) sets the controller's bPlayerIsWaiting (+0x510 bit 0x10; the engine's "waiting to
    // respawn, only valid in Spectating state"), which is what lets RespawnPlayerAfterDeath's ServerRestartPlayer (4.5
    // 0xAA8410 calls slot 0x7E0, APlayerController's 0x23A7400) restart a controller SpectateOnDeath has put in the
    // Spectating state; without it that restart only takes an Inactive one. So the first spectate comes five seconds
    // after the death, before a 10 s countdown (5.0's Anthem_DeathPenalty, AthenaRespawnDelayOverTime) is over, and not
    // at all where the countdown is shorter (6.01 and later, 3 s): the respawn stops it (StopSpectatingOnDeath). From 8.x
    // the zone's own OnPawnDied starts the game's timer instead (AFortGameModeZone::StartsSpectateAfterDeathTimer).
    if (GameMode && GameMode->bAllowSpectateAfterDeath)
    {
        if (Instigator)
        {
            PlayerToSpectateOnDeath = PawnToSpectate;
        }
        if (AFortGameModeZone::StartsSpectateAfterDeathTimer())
        {
            // The zone's OnPawnDied above started the game's own timer (or left it off: IsSpectatingAllowedAfterDeath said
            // no, or a respawning player comes back within 5 s of the first spectate, 12.50 0x23B0DE0's "respawn time -
            // DelayFirst >= 5"). A second timer here asked SpectateOnDeath (and SpectateBeforeRespawn's hide, 12.50
            // 0x1AF2980) every 2 s after the game's own clear of its handle (0x1B028A0), and spectated players Epic
            // doesn't.
            UE_LOG(LogFortDeath, Log, TEXT("OnPawnDied: %s spectates on the game's own timer (first after %.1f s, then every %.1f s)"), *GetName(),
                AFortGameModeZone::HasSpectateAfterDeathDelays() ? GameMode->GetSpectateAfterDeath_DelayFirst() : -1.0f,
                AFortGameModeZone::HasSpectateAfterDeathDelays() ? static_cast<float>(GameMode->SpectateAfterDeath_DelayRepeating) : -1.0f);
        }
        else
        {
            // 1.9: GetWorldTimerManager().SetTimer(Handle, this, &AFortPlayerControllerAthena::SpectateOnDeath, 2, true, 5).
            // Bound to the controller, so the timer manager drops it with the controller.
            World->GetTimerManager().SetTimer(SpectateOnDeathTimerHandleOf(this), FTimerDelegate::CreateUObject(this, &AFortPlayerControllerAthena::SpectateOnDeath),
                SpectateRate, true, SpectateFirstDelay);
        }
    }
    if (AFortPlayerPawnAthena* AthenaPawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(DeadPawn)); AthenaPawn && Instigator)
    {
        AthenaPawn->KillerForSpectatorRotation = PawnToSpectate;
    }

    // Out of the match, once the aircraft is under way, if the player was in it.
    AFortGameStateAthena* GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    // A death on 6.30's warmup island, which hurts (bAllowDamageInWarmup, #452): the game brings the player back there,
    // and the killer the death stored isn't an elimination in the match's results.
    if (GameState && AthenaState && GameState->GamePhase <= EAthenaGamePhase::GetWarmup() && AFortGameModeAthena::AllowsDamageInWarmup(GameMode))
    {
        GameMode->NoteWarmupDeath(AthenaState);
    }
    if (!GameState || !GameMode || GameState->GamePhase <= EAthenaGamePhase::GetWarmup() || !bMarkedAlive || !AthenaState)
    {
        return;
    }
    // The switch to spectating an island game (#583) is no elimination: taking the player out of the match here gave
    // them Battle Royale's end (the match stats and its leave) while the island went on. They stay in it and come back
    // with the game's other players after the game (AFortMinigame::PostGameResetPlayers).
    if (IsSwitchingToSpectate(DeathCause))
    {
        UE_LOG(LogFortDeath, Log, TEXT("OnPawnDied: %s switches to spectating the island's game, still in the match"), *GetName());
        return;
    }
    GameMode->NoteEliminatedAgain(AthenaState);
    SendDeathStatEvent(DeadPawn, KillerPawn, DamageTags);
    GameMode->NoteDeathSourceTags(this, AthenaState, DeadPawn);
    // The elimination is the eliminator's earned kill when they are of another team. For a knocked player that is who downed
    // them, Instigator, not who finished them, the last parameter: 1.7.2's own handler (0x437C30) stores the finisher in the
    // death info and adds the kill to Instigator's player state, and the pawn's HandleDeath (15.21 0x21B6900) keeps the
    // knock's instigator for it. The death report's killer and the XP table's elimination and assist follow the same.
    // The game state's mutators hear of it (21.40's FortGameStateAthena_OnPostEarnedKill), which is how 6.31's Team Rumble
    // scores its teams. Its HUD and the game mode's own Tick (the team placements, the win at 100) read that score. Before
    // the player is taken out, so a win check that follows sees the score.
    AFortPlayerStateAthena* const EliminatorState = Instigator && Instigator != this ? AthenaStateOf(Instigator) : nullptr;
    AFortPlayerStateAthena* const KillerState = EliminatorState && EliminatorState != AthenaState
        && static_cast<uint8_t>(EliminatorState->TeamIndex) != static_cast<uint8_t>(AthenaState->TeamIndex) ? EliminatorState : nullptr;
    if (KillerState)
    {
        // An Epic bot's kill is counted here: it has no account in the match results that count a player's.
        AFortAthenaAIBotController::AddPlayerBotKill(GameMode, KillerState);
        GameState->OnPostEarnedKill(KillerState);
        SendEarnedEliminationEvent(KillerState, DeadPawn);
        UFortControllerComponent_InventoryService::GenerateCurrencyOnPawnDeath(Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(DeadPawn)), reinterpret_cast<const AController*>(this));
    }
    AthenaState->BroadcastPawnDied(DeadPawn, KillerState, DamageCauser, Damage);
    // The death took the bounty's ability, whose end would have forgotten the target: one who comes back may hunt again.
    if (UFortControllerComponent_TransientQuests* const TransientQuests = UFortControllerComponent_TransientQuests::Get(this))
    {
        TransientQuests->TrackedHunterBountyTarget = nullptr;
    }
    AFortAthenaMutator_Payback::NotifyDeadStateChanged(GameState, AthenaState, true);
    if (bRespawning)
    {
        // From 8.40 the respawn starts TimeOfPawnCreation over, so this life's time is added now.
        if (AFortPlayerStateAthena::HasTimeOfPawnCreation())
        {
            AthenaState->SecondsAlive = AthenaState->GetSecondsAlive();
        }
        // Still in the match: the elimination is the killer's, not the player's way out of it (Core's match results; a
        // bot that did it counts it too).
        GameMode->NoteRespawnDeath(AthenaState, KillerState);
        if (FCoreAthenaBotManager* BotManager = FCoreAthenaBotManager::Get(); BotManager && KillerState)
        {
            BotManager->OnRespawningPlayerKilled(KillerState);
        }
        // For #1247: a death with Venom's block on is what should leave the client with it (AFortAthenaMutator_Cobalt's
        // ClearClientPowerCancelTag). Powers that die with no such line before them have another cause.
        FGameplayTagContainer DeathTags;
        if (UAbilitySystemComponent* const AbilitySystem = static_cast<UAbilitySystemComponent*>(AthenaState->AbilitySystemComponent))
        {
            AbilitySystem->GetOwnedGameplayTags(DeathTags);
        }
        if (static_cast<const TArray<FGameplayTag>&>(DeathTags.GameplayTags).Contains(FGameplayTag{ FName(L"Granted.Athena.Power.Cancel") }))
        {
            UE_LOG(LogFortDeath, Log, TEXT("OnPawnDied: %s dies with Granted.Athena.Power.Cancel on, their client may keep it"), *GetName());
        }
        // The countdown the client shows (the death report's ServerTimeForRespawn, which AFortPlayerControllerZone's
        // PrepareDeathReport filled above), against the spectating's first five seconds.
        const float RespawnIn = Member_PlayerDeathReport.IsAvailable() && FFortPlayerDeathReport::HasServerTimeForRespawn()
            ? static_cast<FFortPlayerDeathReport&>(PlayerDeathReport).ServerTimeForRespawn - World->GetTimeSeconds() : -1.0f;
        UE_LOG(LogFortDeath, Log, TEXT("OnPawnDied: %s respawns, the playlist brings its players back (the death report's countdown: %.1f s; spectating from %.0f s)"), *GetName(),
            RespawnIn, GameMode->bAllowSpectateAfterDeath ? SpectateFirstDelay : -1.0f);
        return;
    }
    // The island game's own no (#886): AFortAthenaMutator_RespawnLocation's FortGameStateAthena_IsRespawningAllowed (10.40
    // slot 0xF2, 0x12FF6A0) refuses a player of a game past PreGame whom AFortMinigame::CanPlayerRespawn (0x1722820)
    // refuses: out of its spawns (IsPlayerOutOfLives: Minigame.Stat.Deaths at MaxLivesForPlayer) with no team to move
    // to (Spectator). Like the switch to spectating above, that is no elimination: the player spectates the game and
    // comes back with its other players after it (AFortMinigame::PostGameResetPlayers). The game's own
    // PawnPendingDestroy still takes them out of AlivePlayers when the pawn goes (IsRespawningAllowed refuses them); the
    // reset adds them back (#952).
    if (AFortMinigame* const Minigame = AFortMinigame::FindStaticFunction_CanPlayerRespawn() ? GetMinigame() : nullptr;
        Minigame && Minigame->CurrentState != EFortMinigameState::GetPreGame() && !Minigame->CanPlayerRespawn(AthenaState))
    {
        UE_LOG(LogFortDeath, Log, TEXT("OnPawnDied: %s is out of %s's spawns and spectates its game, still in the match"), *GetName(), *Minigame->GetName());
        return;
    }
    GameMode->NoteEliminatedBy(AthenaState, KillerState);
    // From 4.4 the finisher's pawn, weapon and the death cause go on to the win (ClientNotifyWon's parameters).
    APawn* FinisherPawn = Instigator && Instigator != this ? KillerPawn : nullptr;
    AFortPawn* FinisherFortPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(FinisherPawn));
    AFortWeapon* FinishingWeapon = FinisherFortPawn ? static_cast<AFortWeapon*>(FinisherFortPawn->CurrentWeapon) : nullptr;
    UFortWeaponItemDefinition* FinishingWeaponData = FinishingWeapon ? static_cast<UFortWeaponItemDefinition*>(FinishingWeapon->WeaponData) : nullptr;
    // A mode's mutator that keeps the player among the alive players though they don't respawn (12.50+: 12.61's
    // Operation: Payload, AFortAthenaMutator_Uranium, outside a round; Spy Games, AFortAthenaMutator_Infiltration, before
    // the end game): RemoveFromAlivePlayers asks it first and then leaves the player in, with no team out and no place
    // (21.40 0x148FD7980, 12.61 0xFFFF80099A97DB77). No elimination: Core's place, stats and end-of-match screen
    // followed for a player the mode brings back itself. The game's own call still runs, for its win check.
    if (!GameMode->ShouldRemoveFromAlivePlayers(DeathCause))
    {
        Natives::AFortGameModeAthena_RemoveFromAlivePlayers(GameMode, this, Instigator ? static_cast<APlayerState*>(Instigator->PlayerState) : nullptr, FinisherPawn,
            FinishingWeaponData, DeathCause, false);
        UE_LOG(LogFortDeath, Log, TEXT("OnPawnDied: %s doesn't respawn, but the match's mutators keep them among the alive players (ShouldRemoveFromAlivePlayers): still in the match"),
            *GetName());
        return;
    }
    // Logout's own kill of a leaver hurt just before: the counts are the match's again before the place reads them.
    GameMode->NoteKilledLeaving(this);
    AthenaState->SecondsAlive = AthenaState->GetSecondsAlive();
    if (Natives::AFortPlayerControllerAthena_CountTeammatesOut)
    {
        // What the player outlived (a native count of the player state, copied with it by 1.9 0x450360). 1.9 sets the
        // starting players less those left (this player among them). 1.9.1's handler is gone, but its wins leave out the
        // winner's teammates who are out, and its team win only sets the count of a player who has none (-1), one who
        // died before: so the same count less the teammates who are out.
        const int32_t StartingPlayers = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(GameState) + Natives::AFortGameStateAthena_StartingPlayers);
        *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(AthenaState) + Natives::AFortPlayerStateAthena_PlayersOutlived) = StartingPlayers - Natives::AFortPlayerControllerAthena_CountTeammatesOut(this) - GameState->PlayersLeft;
    }
    else if (Natives::AFortPlayerStateAthena_StartingTeamSize > 0 && AFortGameModeAthena::HasAlivePlayers())
    {
        // From 5.21 a win counts the starting players (15.21 0x213CD70: PlayersLeft and PlayerBotsLeft) less the team's size
        // then, and only for a player still at -1 (0x2105EC9). So a death counted here, in the body the builds lack: the same
        // count as above, with the teammates out worked out from the team's size.
        const auto MemberAt = [](const void* Object, ptrdiff_t Offset) { return *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(Object) + Offset); };
        const int32_t TeamSize = MemberAt(AthenaState, Natives::AFortPlayerStateAthena_StartingTeamSize);
        const int32_t TeammatesOut = FMath::Max(TeamSize - 1 - GameMode->CountTeammatesInMatch(reinterpret_cast<const AController*>(this)), 0);
        const int32_t Outlived = MemberAt(GameState, Natives::AFortGameStateAthena_StartingPlayers) - TeammatesOut - GameState->GetPlayersLeft().Total;
        *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(AthenaState) + Natives::AFortPlayerStateAthena_PlayersOutlived) = FMath::Max(Outlived, 0);
    }
    UE_LOG(LogFortDeath, Log, TEXT("FortGameModeAthena: Player [%s] killed after %d seconds.  Removing from alive players list."), *AthenaState->GetPlayerName(), static_cast<int32_t>(AthenaState->SecondsAlive));

    // The team's place is the teams left when its last player is out (before this one is taken off the count).
    const bool bSquadPlay = GameMode->IsSquadPlay(GameState);
    if (bSquadPlay && Natives::AFortPlayerControllerAthena_UpdateTeamMembersIndex >= 0)
    {
        CallVirtual<void>(this, Natives::AFortPlayerControllerAthena_UpdateTeamMembersIndex);
    }
    const bool bTeamOut = IsTeamOut(this);
    // 11.10's one team against the AI (the Storm King, Horde Rush): TeamsLeft is 1 as that team goes out, so a lost fight
    // was a win. Its place is the end's: 2 from the mutator's CheckWinConditionOnPlayerRemoval below (the game mode's end
    // without a winner, CL-9901083 0x13013F0), which only places a team that has none, or 1 with the boss dead (0x1301A30).
    const bool bDeferPlace = bTeamOut && GameMode->ShouldDeferPlayerTeamPlacementOnPawnDied(this);
    if (bDeferPlace)
    {
        UE_LOG(LogFortDeath, Log, TEXT("OnPawnDied: %s was the last of the team, whose place the match's mutator gives at its end"), *GetName());
    }
    else if (bTeamOut)
    {
        PlaceTeamOut(GameState, GameState->TeamsLeft);
    }
    FCoreAthenaBotManager* BotManager = FCoreAthenaBotManager::Get();
    if (BotManager)
    {
        BotManager->HoldNativeWinCheck(GameState, bSquadPlay);
    }
    {
        // Endgame's win, which RemoveFromAlivePlayers asks the mutator for, counts the bots on each side (CoreV2 #653).
        const FCoreAthenaBotManager::FScopedTeamAliveBots TeamAliveBots(BotManager && BotManager->IsMutatorControlledMatch() ? BotManager : nullptr);
        Natives::AFortGameModeAthena_RemoveFromAlivePlayers(GameMode, this, Instigator ? static_cast<APlayerState*>(Instigator->PlayerState) : nullptr, FinisherPawn,
            FinishingWeaponData, DeathCause, false);
    }
    if (BotManager)
    {
        BotManager->OnPlayerRemoved(AthenaStateOf(Instigator), FinisherPawn, FinishingWeaponData, DeathCause);
    }
    UE_LOG(LogFortDeath, Log, TEXT("OnPawnDied: %s is out (place %d, %d players and %d teams left)"), *GetName(), static_cast<int32_t>(AthenaState->Place), static_cast<int32_t>(GameState->PlayersLeft), static_cast<int32_t>(GameState->TeamsLeft));
    // The player is out of the match: the quest progress it held goes out (UFortPlayerControllerAthenaXPComponent::HoldsMatchQuestProgress).
    if (UFortPlayerControllerAthenaXPComponent* MatchXPComponent = UFortPlayerControllerAthenaXPComponent::HoldsMatchQuestProgress()
        ? static_cast<UFortPlayerControllerAthenaXPComponent*>(XPComponent) : nullptr)
    {
        UFortRegisteredPlayerInfo* PlayerInfo = static_cast<UFortRegisteredPlayerInfo*>(MyPlayerInfo);
        MatchXPComponent->SendEndOfMatchQuests(PlayerInfo ? PlayerInfo->GetAthenaQuestManager() : nullptr);
    }
    // The team is out: the game mode queues it for removal from the server (AFortGameModeAthena::QueueTeamForServerRemoval,
    // 6.10 on). Epic most likely binds it to the event itself: 21.40's OnTeamWipedOutEvent, which the intact
    // RemoveFromAlivePlayers broadcasts with the team as its alive count runs out (8.51 0xFAE8C0, the game mode's +0x1198;
    // 13.00 0x1D54720, +0x1480), and 8.51 has no listener left. The delegate isn't reflected, so Core makes the call where
    // the game broadcasts it: here for a death, in K2_OnLogout for a player who leaves alive.
    if (bTeamOut && AFortGameModeAthena::HasForceKickAfterDeath())
    {
        GameMode->QueueTeamForServerRemoval(static_cast<uint8_t>(AthenaState->TeamIndex));
    }
    GameMode->SendOutliveStatEvents(DeadPawn);
    GameMode->SendPlacementUpdateStatEvents();
    if (bTeamOut)
    {
        GameMode->SendTeamEndOfMatchMedals(AthenaState);
    }
    // The player's own end-of-match stats, their team still in or not: the screen shows them under "Team Still Alive"
    // until the team's place and the rewards come with the match's results (#403). The tick after, as the game mode's
    // results are looked at, once the death's handling is over.
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(static_cast<AFortPlayerController*>(this), &AFortPlayerController::SendMatchStatsForPlayer));

    Reflection::FParams Params(StaticFunction_ClientFinishedInteractionInZone());
    Params.Call(this);
#endif
}
