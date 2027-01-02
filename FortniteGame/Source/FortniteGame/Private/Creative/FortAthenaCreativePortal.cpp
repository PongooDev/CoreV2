#include "pch.h"
#include "Creative/FortAthenaCreativePortal.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Creative/FortCreativeMoveTool.h"
#include "Creative/FortCreativePortalManager.h"
#include "Creative/FortLevelSaveComponent.h"
#include "Creative/FortVolume.h"
#include "Configuration.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "GameplayTagContainer.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Natives.h"
#include "Online/FortMcpProfileCreative.h"
#include "Pawns/FortPlayerPawn.h"
#include "PlaysetLevelStreamComponent.h"
#include "Player/FortPlayerState.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCreative, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortCreative)

// Core's HandleClientVolumeChanged, added to the class by HookNatives (null where the build has no OnClientExitVolume).
static UFunction* HandleClientVolumeChangedFunction = nullptr;
// Whether AFortCreativePortalManager::ReleasePortal's stripped call of the rift's own ReleasePortal is Core's (HookNatives).
static bool bReleasePortalCallRestored = false;
// The rifts whose owner picked a published island by its code (LoadPlotFromMnemonicForUser): its volume has no LoadedPlot,
// and bIsPublishedPortal is for the rifts nobody owns.
static TArray<TWeakObjectPtr<AFortAthenaCreativePortal>> PortalsWithIslandFromMnemonic;

static void FinishTeleportPlayer(AFortAthenaCreativePortal* Portal, AFortPlayerPawn* PlayerPawn, const FVector& Location, const FRotator& Rotation);
static void FinishTeleportToLinkedVolume(AFortAthenaCreativePortal* Portal, AFortPlayerPawn* PlayerPawn, AFortVolume* Volume, const FVector& Location, const FRotator& Rotation, bool bInAir, const wchar_t* What);

// Over the middle of the island, to fall onto it as from a rift: the last of LinkedVolumeSpawn's places, and where a
// rift sends a pawn its island start couldn't take (FinishTeleportToLinkedVolume).
static bool LinkedVolumeAirSpawn(AFortVolume* Volume, FVector& OutLocation, FRotator& OutRotation, const wchar_t*& OutWhat, bool& bOutInAir)
{
    FVector Origin;
    FVector Extent;
    Volume->GetActorBounds(false, Origin, Extent);
    if (Extent.X <= 0.0f || Extent.Y <= 0.0f)
    {
        return false;
    }
    OutLocation = FVector(Origin.X, Origin.Y, Origin.Z + Extent.Z);
    OutRotation = FRotator(0.0f, 0.0f, 0.0f);
    OutWhat = L"the air over it";
    bOutInAir = true;
    return true;
}

// The island's spawn the rift sends a pawn to: from 7.10 a Player Spawner set as an island start (#485: the start
// the game's own respawn place gives a player on the island outside a game, AFortVolume::FindIslandStart), else
// (bUseSpawnTags) its Creative.Island.Spawn start, else any start of the island, else over the middle of the volume.
static bool LinkedVolumeSpawn(AFortVolume* Volume, bool bUseSpawnTags, const FVector& From, FVector& OutLocation, FRotator& OutRotation, const wchar_t*& OutWhat, bool& bOutInAir)
{
    bOutInAir = false;
    AFortPlayerStartCreative* Start = Volume->FindIslandStart();
    OutWhat = Start ? L"its island start" : L"its spawn";
    if (!Start && bUseSpawnTags)
    {
        Start = Volume->FindPlayerStart(L"Creative.Island.Spawn", From);
    }
    // The Battle Royale map's island takes in Battle Lab's platform, whose starts are the way in, not the island.
    if (!Start && !AFortCreativePortalManager::IsBattleRoyaleIsland(Volume))
    {
        Start = Volume->FindPlayerStart(nullptr, From);
    }
    if (Start)
    {
        const FTransform Transform = Start->GetTransform();
        OutLocation = Transform.GetLocation();
        OutRotation = FRotator(0.0f, Transform.Rotation.Rotator().Yaw, 0.0f);
        return true;
    }
    return LinkedVolumeAirSpawn(Volume, OutLocation, OutRotation, OutWhat, bOutInAir);
}

// The rift's skydive (#497): Abilities.Generic.Rift.Trigger, the event GA_Rift_Athena_Skydive triggers on (granted
// with GAS_DefaultPlayer), as BGA_IslandPortal sends it to a pawn it puts in the air (its NotifyTeleportedPlayerPawn
// with StartSkydiving, TeleportToLobbyIsland, a vehicle's passengers).
static void TriggerRiftSkydive(AFortPlayerPawn* PlayerPawn)
{
    static UFunction* Send = FindObject<UFunction>(nullptr, L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary:SendGameplayEventToActor");
    static UClass* LibraryClass = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary");
    UObject* Library = LibraryClass ? LibraryClass->GetDefaultObject() : nullptr;
    const FName TagName(L"Abilities.Generic.Rift.Trigger", FNAME_Find);
    Reflection::FParams Event(Send, true);
    if (!Library || TagName.IsNone() || !Event.Set(L"Actor", reinterpret_cast<AActor*>(PlayerPawn)) || !Event.Set(L"EventTag", FGameplayTag{ TagName }) || !Event.Call(Library))
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: the rift's skydive wasn't triggered (%s)"), TagName.IsNone() ? L"no Abilities.Generic.Rift.Trigger tag" : L"no SendGameplayEventToActor");
    }
}

static UFortLevelSaveComponent* GetLevelSaveComponent(const AFortAthenaCreativePortal* Portal)
{
    AFortVolume* Volume = Portal->LinkedVolume;
    return UFortLevelSaveComponent::GetForVolume(reinterpret_cast<AActor*>(Volume));
}

void AFortAthenaCreativePortal::RefreshPortal()
{
    if (Natives::AFortAthenaCreativePortal_RefreshPortal)
    {
        Natives::AFortAthenaCreativePortal_RefreshPortal(this);
    }
}

static void SetOwningPlayerState(AFortAthenaCreativePortal* Portal, AFortPlayerState* NewOwner)
{
    // A replicated, RepNotify member (OnRep_OwningPlayerState: the rift's name plate and who may use it). The server
    // calls its own OnRep as Epic's server code does after setting one.
    if (AFortAthenaCreativePortal::HasOwningPlayerState())
    {
        Portal->OwningPlayerState = NewOwner;
        if (UFunction* OnRep = AFortAthenaCreativePortal::FindStaticFunction_OnRep_OwningPlayerState())
        {
            Reflection::FParams Params(OnRep, true);
            Params.Call(Portal);
        }
    }
    // 7.10: the owner's id (OnRep_OwningPlayer), copied through the build's own struct. No owner leaves it as it is:
    // ReleasePortal clears it.
    else if (AFortAthenaCreativePortal::HasOwningPlayer() && NewOwner)
    {
        UScriptStruct* NetIdStruct = FUniqueNetIdRepl::StaticStruct();
        const FUniqueNetIdRepl& Id = reinterpret_cast<APlayerState*>(NewOwner)->UniqueId;
        if (!NetIdStruct || !Id.IsValid())
        {
            UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s gets no owner: %s"), *Portal->GetName(), !NetIdStruct ? L"FUniqueNetIdRepl wasn't found" : L"the player has no id");
            return;
        }
        NetIdStruct->CopyScriptStruct(&static_cast<FUniqueNetIdRepl&>(Portal->OwningPlayer), &Id);
        if (UFunction* OnRep = AFortAthenaCreativePortal::FindStaticFunction_OnRep_OwningPlayer())
        {
            Reflection::FParams Params(OnRep, true);
            Params.Call(Portal);
        }
    }
    Portal->ForceNetUpdate();
}

void AFortAthenaCreativePortal::SetIsPublishedPortal(bool bInIsPublishedPortal)
{
#if WITH_SERVER_CODE
    if (!Member_bIsPublishedPortal.IsAvailable() || bIsPublishedPortal == bInIsPublishedPortal)
    {
        return;
    }
    bIsPublishedPortal = bInIsPublishedPortal;
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s %s"), *GetName(), bInIsPublishedPortal ? L"shows a published island (its code entry screen is offered)" : L"no longer shows a published island");
    // OnRep_PublishedPortal (12.21 0x17E8200) sends CuratedPortalChanged, where BGA_IslandPortal updates its base and screen.
    if (UFunction* OnRep = FindStaticFunction_OnRep_PublishedPortal())
    {
        Reflection::FParams Params(OnRep, true);
        Params.Call(this);
    }
    ForceNetUpdate();
#endif
}

bool AFortAthenaCreativePortal::ServerOnInteractWithIslandPortal(const AFortPlayerPawn* InteractingPawn)
{
    // A BlueprintImplementableEvent, as NotifyTeleportedPlayerPawn: the rift Blueprint's own, found by name as Epic's thunk
    // does. The class's own UFunction has no script and runs nothing.
    UFunction* const Event = FindStaticFunction_ServerOnInteractWithIslandPortal();
    UFunction* const Function = Event ? FindFunction(Event->GetFName()) : nullptr;
    Reflection::FParams Params(Function, true);
    return Function && Params.Set(L"InteractingPawn", const_cast<AFortPlayerPawn*>(InteractingPawn)) && Params.Call(this);
}

bool AFortAthenaCreativePortal::HasOwner() const
{
    if (Member_OwningPlayerState.IsAvailable())
    {
        return static_cast<AFortPlayerState*>(OwningPlayerState) != nullptr;
    }
    return Member_OwningPlayer.IsAvailable() && static_cast<const FUniqueNetIdRepl&>(OwningPlayer).IsValid();
}

bool AFortAthenaCreativePortal::IsOwnedBy(const AFortPlayerState* PlayerState) const
{
    if (!PlayerState)
    {
        return false;
    }
    if (Member_OwningPlayerState.IsAvailable())
    {
        return static_cast<AFortPlayerState*>(OwningPlayerState) == PlayerState;
    }
    if (!Member_OwningPlayer.IsAvailable())
    {
        return false;
    }
    const FUniqueNetIdRepl& Owner = OwningPlayer;
    const FUniqueNetIdRepl& Id = reinterpret_cast<const APlayerState*>(PlayerState)->UniqueId;
    return Owner.IsValid() && Id.IsValid() && Owner.ToString().Equals(Id.ToString());
}

void AFortAthenaCreativePortal::NotifyTeleportedPlayerPawn(AFortPlayerPawn* PlayerPawn)
{
    // The rift's Blueprint event: its teleport effects and the quest update.
    UFunction* const Event = FindStaticFunction_NotifyTeleportedPlayerPawn();
    UFunction* const Function = Event ? FindFunction(Event->GetFName()) : nullptr;
    Reflection::FParams Params(Function, true);
    if (Function && Params.Set(L"PlayerPawn", PlayerPawn))
    {
        Params.Call(this);
    }
}

void AFortAthenaCreativePortal::TeleportPlayer(AFortPlayerPawn* PlayerPawn, const FRotator& TeleportRotation)
{
#if WITH_SERVER_CODE
    // To the rift's destination: its DestinationActor, else its TeleportLocation.
    if (!PlayerPawn || Role != ROLE_Authority)
    {
        return;
    }
    AActor* Destination = DestinationActor;
    const FVector Location = Destination ? Destination->GetTransform().GetLocation() : static_cast<FVector>(TeleportLocation);
    if (!Destination && Location.X == 0.0f && Location.Y == 0.0f && Location.Z == 0.0f)
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s has no destination actor or linked volume"), *GetName());
        return;
    }
    // A far destination goes through the travel screen, as TeleportPlayerToLinkedVolume's (#825). BGA_IslandPortal checks
    // the controller's bDelayedTeleporting before its EndSkydiving and TeleportPlayer, and the pawn's two capsule overlaps
    // reach it in the same frame: done at once, the second overlap's EndSkydiving and teleport ran after the first one's
    // arrival (10.40 log: two "through BGA_IslandPortal_28" lines in one ms, the server's next move check "server mode
    // 3/0", Falling), so a Battle Royale rift's traveller fell instead of skydiving. NotifyTeleportedPlayerPawn's skydive
    // (StartSkydiving: BeginSkydiving(false), Abilities.Generic.Rift.Trigger) now comes once, on arrival.
    AController* Controller = reinterpret_cast<APawn*>(PlayerPawn)->Controller;
    AFortPlayerControllerAthena* PlayerController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller));
    const FVector From = reinterpret_cast<AActor*>(PlayerPawn)->GetTransform().GetLocation();
    const float MaxInstant = Member_MaxInstantTeleportDistance.IsAvailable() ? static_cast<float>(MaxInstantTeleportDistance) : 0.0f;
    const float DistanceSquared2D = (Location.X - From.X) * (Location.X - From.X) + (Location.Y - From.Y) * (Location.Y - From.Y);
    if (PlayerController && DistanceSquared2D > MaxInstant * MaxInstant)
    {
        if (PlayerController->IsDelayedTeleporting())
        {
            return;
        }
        if (PlayerController->StartDelayedTeleport(Location, TeleportRotation, L"CreativePortal", PlayerController->GetClientIslandTravelText()))
        {
            const TWeakObjectPtr<AFortAthenaCreativePortal> WeakThis(this);
            const TWeakObjectPtr<AFortPlayerPawn> WeakPawn(PlayerPawn);
            PlayerController->FinishDelayedTeleportWhenReady(
                [WeakThis, WeakPawn](AFortPlayerControllerAthena* Ready, const FVector& ReadyLocation, const FRotator& ReadyRotation)
                {
                    AFortAthenaCreativePortal* Portal = WeakThis.Get();
                    AFortPlayerPawn* Pawn = WeakPawn.Get();
                    if (Portal && Pawn && reinterpret_cast<APawn*>(Pawn)->Controller == reinterpret_cast<AController*>(Ready))
                    {
                        FinishTeleportPlayer(Portal, Pawn, ReadyLocation, ReadyRotation);
                    }
                });
            return;
        }
    }
    FinishTeleportPlayer(this, PlayerPawn, Location, TeleportRotation);
#endif
}

// The end of TeleportPlayer, at once or once the travel screen is up: the move, then OnPlayerPawnTeleported.
static void FinishTeleportPlayer(AFortAthenaCreativePortal* Portal, AFortPlayerPawn* PlayerPawn, const FVector& Location, const FRotator& Rotation)
{
#if WITH_SERVER_CODE
    AActor* PawnActor = reinterpret_cast<AActor*>(PlayerPawn);
    if (PawnActor->TeleportTo(Location, Rotation))
    {
        Portal->OnPlayerPawnTeleported(PlayerPawn);
    }
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s through %s to (%.0f, %.0f, %.0f)"), *PawnActor->GetName(), *Portal->GetName(), Location.X, Location.Y, Location.Z);
#endif
}

void AFortAthenaCreativePortal::OnPlayerPawnTeleported(AFortPlayerPawn* PlayerPawn)
{
    // 7.20's OnPlayerPawnTeleported (intact, 0xCAA200; 10.40 0x1174D00) takes the pawn off the rift's TeleportingPawns and
    // calls the Blueprint's NotifyTeleportedPlayerPawn (the exit effects, the quest, StartSkydiving's skydive); 7.00 and
    // 7.10 have only the event.
    if (UFunction* OnTeleported = FindStaticFunction_OnPlayerPawnTeleported())
    {
        Reflection::FParams Params(OnTeleported, true);
        if (Params.Set(L"PlayerPawn", PlayerPawn))
        {
            Params.Call(this);
        }
        return;
    }
    NotifyTeleportedPlayerPawn(PlayerPawn);
}

void AFortAthenaCreativePortal::TeleportPlayerToLinkedVolume(AFortPlayerPawn* PlayerPawn, bool bUseSpawnTags)
{
#if WITH_SERVER_CODE
    AFortVolume* Volume = LinkedVolume;
    if (!PlayerPawn || !Volume || Role != ROLE_Authority)
    {
        return;
    }
    AActor* PawnActor = reinterpret_cast<AActor*>(PlayerPawn);
    FVector Location;
    FRotator Rotation;
    const wchar_t* What = L"";
    bool bInAir = false;
    if (!LinkedVolumeSpawn(Volume, bUseSpawnTags, GetTransform().GetLocation(), Location, Rotation, What, bInAir))
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s has no spawn on its island %s"), *GetName(), *Volume->GetName());
        return;
    }
    // A far island goes through the travel screen (#497), as TeleportVehicle sends a vehicle's players (7.20 0xCB26E0):
    // further than MaxInstantTeleportDistance (in 2D), the destination is stored, the client hears
    // ClientStartRespawnPreparation (CreativePortal, ClientIslandTravelText) and the pawn moves once it is ready.
    AController* Controller = reinterpret_cast<APawn*>(PlayerPawn)->Controller;
    AFortPlayerControllerAthena* PlayerController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller));
    const FVector From = PawnActor->GetTransform().GetLocation();
    const float MaxInstant = Member_MaxInstantTeleportDistance.IsAvailable() ? static_cast<float>(MaxInstantTeleportDistance) : 0.0f;
    const float DistanceSquared2D = (Location.X - From.X) * (Location.X - From.X) + (Location.Y - From.Y) * (Location.Y - From.Y);
    if (PlayerController && DistanceSquared2D > MaxInstant * MaxInstant)
    {
        // Already on the way: the Blueprint holds the player off its rifts meanwhile (bDelayedTeleporting).
        if (PlayerController->IsDelayedTeleporting())
        {
            return;
        }
        if (PlayerController->StartDelayedTeleport(Location, Rotation, L"CreativePortal", PlayerController->GetClientIslandTravelText()))
        {
            const TWeakObjectPtr<AFortAthenaCreativePortal> WeakThis(this);
            const TWeakObjectPtr<AFortPlayerPawn> WeakPawn(PlayerPawn);
            const TWeakObjectPtr<AFortVolume> WeakVolume(Volume);
            PlayerController->FinishDelayedTeleportWhenReady(
                [WeakThis, WeakPawn, WeakVolume, bInAir, What](AFortPlayerControllerAthena* Ready, const FVector& ReadyLocation, const FRotator& ReadyRotation)
                {
                    AFortAthenaCreativePortal* Portal = WeakThis.Get();
                    AFortPlayerPawn* Pawn = WeakPawn.Get();
                    AFortVolume* Island = WeakVolume.Get();
                    if (Portal && Pawn && Island && reinterpret_cast<APawn*>(Pawn)->Controller == reinterpret_cast<AController*>(Ready))
                    {
                        FinishTeleportToLinkedVolume(Portal, Pawn, Island, ReadyLocation, ReadyRotation, bInAir, What);
                    }
                });
            return;
        }
    }
    FinishTeleportToLinkedVolume(this, PlayerPawn, Volume, Location, Rotation, bInAir, What);
#endif
}

// The end of TeleportPlayerToLinkedVolume, at once or once the travel screen is up: the pawn onto the island, its
// link to it, the rift's skydive for an arrival in the air (bInAir) and OnPlayerPawnTeleported.
static void FinishTeleportToLinkedVolume(AFortAthenaCreativePortal* Portal, AFortPlayerPawn* PlayerPawn, AFortVolume* Volume, const FVector& Location, const FRotator& Rotation, bool bInAir, const wchar_t* What)
{
#if WITH_SERVER_CODE
    AActor* PawnActor = reinterpret_cast<AActor*>(PlayerPawn);
    bool bTeleported = PawnActor->TeleportTo(Location, Rotation);
    FVector Arrival = Location;
    if (!bTeleported && !bInAir)
    {
        // The start's spot has no room for the pawn (TeleportTo's FindTeleportSpot failed): the rift used to leave the
        // player where they stood after the travel screen (#1046, 12.10: five tries at an island start at Z -2572, the
        // pawn still in the hub). Epic's start pick skips a start it can't claim for the pawn (AFortPlayerStartCreative::
        // Claim, 7.20 0x1084E40, its spot check 0x1084900); that check isn't reachable here, so the pawn goes on to the
        // pick's last place, the air over the island, and falls onto it as from a rift.
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s has no room at %s (%.0f, %.0f, %.0f) on the island %s"), *PawnActor->GetName(), What, Location.X, Location.Y, Location.Z,
            *Volume->GetName());
        FRotator AirRotation;
        if (LinkedVolumeAirSpawn(Volume, Arrival, AirRotation, What, bInAir))
        {
            bTeleported = PawnActor->TeleportTo(Arrival, Rotation);
        }
    }
    if (bTeleported)
    {
        // The player is on this island now (#485): their controller's CreativePlotLinkedVolume, through the game's own
        // setter, whose server calls with an island 7.00 to 7.20 strip. It ties them to the island's state (their
        // OnMinigameVolumeStateChanged) and counts them on its rifts (CurrentPopulation counts the controllers linked
        // to a rift's island); the hub takes the link back (ServerTeleportToPlaygroundLobbyIsland).
        AController* Controller = reinterpret_cast<APawn*>(PlayerPawn)->Controller;
        if (AFortPlayerControllerAthena* PlayerController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller)))
        {
            PlayerController->SetCreativePlotLinkedVolume(Volume);
        }
        // No Player Spawner or start to land on: the pawn is in the air over the island, and falls as from a rift (#497).
        if (bInAir)
        {
            TriggerRiftSkydive(PlayerPawn);
        }
        Portal->OnPlayerPawnTeleported(PlayerPawn);
    }
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s through %s onto the island %s at %s (%.0f, %.0f, %.0f)%s"), *PawnActor->GetName(), *Portal->GetName(), *Volume->GetName(),
        What, Arrival.X, Arrival.Y, Arrival.Z, bTeleported ? L"" : L": the teleport failed, the pawn stays where it was");
#endif
}

// Core's: the players on the rift's island (the volume manager's; the rift's owner left out with bOwnerStays) go back
// to the hub through the build's own ServerTeleportToPlaygroundLobbyIsland, before the island they stand on is cleared
// for another one.
static void ReturnIslandPlayersToHub(AFortAthenaCreativePortal* Portal, bool bOwnerStays, const wchar_t* Why)
{
#if WITH_SERVER_CODE
    AFortVolume* Island = Portal->LinkedVolume;
    AFortVolumeManager* VolumeManager = Island && Portal->Role == ROLE_Authority ? AFortVolumeManager::Get(Portal) : nullptr;
    const TArray<AController*> Players = VolumeManager ? VolumeManager->GetAllPlayersInVolume(Island) : TArray<AController*>();
    for (AController* Controller : Players)
    {
        AFortPlayerControllerAthena* Player = Controller && !Controller->IsPendingKill() ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller)) : nullptr;
        APlayerState* State = Player ? static_cast<APlayerState*>(Controller->PlayerState) : nullptr;
        // What their phone holds goes first. The held copy is an actor of the island and in its record (10.40 0x1410BC0
        // skips no preview), and a cut original stays in it: the save that follows kept both, while the trip only starts
        // here.
        AFortPawn* const Pawn = Player ? static_cast<AFortPawn*>(Player->MyFortPawn) : nullptr;
        if (AFortCreativeMoveTool* const Phone = Pawn ? Cast<AFortCreativeMoveTool>(static_cast<UObject*>(static_cast<AFortWeapon*>(Pawn->CurrentWeapon))) : nullptr)
        {
            Phone->CancelMovement();
        }
        if (!State || State->IsPendingKill() || (bOwnerStays && Portal->IsOwnedBy(reinterpret_cast<const AFortPlayerState*>(State))))
        {
            continue;
        }
        UE_LOG(LogFortCreative, Log, TEXT("Creative: %s leaves the island %s for the hub: %s"), *State->GetPlayerName(), *Island->GetName(), Why);
        Player->ServerTeleportToPlaygroundLobbyIsland_Implementation();
    }
#endif
}

static void SetIslandFromMnemonic(AFortAthenaCreativePortal* Portal, bool bFromMnemonic)
{
    for (int32_t Index = PortalsWithIslandFromMnemonic.Num() - 1; Index >= 0; --Index)
    {
        const AFortAthenaCreativePortal* const Other = PortalsWithIslandFromMnemonic[Index].Get();
        if (!Other || Other == Portal)
        {
            PortalsWithIslandFromMnemonic.RemoveAt(Index);
        }
    }
    if (bFromMnemonic)
    {
        PortalsWithIslandFromMnemonic.Add(TWeakObjectPtr<AFortAthenaCreativePortal>(Portal));
    }
}

bool AFortAthenaCreativePortal::HasIslandFromMnemonic() const
{
    for (const TWeakObjectPtr<AFortAthenaCreativePortal>& Portal : PortalsWithIslandFromMnemonic)
    {
        if (Portal.Get() == this)
        {
            return true;
        }
    }
    return false;
}

void AFortAthenaCreativePortal::LoadPlotForUser(const FUniqueNetIdRepl& UserId, UFortCreativeRealEstatePlotItem* PlotItem)
{
#if WITH_SERVER_CODE
    // ServerLoadPlotForPortal_Implementation checked the rift is the player's (or no one's), found PlotItem in their
    // creative profile and calls this with their id; after it, it saves the plot as their last used one
    // (SetLastUsedCreativePlot, McpDedicatedServerCommandUrl). The rift is theirs from now, and its island loads.
    UFortLevelSaveComponent* SaveComponent = GetLevelSaveComponent(this);
    if (!SaveComponent || Role != ROLE_Authority)
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s can't load %s's island: %s"), *GetName(), *UserId.ToString(),
            !static_cast<AFortVolume*>(LinkedVolume) ? L"it has no linked volume" : L"its volume has no UFortLevelSaveComponent");
        return;
    }
    if (!AFortCreativePortalManager::CanLoadPlot(LinkedVolume, PlotItem ? static_cast<UObject*>(PlotItem->ItemDefinition) : nullptr))
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s can't load %s's island %s: %s"), *GetName(), *UserId.ToString(), PlotItem ? *PlotItem->GetItemId() : L"None",
            AFortCreativePortalManager::IsBattleRoyaleIsland(LinkedVolume) ? L"this server's island is the Battle Royale map" : L"the Battle Royale map needs a server of its own (-CoreCreativeBattleRoyaleIsland)");
        return;
    }
    // The island space is cleared for the new island (the load's first step), so whoever still stands on the old one
    // goes back to the hub first (#955). The rift's server half is compiled out of every build (the stripped call in
    // ServerLoadPlotForPortal_Implementation); the rift keeps a TeleportingPlayersText status for it (11.10 +0x7F0).
    // Best guess at Epic's place: here, before the load starts.
    ReturnIslandPlayersToHub(this, false, L"its rift's owner picked another island");
    // A player's own island: no longer a published one.
    SetIsPublishedPortal(false);
    SetIslandFromMnemonic(this, false);
    // Shut while the island loads: CloudLoadFinished opens it (the rift's FinishedReadingCloudFiles, 0xBAF020).
    bPortalOpen = false;
    if (UFunction* OnRep = FindStaticFunction_OnRep_PortalOpen())
    {
        Reflection::FParams Params(OnRep, true);
        Params.Call(this);
    }
    SaveComponent->LoadPlotForUser(UserId, PlotItem);
#endif
}

void AFortAthenaCreativePortal::LoadPlotForUserHK(AFortAthenaCreativePortal* This, const FUniqueNetIdRepl& UserId, UFortCreativeRealEstatePlotItem* PlotItem)
{
    if (This)
    {
        This->LoadPlotForUser(UserId, PlotItem);
    }
}

void AFortAthenaCreativePortal::LoadPlotFromMnemonicForUser(const FUniqueNetIdRepl& UserId, const FString& Mnemonic)
{
#if WITH_SERVER_CODE
    // ServerLoadPlotForPortalFromMnemonic_Implementation (7.10 0xC84E10) checked the rift is no other player's and has
    // the player's id: the code's island loads into the rift's island space (PongooDev/CoreV2#488), the way the featured
    // rifts load theirs. The component's own load rejects what it can't take ("Rejecting plot load for mnemonic %s: %s":
    // not_authorized, invalid_mnemonic, queue_busy, cloudstorage_unavailable), and the links service's answer a code
    // that isn't published.
    UFortLevelSaveComponent* SaveComponent = GetLevelSaveComponent(this);
    if (!SaveComponent || Role != ROLE_Authority)
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s can't load the island %s: %s"), *GetName(), *Mnemonic,
            !static_cast<AFortVolume*>(LinkedVolume) ? L"it has no linked volume" : L"its volume has no UFortLevelSaveComponent");
        return;
    }
    if (AFortCreativePortalManager::IsBattleRoyaleIsland(LinkedVolume))
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: %s can't load the island %s: this server's island is the Battle Royale map"), *GetName(), *Mnemonic);
        return;
    }
    // As for a player's island: the old island's players go back to the hub before its space is cleared (#955).
    ReturnIslandPlayersToHub(this, false, L"its rift's owner picked another island");
    // Shut while the island loads, as for a player's island: the load's end opens it.
    bPortalOpen = false;
    if (UFunction* OnRep = FindStaticFunction_OnRep_PortalOpen())
    {
        Reflection::FParams Params(OnRep, true);
        Params.Call(this);
    }
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s loads the island %s into %s"), *UserId.ToString(), *Mnemonic, *GetName());
    const bool bWasPublished = Member_bIsPublishedPortal.IsAvailable() && bIsPublishedPortal;
    SaveComponent->LoadPlotFromMnemonic(UserId, Mnemonic);
    // Refused at once (queue_busy, invalid_mnemonic): the island the rift had is still in, and no load's end opens it
    // again. The build's own load (up to 11.01) and Core's both clear bIsLoaded only as they start (7.40 0x10B2F70,
    // 10.40 0x161F250). Before the build's own, the rift was already marked as a published island's.
    if (SaveComponent->bIsLoaded)
    {
        SetIsPublishedPortal(bWasPublished);
        RefreshPortal();
        ForceNetUpdate();
        return;
    }
    SetIslandFromMnemonic(this, true);
#endif
}

void AFortAthenaCreativePortal::LoadPlotFromMnemonicForUserHK(AFortAthenaCreativePortal* This, const FUniqueNetIdRepl& UserId, const FString& Mnemonic)
{
    if (This)
    {
        This->LoadPlotFromMnemonicForUser(UserId, Mnemonic);
    }
}

void AFortAthenaCreativePortal::ReleasePortal()
{
#if WITH_SERVER_CODE
    // The rift's half of AFortCreativePortalManager::ReleasePortal (11.21 CL-10481509 0x13B2E00: for a rift of
    // UsedPortals, this call, then the rift goes back to AvailablePortals and the reservations are looked at). 7.00 has
    // a body here that clears the owner (0xBBE570); from 7.40 the call is to the shared empty function (7.40
    // 0xFFFF8009E1132859, 10.40 0xFFFF800893B992C9, 11.21 0x13B2F09, 12.40, 12.50), and 21.40's PDB has the name with a
    // stub for a body. Best guess, from what those builds keep around it: the island's players out and its plot
    // unloaded, UFortLevelSaveComponent::EjectPlayersAndUnload (21.40's name; 11.21 0x18344E0, a jump to UnloadPlot
    // 0x1855020 with its eject half compiled out, which the game's own OnDestroyCreativePlotComplete calls for a deleted
    // island). The unload's end broadcasts OnPlotUnloaded, where the rift's OnUnloadPlotComplete clears the owner.
    // Core's: a rift nobody owns has nothing to give back. The game's own caller, the player controller's EndPlay
    // (11.21 0x1419030, ReleasePortal(OwnedPortal) on a dedicated server), comes after Core's release of a leaving
    // player's rift (ReleasePlayerPortal), and 12.21's ReleasePortal has no UsedPortals to stop the second one.
    if (Role != ROLE_Authority || !HasOwner())
    {
        return;
    }
    // The island's other players go back to the hub before it unloads (#664). The server half that did it is compiled
    // out: 8.20 (CL-5625478) has ServerReleasePortal / ServerTeleportToPlaygroundLobbyIsland as nullsubs (slots 0x427 /
    // 0x455), and nothing in the reset (ResetVolumeAndLevelRecord 0x102DB00) or the portal's OnUnloadPlotComplete
    // (0xE1F790) moves a pawn, so they were left standing in the emptied island.
    ReturnIslandPlayersToHub(this, true, L"its owner gave up the rift (left the game or released it)");
    SetIslandFromMnemonic(this, false);
    if (UFortLevelSaveComponent* SaveComponent = GetLevelSaveComponent(this))
    {
        SaveComponent->UnloadPlotForUser();
    }
    // Core's: a rift that didn't hear the unload (no island space, or a build whose component has no OnPlotUnloaded)
    // ends it itself, so it never stays its last owner's.
    UFunction* UnloadComplete = HasOwner() ? FindStaticFunction_OnUnloadPlotComplete() : nullptr;
    if (UnloadComplete)
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: the rift %s didn't hear its island unload (OnPlotUnloaded); OnUnloadPlotComplete is called for it"), *GetName());
        Reflection::FParams Params(UnloadComplete, true);
        Params.Call(this);
    }
#endif
}

void AFortAthenaCreativePortal::ReleasePortalHK(AFortAthenaCreativePortal* This)
{
    // The call passes the rift alone (11.21 0x13B2F04: mov rcx, rbx). Checked, as the site is found by its target only.
    if (AFortAthenaCreativePortal* Portal = Cast<AFortAthenaCreativePortal>(reinterpret_cast<UObject*>(This)))
    {
        Portal->ReleasePortal();
    }
}

void AFortAthenaCreativePortal::HandleClientVolumeChanged(APlayerState* Client, AFortVolume* Volume)
{
#if WITH_SERVER_CODE
    // The rift's count (AFortAthenaCreativePortal::UpdateStatus, 10.40 0x1185B70) takes each controller's volume from the
    // volume manager's VolumeActivePlayers first (AFortVolumeManager::GetVolumeForPlayerState) and CreativePlotLinkedVolume
    // only without one. The manager takes a player off an island later than their move (its HandleActorExitedVolume,
    // bound to the volume's overlap end), after the link's setter has counted the rift: a player back in the hub after
    // their island still counted "1 of 1" (#803, 10.40). The game counts a rift only at its BeginPlay, its island's load
    // and unload and the link's setter; its server code that answered the manager is compiled out.
    if (Role != ROLE_Authority || !Volume || static_cast<AFortVolume*>(LinkedVolume) != Volume)
    {
        return;
    }
    RefreshPortal();
    ForceNetUpdate();
#endif
}

DEFINE_FUNCTION(AFortAthenaCreativePortal::execHandleClientVolumeChanged)
{
    P_GET_OBJECT(APlayerState, Z_Param_Client);
    P_GET_OBJECT(AFortVolume, Z_Param_Volume);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaCreativePortal*>(Context)->HandleClientVolumeChanged(Z_Param_Client, Z_Param_Volume);
    P_NATIVE_END;
}

// Core's: binds HandleClientVolumeChanged to the volume manager's OnClientEnterVolume/OnClientExitVolume. Bound as a
// player takes the rift (ClaimPortal).
static void BindClientVolumeEvents(AFortAthenaCreativePortal* Portal)
{
#if WITH_SERVER_CODE
    AFortVolumeManager* Manager = HandleClientVolumeChangedFunction ? AFortVolumeManager::Get(Portal) : nullptr;
    if (!Manager)
    {
        return;
    }
    const FName Name = HandleClientVolumeChangedFunction->GetFName();
    FMulticastScriptDelegate& Entered = Manager->OnClientEnterVolume;
    FMulticastScriptDelegate& Exited = Manager->OnClientExitVolume;
    Entered.AddUniqueDynamic(Portal, Name);
    Exited.AddUniqueDynamic(Portal, Name);
#endif
}

DEFINE_FUNCTION(AFortAthenaCreativePortal::execTeleportPlayer)
{
    // 7.00's exec (0x14D4580): the pawn, then the rotation, as the stripped body takes them.
    P_GET_OBJECT(AFortPlayerPawn, Z_Param_PlayerPawn);
    P_GET_STRUCT(FRotator, Z_Param_TeleportRotation);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaCreativePortal*>(Context)->TeleportPlayer(Z_Param_PlayerPawn, Z_Param_TeleportRotation);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaCreativePortal::execTeleportPlayerToLinkedVolume)
{
    P_GET_OBJECT(AFortPlayerPawn, Z_Param_PlayerPawn);
    P_GET_UBOOL(Z_Param_bUseSpawnTags);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaCreativePortal*>(Context)->TeleportPlayerToLinkedVolume(Z_Param_PlayerPawn, Z_Param_bUseSpawnTags);
    P_NATIVE_END;
}

void AFortAthenaCreativePortal::HookNatives()
{
#if WITH_SERVER_CODE
    if (!StaticClass())
    {
        return;
    }
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        UE_LOG(LogFortCreative, Error, TEXT("Hook AFortAthenaCreativePortal natives: the script frame's Step wasn't found"));
        return;
    }
    // The two teleports: their execs call the shared empty function on 7.00 (TeleportPlayer 0x14D4580, and
    // TeleportPlayerToLinkedVolume 0x14D46D0, both to 0x29E850).
    const auto Restore = [](UFunction* Function, FNativeFuncPtr Native, const wchar_t* Name)
    {
        uint8_t* Call = Function ? Finder::ImplementationCall(Function) : nullptr;
        const bool bNoBody = Finder::ExecHasNoBody(Function);
        if (!Call && !bNoBody)
        {
            UE_LOG(LogFortCreative, Error, TEXT("Finder: AFortAthenaCreativePortal::%s's native call not found"), Name);
            return;
        }
        if (!bNoBody && !Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Call), 1, 5)))
        {
            UE_LOG(LogFortCreative, Log, TEXT("Finder: AFortAthenaCreativePortal::%s is native in this build"), Name);
            return;
        }
        Function->SetNativeFunc(Native);
        UE_LOG(LogFortCreative, Log, TEXT("Hook AFortAthenaCreativePortal::%s: native"), Name);
    };
    Restore(FindStaticFunction_TeleportPlayer(), &execTeleportPlayer, L"TeleportPlayer");
    Restore(FindStaticFunction_TeleportPlayerToLinkedVolume(), &execTeleportPlayerToLinkedVolume, L"TeleportPlayerToLinkedVolume");

    // The volume manager's player events (OnClientEnterVolume, OnClientExitVolume share their signature).
    const UFunction* const ExitSignature = AFortVolumeManager::HasClientVolumeEvents() && Finder::ResolveClassFunctionMap()
        ? AFortVolumeManager::StaticClass()->FindDelegateSignature(L"OnClientExitVolume") : nullptr;
    HandleClientVolumeChangedFunction = ExitSignature ? StaticClass()->AddNativeFunction(L"HandleClientVolumeChanged", &execHandleClientVolumeChanged, ExitSignature) : nullptr;
    UE_LOG(LogFortCreative, Log, TEXT("Finder: AFortAthenaCreativePortal's recount on the volume manager's player events %s"), HandleClientVolumeChangedFunction ? L"added"
        : AFortVolumeManager::HasClientVolumeEvents() ? L"not added (no signature or AddNativeFunction failed)" : L"not needed (no OnClientExitVolume)");

    // AFortCreativePortalManager::ReleasePortal's call of the rift's own ReleasePortal: the native's one call of the
    // shared empty function, with the rift in rcx (7.40 to 12.50; 11.21 0x13B2F09 in 0x13B2E00, the exec 0x209EC20).
    // 7.00's native calls a real body there, so nothing is redirected and ReleasePlayerPortal calls Core's first.
    UFunction* const ManagerRelease = AFortCreativePortalManager::StaticClass() ? AFortCreativePortalManager::FindStaticFunction_ReleasePortal() : nullptr;
    const uint8_t* const NativeCall = ManagerRelease ? Finder::ImplementationCall(ManagerRelease) : nullptr;
    const uintptr_t ManagerNative = NativeCall && NativeCall[0] == 0xE8 ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5) : 0;
    uint8_t* const ReleaseCall = ManagerNative && Natives::SharedEmptyFunction && !Finder::IsStubFunction(ManagerNative)
        ? Finder::StrippedCallIn(ManagerNative, [](uintptr_t Target) { return reinterpret_cast<void*>(Target) == Natives::SharedEmptyFunction; }) : nullptr;
    bReleasePortalCallRestored = ReleaseCall
        && Hooks::RedirectCall(L"AFortCreativePortalManager::ReleasePortal -> AFortAthenaCreativePortal::ReleasePortal", ReleaseCall, reinterpret_cast<void*>(&AFortAthenaCreativePortal::ReleasePortalHK));
    UE_LOG(LogFortCreative, Log, TEXT("Finder: AFortCreativePortalManager::ReleasePortal at 0x%llX, its call of the rift's ReleasePortal %s; UFortLevelSaveComponent::OnPlotUnloaded %s, the rift's OnUnloadPlotComplete %s"),
        ManagerNative ? ManagerNative - Finder::ImageBase() : 0,
        bReleasePortalCallRestored ? *FString::Printf(L"restored at 0x%llX", reinterpret_cast<uintptr_t>(ReleaseCall) - Finder::ImageBase())
            : ReleaseCall ? L"not redirected" : L"is no single call of the shared empty function (ReleasePlayerPortal calls Core's before the game's)",
        UFortLevelSaveComponent::HasOnPlotUnloaded() ? L"found" : L"missing", FindStaticFunction_OnUnloadPlotComplete() ? L"found" : L"missing");
#endif
}

// A hub rift a joining player may take. 7.00 to 12.10 read it from AvailablePortals (the manager's own list of free
// rifts). 12.21 (12.20 not checked) has no such list: its ProcessReservations (0x1873CE0, the callback of
// ProcessReservationsTimerHandle) gives a waiting player the first AllPortals rift its in-use check (0x17E44E0) passes:
// not a rift back to the hub, not a featured island's (bIsPublishedPortal), no DestinationActor, no owner, and its
// island's save not busy (unreflected flags, not read here). Core also wants the island space the rift's plot loads into.
static bool IsFreeHubPortal(AFortAthenaCreativePortal* Portal, bool bFromAllPortals)
{
    if (!Portal || Portal->bReturnToCreativeHub || !static_cast<AFortVolume*>(Portal->LinkedVolume) || Portal->HasOwner())
    {
        return false;
    }
    // The hub's featured spaces aren't the players' (#1255), also while their rifts aren't marked as published ones yet.
    // On 15.10 (CP_Island_GroupMaster) BGA_Featured05 and 06 have no console (bUseCodeEntryScreen off in
    // the level), so a player given one couldn't pick an island at all.
    const UFortLevelSaveComponent* const SaveComponent = GetLevelSaveComponent(Portal);
    return !bFromAllPortals || (!Portal->bIsPublishedPortal && !static_cast<AActor*>(Portal->DestinationActor)
        && !(SaveComponent && SaveComponent->IsFeaturedIslandSpace()));
}

// Core's: the rift for a player who finds none of the players' rifts free. Chapter 2's hub has six of them for sixteen
// players; Epic's ReservePortal lets the others wait. A featured rift with no featured island to show and nobody on its
// island serves them instead. Not one without a console (BGA_Featured05 and 06, bUseCodeEntryScreen off): its player
// couldn't pick an island there, and it opens for a featured island only.
static AFortAthenaCreativePortal* FindSpareFeaturedPortal(const TArray<AFortAthenaCreativePortal*>& Portals)
{
    if (UFortLevelSaveComponent::HasFeaturedCodes())
    {
        return nullptr;
    }
    for (AFortAthenaCreativePortal* Portal : Portals)
    {
        const UFortLevelSaveComponent* const SaveComponent = Portal && !Portal->bReturnToCreativeHub && !Portal->HasOwner() ? GetLevelSaveComponent(Portal) : nullptr;
        if (!SaveComponent || !SaveComponent->IsFeaturedIslandSpace() || !SaveComponent->GetLoadedMnemonic().IsEmpty() || Portal->CurrentPopulation > 0)
        {
            continue;
        }
        const UProperty* const Screen = Portal->GetClass()->FindPropertyByName(FName(L"bUseCodeEntryScreen", FNAME_Find));
        if (!Screen || !Screen->GetClass()->HasAnyCastFlag(CASTCLASS_UBoolProperty) || static_cast<const UBoolProperty*>(Screen)->GetPropertyValue_InContainer(Portal))
        {
            return Portal;
        }
    }
    return nullptr;
}

AFortCreativePortalManager* AFortCreativePortalManager::Get(const UObject* WorldContextObject)
{
    // One per world (AFortGameStateAthena::CreativePortalManager on 7.00; GetCreativePortalManager's native 0xC11A50).
    UClass* Class = StaticClass();
    const TArray<AActor*> Managers = Class && WorldContextObject ? UGameplayStatics::GetAllActorsOfClass(WorldContextObject, Class) : TArray<AActor*>();
    return Managers.Num() > 0 ? static_cast<AFortCreativePortalManager*>(Managers[0]) : nullptr;
}

// The island space SpawnBattleRoyaleIsland made in the running world.
static TWeakObjectPtr<AFortVolume> BattleRoyaleIsland;

bool AFortCreativePortalManager::HasBattleRoyaleIsland()
{
    // The plot is the build's (13.00 on). An older build ignores the option.
    static const bool bHasIsland = Configuration::Get().bCreativeBattleRoyaleIsland && StaticClass() && UFortMcpProfileCreative::HasDefaultBattleLabPlot();
    return bHasIsland;
}

void AFortCreativePortalManager::SetBattleRoyaleIslandLevels(UFortPlaylist* Playlist)
{
#if WITH_SERVER_CODE
    if (!Playlist || !HasBattleRoyaleIsland() || _wcsicmp(*Playlist->PlaylistNameText(), L"Playlist_PlaygroundV2") != 0)
    {
        return;
    }
    const UFortPlaylist* const BattleLab = LoadObject<UFortPlaylistAthena>(nullptr, L"/Game/Athena/Playlists/BattleLab/Playlist_BattleLab.Playlist_BattleLab");
    if (!BattleLab)
    {
        UE_LOG(LogFortCreative, Error, TEXT("Creative: this build has no Playlist_BattleLab, so the Battle Royale map can't be an island"));
        return;
    }
    Playlist->TakeAdditionalLevelsOf(BattleLab);
#endif
}

bool AFortCreativePortalManager::IsBattleRoyaleIsland(const AFortVolume* Volume)
{
    return Volume && BattleRoyaleIsland.Get() == Volume;
}

bool AFortCreativePortalManager::CanLoadPlot(const AFortVolume* Volume, const UObject* PlotDefinition)
{
    return IsBattleRoyaleIsland(Volume) == UFortMcpProfileCreative::IsBattleLabPlot(PlotDefinition);
}

// The height of the Battle Royale island's floor. A volume's box goes up from its actor (15.50 0x268C2F0 scales a box of one
// building cell, which stands on its origin, by the playset's SizeX, SizeY and SizeZ), so what is deeper is off the island. The
// hub's own island space is at Z -4224 (15.30's CP_Island_GroupMaster), above the floors of Coral Castle (13.40 on, its plot at
// Z -6916): the map's floor is where its world ends, KillZ (Apollo_Terrain: -10000), and nobody can stand below that.
static float GetBattleRoyaleIslandFloor(const UWorld* World)
{
    constexpr float HubFloor = -4224.0f;
    // The island's pieces stay on the map's building grid.
    constexpr float CellHeight = 384.0f;
    // Half the height of BRIsland_Mega's space (100 cells). A map without a KillZ of its own has the engine's, a world's end away.
    constexpr int32_t MaxCells = 50;
    const AWorldSettings* const Settings = World && AWorldSettings::HasKillZ() ? World->GetWorldSettings(false, false) : nullptr;
    const float Cells = Settings ? (HubFloor - Settings->KillZ) / CellHeight : 0.0f;
    return Cells > 0.0f && Cells <= static_cast<float>(MaxCells) ? HubFloor - static_cast<float>(FMath::CeilToInt(Cells)) * CellHeight : HubFloor;
}

void AFortCreativePortalManager::SpawnBattleRoyaleIsland(const UObject* WorldContextObject)
{
#if WITH_SERVER_CODE
    UWorld* const World = HasBattleRoyaleIsland() && WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    UClass* const PortalBaseClass = AFortAthenaCreativePortal::StaticClass();
    if (!World || !PortalBaseClass || (BattleRoyaleIsland.Get() && BattleRoyaleIsland->GetWorld() == World))
    {
        return;
    }
    // Battle Lab's rifts, a row with room in the middle (15.30: four, x 137194 to 139241); each leads to a place on the map.
    // Called for each level that is shown, so none yet means their level is still to come.
    FVector Middle(0.0f, 0.0f, 0.0f);
    int32_t Rifts = 0;
    AFortAthenaCreativePortal* Model = nullptr;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(WorldContextObject, PortalBaseClass))
    {
        AFortAthenaCreativePortal* const Portal = static_cast<AFortAthenaCreativePortal*>(Actor);
        if (Portal && static_cast<AActor*>(Portal->DestinationActor) && !static_cast<AFortVolume*>(Portal->LinkedVolume))
        {
            Middle = Middle + Portal->GetTransform().GetLocation();
            Model = Model ? Model : Portal;
            ++Rifts;
        }
    }
    if (!Model)
    {
        return;
    }
    UClass* const VolumeClass = LoadObject<UClass>(nullptr, L"/Game/Athena/BuildingActors/FortVolumeActor.FortVolumeActor_C");
    // Centred on the map. The plot's playset gives it its size as it loads. AFortVolumeManager::SpawnVolume (15.30 0x24A08A0)
    // isn't for it: it places a volume beside the ones there are, and there are none.
    FTransform VolumeTransform;
    VolumeTransform.SetLocation(FVector(0.0f, 0.0f, GetBattleRoyaleIslandFloor(World)));
    FActorSpawnParameters SpawnParameters;
    SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AFortVolume* const Volume = VolumeClass ? Cast<AFortVolume>(reinterpret_cast<UObject*>(World->SpawnActor(VolumeClass, &VolumeTransform, SpawnParameters))) : nullptr;
    FTransform PortalTransform = Model->GetTransform();
    PortalTransform.SetLocation(Middle * (1.0f / static_cast<float>(Rifts)));
    // Deferred, so the rift has its volume in BeginPlay, as one placed in the map: only there does it bind the volume's
    // load events (14.40 0x1FE3090; LinkedVolume isn't replicated, so this is the server's to do). FinishedReadingCloudFiles
    // (0x1FE88F0) opens the rift (bPortalOpen) at the island load's end; unbound, the rift stayed shut until a player going
    // in or out of the volume recounted it (RefreshPortal, 0x2006240; Core-Backend #613).
    AFortAthenaCreativePortal* const Portal = Volume ? Cast<AFortAthenaCreativePortal>(reinterpret_cast<UObject*>(UGameplayStatics::BeginDeferredActorSpawnFromClass(
        WorldContextObject, Model->GetClass(), PortalTransform, ESpawnActorCollisionHandlingMethod::AlwaysSpawn))) : nullptr;
    if (!Portal)
    {
        UE_LOG(LogFortCreative, Error, TEXT("Creative: the Battle Royale map's island can't be made: no %s"), Volume ? L"rift" : L"FortVolumeActor_C");
        return;
    }
    BattleRoyaleIsland = Volume;
    Portal->LinkedVolume = Volume;
    // The first of the platform's starts (Playground.LobbyIsland.Spawn, PortalIndex 1 to 16).
    Portal->PortalIndex = 1;
    UGameplayStatics::FinishSpawningActor(Portal, PortalTransform);
    if (AFortVolume::HasLinkedPortals())
    {
        TArray<AFortAthenaCreativePortal*>& Linked = Volume->LinkedPortals;
        if (!Linked.Contains(Portal))
        {
            Linked.Add(Portal);
        }
    }
    Portal->RefreshPortal();
    Portal->ForceNetUpdate();
    const FVector RiftLocation = PortalTransform.GetLocation();
    const AFortVolumeManager* const Volumes = AFortVolumeManager::Get(WorldContextObject);
    const AFortCreativePortalManager* const Portals = Get(WorldContextObject);
    UFortLevelSaveComponent* const SaveComponent = GetLevelSaveComponent(Portal);
    const bool bOpensOnLoad = SaveComponent && UFortLevelSaveComponent::HasOnFinishedReadingCloudFiles()
        && static_cast<FMulticastScriptDelegate&>(SaveComponent->OnFinishedReadingCloudFiles).IsAlreadyBound(Portal, FName(L"FinishedReadingCloudFiles"));
    UE_LOG(LogFortCreative, Log, TEXT("Creative: the Battle Royale map is an island: %s, its floor at Z %.0f, with the rift %s at %.0f, %.0f, %.0f (%s; %s; %s)"), *Volume->GetName(), VolumeTransform.GetLocation().Z, *Portal->GetName(),
        RiftLocation.X, RiftLocation.Y, RiftLocation.Z, Volumes ? L"volume manager there" : L"no volume manager",
        Portals && static_cast<const TArray<AFortAthenaCreativePortal*>&>(Portals->AllPortals).Contains(Portal) ? L"the rift registered" : L"the rift did not register",
        bOpensOnLoad ? L"it opens once its island is loaded" : L"it isn't told of its island's load");
#endif
}

void AFortCreativePortalManager::LogHub(const UObject* WorldContextObject)
{
#if WITH_SERVER_CODE
    AFortCreativePortalManager* Manager = Get(WorldContextObject);
    if (!Manager)
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: the match has no AFortCreativePortalManager, so no player gets a rift"));
        return;
    }
    const TArray<AFortAthenaCreativePortal*>& All = Manager->AllPortals;
    int32_t HubRifts = 0;
    int32_t WithIsland = 0;
    int32_t WithSave = 0;
    int32_t WithPlaysetStream = 0;
    // Hub rifts in their island's LinkedPortals, the list the CreativePlotLinkedVolume setter refreshes (#485).
    int32_t InIslandList = 0;
    for (AFortAthenaCreativePortal* Portal : All)
    {
        if (!Portal || Portal->bReturnToCreativeHub)
        {
            continue;
        }
        ++HubRifts;
        AFortVolume* Volume = Portal->LinkedVolume;
        if (Volume)
        {
            ++WithIsland;
            if (AFortVolume::HasLinkedPortals())
            {
                const TArray<AFortAthenaCreativePortal*>& Listed = Volume->LinkedPortals;
                InIslandList += Listed.Contains(Portal) ? 1 : 0;
            }
        }
        UFortLevelSaveComponent* SaveComponent = GetLevelSaveComponent(Portal);
        if (SaveComponent)
        {
            ++WithSave;
        }
        // The island's own level streams in with its plot (LoadPlotForUser's playset steps).
        if (SaveComponent && SaveComponent->LoadsPlaysetFromPlot() && UPlaysetLevelStreamComponent::GetForActor(reinterpret_cast<AActor*>(Volume)))
        {
            ++WithPlaysetStream;
        }
    }
    int32_t FreeRifts = 0;
    if (HasPortalLists())
    {
        FreeRifts = static_cast<const TArray<AFortAthenaCreativePortal*>&>(Manager->AvailablePortals).Num();
    }
    else
    {
        for (AFortAthenaCreativePortal* Portal : All)
        {
            FreeRifts += IsFreeHubPortal(Portal, true) ? 1 : 0;
        }
    }
    UE_LOG(LogFortCreative, Log, TEXT("Creative: the hub has %d rifts (%d free), %d linked to an island space (%d in its LinkedPortals), %d with its UFortLevelSaveComponent, %d streaming their plot's playset; %d rifts in all with the islands' own"),
        HubRifts, FreeRifts, WithIsland, InIslandList, WithSave, WithPlaysetStream, All.Num());
    // The game mode's StartingItems (#485: what a hub loadout would start from; the Creative phone and the pickaxe aren't
    // among them on 7.00).
    if (AFortGameModeAthena* GameMode = AFortGameModeAthena::GetCurrent(WorldContextObject))
    {
        const TStructArray<FItemAndCount>& StartingItems = GameMode->StartingItems;
        FString Items;
        for (int32_t Index = 0; Index < StartingItems.Num(); ++Index)
        {
            UFortItemDefinition* Item = StartingItems[Index].Item;
            Items += FString::Printf(L"%s%s x%d", Items.IsEmpty() ? L"" : L", ", *(Item ? Item->GetName() : FString(L"None")), static_cast<int32_t>(StartingItems[Index].Count));
        }
        UE_LOG(LogFortCreative, Log, TEXT("Creative: the game mode's StartingItems: %s"), Items.IsEmpty() ? L"none" : *Items);
    }
#endif
}

void AFortCreativePortalManager::MarkPortalUsed(AFortAthenaCreativePortal* PortalUsed)
{
    // Gone on 12.21 with the lists it moved the rift between: the rift's owner is what marks it used there.
    if (!FindStaticFunction_MarkPortalUsed())
    {
        return;
    }
    Reflection::FParams Params(FindStaticFunction_MarkPortalUsed(), true);
    if (Params.Set(L"PortalUsed", PortalUsed))
    {
        Params.Call(this);
    }
}

void AFortCreativePortalManager::ReleasePortal(AFortAthenaCreativePortal* PortalToRelease)
{
    Reflection::FParams Params(FindStaticFunction_ReleasePortal(), true);
    if (Params.Set(L"PortalToRelease", PortalToRelease))
    {
        Params.Call(this);
    }
}

AFortAthenaCreativePortal* AFortCreativePortalManager::ClaimPortal(AFortPlayerControllerAthena* PlayerController)
{
#if WITH_SERVER_CODE
    APlayerState* PlayerState = PlayerController ? static_cast<APlayerState*>(reinterpret_cast<AController*>(PlayerController)->PlayerState) : nullptr;
    if (!PlayerState || Role != ROLE_Authority)
    {
        return nullptr;
    }
    // A player keeps their rift (a respawn, a second possession).
    if (AFortAthenaCreativePortal* Owned = PlayerController->GetOwnedPortal())
    {
        return Owned;
    }
    // The first free rift of the hub, in the order they registered: up to 12.10 from AvailablePortals, the hub's own
    // rifts (RegisterPortal puts the island rifts back to the hub, bReturnToCreativeHub, with the used ones); from 12.21
    // from AllPortals, as ProcessReservations picks one (its hand-over to the waiting player is a nullsub on 12.21, and
    // 21.40's ReservePortal queues the player for it; Core takes the rift at once instead).
    const bool bHasPortalLists = HasPortalLists();
    const TArray<AFortAthenaCreativePortal*>& Candidates = bHasPortalLists ? AvailablePortals : AllPortals;
    AFortAthenaCreativePortal* Portal = nullptr;
    for (AFortAthenaCreativePortal* Candidate : Candidates)
    {
        if (IsFreeHubPortal(Candidate, !bHasPortalLists))
        {
            Portal = Candidate;
            break;
        }
    }
    if (!Portal && !bHasPortalLists)
    {
        Portal = FindSpareFeaturedPortal(AllPortals);
    }
    if (!Portal)
    {
        UE_LOG(LogFortCreative, Warning, TEXT("Creative: Out of available portals! (%s has no rift: %d rifts in all)"), *PlayerState->GetPlayerName(),
            static_cast<const TArray<AFortAthenaCreativePortal*>&>(AllPortals).Num());
        return nullptr;
    }
    SetOwningPlayerState(Portal, reinterpret_cast<AFortPlayerState*>(PlayerState));
    MarkPortalUsed(Portal);
    PlayerController->SetOwnedPortal(Portal);
    BindClientVolumeEvents(Portal);
    UE_LOG(LogFortCreative, Log, TEXT("Creative: %s takes the hub's rift %s (index %d), linked to the island %s"), *PlayerState->GetPlayerName(), *Portal->GetName(),
        static_cast<int32_t>(Portal->PortalIndex), *static_cast<AFortVolume*>(Portal->LinkedVolume)->GetName());
    return Portal;
#else
    return nullptr;
#endif
}

void AFortCreativePortalManager::ReleasePlayerPortal(AFortPlayerState* PlayerState)
{
#if WITH_SERVER_CODE
    if (!PlayerState)
    {
        return;
    }
    // 12.21 keeps no UsedPortals: the player's rift is the one of AllPortals they own.
    const TArray<AFortAthenaCreativePortal*> Used = HasPortalLists() ? UsedPortals : AllPortals;
    for (AFortAthenaCreativePortal* Portal : Used)
    {
        if (!Portal || !Portal->IsOwnedBy(PlayerState))
        {
            continue;
        }
        // The game's ReleasePortal calls the rift's own first (AFortAthenaCreativePortal::ReleasePortal: the island
        // emptied and unloaded, the owner cleared as the unload ends), then gives the rift back to AvailablePortals; on
        // 12.21 (0x18754E0) it only queues ProcessReservations after it. 7.00's (0xC1F3B0) has its own body there, which
        // only clears the owner (0xBBE570), so Core's runs before it.
        if (!bReleasePortalCallRestored)
        {
            Portal->ReleasePortal();
        }
        ReleasePortal(Portal);
        Portal->ForceNetUpdate();
        UE_LOG(LogFortCreative, Log, TEXT("Creative: the rift %s is free again"), *Portal->GetName());
    }
#endif
}
