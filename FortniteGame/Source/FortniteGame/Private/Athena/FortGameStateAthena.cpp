#include "pch.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Athena/Mutators/FortAthenaMutator.h"
#include "Athena/Mutators/FortAthenaMutator_AI.h"
#include "Athena/Mutators/FortAthenaMutator_SpecialEvent.h"
#include "Athena/Mutators/FortAthenaMutator_Titanium.h"
#include "Athena/Mutators/FortMutatorListComponent.h"
#include "Containers/Map.h"
#include "Creative/FortCreativePortalManager.h"
#include "Creative/FortLevelSaveComponent.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/Actor.h"
#include "Hooks.h"
#include "Items/FortItemsForEventMapping.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Math/UnrealMathUtility.h"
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
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortGameStateAthena, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortGameStateAthena)

#if WITH_SERVER_CODE
// The world's Battle Royale game mode, whose playlist manager has the playlists (5.21 0xBD5BBD: the game state's
// world's AuthorityGameMode, if it is an AFortGameModeAthena).
static AFortGameModeAthena* AthenaGameModeOf(AFortGameStateAthena* GameState)
{
    UWorld* World = GameState->GetWorld();
    return World ? Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
}

static bool IsPlaylistLoadedOrLoading(AFortGameStateAthena* GameState)
{
    return AFortGameStateAthena::HasPlaylistDataLoadState() && (GameState->bPlaylistDataIsLoaded || GameState->bPlaylistDataIsActivelyLoading);
}

// What both of SetCurrentPlaylistId's copies in 5.21's OnGivenMatchAssignment do with the playlist they found (from
// 0xBD5DEA): it becomes CurrentPlaylistData (6.01: CurrentPlaylistInfo's) with its aircraft behaviour, the game mode
// takes its AI settings, then the game state's values from it (0xBD2710) and LoadCurrentPlaylistData (0xBD3AD0),
// then its additional levels (0xBE7080).
static void TakePlaylist(AFortGameStateAthena* GameState, AFortGameModeAthena* GameMode, UFortPlaylistAthena* Playlist)
{
    AFortCreativePortalManager::SetBattleRoyaleIslandLevels(Playlist);
    GameState->SetCurrentPlaylist(Playlist);
    if (AFortGameStateAthena::HasAirCraftBehavior())
    {
        GameState->AirCraftBehavior = Playlist->AirCraftBehavior;
    }
    // AFortGameModeAthena::OverrideAISettings (5.21 0xBD80F0; 21.40's SetCurrentPlaylistId, 0x149039300, calls it here too),
    // stripped with it from 5.30: Battle Royale's own playlists have none; 6.20's Fortnitemares (the Deimos playlists) bring
    // the Cube Monsters' AI director with theirs.
    UObject* PlaylistAISettings = UFortPlaylistAthena::HasAISettings() ? static_cast<UObject*>(Playlist->AISettings) : nullptr;
    if (PlaylistAISettings && GameMode && AFortGameModeAthena::HasAISettings())
    {
        UE_LOG(LogFortGameStateAthena, Log, TEXT("PLAYLIST: %s has AI settings (%s), the game mode takes them"), *Playlist->PlaylistNameText(),
            *PlaylistAISettings->GetName());
        GameMode->OverrideAISettings(*PlaylistAISettings);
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
        UE_LOG(LogFortGameStateAthena, Error, TEXT("PLAYLIST: AFortGameStateAthena has neither OnRep_CurrentPlaylistData nor OnRep_CurrentPlaylistInfo on this build, so %s doesn't load"),
            *Playlist->PlaylistNameText());
    }
    GameState->StreamAdditionalPlaylistLevels();
}
#endif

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

bool AFortGameStateAthena::IsBattleLabModePlaylist() const
{
    if (UFunction* const Function = FindStaticFunction_IsBattleLabModePlaylist())
    {
        Reflection::FParams Params(Function, true);
        return Params.Call(const_cast<AFortGameStateAthena*>(this)) && Params.Take<bool>(L"ReturnValue");
    }
    const UFortPlaylistAthena* const Playlist = HasCurrentPlaylist() ? GetCurrentPlaylist() : nullptr;
    const FName BattleLabTag(L"Athena.BattleLab", FNAME_Find);
    return Playlist && !BattleLabTag.IsNone() && Playlist->GameplayTagContainer.HasTag(FGameplayTag{ BattleLabTag });
}

FGameplayTagContainer AFortGameStateAthena::GetPoiGridTagsForLocation(const FVector& Location) const
{
    UFunction* const Function = FindStaticFunction_GetPoiGridTagsForLocation();
    if (!Function)
    {
        return FGameplayTagContainer();
    }
    Reflection::FParams Params(Function, true);
    Params.Set(L"Location", Location);
    return Params.Call(const_cast<AFortGameStateAthena*>(this)) ? FGameplayTagContainer(*Params.Get<FGameplayTagContainer>(L"ReturnValue")) : FGameplayTagContainer();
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
            UE_LOG(LogFortGameStateAthena, Warning, TEXT("PLAYLIST: FPlaylistPropertyArray's PlaylistReplicationKey isn't where 6.01 has it, so a playlist set after a player joined reaches only the players who join later"));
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
        UE_LOG(LogFortGameStateAthena, Warning, TEXT("PLAYLIST: playlist %d isn't one of the game mode's playlist manager's, so the game state's stays %s"), PlaylistId,
            Current ? *Current->PlaylistNameText() : L"none");
        return;
    }
    UE_LOG(LogFortGameStateAthena, Log, TEXT("PLAYLIST: Playlist Object found in AFortGameStateAthena::SetCurrentPlaylistId() PlaylistName is %s (Server Only)"), *Playlist->PlaylistNameText());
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
        UE_LOG(LogFortGameStateAthena, Warning, TEXT("PLAYLIST: %s isn't one of the game mode's playlist manager's, so the game state's stays %s"), *PlaylistName.ToString(),
            Current ? *Current->PlaylistNameText() : L"none");
        return;
    }
    UE_LOG(LogFortGameStateAthena, Log, TEXT("PLAYLIST: Playlist Object found in AFortGameStateAthena::SetCurrentPlaylistId() PlaylistName is %s (Server Only)"), *PlaylistName.ToString());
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
    // The events the calendar had on as the playlist loaded: Epic's caller of FindNamedWeightsForEvents went with the
    // stripped loot rolls (no 21.40 export names it; 11.31's IsEventFlagActive callers don't include it), so it is asked
    // here, with the list the intact LoadCurrentPlaylistData keeps for FindItemsForEvents.
    // Core's floor loot rolls as the world begins play, before the match's playlist (and the calendar) arrive, so only
    // the later rolls (containers searched, supply drops, llamas) can see the events.
    if (static int32_t LoggedEvents = -1; HasActiveEventNamesAtPlaylistLoad() && LoggedEvents != ActiveEventNamesAtPlaylistLoad.Num())
    {
        LoggedEvents = ActiveEventNamesAtPlaylistLoad.Num();
        UE_LOG(LogFortGameStateAthena, Log, TEXT("Event loot weights: %d calendar event flag(s) on as the playlist loaded"), LoggedEvents);
    }
    if (HasActiveEventNamesAtPlaylistLoad() && ActiveEventNamesAtPlaylistLoad.Num() > 0)
    {
        if (const UFortItemsForEventMapping* EventMapping = UFortItemsForEventMapping::Get())
        {
            EventMapping->FindNamedWeightsForEvents(ActiveEventNamesAtPlaylistLoad, NamedWeights);
        }
    }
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

void AFortGameStateAthena::AdjustResourcesEarned(APawn* Pawn, float& ResourcesEarned)
{
#if WITH_SERVER_CODE
    if (!Pawn || !AFortAthenaMutator_ResourcesEarned::StaticClass() || !FFortMutatorIterator::IsAvailable())
    {
        return;
    }
    const float Earned = ResourcesEarned;
    for (FFortMutatorIterator It(reinterpret_cast<const AActor*>(Pawn), this); It; ++It)
    {
        if (It->FortGameStateAthena_AdjustResourcesEarned(Pawn, ResourcesEarned) == 2)
        {
            break;
        }
    }
    static bool bLogged = false;
    if (!bLogged && ResourcesEarned != Earned)
    {
        bLogged = true;
        UE_LOG(LogFortGameStateAthena, Log, TEXT("AdjustResourcesEarned: %s's hit earns %.2f resources, not %.2f, by the match's harvest multiplier"), *Pawn->GetName(), ResourcesEarned, Earned);
    }
#endif
}

bool AFortGameStateAthena::EvaluateHealthAndShieldMutators(AController* Controller)
{
#if WITH_SERVER_CODE
    return Controller && Finder::ResolveRestartHealthAndShieldLive() && Natives::AFortGameStateAthena_EvaluateHealthAndShieldMutators(this, Controller);
#else
    return false;
#endif
}

void AFortGameStateAthena::ApplyMutatorGameDifficulty()
{
#if WITH_SERVER_CODE
    // Epic tells each mutator FortGameStateAthena_OnMutatorAdded as it joins the game state's list. That call is stripped (8.51
    // and 9.41 call the slot from no function that walks the mutators, 21.40's AddMutatorToList doesn't either), so this
    // runs once the playlist's modifiers have added theirs. AFortGameStateZone::SetGameDifficulty (7.40 0x105CCD0) ignores
    // the value it already has and tells OnGameDifficultyChanged's listeners, the encounters and the rifts.
    UClass* const DifficultyClass = AFortAthenaMutator_GameDifficulty::StaticClass();
    if (!DifficultyClass || !HasGameDifficulty())
    {
        return;
    }
    const AFortGameModeAthena* const GameMode = AthenaGameModeOf(this);
    for (const TArray<UObject*>* const List : { GetGameplayMutatorList(), GameMode ? GameMode->GetGameplayMutatorList() : nullptr })
    {
        for (int32_t Index = 0; List && Index < List->Num(); ++Index)
        {
            UObject* const Object = (*List)[Index];
            if (!Object || !Object->IsA(DifficultyClass))
            {
                continue;
            }
            AFortAthenaMutator_GameDifficulty* const Mutator = reinterpret_cast<AFortAthenaMutator_GameDifficulty*>(Object);
            if (Mutator->FortGameStateAthena_OnMutatorAdded(*this) != 0)
            {
                UE_LOG(LogFortGameStateAthena, Log, TEXT("%s sets the match's game difficulty to %.2f"), *Object->GetName(), static_cast<float>(GameDifficulty));
                return;
            }
        }
    }
#endif
}

bool AFortGameStateAthena::HasActiveHealthAndShieldMutator() const
{
    static UClass* const HealthAndShieldClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_HealthAndShield");
    const TArray<UObject*>* const MutatorList = HealthAndShieldClass ? GetGameplayMutatorList() : nullptr;
    for (int32_t Index = 0; MutatorList && Index < MutatorList->Num(); ++Index)
    {
        const UObject* const Mutator = (*MutatorList)[Index];
        if (Mutator && Mutator->IsA(HealthAndShieldClass)
            && (!AFortAthenaMutator::HasMutatorActive() || reinterpret_cast<const AFortAthenaMutator*>(Mutator)->bMutatorActive))
        {
            return true;
        }
    }
    return false;
}

bool AFortGameStateAthena::GetMutatorGravityData(FGravityMovementData& OutData, const APawn* Pawn) const
{
    if (Pawn && Finder::ResolveGravityDataForPawnLive())
    {
        return Natives::AFortGameStateAthena_GetGravityDataForPawn(this, Pawn, &OutData.GravityZScale, &OutData.VehicleGravityZScale, &OutData.JumpZVelocityOverride,
            &OutData.JumpHorizontalAccelerationOverride, &OutData.JumpHorizontalVelocityOverride);
    }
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
            const FString PackageName = Package ? Package->GetName() : FString();
            int32_t Slash = -1;
            PackageName.FindLastChar(L'/', Slash);
            if (Package && PackageName.Mid(Slash + 1).Equals(Scope, ESearchCase::IgnoreCase))
            {
                Taker = Mutator;
            }
        }
        if (!Taker)
        {
            UE_LOG(LogFortGameStateAthena, Warning, TEXT("PLAYLIST: property override %s:%s has no mutator of its scope among the game state's %d, so nothing took it"), *Scope, *PropertyName,
                Mutators.Num());
            continue;
        }
        const UProperty* Property = Taker->GetClass()->FindPropertyByName(FName(*PropertyName, FNAME_Find));
        const uint8_t* Value = Property ? reinterpret_cast<const uint8_t*>(Taker) + Property->GetOffset_ForInternal() : nullptr;
        FString ValueText = L"not a property of its class";
        if (Value && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UFloatProperty))
        {
            ValueText = FString::Printf(L"%.2f", *reinterpret_cast<const float*>(Value));
        }
        else if (Value && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UIntProperty))
        {
            ValueText = FString::FromInt(*reinterpret_cast<const int32_t*>(Value));
        }
        else if (Value && Property->ElementSize == 1)
        {
            ValueText = FString::FromInt(static_cast<int32_t>(*Value));
        }
        else if (Value)
        {
            ValueText = L"of a type Core's log doesn't read";
        }
        UE_LOG(LogFortGameStateAthena, Log, TEXT("PLAYLIST: %s's %s is %s (the match's property override: %s)"), *Taker->GetName(), *PropertyName, *ValueText, *PropertyData);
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

#if WITH_SERVER_CODE
// The bot controller's UFortControllerComponent_Aircraft, null where it has none.
static UFortControllerComponent_Aircraft* AircraftComponentOf(AActor* Controller)
{
    UClass* const AircraftClass = UFortControllerComponent_Aircraft::StaticClass();
    const TArray<UActorComponent*> Components = Controller && AircraftClass ? Controller->GetComponentsByClass(AircraftClass) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? reinterpret_cast<UFortControllerComponent_Aircraft*>(Components[0]) : nullptr;
}

// UAIBlueprintHelperLibrary::GetBlackboard(Target): the controller's UBlackboardComponent.
static UObject* BlackboardOf(AActor* Controller)
{
    static UClass* const AIHelperClass = FindObject<UClass>(nullptr, L"/Script/AIModule.AIBlueprintHelperLibrary");
    UObject* const AIHelper = AIHelperClass ? AIHelperClass->GetDefaultObject(false) : nullptr;
    UFunction* const GetBlackboard = AIHelper ? AIHelper->FindFunction(FName(L"GetBlackboard")) : nullptr;
    Reflection::FParams Params(GetBlackboard, true);
    return GetBlackboard && Controller && Params.Set(L"Target", Controller) && Params.Call(AIHelper) ? Params.Take<UObject*>(L"ReturnValue") : nullptr;
}

static bool GetBlackboardBool(UObject* Blackboard, const FName& KeyName)
{
    UFunction* const GetValueAsBool = Blackboard ? Blackboard->FindFunction(FName(L"GetValueAsBool")) : nullptr;
    Reflection::FParams Params(GetValueAsBool, true);
    return GetValueAsBool && Params.Set(L"KeyName", KeyName) && Params.Call(Blackboard) && Params.Take<bool>(L"ReturnValue");
}

static int32_t GetBlackboardEnum(UObject* Blackboard, const FName& KeyName)
{
    UFunction* const GetValueAsEnum = Blackboard ? Blackboard->FindFunction(FName(L"GetValueAsEnum")) : nullptr;
    Reflection::FParams Params(GetValueAsEnum, true);
    return GetValueAsEnum && Params.Set(L"KeyName", KeyName) && Params.Call(Blackboard) ? static_cast<int32_t>(Params.Take<uint8_t>(L"ReturnValue")) : -1;
}

// Log only: where a bot's bus jump stands (BT_Phoebe's keys, its UFortAthenaAIBotEvaluator_JumpOffBus) and the
// manager's drop caches.
// The bot's JumpOffBus destination on its blackboard (AIEvaluator_JumpOffBus_Destination); zero without one.
static FVector GetBotDropDestination(UObject* Blackboard)
{
    static const FName DestinationKey(L"AIEvaluator_JumpOffBus_Destination");
    UFunction* const GetValueAsVector = Blackboard ? Blackboard->FindFunction(FName(L"GetValueAsVector")) : nullptr;
    Reflection::FParams VectorParams(GetValueAsVector, true);
    return GetValueAsVector && VectorParams.Set(L"KeyName", DestinationKey) && VectorParams.Call(Blackboard) ? VectorParams.Take<FVector>(L"ReturnValue") : FVector(0.0f, 0.0f, 0.0f);
}

static bool IsBotDropDestinationUnset(const FVector& Destination)
{
    return FMath::Abs(Destination.X) > 1.0e30f || (Destination.X == 0.0f && Destination.Y == 0.0f);
}

// How many different spots (within 10 m) the bots' JumpOffBus evaluators picked, of OutWithSpot bots that have one.
static int32_t CountBotDropSpots(const TArray<TWeakObjectPtr<AActor>>& Bots, int32_t& OutWithSpot)
{
    TArray<FVector> Spots;
    OutWithSpot = 0;
    for (const TWeakObjectPtr<AActor>& Weak : Bots)
    {
        const FVector Destination = GetBotDropDestination(BlackboardOf(Weak.Get()));
        if (IsBotDropDestinationUnset(Destination))
        {
            continue;
        }
        ++OutWithSpot;
        bool bKnown = false;
        for (const FVector& Spot : Spots)
        {
            bKnown = bKnown || (FMath::Abs(Spot.X - Destination.X) < 1000.0f && FMath::Abs(Spot.Y - Destination.Y) < 1000.0f);
        }
        if (!bKnown)
        {
            Spots.Add(Destination);
        }
    }
    return Spots.Num();
}

static FString DescribeBotDrop(AActor* Controller)
{
    static const FName StepKey(L"AIEvaluator_Global_GamePhaseStep");
    static const FName IsInBusKey(L"AIEvaluator_Global_IsInBus");
    static const FName JumpStatusKey(L"AIEvaluator_JumpOffBus_ExecutionStatus");
    UObject* const Blackboard = BlackboardOf(Controller);
    UFunction* const GetValueAsBool = Blackboard ? Blackboard->FindFunction(FName(L"GetValueAsBool")) : nullptr;
    const FVector Destination = GetBotDropDestination(Blackboard);
    Reflection::FParams BoolParams(GetValueAsBool, true);
    const bool bInBus = GetValueAsBool && BoolParams.Set(L"KeyName", IsInBusKey) && BoolParams.Call(Blackboard) && BoolParams.Take<bool>(L"ReturnValue");
    // The evaluator the service made for the bot and its BusDroppingVolume.
    FString Evaluator = L"no JumpOffBus evaluator yet";
    const AFortAthenaAIBotController* const BotController = Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(Controller));
    const TArray<UObject*> Evaluators = BotController ? BotController->GetAIEvaluators() : TArray<UObject*>();
    for (UObject* const Candidate : Evaluators)
    {
        if (!Candidate || !Candidate->GetClass()->GetName().Contains(L"JumpOffBus", ESearchCase::CaseSensitive))
        {
            continue;
        }
        const UProperty* const VolumeProperty = Candidate->GetClass()->FindPropertyByName(FName(L"BusDroppingVolume", FNAME_Find));
        UObject* const Volume = VolumeProperty ? *reinterpret_cast<UObject* const*>(reinterpret_cast<const uint8_t*>(Candidate) + VolumeProperty->GetOffset_ForInternal()) : nullptr;
        Evaluator = L"its JumpOffBus evaluator's volume " + (Volume ? Volume->GetName() : FString(L"none"));
    }
    const bool bUnset = IsBotDropDestinationUnset(Destination);
    return FString::Printf(L"step %d, on the bus %s, jump status %d, spot %s, %s", GetBlackboardEnum(Blackboard, StepKey), bInBus ? L"yes" : L"no",
        GetBlackboardEnum(Blackboard, JumpStatusKey), *(bUnset ? FString(L"unset") : FString::Printf(L"(%.0f, %.0f, %.0f)", Destination.X, Destination.Y, Destination.Z)), *Evaluator);
}

// AAIController::BrainComponent's UBrainComponent::RestartLogic (a UBehaviorTreeComponent restarts its tree from the root).
static bool RestartBrainOf(AActor* Controller)
{
    const UProperty* const BrainProperty = Controller ? Controller->GetClass()->FindPropertyByName(FName(L"BrainComponent", FNAME_Find)) : nullptr;
    UObject* const Brain = BrainProperty ? *reinterpret_cast<UObject* const*>(reinterpret_cast<const uint8_t*>(Controller) + BrainProperty->GetOffset_ForInternal()) : nullptr;
    UFunction* const RestartLogic = Brain ? Brain->FindFunction(FName(L"RestartLogic")) : nullptr;
    Reflection::FParams Params(RestartLogic, true);
    return RestartLogic && Params.Call(Brain);
}

namespace
{
    // The bots Core boarded this match and how they left, for the drop's timers (one match per server).
    struct FBotsAboard
    {
        TArray<TWeakObjectPtr<AActor>> Bots;
        // Bots that are game members of their squad (the server's squad map), so GetSquadLeader finds them and their own
        // UFortAthenaAIBotEvaluator_JumpOffBus picks their spot.
        int32_t SquadMembers = 0;
        int32_t LeftOnTheirOwn = 0;
        int32_t LeftByFallback = 0;
        int32_t FallbackFailed = 0;
    };
}

static FBotsAboard BotsAboard;

namespace
{
    // The bots' squads as they leave the warmup: where the game gave a team's bots none, a teammate's, else one clear of
    // the match's squads, counting down from 255 as late players' do.
    struct FBotSquads
    {
        TMap<uint8_t, uint8_t> TeamSquads;
        uint8_t NextFreeSquad = 255;

        static bool IsInUse(const AFortGameStateAthena* GameState, uint8_t Squad)
        {
            for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
            {
                const AFortPlayerStateAthena* const Other = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
                if (Other && static_cast<uint8_t>(Other->SquadId) == Squad)
                {
                    return true;
                }
            }
            return false;
        }

        // The bot in its squad's map: UFortAthenaAIBotEvaluator_JumpOffBus (CL-9562734 0x124C4F0) picks a spot only for its
        // squad's leader, AFortAthenaAIBotController::GetSquadLeader (0x109AA90), which walks the game state's squad map
        // (+0x14A8, by SquadId). The server fills that map only through FGameMemberInfo's add (0x1337690; Core's
        // AddPlayerStateToGameMemberInfo for the players), so with the bots never game members every bot's leader was
        // null, no bot got a spot and none jumped on its own. UFortAthenaAIBotEvaluator_FreeFalling asks for the leader
        // too when it picks the spot of a bot that had no bus. True once the bot is in the map.
        bool Add(AFortGameStateAthena* GameState, AFortPlayerStateAthena* State)
        {
            if (!AFortPlayerStateAthena::HasSquadId() || !AFortGameStateAthena::HasGameMemberInfoArray())
            {
                return false;
            }
            const uint8_t Team = static_cast<uint8_t>(State->TeamIndex);
            if (static_cast<uint8_t>(State->SquadId) == 0)
            {
                const uint8_t* const Shared = TeamSquads.Find(Team);
                uint8_t Squad = Shared ? *Shared : 0;
                for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
                {
                    const AFortPlayerStateAthena* const Other = Squad == 0 ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState)) : nullptr;
                    Squad = Other && Other != State && static_cast<uint8_t>(Other->TeamIndex) == Team ? static_cast<uint8_t>(Other->SquadId) : Squad;
                }
                while (Squad == 0 && NextFreeSquad > 0)
                {
                    Squad = IsInUse(GameState, NextFreeSquad) ? 0 : NextFreeSquad;
                    --NextFreeSquad;
                }
                TeamSquads.Add(Team, Squad);
                State->SquadId = Squad;
            }
            GameState->AddPlayerStateToGameMemberInfo(State);
            return State->UniqueId.IsValid() && static_cast<uint8_t>(State->SquadId) != 0 && Natives::FGameMemberInfo_PostReplicatedAdd;
        }
    };
}

// Whether a player is in the bot's squad.
static bool IsInPlayersSquad(const AFortGameStateAthena* GameState, AActor* Bot)
{
    const AController* const Controller = Bot ? Cast<AController>(reinterpret_cast<UObject*>(Bot)) : nullptr;
    const AFortPlayerStateAthena* const State = Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    if (!State || static_cast<uint8_t>(State->SquadId) == 0)
    {
        return false;
    }
    for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        const AFortPlayerStateAthena* const Other = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (Other && static_cast<uint8_t>(Other->SquadId) == static_cast<uint8_t>(State->SquadId) && Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Other->GetOwner())))
        {
            return true;
        }
    }
    return false;
}

// Core's drop fallback for one bot still aboard: the exit UFortAthenaBTService_JumpOffBus runs, with what Core restores
// after it (AFortAthenaAIBotController::ExitAircraft). False when it stays.
static bool ExitBotFromAircraft(AActor* Controller)
{
    UFortControllerComponent_Aircraft* const Component = AircraftComponentOf(Controller);
    AFortAthenaAIBotController* const BotController = Controller ? Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(Controller)) : nullptr;
    return Component && Component->IsInAircraft() && BotController && BotController->ExitAircraft();
}

// Core's fallback (owner-approved): one FTimerManager timer per bot still aboard, each at its own random time between
// From and To (world seconds), through the same exit.
static void ScheduleFallbackExits(UWorld* World, const TArray<TWeakObjectPtr<AActor>>& Bots, float From, float To)
{
    const float Now = World->GetTimeSeconds();
    for (int32_t Index = 0; Index < Bots.Num(); ++Index)
    {
        const TWeakObjectPtr<AActor> Weak = Bots[Index];
        const float JumpAt = From + FMath::FRand() * FMath::Max(0.0f, To - From);
        FTimerHandle Handle;
        World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([Weak]()
        {
            AActor* const Controller = Weak.Get();
            UFortControllerComponent_Aircraft* const Component = AircraftComponentOf(Controller);
            if (!Component || !Component->IsInAircraft())
            {
                return;
            }
            const bool bLeft = ExitBotFromAircraft(Controller);
            BotsAboard.LeftByFallback += bLeft ? 1 : 0;
            BotsAboard.FallbackFailed += bLeft ? 0 : 1;
            if (BotsAboard.LeftByFallback + BotsAboard.FallbackFailed == 1)
            {
                UE_LOG(LogFortGameStateAthena, Log, TEXT("Battle Royale bots: Core's fallback takes %s off the bus: %s"), *Controller->GetName(), bLeft ? L"it left" : L"its exit refused");
            }
        }), FMath::Max(0.1f, JumpAt - Now), false);
    }
}

static int32_t CountBotsAboard()
{
    int32_t Aboard = 0;
    for (const TWeakObjectPtr<AActor>& Weak : BotsAboard.Bots)
    {
        UFortControllerComponent_Aircraft* const Component = AircraftComponentOf(Weak.Get());
        Aboard += Component && Component->IsInAircraft() ? 1 : 0;
    }
    return Aboard;
}

// At the drop's end: every bot still aboard leaves, as OnAircraftExitedDropZone forces the players out.
static void ForceBotsOffAircraft(const wchar_t* When)
{
    int32_t Aboard = 0;
    int32_t Left = 0;
    // A bot still aboard: its evaluator's spot never came in reach along this match's flight path, or it got none.
    FString FirstAboard;
    for (const TWeakObjectPtr<AActor>& Weak : BotsAboard.Bots)
    {
        AActor* const Controller = Weak.Get();
        UFortControllerComponent_Aircraft* const Component = AircraftComponentOf(Controller);
        if (!Component || !Component->IsInAircraft())
        {
            continue;
        }
        ++Aboard;
        FirstAboard = FirstAboard.IsEmpty() ? L" (" + Controller->GetName() + L": " + DescribeBotDrop(Controller) + L")" : FirstAboard;
        Left += ExitBotFromAircraft(Controller) ? 1 : 0;
    }
    BotsAboard.LeftOnTheirOwn = BotsAboard.Bots.Num() - Aboard - BotsAboard.LeftByFallback;
    int32_t WithSpot = 0;
    const int32_t Spots = CountBotDropSpots(BotsAboard.Bots, WithSpot);
    UE_LOG(LogFortGameStateAthena, Log, TEXT("Battle Royale bots: %s: %d left the bus through their own jump service, %d through Core's fallback (%d refused); %d still aboard%s, %d of them forced out now; %d different drop spots among %d bots with one"),
        When, BotsAboard.LeftOnTheirOwn, BotsAboard.LeftByFallback, BotsAboard.FallbackFailed, Aboard, *FirstAboard, Left, Spots, WithSpot);
}
#endif

void AFortGameStateAthena::PlaceBotsInAircraft()
{
#if WITH_SERVER_CODE
    // 11.00's PlacePlayersInAircraft (CL-9562734 0x1337010; OnRep_GamePhase 0x132BAD0 calls it as the phase becomes
    // Aircraft) walks the world's controllers but boards only AFortPlayerControllerAthena, and no other server code calls
    // UFortControllerComponent_Aircraft::EnterAircraft for an AFortAthenaAIBotController (12.41's the same). The bot's
    // exit (0x10945E0, which UFortAthenaBTService_JumpOffBus calls once UFortAthenaAIBotEvaluator_JumpOffBus, 0x1247F80,
    // reports the jump: its Evaluate, 12.61 +0x185B520 / 21.40 0x1535A5CB0, once the angle between the bus's flight
    // direction and the bus-to-destination vector reaches the bot's JumpOffBusAngle, a random pick between its movement
    // skill set's JumpOffMinAngle and JumpOffMaxAngle, pi/2 for deterministic bots; no distance) needs the component's
    // bInAircraft, so without this the bots stay on the warmup island. These builds keep no boarding of bots; 21.40's is
    // UAthenaAIServicePlayerBots::PlacePlayerBotsInAircraft (0x1536BAA40; only its .pdata entry refers to it, so its
    // caller is compiled out there too): for each PlayerBots entry, AFortAthenaAIBotController::EnterAircraft
    // (0x1533B4E10) with the aircraft of its player state's GetAircraftIndex, then RemainingSquadsToUseAllPOIs. The
    // service's OnGamePhaseChanged (0x1536B5A30) only resumes its spawning flow. The players' half, PlacePlayersInAircraft
    // (0x149031AB0), runs from HandleGamePhaseChanged (OnRep_GamePhase's body) as the phase becomes Aircraft, so Epic's
    // bots most likely board at that phase change too; Core's GamePhaseChanged handler calls this the tick after. Core does the
    // same for each bot with a pawn (Core's restored EnterAircraft).
    // The component's EnterAircraft (0x15B2010) itself clears the player state's bHasEverSkydivedFromBus and
    // bHasEverSkydivedFromBusAndLanded, sets bInAircraft, and calls ClientEnterAircraft when the controller has
    // authority. The warmup pawn stays: the exit teleports it to the bus.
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
    UFortServerBotManagerAthena* const BotManager = Manager && UFortServerBotManagerAthena::StaticClass() && Manager->IsA(UFortServerBotManagerAthena::StaticClass())
        ? reinterpret_cast<UFortServerBotManagerAthena*>(Manager) : nullptr;
    if (BotManager)
    {
        BotManager->CheckForBotBrainActivation();
        // The bots' JumpOffBus evaluators pick from these as the bus flies; a bots mutator that ended since
        // (AFortAthenaMutator_Bots::EndPlay) emptied them.
        BotManager->RefillBusDropCaches();
        BotManager->KeepBusDropCachesInSafeZone();
    }
    AFortAthenaAIBotController::LogWarmupSummary(GetWorld());
    static const FName IsInBusKey(L"AIEvaluator_Global_IsInBus");
    static const FName GamePhaseKey(L"AIEvaluator_Global_GamePhase");
    static const FName GamePhaseStepKey(L"AIEvaluator_Global_GamePhaseStep");
    static const FName JumpStatusKey(L"AIEvaluator_JumpOffBus_ExecutionStatus");
    BotsAboard = FBotsAboard();
    int32_t Boarded = 0;
    int32_t Bots = 0;
    int32_t InBus = 0;
    int32_t Restarted = 0;
    FBotSquads Squads;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(this, BotControllerClass))
    {
        AController* const Controller = Cast<AController>(reinterpret_cast<UObject*>(Actor));
        AFortPlayerStateAthena* const State = Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
        // AI that isn't a match player (11.30's stormtroopers, bIsAnAthenaGameParticipant false) stays where its spawner
        // put it: only the match's players fly the bus.
        if (!State || !Controller->Pawn || !reinterpret_cast<AFortAthenaAIBotController*>(Actor)->IsAnAthenaGameParticipant())
        {
            continue;
        }
        ++Bots;
        UFortControllerComponent_Aircraft* const Component = AircraftComponentOf(Actor);
        AFortAthenaAircraft* const Aircraft = GetAircraft(GetAircraftIndex(State));
        if (!Component || !Aircraft || Component->IsInAircraft())
        {
            continue;
        }
        reinterpret_cast<AFortAthenaAIBotController*>(Actor)->EnterAircraft(Aircraft);
        if (!Component->IsInAircraft())
        {
            continue;
        }
        ++Boarded;
        // StartAircraftPhase (CL-11556442 0x17D0750) takes a player's warmup pawn out of play as they board: it unequips
        // it and destroys it, so nobody on the bus can kill or be killed. The bot keeps its warmup pawn (the exit teleports
        // it to the bus), which stood armed on the island while its tree was still on the warmup branch: bots eliminated
        // each other in the first second of the bus (owner, 2026-12-08). It takes no damage until its exit
        // (AFortAthenaAIBotController::ExitAircraft turns it back on), the nearest to the player's destroyed pawn.
        AActor* const WarmupPawn = Natives::AFortAthenaAIBotController_ExitAircraft ? reinterpret_cast<AActor*>(static_cast<APawn*>(Controller->Pawn)) : nullptr;
        if (WarmupPawn)
        {
            WarmupPawn->bCanBeDamaged = false;
        }
        BotsAboard.Bots.Add(TWeakObjectPtr<AActor>(Actor));
        BotsAboard.SquadMembers += Squads.Add(this, State) ? 1 : 0;
        // AIEvaluator_Global_IsInBus, which the bot's EnterAircraft set: the exit (CL-9562734 0x10945E0) and the forced exit
        // (0x10A6400) clear it and GetSquadLeader (0x109AA90) reads it, but nothing in 11.00 sets it.
        UObject* const Blackboard = BlackboardOf(Actor);
        if (Boarded == 1 && Blackboard)
        {
            UE_LOG(LogFortGameStateAthena, Log, TEXT("Battle Royale bots: %s's blackboard as it boards: game phase %d, step %d, jump status %d; team %d, squad %d, unique id %s; PlayersLeft %d, PlayerBotsLeft %d (the HUD counts both), TeamsLeft %d"),
                *Actor->GetName(), GetBlackboardEnum(Blackboard, GamePhaseKey), GetBlackboardEnum(Blackboard, GamePhaseStepKey), GetBlackboardEnum(Blackboard, JumpStatusKey),
                static_cast<int32_t>(static_cast<uint8_t>(State->TeamIndex)), AFortPlayerStateAthena::HasSquadId() ? static_cast<int32_t>(static_cast<uint8_t>(State->SquadId)) : -1,
                State->UniqueId.IsValid() ? L"valid" : L"none", GetPlayersLeft().Humans, GetPlayersLeft().Bots, static_cast<int32_t>(TeamsLeft));
        }
        const bool bInBus = GetBlackboardBool(Blackboard, IsInBusKey);
        InBus += bInBus ? 1 : 0;
        // BT_Phoebe's root selector tries Warmup, then the bus branch (Selector_7: the Wait tasks for Bus Locked and Bus
        // Flying, the latter with the JumpOffBus evaluator and service), then "In Gameplay?" (GamePhase >= Aircraft). The
        // bus branch's "Is On Bus?" decorator on AIEvaluator_Global_IsInBus aborts Self only, so setting the key doesn't
        // pull back a tree that already went down "In Gameplay?" when the phase delegate wrote Aircraft. Restart the tree
        // from its root so it picks the bus branch.
        Restarted += bInBus && RestartBrainOf(Actor) ? 1 : 0;
    }
    if (BotManager)
    {
        BotManager->InitRemainingSquadsToUseAllPOIs();
    }
    UE_LOG(LogFortGameStateAthena, Log, TEXT("Battle Royale bots: %d of %d player bots boarded the aircraft, %d with AIEvaluator_Global_IsInBus set, %d behavior trees restarted on the bus branch, %d in their squad's map"),
        Boarded, Bots, InBus, Restarted, BotsAboard.SquadMembers);

    // At the drop's end any bot still aboard is forced out, as OnAircraftExitedDropZone (CL-9562734 0x12EB080) does for the
    // players only. Fallback (owner-approved) when a bot isn't in its squad's map (no unique id, or no FGameMemberInfo add
    // found), so no evaluator can pick its spot: from the drop's start, one FTimerManager timer per bot at its own random
    // time over the whole drop, through the same exit.
    UWorld* const World = GetWorld();
    AFortAthenaAircraft* const FirstAircraft = GetAircraft(0);
    if (!World || !FirstAircraft || !AFortAthenaAircraft::HasDropTimes() || FirstAircraft->DropEndTime <= FirstAircraft->DropStartTime || BotsAboard.Bots.Num() == 0
        || !Natives::AFortAthenaAIBotController_ExitAircraft)
    {
        return;
    }
    const float Now = World->GetTimeSeconds();
    const float DropStart = FMath::Max(static_cast<float>(FirstAircraft->DropStartTime), Now);
    const float DropEnd = FirstAircraft->DropEndTime;
    const bool bFallback = BotsAboard.SquadMembers < BotsAboard.Bots.Num();
    if (bFallback)
    {
        ScheduleFallbackExits(World, BotsAboard.Bots, DropStart + 0.5f, DropEnd - 1.0f);
    }
    else
    {
        // A player's squadmates (UFortServerBotManagerAthena::PickNextBotTeam): the player is in the squad's map before
        // them, so GetSquadLeader (CL-9603448 0x109B150), which ends at the first member that isn't a bot, gives them no
        // leader and their evaluators no spot.
        TArray<TWeakObjectPtr<AActor>> PlayersSquadmates;
        for (const TWeakObjectPtr<AActor>& Weak : BotsAboard.Bots)
        {
            if (IsInPlayersSquad(this, Weak.Get()))
            {
                PlayersSquadmates.Add(Weak);
            }
        }
        ScheduleFallbackExits(World, PlayersSquadmates, DropStart + 0.5f, DropEnd - 1.0f);
        // Every bot is in its squad's map, but if none has left on its own a third into the drop (their evaluators found
        // no spot after all), the fallback takes the rest out over the remaining drop.
        const float Third = DropStart + (DropEnd - DropStart) / 3.0f;
        FTimerHandle ThirdHandle;
        const TWeakObjectPtr<UObject> WeakManager(Manager);
        World->GetTimerManager().SetTimer(ThirdHandle, FTimerDelegate::CreateLambda([World, DropEnd, WeakManager]()
        {
            const int32_t Aboard = CountBotsAboard();
            AActor* const FirstBot = BotsAboard.Bots.Num() > 0 ? BotsAboard.Bots[0].Get() : nullptr;
            UObject* const DropManager = WeakManager.Get();
            int32_t WithSpot = 0;
            const int32_t Spots = CountBotDropSpots(BotsAboard.Bots, WithSpot);
            UE_LOG(LogFortGameStateAthena, Log, TEXT("Battle Royale bots: a third into the drop %d of %d bots are aboard, %d with a drop spot, at %d different spots; %s: %s; %s"), Aboard, BotsAboard.Bots.Num(),
                WithSpot, Spots, FirstBot ? *FirstBot->GetName() : L"no bot", *(FirstBot ? DescribeBotDrop(FirstBot) : FString()), DropManager && UFortServerBotManagerAthena::StaticClass() && DropManager->IsA(UFortServerBotManagerAthena::StaticClass())
                    ? *reinterpret_cast<UFortServerBotManagerAthena*>(DropManager)->DescribeBusDropCaches() : L"no bot manager");
            if (Aboard < BotsAboard.Bots.Num() - BotsAboard.LeftByFallback || Aboard == 0)
            {
                return;
            }
            UE_LOG(LogFortGameStateAthena, Log, TEXT("Battle Royale bots: a third into the drop none of the %d bots left through its own jump service, so Core's fallback takes them out over the rest of the drop"), Aboard);
            ScheduleFallbackExits(World, BotsAboard.Bots, World->GetTimeSeconds() + 0.5f, DropEnd - 1.0f);
        }), FMath::Max(0.1f, Third - Now), false);
    }
    FTimerHandle EndHandle;
    World->GetTimerManager().SetTimer(EndHandle, FTimerDelegate::CreateLambda([]() { ForceBotsOffAircraft(L"the drop ends"); }), FMath::Max(0.1f, DropEnd - 0.5f - Now), false);
    UE_LOG(LogFortGameStateAthena, Log, TEXT("Battle Royale bots: the drop runs from %.0f s to %.0f s; %s"), DropStart, DropEnd,
        bFallback ? L"not every bot is in its squad's map, so Core's fallback takes each bot out at its own random time over the drop"
                  : L"each bot jumps at the spot its own JumpOffBus evaluator picks");
#endif
}

// AFortGameStateAthena::StartPlaylistTimer: the function with its log line, taken only where it writes PlaylistEndTime
// at the reflected offset (12.50 0x1984230: movss [rbx+11C0h], xmm0). Builds without the line or the member have none.
static void (*ResolveStartPlaylistTimer(uint32_t PlaylistEndTimeOffset))(AFortGameStateAthena*, float, bool)
{
    static void (*const Function)(AFortGameStateAthena*, float, bool) = [PlaylistEndTimeOffset]() -> void (*)(AFortGameStateAthena*, float, bool)
    {
        const uint32_t Offset = PlaylistEndTimeOffset;
        uintptr_t Found = 0;
        for (const uintptr_t Ref : Finder::StringRefs(L"AFortGameStateAthena::StartPlaylistTimer(%f) Set PlaylistSecondsRemainingCount to: %d"))
        {
            for (const uintptr_t Owner : Finder::OwningFunctions(Ref))
            {
                const uintptr_t End = Finder::FunctionEnd(Owner);
                for (uintptr_t At = Owner; End && At + sizeof(uint32_t) <= End && !Found; ++At)
                {
                    Found = *reinterpret_cast<const uint32_t*>(At) == Offset ? Owner : 0;
                }
            }
        }
        UE_LOG(LogFortGameStateAthena, Log, TEXT("Finder: AFortGameStateAthena::StartPlaylistTimer %s"),
            Found ? *FString::Printf(TEXT("at +0x%llX (PlaylistEndTime +0x%X)"), static_cast<unsigned long long>(Found - Finder::ImageBase()), Offset) : TEXT("not found"));
        return reinterpret_cast<void (*)(AFortGameStateAthena*, float, bool)>(Found);
    }();
    return Function;
}

bool AFortGameStateAthena::HasPlaylistTimer()
{
    return Member_PlaylistEndTime.IsAvailable() && ResolveStartPlaylistTimer(static_cast<uint32_t>(Member_PlaylistEndTime.GetOffsetChecked())) != nullptr;
}

void AFortGameStateAthena::StartPlaylistTimer(float AmountOfTime, bool bUseExistingTimer)
{
    if (void (*const Function)(AFortGameStateAthena*, float, bool) = HasPlaylistTimer() ? ResolveStartPlaylistTimer(static_cast<uint32_t>(Member_PlaylistEndTime.GetOffsetChecked())) : nullptr)
    {
        Function(this, AmountOfTime, bUseExistingTimer);
        ForceNetUpdate();
    }
}

void AFortGameStateAthena::StopPlaylistTimer()
{
    // Epic's body on the authority: PlaylistEndTime -1 (the clients' OnRep ends their countdowns) and its
    // TimerHandle_PlaylistTimer cleared. The handle isn't reflected; OnServerPlaylistTimerLooped does nothing without a
    // PlaylistEndTime, and the next StartPlaylistTimer sets the timer again.
    if (Role != ROLE_Authority || !Member_PlaylistEndTime.IsAvailable())
    {
        return;
    }
    PlaylistEndTime = -1.0f;
    ForceNetUpdate();
}

#if WITH_SERVER_CODE
static Finder::FPlaylistTimerSites PlaylistTimerSites;
#endif

void AFortGameStateAthena::OnServerPlaylistTimerLooped()
{
#if WITH_SERVER_CODE
    // 12.00's body (0x1806790): count down, unless paused, and at 0 end the match by the playlist's win condition. There a
    // paused timer has a flag of its own; from 12.50 it is SafeZonePauseTime (0x1E18000 on 13.20 sets it as the match ends).
    AFortGameModeAthena* const GameMode = AthenaGameModeOf(this);
    if (Role != ROLE_Authority || !GameMode || PlaylistTimerSites.SecondsRemainingCountOffset <= 0 || PlaylistEndTime < 0.0f || (Member_SafeZonePauseTime.IsAvailable() && SafeZonePauseTime >= 0.0f))
    {
        return;
    }
    uint8_t* const Bytes = reinterpret_cast<uint8_t*>(this);
    int32_t& PlaylistSecondsRemainingCount = *reinterpret_cast<int32_t*>(Bytes + PlaylistTimerSites.SecondsRemainingCountOffset);
    if (PlaylistSecondsRemainingCount <= 0 || --PlaylistSecondsRemainingCount > 0)
    {
        return;
    }

    UFortPlaylistAthena* const Playlist = GetCurrentPlaylist();
    if (!Playlist)
    {
        UE_LOG(LogFortGameStateAthena, Warning, TEXT("PLAYLIST: OnServerPlaylistTimerLooped called with no playlist data"));
        return;
    }
    const EAthenaWinCondition WinCondition = Playlist->WinConditionType;
    const bool bScoring = WinCondition == EAthenaWinCondition::GetTimedTeamFinalFight() || WinCondition == EAthenaWinCondition::GetFirstToGoalScore();
    const bool bLastMen = WinCondition == EAthenaWinCondition::GetTimedLastMenStanding();
    // MutatorControlledChinaSupported is newer than 12.00's body; it is the mutators' too.
    const bool bMutators = WinCondition == EAthenaWinCondition::GetMutatorControlled() || WinCondition == EAthenaWinCondition::GetMutatorControlledGoalScore()
        || WinCondition == EAthenaWinCondition::GetMutatorControlledChinaSupported();
    if (!bScoring && !bLastMen && !bMutators)
    {
        return;
    }
    // A timer that ran before the playlist's last zone brings that zone on, which starts the timer again.
    if (!Bytes[PlaylistTimerSites.LastSafeZoneStartedOffset] && Playlist->LastSafeZoneIndex >= 0)
    {
        Natives::AFortGameStateAthena_StartPlaylistInducedLastSafeZone(this);
        return;
    }

    UE_LOG(LogFortGameStateAthena, Log, TEXT("OnServerPlaylistTimerLooped: %s's time is up, %s"), *Playlist->GetName(),
        bScoring ? TEXT("the best team wins") : bLastMen ? TEXT("every team left wins") : TEXT("its mutators decide who wins"));
    Bytes[PlaylistTimerSites.PlaylistTimerShownOffset] = 0;
    Bytes[PlaylistTimerSites.FinalCountdownShownOffset] = 0;
    if (bScoring)
    {
        Natives::AFortGameModeAthena_CheckWinConditionScoringBased(GameMode, static_cast<uint8_t>(WinCondition), true, -1, false);
    }
    else if (bLastMen)
    {
        Natives::AFortGameModeAthena_GrantVictoryToAllRemainingTeams(GameMode);
    }
    else
    {
        for (FFortMutatorIterator It(nullptr, this); It; ++It)
        {
            if (It->FortGameStateAthena_OnMutatorControlledWinConditionTimeExpired() == 2)
            {
                break;
            }
        }
    }
#endif
}

int32_t AFortGameStateAthena::AddBotsToSquads(const TArray<AActor*>& Bots)
{
    int32_t Members = 0;
#if WITH_SERVER_CODE
    FBotSquads Squads;
    for (AActor* Bot : Bots)
    {
        AController* const Controller = Cast<AController>(reinterpret_cast<UObject*>(Bot));
        AFortPlayerStateAthena* const State = Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
        Members += State && Squads.Add(this, State) ? 1 : 0;
    }
#endif
    return Members;
}

void AFortGameStateAthena::JumpBotsOffAircraft()
{
#if WITH_SERVER_CODE
    // As the phase becomes SafeZones: any bot the drop-end timer missed (no drop times, or the exit refused then) gets one
    // more try. 11.00's AFortGameModeAthena::OnAircraftExitedDropZone (CL-9562734 0x12EB080) forces out only
    // AFortPlayerControllerAthena.
    if (Role != ROLE_Authority || !FCoreAthenaBotManager::HasNativePlayerBots() || BotsAboard.Bots.Num() == 0 || CountBotsAboard() == 0)
    {
        return;
    }
    ForceBotsOffAircraft(L"the storm phase starts");
#endif
}

#if WITH_SERVER_CODE
// The id a player state's game member item goes by: its UniqueId, else a bot's BotUniqueId. A bot whose BotData sets
// bRequiresUniqueNetId but isn't named by Core's name pick (a Decoy Grenade's copy, BD_DangerGrape_Default: SkinName)
// gets no UniqueId from Core, only the BotUniqueId its name step makes (12.10 0x1571A70: the MCP identity's
// CreateUniquePlayerId of its name), which the item's add finds it by.
static const FUniqueNetIdRepl& GetGameMemberUniqueId(AFortPlayerStateAthena* PlayerState)
{
    if (!PlayerState->UniqueId.IsValid() && PlayerState->bIsABot && AFortPlayerStateAthena::HasBotUniqueId())
    {
        return PlayerState->GetMember_BotUniqueId();
    }
    return PlayerState->GetMember_UniqueId();
}
#endif

void AFortGameStateAthena::AddPlayerStateToGameMemberInfo(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !PlayerState || !HasGameMemberInfoArray() || !AFortPlayerStateAthena::HasSquadId())
    {
        return;
    }
    const FUniqueNetIdRepl& UniqueId = GetGameMemberUniqueId(PlayerState);
    const uint8_t SquadId = PlayerState->SquadId;
    const uint8_t TeamIndex = static_cast<uint8_t>(PlayerState->TeamIndex);
    // A player not placed yet: squad 0 is none, and the clients' maps would file them under it.
    if (!UniqueId.IsValid() || SquadId == 0)
    {
        return;
    }
    // The item's add finds the player state by its id virtual, AFortPlayerState::GetPlayerUniqueNetID (11.31 slot 0xEC,
    // 0x15EC4A0), which gives a bIsABot player state's BotUniqueId. The bot controller's name step (11.31 0x1296EB0)
    // sets BotUniqueId from the bot's name after Core's name pick gave it the bot's UniqueId (AssignBotUniqueId), so on
    // 11.31 all 99 bots' adds logged "Didn't find existing player state" and no bot was in its team's map, where the
    // knock check (AFortPlayerPawnAthena 0x16022C0, through 0x15A10A0) looks for a standing teammate: every bot died
    // without going down (CoreV2 #966). 11.11's maps go by UniqueId, so the bot keeps the one id for both.
    PlayerState->SetBotUniqueIdToUniqueId();

    FGameMemberInfoArray& MemberInfo = GameMemberInfoArray;
    TStructArray<FGameMemberInfo>& Members = MemberInfo.Members;
    const FString Id = UniqueId.ToString();
    bool bRemoved = false;
    for (int32_t Index = Members.Num() - 1; Index >= 0; --Index)
    {
        FGameMemberInfo& Member = Members[Index];
        const FUniqueNetIdRepl& MemberUniqueId = Member.MemberUniqueId;
        if (!MemberUniqueId.ToString().Equals(Id))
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
        void* DeltaParams[2] = { nullptr, &MemberInfo };
        Natives::FGameMemberInfo_PostReplicatedAdd(&Member, Natives::bGameMemberInfoTakesDeltaParams ? static_cast<void*>(DeltaParams) : &MemberInfo);
    }
    AddActiveTeamNum(TeamIndex);
    ForceNetUpdate();
    UE_LOG(LogFortGameStateAthena, Log, TEXT("Battle Royale: %s is a game member in squad %u of team %u (%d members, %d teams)"), *PlayerState->GetPlayerName(), SquadId, TeamIndex, Members.Num(),
        HasActiveTeamNums() ? static_cast<const TArray<uint8_t>&>(ActiveTeamNums).Num() : 0);
#endif
}

void AFortGameStateAthena::AddPlayerStateIndicatorToGameMemberInfo(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !PlayerState || !HasGameMemberInfoArray())
    {
        return;
    }
    const FUniqueNetIdRepl& UniqueId = GetGameMemberUniqueId(PlayerState);
    if (!UniqueId.IsValid())
    {
        return;
    }
    FGameMemberInfoArray& MemberInfo = GameMemberInfoArray;
    TStructArray<FGameMemberInfo>& Members = MemberInfo.Members;
    const FString Id = UniqueId.ToString();
    for (int32_t Index = 0; Index < Members.Num(); ++Index)
    {
        const FUniqueNetIdRepl& MemberUniqueId = Members[Index].MemberUniqueId;
        if (MemberUniqueId.ToString().Equals(Id))
        {
            return;
        }
    }
    FGameMemberInfo& Member = Members.AddDefaulted();
    Member.SquadId = 0;
    Member.TeamIndex = 0;
    FUniqueNetIdRepl::StaticStruct()->CopyScriptStruct(&Member.MemberUniqueId, &UniqueId);
    MemberInfo.MarkItemDirty(Member);
    ForceNetUpdate();
#endif
}

void AFortGameStateAthena::RemovePlayerStateFromGameMemberInfo(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !PlayerState || !HasGameMemberInfoArray() || !GetGameMemberUniqueId(PlayerState).IsValid()
        || !Finder::ResolveGameMemberRemovedLive(FGameMemberInfoArray::OwningGameStateOffset()))
    {
        return;
    }
    FGameMemberInfoArray& MemberInfo = GameMemberInfoArray;
    if (static_cast<AFortGameStateAthena*>(MemberInfo.OwningGameState) != this)
    {
        return;
    }
    TStructArray<FGameMemberInfo>& Members = MemberInfo.Members;
    const FString Id = GetGameMemberUniqueId(PlayerState).ToString();
    int32_t Removed = 0;
    for (int32_t Index = Members.Num() - 1; Index >= 0; --Index)
    {
        FGameMemberInfo& Member = Members[Index];
        const FUniqueNetIdRepl& MemberUniqueId = Member.MemberUniqueId;
        if (MemberUniqueId.ToString() != Id)
        {
            continue;
        }
        void* DeltaParams[2] = { nullptr, &MemberInfo };
        Natives::FGameMemberInfo_PreReplicatedRemove(&Member, Natives::bGameMemberInfoTakesDeltaParams ? static_cast<void*>(DeltaParams) : &MemberInfo);
        Members.RemoveAt(Index);
        ++Removed;
    }
    if (Removed > 0)
    {
        MemberInfo.MarkArrayDirty();
        ForceNetUpdate();
    }
#endif
}

void AFortGameStateAthena::AddActiveTeamNum(uint8_t TeamNum)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || TeamNum == 0 || !HasActiveTeamNums())
    {
        return;
    }
    TArray<uint8_t>& TeamNums = ActiveTeamNums;
    int32_t Index = 0;
    while (Index < TeamNums.Num() && TeamNums[Index] < TeamNum)
    {
        ++Index;
    }
    if (Index == TeamNums.Num() || TeamNums[Index] != TeamNum)
    {
        TeamNums.Insert(TeamNum, Index);
    }
#endif
}

bool AFortGameStateAthena::HasStreamedAdditionalPlaylistLevels() const
{
    UFortPlaylistAthena* Playlist = HasCurrentPlaylist() && UFortPlaylist::HasAdditionalLevels() && HasAdditionalPlaylistLevelsStreamed() ? GetCurrentPlaylist() : nullptr;
    if (!Playlist)
    {
        return true;
    }
    // Counted, not matched by name: the name each streamed level is listed under is the game's to choose. 12.00's
    // elements are FAdditionalLevelStreamed (FName, bIsServerOnly; 12 bytes), so only Num() is read.
    const TArray<FName>& Streamed = AdditionalPlaylistLevelsStreamed;
    return Streamed.Num() >= Playlist->GetAdditionalLevelPackageNames().Num() + Playlist->GetAdditionalLevelServerOnlyPackageNames().Num();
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
    const TArray<FString> ServerOnlyPackageNames = Playlist->GetAdditionalLevelServerOnlyPackageNames();
    if (PackageNames.Num() + ServerOnlyPackageNames.Num() > 0 && !Natives::AFortGameState_StartStreamingAdditionalPlaylistLevel)
    {
        UE_LOG(LogFortGameStateAthena, Error, TEXT("PLAYLIST: AFortGameState::StartStreamingAdditionalPlaylistLevel wasn't found, so %s's %d additional levels don't stream in"),
            *Playlist->PlaylistNameText(), PackageNames.Num() + ServerOnlyPackageNames.Num());
        return;
    }
    const TArray<UFortSharedAssetList*> ConditionalLists = Playlist->GetConditionalAssetLists();
    for (UFortSharedAssetList* List : ConditionalLists)
    {
        UE_LOG(LogFortGameStateAthena, Log, TEXT("PLAYLIST: %s's conditional assets %s are brought by the runtime options' flags"), *Playlist->PlaylistNameText(), *List->GetName());
    }
    for (const FString& PackageName : PackageNames)
    {
        Natives::AFortGameState_StartStreamingAdditionalPlaylistLevel(reinterpret_cast<AFortGameState*>(this), FName(*PackageName), false);
    }
    // 12.00+: the henchmen's levels (BP_MANG_Spawner, patrol paths) are server-only; the flag keeps them out of the
    // clients' streaming.
    for (const FString& PackageName : ServerOnlyPackageNames)
    {
        Natives::AFortGameState_StartStreamingAdditionalPlaylistLevel(reinterpret_cast<AFortGameState*>(this), FName(*PackageName), true);
    }
    if (ServerOnlyPackageNames.Num() > 0)
    {
        UE_LOG(LogFortGameStateAthena, Log, TEXT("PLAYLIST: %s streams %d additional levels and %d server-only ones"), *Playlist->PlaylistNameText(), PackageNames.Num(), ServerOnlyPackageNames.Num());
        // Their BP_MANG_Spawners wait for the navigation's initial lock, which the match's start releases. On a match
        // that started before its playlist came, a release that was missed is done now.
        static const FName InProgress(L"InProgress");
        AFortGameModeAthena* GameMode = AthenaGameModeOf(this);
        const bool bMatchStarted = GameMode && AGameMode::MatchStateOffset() >= 0 && GameMode->MatchState == InProgress;
        UAthenaNavSystem::RemoveNavigationLocks(GetWorld(), bMatchStarted, L"as the server-only levels stream");
    }
    // 11.00+ Creative: CP_Island_GroupMaster's AthenaNavSystemConfigOverride makes a new navigation system as the level
    // comes in (UAthenaNavSystem::SpawnMissingInvokerNavigationData). The playlist's streaming levels tell when they are shown,
    // as they tell Epic's AFortGameState::OnFinishedShowingAdditionalPlaylistLevel (bound by StartStreamingAdditionalPlaylistLevel,
    // CL-9603448 0x16FD2A0; the handler 0x16F1DF0 only broadcasts once all are shown). The same moment binds the hub's
    // island spaces' default loads (UFortLevelSaveComponent::BindRestrictedPlotDefaults, 10.40+): CP_Island_GroupMaster's
    // FortHubVolume and featured island spaces have begun their loads by then.
    const bool bCreative = UFortPlaylistAthena::HasEnableCreativeMode() && Playlist->bEnableCreativeMode;
    UClass* const AthenaNavSystemClass = bCreative ? FindObject<UClass>(nullptr, L"/Script/FortniteGame.AthenaNavSystem") : nullptr;
    const bool bInvokerNavigation = AthenaNavSystemClass && AthenaNavSystemClass->FindPropertyByName(FName(L"bSupportRuntimeNavmeshDisabling", FNAME_Find));
    if (!bCreative || !(bInvokerNavigation || UFortLevelSaveComponent::HasCuratedHub()) || !Finder::ResolveClassFunctionMap())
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
            if (!Package.IsEmpty() && (PackageName.IsEmpty() || Package.StartsWith(*PackageName, ESearchCase::CaseSensitive)))
            {
                Streaming->OnLevelShown.AddUniqueDynamic(this, AdditionalPlaylistLevelShownHandler->GetFName());
                ++Bound;
                break;
            }
        }
    }
    UE_LOG(LogFortGameStateAthena, Log, TEXT("Creative: %d of %s's %d levels tell the navigation system and the hub's island spaces when they are shown"), Bound, *Playlist->PlaylistNameText(), PackageNames.Num());
#endif
}

int32_t AFortGameStateAthena::StreamBossLevels(int32_t& OutThere)
{
    OutThere = 0;
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    if (!World || Role != ROLE_Authority || !UFortPlaylist::HasAdditionalLevelsServerOnly() || !Natives::AFortGameState_StartStreamingAdditionalPlaylistLevel)
    {
        return 0;
    }
    const UFortPlaylistAthena* const Solo = LoadObject<UFortPlaylistAthena>(nullptr, L"/Game/Athena/Playlists/Playlist_DefaultSolo.Playlist_DefaultSolo");
    int32_t Streamed = 0;
    for (const FString& PackageName : Solo ? Solo->GetAdditionalLevelServerOnlyPackageNames() : TArray<FString>())
    {
        // The levels' coordinates are the island's, whose name theirs start with (Apollo_Terrain, Apollo_POI_Agency_MANG).
        int32_t Slash = INDEX_NONE;
        PackageName.FindLastChar(L'/', Slash);
        const FString LevelName = PackageName.Mid(Slash + 1);
        int32_t Underscore = INDEX_NONE;
        if (!LevelName.Contains(TEXT("_MANG"), ESearchCase::CaseSensitive) || !LevelName.FindChar(L'_', Underscore) || !reinterpret_cast<UObject*>(World)->GetName().StartsWith(*LevelName.Left(Underscore), ESearchCase::CaseSensitive))
        {
            continue;
        }
        const bool bThere = static_cast<TArray<ULevelStreaming*>&>(World->StreamingLevels).ContainsByPredicate([&PackageName](const ULevelStreaming* Streaming)
        {
            return Streaming && Streaming->GetWorldAssetPackageFName().ToString().StartsWith(*PackageName, ESearchCase::IgnoreCase);
        });
        if (bThere)
        {
            ++OutThere;
            continue;
        }
        Natives::AFortGameState_StartStreamingAdditionalPlaylistLevel(reinterpret_cast<AFortGameState*>(this), FName(*PackageName), true);
        ++Streamed;
    }
    UE_LOG(LogFortGameStateAthena, Log, TEXT("PLAYLIST: %d of Solo's henchmen levels stream in for the bosses, %d are there"), Streamed, OutThere);
    return Streamed;
#else
    return 0;
#endif
}

void AFortGameStateAthena::OnAdditionalPlaylistLevelShown()
{
#if WITH_SERVER_CODE
    UAthenaNavSystem::SpawnMissingInvokerNavigationData(GetWorld());
    UFortLevelSaveComponent::BindRestrictedPlotDefaults(this);
    AFortCreativePortalManager::SpawnBattleRoyaleIsland(this);
#endif
}

DEFINE_FUNCTION(AFortGameStateAthena::execOnAdditionalPlaylistLevelShown)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortGameStateAthena*>(Context)->OnAdditionalPlaylistLevelShown();
    P_NATIVE_END;
}

bool AFortGameStateAthena::ShouldBlockBuilding(const AActor* ContextActor) const
{
#if WITH_SERVER_CODE
    if (Finder::ResolveShouldBlockBuildingLive(AFortAthenaMutator_BlockBuilding::AllowBuildingOffset()))
    {
        return CallVirtual<bool>(const_cast<AFortGameStateAthena*>(this), Natives::AFortGameStateAthena_ShouldBlockBuildingIndex, ContextActor);
    }
#endif
    return false;
}

bool AFortGameStateAthena::IsBlockingXP() const
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !Finder::ResolveMutatorIsBlockingXPLive())
    {
        return false;
    }
    // The special event's mutator can be in the game mode's list alone, as for ModifyNamedWeights.
    UClass* const MutatorClass = AFortAthenaMutator::StaticClass();
    const AFortGameModeAthena* const GameMode = AthenaGameModeOf(const_cast<AFortGameStateAthena*>(this));
    for (const TArray<UObject*>* List : { GetGameplayMutatorList(), GameMode ? GameMode->GetGameplayMutatorList() : nullptr })
    {
        for (int32_t Index = 0; List && Index < List->Num(); ++Index)
        {
            AFortAthenaMutator* const Mutator = (*List)[Index] && (*List)[Index]->IsA(MutatorClass) ? reinterpret_cast<AFortAthenaMutator*>((*List)[Index]) : nullptr;
            if (Mutator && (!AFortAthenaMutator::HasMutatorActive() || Mutator->bMutatorActive) && Mutator->FortGameStateAthena_IsBlockingXP())
            {
                return true;
            }
        }
    }
#endif
    return false;
}

void AFortGameStateAthena::OnPostEarnedKill(AFortPlayerStateAthena* KillerPlayerState)
{
#if WITH_SERVER_CODE
    const TArray<UObject*>* MutatorList = GetGameplayMutatorList();
    if (!KillerPlayerState || Role != ROLE_Authority || !MutatorList || !AFortAthenaMutator::HasOnPostEarnedKill())
    {
        return;
    }
    // The killer's controller (6.31), pawn (11.01, 11.10) or player state, as the build's mutators take it. Without one (6.31
    // and a player bot, whose stock AAIController has no team) Team Rumble's mutator scores the kill by Core's copy.
    AActor* const KillEarner = AFortAthenaMutator::GetKillEarner(KillerPlayerState);
    UClass* const TdmClass = AFortAthenaMutator_TDM::StaticClass();
    UClass* const TitaniumClass = AFortAthenaMutator_Titanium::StaticClass();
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
        if (KillEarner)
        {
            Mutator->FortGameStateAthena_OnPostEarnedKill(KillEarner);
        }
        else if (TdmClass && Mutators[Index]->IsA(TdmClass))
        {
            reinterpret_cast<AFortAthenaMutator_TDM*>(Mutator)->ScoreBotKill(this, KillerPlayerState);
        }
        // Rags to Riches overrides neither this slot nor a pawn death's. Epic most likely binds its elimination handler in the
        // one BeginPlay adds to OnAllAdditionalPlaylistLevelsLoadedDelegate (13.40 0x2081B10, game state +0x618), which is
        // the empty function in the build, so what it binds to can't be read.
        if (TitaniumClass && Mutators[Index]->IsA(TitaniumClass))
        {
            reinterpret_cast<AFortAthenaMutator_Titanium*>(Mutator)->OnPlayerEarnedElimination(KillerPlayerState);
        }
    }
    // Team Rumble's two scores, as its HUD shows them (team 2's, the other team's, of the eliminations that win). Nothing to
    // say in a match without its mutator.
    if (!bTeamScores)
    {
        return;
    }
    // Solo, duos and squads (bIsTwoTeamTDM off) have only the killer's team's own score and the high score below.
    UE_LOG(LogFortGameStateAthena, Log, TEXT("OnPostEarnedKill: %s (team %d) earned a kill; the mutators' team scores are %d and %d of %d"), *KillerPlayerState->GetPlayerName(),
        static_cast<int32_t>(static_cast<uint8_t>(KillerPlayerState->TeamIndex)), static_cast<int32_t>(MutatorGenericInt_0), static_cast<int32_t>(MutatorGenericInt_1),
        static_cast<int32_t>(MutatorGenericInt_2));
    // And the game mode's own ranking of that score, once its Tick has run (the best team's score and team). Only
    // AFortGameModeAthena::CheckWinConditionScoringBased writes them (12.61 0x19274E0, from the Tick's UpdateScoringLogic
    // 0x1967800), and it returns before that while IsEndGamePhaseAllowed (0x193DAD0) is false: before the safe zones'
    // phases, or while a special event's AFortAthenaMutator_SpecialEvent holds the end game back (bPreventEndGame,
    // PauseWinCondition; The Device on Playlist_Fritter_40). Team 0 is never a match team, so team 0 means not ranked yet.
    UWorld* World = HasCurrentHighScore() ? GetWorld() : nullptr;
    if (World)
    {
        const TWeakObjectPtr<AFortGameStateAthena> WeakThis(this);
        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis]
        {
            if (AFortGameStateAthena* GameState = WeakThis.Get())
            {
                if (GameState->CurrentHighScoreTeam == 0)
                {
                    UE_LOG(LogFortGameStateAthena, Log, TEXT("OnPostEarnedKill: the game mode's Tick hasn't ranked the teams (it waits until the end game is allowed, which a special event's mutator can hold back)"));
                }
                else
                {
                    UE_LOG(LogFortGameStateAthena, Log, TEXT("OnPostEarnedKill: the game mode's Tick has team %d best, with %d"), static_cast<int32_t>(GameState->CurrentHighScoreTeam), static_cast<int32_t>(GameState->CurrentHighScore));
                }
            }
        }));
    }
#endif
}

void AFortGameStateAthena::HookCallSites()
{
#if WITH_SERVER_CODE
    // The playlist timer's end (Team Rumble's, Payback's, Final Fight's...), stripped from 12.50 on.
    if (HasPlaylistTimer() && HasCurrentHighScore() && UFortPlaylistAthena::HasWinConditionType() && UFortPlaylistAthena::HasLastSafeZoneIndex() && FFortMutatorIterator::IsAvailable()
        && Finder::ResolvePlaylistTimerLive(reinterpret_cast<uintptr_t>(ResolveStartPlaylistTimer(static_cast<uint32_t>(Member_PlaylistEndTime.GetOffsetChecked()))),
            Member_PlaylistEndTime.GetOffsetChecked(), Member_CurrentHighScoreTeam.GetOffsetChecked(), PlaylistTimerSites))
    {
        Natives::AFortGameStateAthena_StartPlaylistInducedLastSafeZone = reinterpret_cast<decltype(Natives::AFortGameStateAthena_StartPlaylistInducedLastSafeZone)>(PlaylistTimerSites.StartPlaylistInducedLastSafeZone);
        Natives::AFortGameModeAthena_CheckWinConditionScoringBased = reinterpret_cast<decltype(Natives::AFortGameModeAthena_CheckWinConditionScoringBased)>(PlaylistTimerSites.CheckWinConditionScoringBased);
        Natives::AFortGameModeAthena_GrantVictoryToAllRemainingTeams = reinterpret_cast<decltype(Natives::AFortGameModeAthena_GrantVictoryToAllRemainingTeams)>(PlaylistTimerSites.GrantVictoryToAllRemainingTeams);
        Natives::AFortAthenaMutator_OnMutatorControlledWinConditionTimeExpiredIndex = PlaylistTimerSites.WinConditionTimeExpiredIndex;
        void (AFortGameStateAthena::*const Callback)() = &AFortGameStateAthena::OnServerPlaylistTimerLooped;
        Hooks::RedirectAddress(L"AFortGameStateAthena::StartPlaylistTimer -> OnServerPlaylistTimerLooped", PlaylistTimerSites.TimerLea, *reinterpret_cast<void* const*>(&Callback));
    }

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
        UE_LOG(LogFortGameStateAthena, Log, TEXT("Finder: AFortAthenaMutator_AI's character movement hand-over is %s on this build, left as it is"), !Sites.AddMutatorCall && !Sites.RemoveMutatorCall ? L"the build's own" : L"only half stripped");
        return;
    }
    Natives::UFortMovementComp_Character_ManagedTickIndex = Sites.ManagedTickIndexOffset;
    Hooks::RedirectCall(L"AFortGameStateAthena::AddManagedCharacterMovementComponent -> AFortAthenaMutator_AI::FortGameStateAthena_AddManagedCharacterMovementComponent", Sites.AddMutatorCall,
        reinterpret_cast<void*>(&AFortAthenaMutator_AI::AddManagedCharacterMovementComponentHK));
    Hooks::RedirectCall(L"AFortGameStateAthena::RemoveManagedCharacterMovementComponent -> AFortAthenaMutator_AI::FortGameStateAthena_RemoveManagedCharacterMovementComponent", Sites.RemoveMutatorCall,
        reinterpret_cast<void*>(&AFortAthenaMutator_AI::RemoveManagedCharacterMovementComponentHK));
#endif
}

static void (*SetSafeZoneTimerPausedNative)(AFortGameStateAthena* This, bool bShouldPause) = nullptr;

// 21.40's AFortGameStateAthena::SetSafeZoneTimerPaused (0x14903A840): the build's own body, then the line it lost.
static void SetSafeZoneTimerPausedCall(AFortGameStateAthena* GameState, bool bShouldPause)
{
    SetSafeZoneTimerPausedNative(GameState, bShouldPause);
    if (AFortSafeZoneIndicator* const Indicator = GameState->SafeZoneIndicator)
    {
        Indicator->OnSafeZoneTimerPauseChanged(GameState->SafeZonePauseTime >= 0.0f);
    }
}

void AFortGameStateAthena::HookSafeZoneTimerPause()
{
#if WITH_SERVER_CODE
    if (!HasSafeZoneIndicator() || !Member_SafeZonePauseTime.IsAvailable() || !Member_PlaylistEndTime.IsAvailable())
    {
        return;
    }
    // 16.00: SafeZonePauseTime = -1 is mov dword ptr [reg+12B8h], 0BF800000h in two functions, this one (0x42DEF16) and
    // EndPlay (0x3129241), which only its vtables hold. The game mode's SetSafeZonePaused (0x42B82A3) and its safe zone
    // update at the playlist's last zone (0x42CA1FD) call this one.
    const int32_t Offset = static_cast<int32_t>(Member_SafeZonePauseTime.GetOffsetChecked());
    const int32_t Pattern[] = { 0xC7, -1, Offset & 0xFF, (Offset >> 8) & 0xFF, (Offset >> 16) & 0xFF, (Offset >> 24) & 0xFF, 0x00, 0x00, 0x80, 0xBF };
    TArray<uintptr_t> Functions;
    for (uintptr_t Site = Finder::FindBytes(Finder::TextBegin(), Finder::TextEnd(), Pattern, std::size(Pattern)); Site;
         Site = Finder::FindBytes(Site + 1, Finder::TextEnd(), Pattern, std::size(Pattern)))
    {
        const uintptr_t Function = Finder::FunctionStart(Site);
        if (Function && !Functions.Contains(Function) && Finder::ReadsMemberAt(Function, static_cast<int32_t>(Member_PlaylistEndTime.GetOffsetChecked()))
            && Finder::ReadOnlySlotsHolding(Function).empty() && !Finder::CallsTo(Function, true).empty())
        {
            Functions.Add(Function);
        }
    }
    // 16.30 (CL-16163563) splits EndPlay: the part with the store (0x1AE3FF4) is called by the vtables' one (0x1AE4524) alone.
    for (int32_t Index = Functions.Num() - 1; Index >= 0 && Functions.Num() > 1; --Index)
    {
        const std::vector<uintptr_t> Calls = Finder::CallsTo(Functions[Index], true);
        const uintptr_t Caller = Calls.size() == 1 ? Finder::FunctionStart(Calls[0]) : 0;
        if (Caller && !Finder::ReadOnlySlotsHolding(Caller).empty())
        {
            Functions.RemoveAt(Index);
        }
    }
    if (Functions.Num() != 1)
    {
        UE_LOG(LogFortGameStateAthena, Warning, TEXT("Finder: AFortGameStateAthena::SetSafeZoneTimerPaused not found (%d functions fit), a paused storm goes on"), Functions.Num());
        return;
    }
    SetSafeZoneTimerPausedNative = reinterpret_cast<decltype(SetSafeZoneTimerPausedNative)>(Functions[0]);
    for (const uintptr_t Call : Finder::CallsTo(Functions[0], true))
    {
        Hooks::RedirectCall(L"AFortGameStateAthena::SetSafeZoneTimerPaused", reinterpret_cast<uint8_t*>(Call), reinterpret_cast<void*>(&SetSafeZoneTimerPausedCall));
    }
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
