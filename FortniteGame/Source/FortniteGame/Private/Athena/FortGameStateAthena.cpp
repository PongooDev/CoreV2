#include "pch.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/Mutators/FortAthenaMutator.h"
#include "Athena/Mutators/FortAthenaMutator_AI.h"
#include "Athena/Mutators/FortAthenaMutator_SpecialEvent.h"
#include "Athena/Mutators/FortMutatorListComponent.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/Actor.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Natives.h"
#include "Pawns/FortMovementComp_Character.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/AssetPtr.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

namespace
{
#if WITH_SERVER_CODE
    // The world's Battle Royale game mode, whose playlist manager has the playlists (5.21 0xBD5BBD: the game state's
    // world's AuthorityGameMode, if it is an AFortGameModeAthena).
    AFortGameModeAthena* AthenaGameModeOf(AFortGameStateAthena* GameState)
    {
        UWorld* World = GameState->GetWorld();
        return World ? Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
    }

    bool IsPlaylistLoadedOrLoading(AFortGameStateAthena* GameState)
    {
        return AFortGameStateAthena::HasPlaylistDataLoadState() && (GameState->bPlaylistDataIsLoaded || GameState->bPlaylistDataIsActivelyLoading);
    }

    // What both of SetCurrentPlaylistId's copies in 5.21's OnGivenMatchAssignment do with the playlist they found (from
    // 0xBD5DEA): it becomes CurrentPlaylistData (6.01: CurrentPlaylistInfo's) with its aircraft behaviour, the game mode
    // takes its AI settings, then the game state's values from it (0xBD2710) and LoadCurrentPlaylistData (0xBD3AD0),
    // then its additional levels (0xBE7080).
    void TakePlaylist(AFortGameStateAthena* GameState, AFortGameModeAthena* GameMode, UFortPlaylistAthena* Playlist)
    {
        GameState->SetCurrentPlaylist(Playlist);
        if (AFortGameStateAthena::HasAirCraftBehavior())
        {
            GameState->AirCraftBehavior = Playlist->AirCraftBehavior;
        }
        // AFortGameModeAthena::SetAISettings (5.21 0xBD80F0), stripped with it from 5.30: Battle Royale's own playlists
        // have none; 6.20's Fortnitemares (the Deimos playlists) bring the Cube Monsters' AI director with theirs.
        UObject* PlaylistAISettings = UFortPlaylistAthena::HasAISettings() ? static_cast<UObject*>(Playlist->AISettings) : nullptr;
        if (PlaylistAISettings && GameMode && AFortGameModeAthena::HasAISettings())
        {
            Log::Info(L"PLAYLIST: {} has AI settings ({}), the game mode takes them", Playlist->PlaylistNameText(),
                PlaylistAISettings->GetName().ToStdString());
            GameMode->SetAISettings(PlaylistAISettings);
        }
        // 0xBD2710 and LoadCurrentPlaylistData are what OnRep_CurrentPlaylistData does (5.21 0xBD7770, 5.30 0xBEC6C0),
        // whose "(Client Only)" log shows on the server. 6.01's is OnRep_CurrentPlaylistInfo (0xC1DFF0), the same steps.
        UFunction* OnRep = AFortGameStateAthena::FindStaticFunction_OnRep_CurrentPlaylistData();
        if (!OnRep)
        {
            OnRep = AFortGameStateAthena::FindStaticFunction_OnRep_CurrentPlaylistInfo();
        }
        if (OnRep)
        {
            Reflection::FParams Params(OnRep);
            Params.Call(GameState);
        }
        else
        {
            Log::Error(L"PLAYLIST: AFortGameStateAthena has neither OnRep_CurrentPlaylistData nor OnRep_CurrentPlaylistInfo on this build, so {} doesn't load",
                Playlist->PlaylistNameText());
        }
        GameState->StreamAdditionalPlaylistLevels();
    }
#endif
}

UFortPlaylistAthena* AFortGameStateAthena::GetCurrentPlaylist() const
{
    if (Member_CurrentPlaylistData.IsAvailable())
    {
        return CurrentPlaylistData;
    }
    if (HasCurrentPlaylistInfo())
    {
        return static_cast<FPlaylistPropertyArray&>(CurrentPlaylistInfo).GetCurrentPlaylist();
    }
    return nullptr;
}

bool AFortGameStateAthena::SetCurrentPlaylist(UFortPlaylistAthena* Playlist)
{
#if WITH_SERVER_CODE
    if (Member_CurrentPlaylistData.IsAvailable())
    {
        CurrentPlaylistData = Playlist;
        return true;
    }
    if (!HasCurrentPlaylistInfo())
    {
        return false;
    }
    FPlaylistPropertyArray& Info = CurrentPlaylistInfo;
    Info.BasePlaylist = Playlist;
    Info.OverridePlaylist = nullptr;
    // The match's overrides: what its party chose for the playlist's user options, which the game mode's
    // OnGivenMatchAssignment left in MatchOptions before it gave the game state the playlist. They have to be in the
    // array before the playlist's modifiers register (UpdatePlaylistDependentData, once its assets have loaded), as each
    // mutator takes the ones of its scope when it spawns.
    Info.SetPropertyOverrides(Playlist, GetMatchOptions());
    const ptrdiff_t KeyOffset = FPlaylistPropertyArray::PlaylistReplicationKeyOffset();
    if (KeyOffset >= 0)
    {
        ++*reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(&Info) + KeyOffset);
    }
    else
    {
        static bool bLogged = false;
        if (!bLogged)
        {
            bLogged = true;
            Log::Warning(L"PLAYLIST: FPlaylistPropertyArray's PlaylistReplicationKey isn't where 6.01 has it, so a playlist set after a player joined reaches only the players who join later");
        }
    }
    return true;
#else
    return false;
#endif
}

void AFortGameStateAthena::SetCurrentPlaylistId(int32_t PlaylistId)
{
#if WITH_SERVER_CODE
    if (!HasCurrentPlaylist())
    {
        return;
    }
    // The game's own where it is a function of its own.
    const ptrdiff_t StormReachedFinalPositionOffset = HasStormReachedFinalPosition() ? Member_bStormReachedFinalPosition.GetOffsetChecked() : 0;
    if (Finder::ResolveSetCurrentPlaylistIdLive(StormReachedFinalPositionOffset))
    {
        Natives::AFortGameStateAthena_SetCurrentPlaylistId(this, PlaylistId);
        return;
    }
    // 5.21's copy of the id's (0xBD5CBA): the storm hasn't reached its final position; then, on the server, unless the
    // game state has the playlist with that id already, loaded or loading, the game mode's playlist manager's with that
    // id becomes its playlist. 5.30's game state has no CurrentPlaylistId of its own: its playlist's is the one compared.
    if (HasStormReachedFinalPosition())
    {
        bStormReachedFinalPosition = false;
    }
    UFortPlaylistAthena* Current = GetCurrentPlaylist();
    const int32_t CurrentId = HasCurrentPlaylistId() ? static_cast<int32_t>(CurrentPlaylistId) : Current ? static_cast<int32_t>(Current->PlaylistId) : -1;
    if (Role != ROLE_Authority || (CurrentId == PlaylistId && IsPlaylistLoadedOrLoading(this)))
    {
        return;
    }
    if (HasCurrentPlaylistId())
    {
        CurrentPlaylistId = PlaylistId;
    }
    AFortGameModeAthena* GameMode = AthenaGameModeOf(this);
    UFortPlaylistManager* Playlists = GameMode ? GameMode->GetPlaylistManager() : nullptr;
    UFortPlaylistAthena* Playlist = Playlists ? Playlists->GetPlaylist(PlaylistId) : nullptr;
    if (!Playlist)
    {
        Log::Warning(L"PLAYLIST: playlist {} isn't one of the game mode's playlist manager's, so the game state's stays {}", PlaylistId,
            Current ? Current->PlaylistNameText() : std::wstring(L"none"));
        return;
    }
    Log::Info(L"PLAYLIST: Playlist Object found in AFortGameStateAthena::SetCurrentPlaylistId() PlaylistName is {} (Server Only)", Playlist->PlaylistNameText());
    TakePlaylist(this, GameMode, Playlist);
#endif
}

void AFortGameStateAthena::SetCurrentPlaylistId(FName PlaylistName)
{
#if WITH_SERVER_CODE
    if (!HasCurrentPlaylist() || PlaylistName.IsNone())
    {
        return;
    }
    // 5.21's copy of the name's (0xBD5B68): unless the game state has the playlist of that name already, loaded or
    // loading, the game mode's playlist manager's of that name becomes its playlist, and its id the game state's and the
    // game mode's CurrentPlaylistId.
    UFortPlaylistAthena* Current = GetCurrentPlaylist();
    if (Current && Current->IsPlaylistNamed(PlaylistName) && IsPlaylistLoadedOrLoading(this))
    {
        return;
    }
    AFortGameModeAthena* GameMode = AthenaGameModeOf(this);
    UFortPlaylistManager* Playlists = GameMode ? GameMode->GetPlaylistManager() : nullptr;
    UFortPlaylistAthena* Playlist = Playlists ? Playlists->GetPlaylist(PlaylistName) : nullptr;
    if (!Playlist)
    {
        Log::Warning(L"PLAYLIST: {} isn't one of the game mode's playlist manager's, so the game state's stays {}", PlaylistName.ToStdString(),
            Current ? Current->PlaylistNameText() : std::wstring(L"none"));
        return;
    }
    Log::Info(L"PLAYLIST: Playlist Object found in AFortGameStateAthena::SetCurrentPlaylistId() PlaylistName is {} (Server Only)", PlaylistName.ToStdString());
    if (HasCurrentPlaylistId())
    {
        CurrentPlaylistId = Playlist->PlaylistId;
    }
    GameMode->CurrentPlaylistId = Playlist->PlaylistId;
    TakePlaylist(this, GameMode, Playlist);
#endif
}

TArray<UObject*>* AFortGameStateAthena::GetGameplayMutatorList() const
{
    if (GameplayMutatorsOffset() >= 0)
    {
        return &GetMember_GameplayMutators();
    }
    UFortMutatorListComponent* List = Member_MutatorListComponent.IsAvailable() && UFortMutatorListComponent::HasMutators() ? MutatorListComponent : nullptr;
    return List ? &List->GetMember_Mutators() : nullptr;
}

void AFortGameStateAthena::ModifyNamedWeights(TMap<FName, float>& NamedWeights) const
{
#if WITH_SERVER_CODE
    if (!AFortAthenaMutator_SpecialEvent::HasContainerLootRollWeight())
    {
        return;
    }
    // Athena_GameMode's SpecialEventModifier puts its mutator in the game mode's list; the game state's too where it
    // has it.
    UClass* SpecialEventClass = AFortAthenaMutator_SpecialEvent::StaticClass();
    const AFortGameModeAthena* GameMode = AthenaGameModeOf(const_cast<AFortGameStateAthena*>(this));
    for (const TArray<UObject*>* List : { GetGameplayMutatorList(), GameMode ? GameMode->GetGameplayMutatorList() : nullptr })
    {
        for (int32_t Index = 0; List && Index < List->Num(); ++Index)
        {
            const UObject* Mutator = (*List)[Index];
            if (Mutator && Mutator->IsA(SpecialEventClass))
            {
                static_cast<const AFortAthenaMutator_SpecialEvent*>(Mutator)->FortGameStateAthena_ModifyNamedWeights(NamedWeights);
            }
        }
    }
#endif
}

void AFortGameStateAthena::ModifyNamedWeights(const UObject* WorldContextObject, TMap<FName, float>& NamedWeights)
{
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    const AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (GameState)
    {
        GameState->ModifyNamedWeights(NamedWeights);
    }
}

bool AFortGameStateAthena::ApplyMutatorHealthAndShield(AController* Controller)
{
#if WITH_SERVER_CODE
    return Controller && Finder::ResolveRestartHealthAndShieldLive() && Natives::AFortGameStateAthena_ApplyMutatorHealthAndShield(this, Controller);
#else
    return false;
#endif
}

bool AFortGameStateAthena::GetMutatorGravityData(FGravityMovementData& OutData) const
{
    // As 0xD4D100: each active mutator of the list in turn, the first answer kept. Only the gravity mutator answers in
    // the builds checked (AFortAthenaMutator's own slot is the shared empty stub, 0x2B1CB0).
    const TArray<UObject*>* MutatorList = AFortAthenaMutator_GravityMultiplier::IsAvailable() ? GetGameplayMutatorList() : nullptr;
    if (!MutatorList)
    {
        return false;
    }
    UClass* const GravityClass = AFortAthenaMutator_GravityMultiplier::StaticClass();
    const TArray<UObject*>& Mutators = *MutatorList;
    for (int32_t Index = 0; Index < Mutators.Num(); ++Index)
    {
        UObject* const Object = Mutators[Index];
        if (!Object || !Object->IsA(GravityClass))
        {
            continue;
        }
        const AFortAthenaMutator_GravityMultiplier* Mutator = reinterpret_cast<const AFortAthenaMutator_GravityMultiplier*>(Object);
        if (AFortAthenaMutator::HasMutatorActive() && !Mutator->bMutatorActive)
        {
            continue;
        }
        if (Mutator->GetGravityData(OutData))
        {
            return true;
        }
    }
    return false;
}

void AFortGameStateAthena::ReportPropertyOverrides() const
{
#if WITH_SERVER_CODE
    const TArray<UObject*>* MutatorList = GetGameplayMutatorList();
    if (!HasCurrentPlaylistInfo() || !MutatorList || !FPropertyOverride::IsAvailable())
    {
        return;
    }
    const FPlaylistPropertyArray& Info = CurrentPlaylistInfo;
    const TStructArray<FPropertyOverride>& Overrides = Info.PropertyOverrides;
    const TArray<UObject*>& Mutators = *MutatorList;
    for (int32_t Index = 0; Index < Overrides.Num(); ++Index)
    {
        const FPropertyOverride& Override = Overrides[Index];
        const FString& Scope = Override.PropertyScope;
        const FString& PropertyName = Override.PropertyName;
        const FString& PropertyData = Override.PropertyData;
        // An object's scope as FPlaylistPropertyArray has it (6.01 0xEF1FF0): the short name of its class's package.
        UObject* Taker = nullptr;
        for (int32_t MutatorIndex = 0; MutatorIndex < Mutators.Num() && !Taker; ++MutatorIndex)
        {
            UObject* Mutator = Mutators[MutatorIndex];
            UObject* Package = Mutator ? Mutator->GetClass()->GetOutermost() : nullptr;
            const std::wstring PackageName = Package ? Package->GetName().ToStdString() : std::wstring();
            const size_t Slash = PackageName.rfind(L'/');
            if (Package && _wcsicmp(PackageName.c_str() + (Slash == std::wstring::npos ? 0 : Slash + 1), *Scope) == 0)
            {
                Taker = Mutator;
            }
        }
        if (!Taker)
        {
            Log::Warning(L"PLAYLIST: property override {}:{} has no mutator of its scope among the game state's {}, so nothing took it", Scope.ToStdString(), PropertyName.ToStdString(),
                Mutators.Num());
            continue;
        }
        const UProperty* Property = Taker->GetClass()->FindPropertyByName(FName(*PropertyName, FNAME_Find));
        const uint8_t* Value = Property ? reinterpret_cast<const uint8_t*>(Taker) + Property->GetOffset_ForInternal() : nullptr;
        std::wstring ValueText = L"not a property of its class";
        if (Value && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UFloatProperty))
        {
            ValueText = std::format(L"{:.2f}", *reinterpret_cast<const float*>(Value));
        }
        else if (Value && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UIntProperty))
        {
            ValueText = std::to_wstring(*reinterpret_cast<const int32_t*>(Value));
        }
        else if (Value && Property->ElementSize == 1)
        {
            ValueText = std::to_wstring(static_cast<int32_t>(*Value));
        }
        else if (Value)
        {
            ValueText = L"of a type Core's log doesn't read";
        }
        Log::Info(L"PLAYLIST: {}'s {} is {} (the match's property override: {})", Taker->GetName().ToStdString(), PropertyName.ToStdString(), ValueText, PropertyData.ToStdString());
    }
#endif
}

int32_t AFortGameStateAthena::GetAircraftIndex(const AFortPlayerStateAthena* PlayerState) const
{
    UFortPlaylistAthena* const Playlist = PlayerState && HasAirCraftBehavior() ? GetCurrentPlaylist() : nullptr;
    if (!Playlist || AirCraftBehavior != 1 || !UFortPlaylist::HasDefaultFirstTeam())
    {
        return 0;
    }
    return static_cast<int32_t>(static_cast<uint8_t>(PlayerState->TeamIndex)) - static_cast<int32_t>(Playlist->DefaultFirstTeam);
}

AFortAthenaAircraft* AFortGameStateAthena::GetAircraft(int32_t AircraftIndex) const
{
    if (!HasAircrafts())
    {
        return nullptr;
    }
    const TArray<AFortAthenaAircraft*>& AllAircrafts = GetMember_Aircrafts();
    return AllAircrafts.IsValidIndex(AircraftIndex) ? AllAircrafts[AircraftIndex] : nullptr;
}

void AFortGameStateAthena::PlaceBotsInAircraft()
{
#if WITH_SERVER_CODE
    // 11.00's PlacePlayersInAircraft (CL-9562734 0x1337010; OnRep_GamePhase 0x132BAD0 calls it as the phase becomes
    // Aircraft) walks the world's controllers but boards only AFortPlayerControllerAthena, and no other server code calls
    // UFortControllerComponent_Aircraft::EnterAircraft for an AFortAthenaAIBotController (12.41's the same). The bot's
    // exit (0x10945E0, which UFortAthenaBTService_JumpOffBus calls once UFortAthenaAIBotEvaluator_JumpOffBus, 0x1247F80,
    // sees the bus past the bot's destination) needs the component's bInAircraft, so without this the bots stay on the
    // warmup island. Epic's own boarding of bots wasn't found in these builds; later builds board every game member here
    // (26.20 needs bots in GameMemberInfoArray to jump). Core does what PlacePlayersInAircraft does for a player, for
    // each bot with a pawn: EnterAircraft with its team's aircraft. Its warmup pawn stays, as the exit teleports it
    // (PlayerBotPawn) to the bus; the players' pawn handling (StartAircraftPhase) is player-only.
    static UClass* const BotControllerClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotController");
    UClass* const AircraftClass = UFortControllerComponent_Aircraft::StaticClass();
    if (Role != ROLE_Authority || !BotControllerClass || !AircraftClass || !Natives::UFortControllerComponent_Aircraft_EnterAircraft || !HasAircrafts()
        || !FCoreAthenaBotManager::HasNativePlayerBots())
    {
        return;
    }
    // The bots' trees must run on the bus: the jump is UFortAthenaBTService_JumpOffBus's. Their brains start where
    // Phoebe's warmup goes on (UFortServerBotManagerAthena::CheckForBotBrainActivation), at the latest here.
    AFortGameModeAthena* const GameMode = Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(GetWorld() ? GetWorld()->GetAuthGameMode() : nullptr));
    UObject* const Manager = GameMode ? GameMode->GetServerBotManager() : nullptr;
    if (Manager && UFortServerBotManagerAthena::StaticClass() && Manager->IsA(UFortServerBotManagerAthena::StaticClass()))
    {
        reinterpret_cast<UFortServerBotManagerAthena*>(Manager)->CheckForBotBrainActivation();
    }
    // UAIBlueprintHelperLibrary::GetBlackboard(Target): the controller's UBlackboardComponent.
    static UClass* const AIHelperClass = FindObject<UClass>(nullptr, L"/Script/AIModule.AIBlueprintHelperLibrary");
    UObject* const AIHelper = AIHelperClass ? AIHelperClass->GetDefaultObject(false) : nullptr;
    UFunction* const GetBlackboard = AIHelper ? AIHelper->FindFunction(FName(L"GetBlackboard")) : nullptr;
    static const FName IsInBusKey(L"AIEvaluator_Global_IsInBus");
    int32_t Boarded = 0;
    int32_t Bots = 0;
    int32_t InBus = 0;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(this, BotControllerClass))
    {
        AController* const Controller = Cast<AController>(reinterpret_cast<UObject*>(Actor));
        const AFortPlayerStateAthena* const State = Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
        if (!State || !Controller->Pawn)
        {
            continue;
        }
        ++Bots;
        const TArray<UActorComponent*> Components = Controller->GetComponentsByClass(AircraftClass);
        UFortControllerComponent_Aircraft* const Component = Components.Num() > 0 ? reinterpret_cast<UFortControllerComponent_Aircraft*>(Components[0]) : nullptr;
        AFortAthenaAircraft* const Aircraft = GetAircraft(GetAircraftIndex(State));
        if (!Component || !Aircraft || Component->IsInAircraft())
        {
            continue;
        }
        Component->EnterAircraft(Aircraft);
        if (!Component->IsInAircraft())
        {
            continue;
        }
        ++Boarded;
        // The bot's blackboard AIEvaluator_Global_IsInBus: the exit (CL-9562734 0x10945E0) and the forced exit
        // (0x10A6400) clear it and GetSquadLeader (0x109AA90) reads it, but nothing in 11.00 sets it (the boarding of
        // bots is gone with it). Set as the bot boards, as the exit clears it as it leaves.
        Reflection::FParams BlackboardParams(GetBlackboard, true);
        UObject* const Blackboard = GetBlackboard && BlackboardParams.Set(L"Target", static_cast<AActor*>(Actor)) && BlackboardParams.Call(AIHelper) ? BlackboardParams.Take<UObject*>(L"ReturnValue") : nullptr;
        UFunction* const SetValueAsBool = Blackboard ? Blackboard->FindFunction(FName(L"SetValueAsBool")) : nullptr;
        Reflection::FParams Params(SetValueAsBool, true);
        InBus += SetValueAsBool && Params.Set(L"KeyName", IsInBusKey) && Params.Set(L"BoolValue", true) && Params.Call(Blackboard) ? 1 : 0;
    }
    Log::Info(L"Battle Royale bots: {} of {} player bots boarded the aircraft, {} with AIEvaluator_Global_IsInBus set", Boarded, Bots, InBus);
#endif
}

void AFortGameStateAthena::JumpBotsOffAircraft()
{
#if WITH_SERVER_CODE
    // As the drop ends, 11.00's AFortGameModeAthena::OnAircraftExitedDropZone (CL-9562734 0x12EB080) forces out each
    // AFortPlayerControllerAthena still aboard, but no bot. A bot leaves when its blackboard's
    // AIEvaluator_JumpOffBus_ExecutionStatus becomes 4 (what UFortAthenaAIBotEvaluator_JumpOffBus sets): the observer
    // UFortAthenaBTService_JumpOffBus adds as it becomes relevant (0x1243E70 -> 0x12448C0) then runs the bot's exit
    // (0x10945E0) and writes 2 (left) or 1 (failed). Core writes the 4 for each bot still aboard, so the bot's own service
    // takes it off the bus.
    static UClass* const BotControllerClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotController");
    // UAIBlueprintHelperLibrary::GetBlackboard(Target): the controller's UBlackboardComponent.
    static UClass* const AIHelperClass = FindObject<UClass>(nullptr, L"/Script/AIModule.AIBlueprintHelperLibrary");
    UObject* const AIHelper = AIHelperClass ? AIHelperClass->GetDefaultObject(false) : nullptr;
    UFunction* const GetBlackboard = AIHelper ? AIHelper->FindFunction(FName(L"GetBlackboard")) : nullptr;
    UClass* const AircraftClass = UFortControllerComponent_Aircraft::StaticClass();
    if (Role != ROLE_Authority || !BotControllerClass || !AircraftClass || !GetBlackboard || !FCoreAthenaBotManager::HasNativePlayerBots())
    {
        return;
    }
    static const FName ExecutionStatusKey(L"AIEvaluator_JumpOffBus_ExecutionStatus");
    constexpr uint8_t JumpNow = 4;
    int32_t Told = 0;
    int32_t Aboard = 0;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(this, BotControllerClass))
    {
        AController* const Controller = Cast<AController>(reinterpret_cast<UObject*>(Actor));
        const TArray<UActorComponent*> Components = Controller ? Controller->GetComponentsByClass(AircraftClass) : TArray<UActorComponent*>();
        const UFortControllerComponent_Aircraft* const Component = Components.Num() > 0 ? reinterpret_cast<UFortControllerComponent_Aircraft*>(Components[0]) : nullptr;
        if (!Component || !Component->IsInAircraft())
        {
            continue;
        }
        ++Aboard;
        Reflection::FParams BlackboardParams(GetBlackboard, true);
        UObject* const Blackboard = BlackboardParams.Set(L"Target", Actor) && BlackboardParams.Call(AIHelper) ? BlackboardParams.Take<UObject*>(L"ReturnValue") : nullptr;
        UFunction* const SetValueAsEnum = Blackboard ? Blackboard->FindFunction(FName(L"SetValueAsEnum")) : nullptr;
        if (!SetValueAsEnum)
        {
            continue;
        }
        Reflection::FParams Params(SetValueAsEnum, true);
        if (Params.Set(L"KeyName", ExecutionStatusKey) && Params.Set(L"EnumValue", JumpNow) && Params.Call(Blackboard))
        {
            ++Told;
        }
    }
    Log::Info(L"Battle Royale bots: the drop has ended with {} player bots aboard, {} told to jump", Aboard, Told);
#endif
}

void AFortGameStateAthena::AddPlayerStateToGameMemberInfo(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !PlayerState || !HasGameMemberInfoArray() || !AFortPlayerStateAthena::HasSquadId())
    {
        return;
    }
    const FUniqueNetIdRepl& UniqueId = PlayerState->UniqueId;
    const uint8_t SquadId = PlayerState->SquadId;
    const uint8_t TeamIndex = static_cast<uint8_t>(PlayerState->TeamIndex);
    // A player not placed yet: squad 0 is none, and the clients' maps would file them under it.
    if (!UniqueId.IsValid() || SquadId == 0)
    {
        return;
    }

    FGameMemberInfoArray& MemberInfo = GameMemberInfoArray;
    TStructArray<FGameMemberInfo>& Members = MemberInfo.Members;
    const std::wstring Id = UniqueId.ToString().ToStdString();
    bool bRemoved = false;
    for (int32_t Index = Members.Num() - 1; Index >= 0; --Index)
    {
        FGameMemberInfo& Member = Members[Index];
        const FUniqueNetIdRepl& MemberUniqueId = Member.MemberUniqueId;
        if (MemberUniqueId.ToString().ToStdString() != Id)
        {
            continue;
        }
        if (Member.SquadId == SquadId && Member.TeamIndex == TeamIndex)
        {
            return;
        }
        Members.RemoveAt(Index);
        bRemoved = true;
    }
    if (bRemoved)
    {
        MemberInfo.MarkArrayDirty();
    }

    FGameMemberInfo& Member = Members.AddDefaulted();
    Member.SquadId = SquadId;
    Member.TeamIndex = TeamIndex;
    FUniqueNetIdRepl::StaticStruct()->CopyScriptStruct(&Member.MemberUniqueId, &UniqueId);
    MemberInfo.MarkItemDirty(Member);
    // The server's own team and squad maps (+0x12C8 and +0x12E0 on 8.30), which the clients fill from this item and
    // the server's code reads: GetSquadMembers (0xF6F730) is how 8.30's IsResurrectionEnabled (0xF4ECF0) sees a squad
    // of more than one, so with them empty no Reboot Card dropped (CoreV2 #586); the card's pickup and the van's
    // interaction read the squad from them too. Core's: the item's own add (the clients' PostReplicatedAdd), as the
    // stripped server writer must have filled the maps. An item removed above stays in them (no team switch in Battle
    // Royale from 7.40).
    if (Finder::ResolveGameMemberAddedLive(FGameMemberInfoArray::OwningGameStateOffset()) && static_cast<AFortGameStateAthena*>(MemberInfo.OwningGameState) == this)
    {
        Natives::FGameMemberInfo_PostReplicatedAdd(&Member, &MemberInfo);
    }
    ForceNetUpdate();
    Log::Info(L"Battle Royale: {} is a game member in squad {} of team {} ({} members)", PlayerState->GetPlayerName().ToStdString(), SquadId, TeamIndex, Members.Num());
#endif
}

bool AFortGameStateAthena::HasStreamedAdditionalPlaylistLevels() const
{
    UFortPlaylistAthena* Playlist = HasCurrentPlaylist() && UFortPlaylist::HasAdditionalLevels() && HasAdditionalPlaylistLevelsStreamed() ? GetCurrentPlaylist() : nullptr;
    if (!Playlist)
    {
        return true;
    }
    // Counted, not matched by name: the name each streamed level is listed under is the game's to choose.
    const TArray<FName>& Streamed = AdditionalPlaylistLevelsStreamed;
    return Streamed.Num() >= Playlist->GetAdditionalLevelPackageNames().Num();
}

void AFortGameStateAthena::StreamAdditionalPlaylistLevels()
{
#if WITH_SERVER_CODE
    UFortPlaylistAthena* Playlist = HasCurrentPlaylist() && UFortPlaylist::HasAdditionalLevels() && Role == ROLE_Authority ? GetCurrentPlaylist() : nullptr;
    if (!Playlist)
    {
        return;
    }
    // 8.51+: with the playlist's ConditionalAssetGroup lists its flags bring (8.51's Creative hub's Battle Royale rifts,
    // BR_Portals_Enabled: PongooDev/CoreV2#654); the clients stream what AdditionalPlaylistLevelsStreamed lists
    // (OnRep_AdditionalPlaylistLevelsStreamed, 8.51 0x12DB650).
    const TArray<FString> PackageNames = Playlist->GetAdditionalLevelPackageNames();
    if (PackageNames.Num() > 0 && !Natives::AFortGameState_StartStreamingAdditionalPlaylistLevel)
    {
        Log::Error(L"PLAYLIST: AFortGameState::StartStreamingAdditionalPlaylistLevel wasn't found, so {}'s {} additional levels don't stream in",
            Playlist->PlaylistNameText(), PackageNames.Num());
        return;
    }
    const TArray<UFortSharedAssetList*> ConditionalLists = Playlist->GetConditionalAssetLists();
    for (UFortSharedAssetList* List : ConditionalLists)
    {
        Log::Info(L"PLAYLIST: {}'s conditional assets {} are brought by the runtime options' flags", Playlist->PlaylistNameText(), List->GetName().ToStdString());
    }
    for (const FString& PackageName : PackageNames)
    {
        Natives::AFortGameState_StartStreamingAdditionalPlaylistLevel(reinterpret_cast<AFortGameState*>(this), FName(*PackageName));
    }
    // 11.00+ Creative: CP_Island_GroupMaster's AthenaNavSystemConfigOverride makes a new navigation system as the level
    // comes in (UAthenaNavSystem::SpawnMissingInvokerNavigationData). The playlist's streaming levels tell when they are shown,
    // as they tell Epic's AFortGameState::OnFinishedShowingAdditionalPlaylistLevel (bound by StartStreamingAdditionalPlaylistLevel,
    // CL-9603448 0x16FD2A0; the handler 0x16F1DF0 only broadcasts once all are shown).
    UClass* const AthenaNavSystemClass = UFortPlaylistAthena::HasEnableCreativeMode() && Playlist->bEnableCreativeMode ? FindObject<UClass>(nullptr, L"/Script/FortniteGame.AthenaNavSystem") : nullptr;
    if (!AthenaNavSystemClass || !AthenaNavSystemClass->FindPropertyByName(FName(L"bSupportRuntimeNavmeshDisabling", FNAME_Find)) || !Finder::ResolveClassFunctionMap())
    {
        return;
    }
    if (!AdditionalPlaylistLevelShownHandler)
    {
        AdditionalPlaylistLevelShownHandler = StaticClass()->AddNativeFunction(L"OnAdditionalPlaylistLevelShown", &execOnAdditionalPlaylistLevelShown);
    }
    UWorld* World = GetWorld();
    if (!World || !AdditionalPlaylistLevelShownHandler)
    {
        return;
    }
    int32_t Bound = 0;
    for (ULevelStreaming* Streaming : static_cast<TArray<ULevelStreaming*>&>(World->StreamingLevels))
    {
        const FString Package = Streaming ? Streaming->GetWorldAssetPackageFName().ToString() : FString();
        for (const FString& PackageName : PackageNames)
        {
            if (!Package.IsEmpty() && std::wstring_view(*Package).starts_with(std::wstring_view(*PackageName)))
            {
                Streaming->OnLevelShown.AddUniqueDynamic(this, AdditionalPlaylistLevelShownHandler->GetFName());
                ++Bound;
                break;
            }
        }
    }
    Log::Info(L"Creative navigation: {} of {}'s {} levels tell the navigation system when they are shown", Bound, Playlist->PlaylistNameText(), PackageNames.Num());
#endif
}

void AFortGameStateAthena::OnAdditionalPlaylistLevelShown()
{
#if WITH_SERVER_CODE
    UAthenaNavSystem::SpawnMissingInvokerNavigationData(GetWorld());
#endif
}

DEFINE_FUNCTION(AFortGameStateAthena::execOnAdditionalPlaylistLevelShown)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortGameStateAthena*>(Context)->OnAdditionalPlaylistLevelShown();
    P_NATIVE_END;
}

void AFortGameStateAthena::OnPostEarnedKill(AFortPlayerStateAthena* KillerPlayerState)
{
#if WITH_SERVER_CODE
    const TArray<UObject*>* MutatorList = GetGameplayMutatorList();
    if (!KillerPlayerState || Role != ROLE_Authority || !MutatorList || !AFortAthenaMutator::HasOnPostEarnedKill())
    {
        return;
    }
    // 6.31 hands the mutators the killer's controller. A player bot's is a stock AAIController, which the TDM mutator's
    // override can't read a team from, so Team Rumble's mutator scores a bot's kill by Core's copy of it.
    AFortPlayerController* const KillerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(KillerPlayerState->GetOwner()));
    UClass* const TdmClass = AFortAthenaMutator_TDM::StaticClass();
    // Each active mutator of the list, as the game state's other loops over it ask them (OnPlaylistTimerTicked, 6.31
    // 0xCAF640: skip a null one or one whose IsMutatorActive is false). A copy, as a mutator's answer may change the list.
    const TArray<UObject*> Mutators = *MutatorList;
    UClass* const MutatorClass = AFortAthenaMutator::StaticClass();
    bool bTeamScores = false;
    for (int32_t Index = 0; Index < Mutators.Num(); ++Index)
    {
        AFortAthenaMutator* Mutator = Mutators[Index] && Mutators[Index]->IsA(MutatorClass) ? reinterpret_cast<AFortAthenaMutator*>(Mutators[Index]) : nullptr;
        if (!Mutator || (AFortAthenaMutator::HasMutatorActive() && !Mutator->bMutatorActive))
        {
            continue;
        }
        bTeamScores = bTeamScores || (TdmClass && Mutators[Index]->IsA(TdmClass));
        if (KillerController)
        {
            Mutator->FortGameStateAthena_OnPostEarnedKill(KillerController);
        }
        else if (TdmClass && Mutators[Index]->IsA(TdmClass))
        {
            reinterpret_cast<AFortAthenaMutator_TDM*>(Mutator)->ScoreBotKill(this, KillerPlayerState);
        }
    }
    // Team Rumble's two scores, as its HUD shows them (team 2's, the other team's, of the eliminations that win). Nothing to
    // say in a match without its mutator.
    if (!bTeamScores)
    {
        return;
    }
    Log::Info(L"OnPostEarnedKill: {} (team {}) earned a kill; the mutators' team scores are {} and {} of {}", KillerPlayerState->GetPlayerName().ToStdString(),
        static_cast<int32_t>(static_cast<uint8_t>(KillerPlayerState->TeamIndex)), static_cast<int32_t>(MutatorGenericInt_0), static_cast<int32_t>(MutatorGenericInt_1),
        static_cast<int32_t>(MutatorGenericInt_2));
    // And the game mode's own ranking of that score, once its Tick has run (the best team's score and team).
    UWorld* World = HasCurrentHighScore() ? GetWorld() : nullptr;
    if (World)
    {
        const TWeakObjectPtr<AFortGameStateAthena> WeakThis(this);
        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis]
        {
            if (AFortGameStateAthena* GameState = WeakThis.Get())
            {
                Log::Info(L"OnPostEarnedKill: the game mode's Tick has team {} best, with {}", static_cast<int32_t>(GameState->CurrentHighScoreTeam), static_cast<int32_t>(GameState->CurrentHighScore));
            }
        }));
    }
#endif
}

void AFortGameStateAthena::HookCallSites()
{
#if WITH_SERVER_CODE
    // The Cube Monsters' movement (6.20 to 6.22): AFortGameStateAthena::AddManagedCharacterMovementComponent (6.22
    // 0xC6F230) asks the active AI mutator to take the component and adds it to AFortGameState's
    // ManagedCharMovementComponents when the mutator says no; the mutator's FortGameStateAthena_AddManagedCharacter-
    // MovementComponent always said no (the shared `xor al, al; ret`), so AFortAthenaMutator_AI's DeimosMoveComponents
    // stayed empty and its batched movement (FortGameStateAthena_TickActor) never moved one. Both calls go to Core's, or
    // neither: a component the mutator took must also come out of its list.
    UClass* Class = StaticClass();
    UObject* Default = Class ? Class->GetDefaultObject(false) : nullptr;
    if (!Default || !AFortAthenaMutator_AI::HasDeimosMoveComponents() || !UFortMovementComp_AIChar::HasDeimos())
    {
        return;
    }
    Finder::FManagedCharacterMovementSites Sites;
    if (!Finder::ResolveManagedCharacterMovementLive(*reinterpret_cast<void***>(Default), Sites))
    {
        return;
    }
    if (!Sites.AddMutatorCall || !Sites.RemoveMutatorCall)
    {
        Log::Info(L"Finder: AFortAthenaMutator_AI's character movement hand-over is {} on this build, left as it is", !Sites.AddMutatorCall && !Sites.RemoveMutatorCall ? L"the build's own" : L"only half stripped");
        return;
    }
    Natives::UFortMovementComp_Character_ManagedTickIndex = Sites.ManagedTickIndexOffset;
    Hooks::RedirectCall(L"AFortGameStateAthena::AddManagedCharacterMovementComponent -> AFortAthenaMutator_AI::FortGameStateAthena_AddManagedCharacterMovementComponent", Sites.AddMutatorCall,
        reinterpret_cast<void*>(&AFortAthenaMutator_AI::AddManagedCharacterMovementComponentHK));
    Hooks::RedirectCall(L"AFortGameStateAthena::RemoveManagedCharacterMovementComponent -> AFortAthenaMutator_AI::FortGameStateAthena_RemoveManagedCharacterMovementComponent", Sites.RemoveMutatorCall,
        reinterpret_cast<void*>(&AFortAthenaMutator_AI::RemoveManagedCharacterMovementComponentHK));
#endif
}

bool AFortGameStateAthena::HasOnPickupGivenToPlayer()
{
    return Natives::AFortGameStateAthena_OnPickupPreGivenToPlayerIndex > 0 && Natives::AFortGameStateAthena_OnPickupPostGivenToPlayerIndex > 0;
}

void AFortGameStateAthena::OnPickupPreGivenToPlayer(AController* Controller, AFortPickup* Pickup)
{
#if WITH_SERVER_CODE
    if (HasOnPickupGivenToPlayer() && Pickup)
    {
        CallVirtual<void>(this, Natives::AFortGameStateAthena_OnPickupPreGivenToPlayerIndex, Controller, Pickup);
    }
#endif
}

void AFortGameStateAthena::OnPickupPostGivenToPlayer(AController* Controller, AFortPickup* Pickup)
{
#if WITH_SERVER_CODE
    if (HasOnPickupGivenToPlayer() && Pickup)
    {
        CallVirtual<void>(this, Natives::AFortGameStateAthena_OnPickupPostGivenToPlayerIndex, Controller, Pickup);
    }
#endif
}
