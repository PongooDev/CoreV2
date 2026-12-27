#include "pch.h"
#include "Athena/AthenaMarkerComponent.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Configuration.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortMarkableActorInterface.h"
#include "FortRuntimeOptions.h"
#include "GameFramework/GameStateBase.h"
#include "Hooks.h"
#include "Items/FortItem.h"
#include "Items/FortPickup.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Quests/FortQuestManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

DEFINE_LOG_CATEGORY_STATIC(LogAthenaMarker, Log, All);

static void AddBotMarker(UAthenaMarkerComponent* MarkerComponent, AFortAthenaAIBotController* Bot, const FFortClientMarkerRequest& MarkerRequest);
static void AddReplicatedMarker(UAthenaMarkerComponent* MarkerComponent, const FFortClientMarkerRequest& MarkerRequest, AFortPlayerState* MarkerOwner, AFortPlayerControllerAthena* Marker);
static void RemoveReplicatedMarker(UAthenaMarkerComponent* MarkerComponent, FMarkerID MarkerID);
static int32_t GetMaxMarkers(uint8_t MarkerType);
static void RemoveMarkersOverMax(FFortWorldMarkerContainer& Container, uint8_t MarkerType, const AFortPlayerState* MarkerOwner);
static void SetBotLocationMarker(UAthenaMarkerComponent* MarkerComponent, const FFortClientMarkerRequest& MarkerRequest);
static void TellSquadBots(AFortPlayerState* MarkerOwner, const FFortClientMarkerRequest& MarkerRequest);
static void SendMarkerStatEvent(AFortPlayerControllerAthena* Controller, const FFortClientMarkerRequest& MarkerRequest);
static TArray<UAthenaMarkerComponent*> GetSquadMarkerComponents(const UAthenaMarkerComponent* MarkerComponent);
static void FillMarkerData(FFortWorldMarkerData& MarkerData, const FFortClientMarkerRequest& MarkerRequest, AFortPlayerState* MarkerOwner);
static void SetupMarkerForMarkedActor(FFortWorldMarkerData& MarkerData, const FFortClientMarkerRequest& MarkerRequest, AFortPlayerControllerAthena* Marker);
static bool IsBeingPickedUpOrGone(const FFortClientMarkerRequest& MarkerRequest);
static void BindMarkedActor(UAthenaMarkerComponent* MarkerComponent, AActor* MarkedActor);
static int32_t RemoveMarkersOfActor(UAthenaMarkerComponent* MarkerComponent, const AActor* MarkedActor);

// Core's natives on UAthenaMarkerComponent for a marked actor's delegates (BindMarkedActor), added at boot. Hook data, not
// members of Epic's class.
static UFunction* PickedUpFunction = nullptr;
static UFunction* ActorDestroyedFunction = nullptr;

// 8.20 to 12.30: the markers of actors sent to a squadmate's client (ClientAddMarker). The server's component keeps none
// itself there, and ClientCancelMarker needs the id.
struct FSentActorMarker
{
    TWeakObjectPtr<UAthenaMarkerComponent> MarkerComponent;
    TWeakObjectPtr<AActor> MarkedActor;
    FMarkerID MarkerID;
};
static TArray<FSentActorMarker> SentActorMarkers;

// 8.20 to 12.30: each player's Location marker as their client asked for it, for GetCurrentLocationMarkerPosition. The
// server's MarkerStream there takes marker objects, which Core doesn't make for a player.
struct FPlayerLocationMarker
{
    TWeakObjectPtr<UAthenaMarkerComponent> MarkerComponent;
    int32_t InstanceID;
    FVector Position;
};
static TArray<FPlayerLocationMarker> PlayerLocationMarkers;

// Squad markers never reached the squad (8.20 CL-5625478 to 10.10 CL-7955722). The owner's client builds the whole
// FFortWorldMarkerData, shows it itself and sends only an FFortClientMarkerRequest (10.10 0x1313000: InstanceID, type,
// the three vectors and MarkedActor); its squadmates' clients add a marker only from ClientAddMarker (10.10 0x12F4FB0,
// the same local add 0x1304CE0, which ignores a marker without Owner) and drop one only from ClientCancelMarker
// (0x12F4FD0, by MarkerID). Both server halves are the shared empty function after a return-true _Validate (10.10
// UAthenaMarkerComponent slots 0x7C and 0x7E; 8.20 the same), and nothing else sends either client RPC. No build keeps
// the server's body (8.00's ServerAddMapMarker took the whole FFortWorldMarkerData and only destroyed it): the request,
// the data the client fills from it and the two client RPCs are the evidence.
// 12.40 CL-12837456 drops ClientAddMarker and ClientCancelMarker; MarkerStream becomes a fast array the owning client
// shows as entries arrive (FFortWorldMarkerContainer). Both server halves are still the shared empty function (slots
// 0x7E and 0x7D, no _Validate any more). The request gains bIncludeSquad, copied into the marker. The marked actor's own
// part of the marker (a building prop's name and icon) isn't in the request: the server asks the actor for it again
// (SetupMarkerForMarkedActor), or squadmates see only the type's name, "Item" (#1193).
void UAthenaMarkerComponent::ServerAddMapMarker_Implementation(const FFortClientMarkerRequest& MarkerRequest)
{
#if WITH_SERVER_CODE
    if (AFortAthenaAIBotController* const Bot = Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(GetOwner())))
    {
        AddBotMarker(this, Bot, MarkerRequest);
        return;
    }
    AFortPlayerControllerAthena* Controller = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(GetOwner()));
    AFortPlayerState* MarkerOwner = Controller ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    if (!MarkerOwner)
    {
        return;
    }
    TArray<UAthenaMarkerComponent*> Squad = GetSquadMarkerComponents(this);
    AActor* const MarkedActor = MarkerRequest.MarkedActor;
    if (IsBeingPickedUpOrGone(MarkerRequest))
    {
        // Its events have passed, so nothing would take the marker out again.
        Squad.Empty();
    }
    else if (HasMarkerContainer())
    {
        // The owner's own stream too: its client's local copy (ReplicationID -1) is swapped for the server's. Not an item
        // marker whose actor is unknown here (a pickup destroyed before the request came): the owner's client keeps its
        // own copy, and nothing would take the server's out again.
        static const uint8_t Item = EFortWorldMarkerType::StaticEnumInfo().FindValue(L"Item");
        if (MarkedActor || MarkerRequest.MarkerType != Item)
        {
            AddReplicatedMarker(this, MarkerRequest, MarkerOwner, Controller);
        }
        if (!MarkerRequest.bIncludeSquad)
        {
            Squad.Empty();
        }
        for (UAthenaMarkerComponent* Squadmate : Squad)
        {
            AddReplicatedMarker(Squadmate, MarkerRequest, MarkerOwner, Controller);
        }
    }
    else
    {
        if (MarkerRequest.MarkerType == EFortWorldMarkerType::GetLocation())
        {
            PlayerLocationMarkers.RemoveAll([this](const FPlayerLocationMarker& Placed) { return !Placed.MarkerComponent.Get() || Placed.MarkerComponent.Get() == this; });
            PlayerLocationMarkers.Add(FPlayerLocationMarker{ this, MarkerRequest.InstanceID, MarkerRequest.BasePosition });
        }
        for (UAthenaMarkerComponent* Squadmate : Squad)
        {
            Squadmate->ClientAddMarker(MarkerRequest, MarkerOwner);
            if (MarkedActor)
            {
                SentActorMarkers.RemoveAll([](const FSentActorMarker& Sent) { return !Sent.MarkerComponent.Get() || !Sent.MarkedActor.Get(); });
                SentActorMarkers.Add(FSentActorMarker{ Squadmate, MarkedActor, FMarkerID{ reinterpret_cast<APlayerState*>(MarkerOwner)->PlayerId, MarkerRequest.InstanceID } });
                BindMarkedActor(Squadmate, MarkedActor);
            }
        }
    }
    TellSquadBots(MarkerOwner, MarkerRequest);
    // Core's bots (8.20 to 10.40) follow a player's marker too: up to 7.40 they read it off the player state.
    FCoreAthenaBotManager* const BotManager = FCoreAthenaBotManager::HasNativePlayerBots() ? nullptr : FCoreAthenaBotManager::Get();
    AFortPlayerStateAthena* const AthenaOwner = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(MarkerOwner));
    if (BotManager && AthenaOwner && MarkerRequest.MarkerType == EFortWorldMarkerType::GetLocation())
    {
        BotManager->OnSquadMarkerAdded(AthenaOwner, MarkerRequest.InstanceID, MarkerRequest.BasePosition);
    }
    UE_LOG(LogAthenaMarker, Log, TEXT("ServerAddMapMarker: %s marks type %d (%s) at (%.0f, %.0f, %.0f) for %d squadmate(s)"), *Controller->GetName(),
        static_cast<int32_t>(MarkerRequest.MarkerType), MarkedActor ? *reinterpret_cast<UObject*>(MarkedActor)->GetName() : TEXT("no actor"), MarkerRequest.BasePosition.X, MarkerRequest.BasePosition.Y, MarkerRequest.BasePosition.Z, Squad.Num());
    SendMarkerStatEvent(Controller, MarkerRequest);
#endif
}

// Epic's player bots (11.00+) lead their squads by map marker. The squad's leader (GetSquadLeader, 11.11 CL-10082788
// 0x10B8F00) marks where it jumps (0x12671D0) and each place it goes next (0x1267D70), and the others read the marker of
// type Location off its MarkerStream (0x10B9190) for their own jump, glide and next place. The local add that fills
// MarkerStream (0x1417C90) is for player controllers only, so a bot's marker got there through the stripped server half
// or not at all: every bot but the leader stayed on the bus until the drop's end and then went its own way (#921).
static void AddBotMarker(UAthenaMarkerComponent* MarkerComponent, AFortAthenaAIBotController* Bot, const FFortClientMarkerRequest& MarkerRequest)
{
#if WITH_SERVER_CODE
    AFortPlayerState* const MarkerOwner = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Bot->PlayerState)));
    if (!MarkerOwner || !FCoreAthenaBotManager::HasNativePlayerBots())
    {
        return;
    }
    SetBotLocationMarker(MarkerComponent, MarkerRequest);
    TellSquadBots(MarkerOwner, MarkerRequest);
    static int32_t Logged = 0;
    if (Logged < 12)
    {
        ++Logged;
        const AFortPlayerStateAthena* const AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(MarkerOwner));
        UE_LOG(LogAthenaMarker, Log, TEXT("ServerAddMapMarker: %s marks type %d at (%.0f, %.0f, %.0f) for its squad %d"), *Bot->GetName(), static_cast<int32_t>(MarkerRequest.MarkerType),
            MarkerRequest.BasePosition.X, MarkerRequest.BasePosition.Y, MarkerRequest.BasePosition.Z, AthenaState ? static_cast<int32_t>(static_cast<uint8_t>(AthenaState->SquadId)) : -1);
    }
#endif
}

// 12.40+: the marker as a squadmate's (or the owner's) client receives it.
static void AddReplicatedMarker(UAthenaMarkerComponent* MarkerComponent, const FFortClientMarkerRequest& MarkerRequest, AFortPlayerState* MarkerOwner, AFortPlayerControllerAthena* Marker)
{
    FFortWorldMarkerContainer& Container = MarkerComponent->MarkerStream;
    const FMarkerID MarkerID{ reinterpret_cast<APlayerState*>(MarkerOwner)->PlayerId, MarkerRequest.InstanceID };
    FFortWorldMarkerData& MarkerData = Container.AddOrGetMarker(MarkerID);
    FillMarkerData(MarkerData, MarkerRequest, MarkerOwner);
    SetupMarkerForMarkedActor(MarkerData, MarkerRequest, Marker);
    Container.MarkItemDirty(MarkerData);
    RemoveMarkersOverMax(Container, MarkerRequest.MarkerType, MarkerOwner);
    BindMarkedActor(MarkerComponent, MarkerRequest.MarkedActor);
}

void UAthenaMarkerComponent::AddServerMarker(AActor* MarkedActor, bool bIncludeSquad, bool bUseHoveredMarkerDetail)
{
#if WITH_SERVER_CODE
    AFortPlayerControllerAthena* const Controller = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(GetOwner()));
    AFortPlayerState* const MarkerOwner = Controller ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    static const uint8_t SpecialServer = EFortWorldMarkerType::StaticEnumInfo().FindValue(L"SpecialServer");
    if (!MarkerOwner || !MarkedActor || !HasMarkerContainer() || !FFortClientMarkerRequest::StaticStruct() || SpecialServer == Reflection::InvalidEnumValue)
    {
        return;
    }
    // The player's client counts its own markers up from 0.
    static int32_t NextInstanceID = 1 << 24;
    TArray<uint8_t> Buffer;
    Buffer.AddZeroed(FFortClientMarkerRequest::StaticStruct()->GetStructureSize());
    FFortClientMarkerRequest& Request = *reinterpret_cast<FFortClientMarkerRequest*>(Buffer.GetData());
    FFortClientMarkerRequest::StaticStruct()->InitializeStruct(&Request);
    Request.InstanceID = NextInstanceID++;
    Request.MarkerType = SpecialServer;
    Request.BasePosition = MarkedActor->GetTransform().GetLocation();
    Request.MarkedActor = MarkedActor;
    Request.bIncludeSquad = bIncludeSquad;
    Request.bUseHoveredMarkerDetail = bUseHoveredMarkerDetail;
    if (!IsBeingPickedUpOrGone(Request))
    {
        AddReplicatedMarker(this, Request, MarkerOwner, Controller);
        for (UAthenaMarkerComponent* const Squadmate : bIncludeSquad ? GetSquadMarkerComponents(this) : TArray<UAthenaMarkerComponent*>())
        {
            AddReplicatedMarker(Squadmate, Request, MarkerOwner, Controller);
        }
    }
    FFortClientMarkerRequest::StaticStruct()->DestroyStruct(&Request);
#endif
}

// A marker goes with its actor. Epic's UFortWorldMarker::InitializeMarker (21.40 0x149239DC0; 13.00 CL-13649278 0x1E79BF0)
// binds the marker object to the marked pickup's OnPickup and OnPickupAttempted (PickedUp) and to the actor's OnDestroyed
// (ActorDestroyed). Both run NotifyRemove (13.00 0x1E7C880), whose OnMarkerIrrelevantEvent is
// UAthenaMarkerComponent::LocalRemoveMapMarker (13.00 0x1E7C190; 21.40 0x14923D1E0). On a client that drops only the
// client's own entry (ReplicationID -1), never one the server sent; 21.40's also drops an entry whose Owner's controller is
// there, which on the server is every player's. When the server drops it, the clients' PreReplicatedRemove (13.00
// 0x1E80FA0) hides the marker. Up to 12.30 a squadmate's client looks the marked actor up by the server's path (12.00
// 0x18E00E0's soft pointer), which a spawned pickup needn't have there: it gets ClientCancelMarker.
// 🟡 Core's entries have no marker object on the server (13.00's LocalRemoveMapMarker would keep a sent entry anyway, and an
// object let go uncancelled is a fatal error in GC, #922), so the component itself hears the same delegates.
static void BindMarkedActor(UAthenaMarkerComponent* MarkerComponent, AActor* MarkedActor)
{
#if WITH_SERVER_CODE
    if (!MarkedActor)
    {
        return;
    }
    UObject* const Listener = reinterpret_cast<UObject*>(MarkerComponent);
    if (AFortPickup* const Pickup = PickedUpFunction ? Cast<AFortPickup>(reinterpret_cast<UObject*>(MarkedActor)) : nullptr)
    {
        FMulticastScriptDelegate& OnPickup = Pickup->OnPickup;
        OnPickup.AddUniqueDynamic(Listener, PickedUpFunction->GetFName());
        FMulticastScriptDelegate& OnPickupAttempted = Pickup->OnPickupAttempted;
        OnPickupAttempted.AddUniqueDynamic(Listener, PickedUpFunction->GetFName());
    }
    if (ActorDestroyedFunction)
    {
        MarkedActor->OnDestroyed.AddUniqueDynamic(Listener, ActorDestroyedFunction->GetFName());
    }
#endif
}

// A pickup on its way to a pawn (SetPickupTarget has broadcast OnPickupAttempted), or an actor being destroyed.
static bool IsBeingPickedUpOrGone(const FFortClientMarkerRequest& MarkerRequest)
{
    AActor* const MarkedActor = MarkerRequest.MarkedActor;
    if (!MarkedActor)
    {
        return false;
    }
    const AFortPickup* const Pickup = AFortPickup::HasPickedUp() ? Cast<AFortPickup>(reinterpret_cast<UObject*>(MarkedActor)) : nullptr;
    return reinterpret_cast<UObject*>(MarkedActor)->IsPendingKill() || (Pickup && Pickup->bPickedUp);
}

// The markers of an actor that this component's player was sent. How many went.
static int32_t RemoveMarkersOfActor(UAthenaMarkerComponent* MarkerComponent, const AActor* MarkedActor)
{
    int32_t NumRemoved = 0;
    if (!MarkedActor)
    {
        return NumRemoved;
    }
    if (!UAthenaMarkerComponent::HasMarkerContainer())
    {
        for (int32_t Index = SentActorMarkers.Num() - 1; Index >= 0; --Index)
        {
            const FSentActorMarker Sent = SentActorMarkers[Index];
            if (Sent.MarkerComponent.Get() == MarkerComponent && Sent.MarkedActor.Get(true) == MarkedActor)
            {
                SentActorMarkers.RemoveAt(Index);
                MarkerComponent->ClientCancelMarker(Sent.MarkerID);
                ++NumRemoved;
            }
        }
        return NumRemoved;
    }
    FFortWorldMarkerContainer& Container = MarkerComponent->MarkerStream;
    TStructArray<FFortWorldMarkerData>& Entries = Container.Markers;
    for (int32_t Index = Entries.Num() - 1; Index >= 0; --Index)
    {
        if (Entries[Index].IsMarkedActor(MarkedActor))
        {
            Entries.RemoveAt(Index);
            ++NumRemoved;
        }
    }
    if (NumRemoved > 0)
    {
        Container.MarkArrayDirty();
    }
    return NumRemoved;
}

void UAthenaMarkerComponent::PickedUp(AFortPickup* Pickup, AActor* InteractingPawn)
{
#if WITH_SERVER_CODE
    static int32_t Logged = 0;
    if (RemoveMarkersOfActor(this, reinterpret_cast<AActor*>(Pickup)) > 0 && Logged < 12)
    {
        ++Logged;
        AActor* const Owner = GetOwner();
        UE_LOG(LogAthenaMarker, Log, TEXT("%s's item marker removed: %s was picked up by %s"), Owner ? *reinterpret_cast<UObject*>(Owner)->GetName() : TEXT("None"),
            *reinterpret_cast<UObject*>(Pickup)->GetName(), InteractingPawn ? *reinterpret_cast<UObject*>(InteractingPawn)->GetName() : TEXT("None"));
    }
#endif
}

void UAthenaMarkerComponent::ActorDestroyed(AActor* DestroyedActor)
{
#if WITH_SERVER_CODE
    static int32_t Logged = 0;
    if (RemoveMarkersOfActor(this, DestroyedActor) > 0 && Logged < 12)
    {
        ++Logged;
        AActor* const Owner = GetOwner();
        UE_LOG(LogAthenaMarker, Log, TEXT("%s's marker removed: %s was destroyed"), Owner ? *reinterpret_cast<UObject*>(Owner)->GetName() : TEXT("None"),
            *reinterpret_cast<UObject*>(DestroyedActor)->GetName());
    }
#endif
}

DEFINE_FUNCTION(UAthenaMarkerComponent::execPickedUp)
{
    // FPickupOnPickup: the pickup and the pawn; the item and where it goes aren't read (called by the broadcast only).
    P_GET_OBJECT(AFortPickup, Z_Param_Pickup);
    P_GET_OBJECT(AActor, Z_Param_InteractingPawn);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UAthenaMarkerComponent*>(Context)->PickedUp(Z_Param_Pickup, Z_Param_InteractingPawn);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UAthenaMarkerComponent::execActorDestroyed)
{
    P_GET_OBJECT(AActor, Z_Param_DestroyedActor);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UAthenaMarkerComponent*>(Context)->ActorDestroyed(Z_Param_DestroyedActor);
    P_NATIVE_END;
}

static void AddMarkedActorNatives()
{
#if WITH_SERVER_CODE
    UClass* const Class = UAthenaMarkerComponent::StaticClass();
    // Both delegates have the one signature (FPickupOnPickup).
    const UFunction* const PickupSignature = AFortPickup::HasOnPickup() ? AFortPickup::StaticClass()->FindDelegateSignature(L"OnPickup") : nullptr;
    if (PickupSignature && PickupSignature->NumParms >= 2 && AFortPickup::StaticClass()->FindDelegateSignature(L"OnPickupAttempted"))
    {
        PickedUpFunction = Class->AddNativeFunction(L"PickedUp", &UAthenaMarkerComponent::execPickedUp, PickupSignature);
    }
    if (const UFunction* const DestroyedSignature = AActor::HasOnDestroyed() ? AActor::StaticClass()->FindDelegateSignature(L"OnDestroyed") : nullptr)
    {
        ActorDestroyedFunction = Class->AddNativeFunction(L"ActorDestroyed", &UAthenaMarkerComponent::execActorDestroyed, DestroyedSignature);
    }
    UE_LOG(LogAthenaMarker, Log, TEXT("A marker goes with its actor (%s): the pickup's OnPickup and OnPickupAttempted %s, the actor's OnDestroyed %s"),
        UAthenaMarkerComponent::HasMarkerContainer() ? TEXT("out of MarkerStream") : TEXT("ClientCancelMarker to the squadmates"), PickedUpFunction ? TEXT("heard") : TEXT("not found"),
        ActorDestroyedFunction ? TEXT("heard") : TEXT("not found"));
#endif
}

// How many markers of a type one player has at once, as UAthenaMarkerComponent::CreateMarkerInstance counts them (12.50
// CL-13137020 0x1A46580; 21.40 0x149223020): UFortRuntimeOptions' PlayerMarkerConfig for Enemy, Item, Elimination,
// SpecialLocal and SpecialServer, one for any other type (Location).
static int32_t GetMaxMarkers(uint8_t MarkerType)
{
    const UFortRuntimeOptions* const Options = UFortRuntimeOptions::HasPlayerMarkerConfig() ? UFortRuntimeOptions::Get() : nullptr;
    if (!Options || MarkerType == Reflection::InvalidEnumValue)
    {
        return 1;
    }
    Reflection::FEnumInfo& Types = EFortWorldMarkerType::StaticEnumInfo();
    static const uint8_t Enemy = Types.FindValue(L"Enemy");
    static const uint8_t Item = Types.FindValue(L"Item");
    static const uint8_t Elimination = Types.FindValue(L"Elimination");
    static const uint8_t SpecialLocal = Types.FindValue(L"SpecialLocal");
    static const uint8_t SpecialServer = Types.FindValue(L"SpecialServer");
    const FPlayerMarkerConfig& Config = Options->PlayerMarkerConfig;
    if (MarkerType == Enemy)
    {
        return Config.MaxEnemyMarkers;
    }
    if (MarkerType == Item)
    {
        return Config.MaxItemMarkers;
    }
    if (MarkerType == Elimination)
    {
        return Config.MaxEliminationMarkers;
    }
    if (MarkerType == SpecialLocal)
    {
        return Config.MaxSpecialLocalMarkers;
    }
    if (MarkerType == SpecialServer)
    {
        return Config.MaxSpecialServerMarkers;
    }
    return 1;
}

// A new marker takes the owner's older ones of its type out of the stream, down to the type's count (#1184). The client
// does this where it makes a marker's object (CreateMarkerInstance's loop, newest first, same type and Owner: the ones
// past the count get UFortWorldMarker::NotifyRemove, 12.50 0x1A56F30), and never asks the server to remove them
// (ServerRemoveMapMarker's only senders are the player's own removals, 0x1A5C190). Its handler,
// UAthenaMarkerComponent::LocalRemoveMapMarker(UFortWorldMarker*) (0x1A56830; 21.40 0x14923D1E0), takes the entry out
// only while it is the client's own (ReplicationID -1), so an entry the server sent stays in the client's stream, on its
// map, until the server takes it out: the squadmates' always, the owner's own when the server's copy arrives after the
// next marker was placed (the client drops the server's copy only while it still has its own, 0x1A5ACC0).
// 🟡 Epic's server half is stripped in every build (21.40's is the 3-byte stub 0x149248B00): it most likely ran the
// same count, since nothing else could clear a squadmate's stream.
static void RemoveMarkersOverMax(FFortWorldMarkerContainer& Container, uint8_t MarkerType, const AFortPlayerState* MarkerOwner)
{
    TStructArray<FFortWorldMarkerData>& Entries = Container.Markers;
    const int32_t MaxMarkers = GetMaxMarkers(MarkerType);
    int32_t NumMarkers = 0;
    bool bRemoved = false;
    for (int32_t Index = Entries.Num() - 1; Index >= 0; --Index)
    {
        const FFortWorldMarkerData& Entry = Entries[Index];
        if (Entry.MarkerType != MarkerType || Entry.Owner != MarkerOwner)
        {
            continue;
        }
        if (NumMarkers < MaxMarkers)
        {
            ++NumMarkers;
            continue;
        }
        Entries.RemoveAt(Index);
        bRemoved = true;
    }
    if (bRemoved)
    {
        Container.MarkArrayDirty();
    }
}

static void RemoveReplicatedMarker(UAthenaMarkerComponent* MarkerComponent, FMarkerID MarkerID)
{
    FFortWorldMarkerContainer& Container = MarkerComponent->MarkerStream;
    Container.RemoveMarker(MarkerID);
}

FFortWorldMarkerData& FFortWorldMarkerContainer::AddOrGetMarker(FMarkerID MarkerID)
{
    TStructArray<FFortWorldMarkerData>& Entries = Markers;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        FFortWorldMarkerData& Entry = Entries[Index];
        if (static_cast<FMarkerID>(Entry.MarkerID) == MarkerID)
        {
            return Entry;
        }
    }
    return Entries.AddDefaulted();
}

bool FFortWorldMarkerContainer::RemoveMarker(FMarkerID MarkerID)
{
    TStructArray<FFortWorldMarkerData>& Entries = Markers;
    bool bRemoved = false;
    for (int32_t Index = Entries.Num() - 1; Index >= 0; --Index)
    {
        if (static_cast<FMarkerID>(Entries[Index].MarkerID) == MarkerID)
        {
            Entries.RemoveAt(Index);
            bRemoved = true;
        }
    }
    if (bRemoved)
    {
        MarkArrayDirty();
    }
    return bRemoved;
}

void FFortWorldMarkerData::SetMarkedActor(AActor* Actor)
{
    if (Member_MarkedActor.IsAvailable())
    {
        GetMember_MarkedActor().SetPath(Actor ? Actor->GetPathName() : FString());
    }
    else if (Member_MarkedActorObject.IsAvailable())
    {
        MarkedActorObject = Actor;
    }
}

bool FFortWorldMarkerData::IsMarkedActor(const AActor* Actor)
{
    if (Member_MarkedActor.IsAvailable() || !Member_MarkedActorObject.IsAvailable())
    {
        return false;
    }
    const AActor* const Marked = MarkedActorObject;
    return Marked && Marked == Actor;
}

// Only the Location marker, all that the squad's bots read (11.11 0x10B9190: its type and position), and one object for
// it, changed in place. A UFortWorldMarker that is let go uncancelled runs its cancel step (0x1419190) from its destructor
// (0x14025D0), inside garbage collection: there the lookup of Data.MarkedActor by its path is the engine's fatal error
// "Illegal call to StaticFindObject() while collecting garbage!" (#922), and Data.Owner may be freed already. So neither is
// set.
static void SetBotLocationMarker(UAthenaMarkerComponent* MarkerComponent, const FFortClientMarkerRequest& MarkerRequest)
{
#if WITH_SERVER_CODE
    if (MarkerRequest.MarkerType != EFortWorldMarkerType::GetLocation())
    {
        return;
    }
    // 12.40: the squad reads the leader's marker object, not the entry. AFortAthenaAIBotController's reader (0x162F9C0,
    // GetSquadLeader 0x162F800, bots only as on 12.30) takes UAthenaMarkerComponent::GetCurrentLocationMarker
    // (0x19FC690): the first entry whose MarkerInstance has type Location and the component owner's player state as its
    // Owner, and its position from MarkerInstance->MarkerDataCache (0x19FC7A0). So the entry gets its marker object the
    // way the build's local add gives one (Finder::AthenaMarkerComponentCreateMarkerInstance), which also cancels the
    // bot's older Location marker, and its cancel takes the entry out again. The entry stays unsent (ReplicationID -1:
    // no MarkItemDirty, a bot's controller doesn't replicate), as the cancel only takes out such entries.
    if (UAthenaMarkerComponent::HasMarkerContainer())
    {
        AFortAthenaAIBotController* const Bot = Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(MarkerComponent->GetOwner()));
        AFortPlayerState* const MarkerOwner = Bot ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Bot->PlayerState))) : nullptr;
        const int32_t MarkerInstanceOffset = FFortWorldMarkerData::GetMarkerInstanceOffset();
        using FCreateMarkerInstance = UFortWorldMarker* (*)(UAthenaMarkerComponent* This, FFortWorldMarkerData* MarkerData);
        const FCreateMarkerInstance CreateMarkerInstance = MarkerInstanceOffset > 0 ? reinterpret_cast<FCreateMarkerInstance>(Finder::AthenaMarkerComponentCreateMarkerInstance(MarkerInstanceOffset)) : nullptr;
        if (!MarkerOwner || !CreateMarkerInstance)
        {
            return;
        }
        FFortWorldMarkerContainer& Container = MarkerComponent->MarkerStream;
        FFortWorldMarkerData& MarkerData = Container.AddOrGetMarker(FMarkerID{ reinterpret_cast<APlayerState*>(MarkerOwner)->PlayerId, MarkerRequest.InstanceID });
        FillMarkerData(MarkerData, MarkerRequest, MarkerOwner);
        if (UFortWorldMarker* const Existing = MarkerData.MarkerInstance)
        {
            FillMarkerData(Existing->MarkerDataCache, MarkerRequest, MarkerOwner);
        }
        else
        {
            MarkerData.ReplicationID = -1;
            CreateMarkerInstance(MarkerComponent, &MarkerData);
        }
        return;
    }
    if (!UFortWorldMarker::IsAvailable() || !UAthenaMarkerComponent::HasMarkerObjects())
    {
        return;
    }
    TArray<UFortWorldMarker*>& Stream = MarkerComponent->MarkerObjects;
    UFortWorldMarker* Marker = nullptr;
    for (UFortWorldMarker* const Existing : Stream)
    {
        if (Existing && Existing->MarkerDataCache.MarkerType == MarkerRequest.MarkerType)
        {
            Marker = Existing;
            break;
        }
    }
    if (!Marker)
    {
        Marker = NewObject<UFortWorldMarker>(MarkerComponent, UFortWorldMarker::StaticClass());
        if (!Marker)
        {
            return;
        }
        Marker->MarkerComponent = MarkerComponent;
        Marker->MarkerDataCache.MarkerType = MarkerRequest.MarkerType;
        Stream.Add(Marker);
    }
    FFortWorldMarkerData& MarkerData = Marker->MarkerDataCache;
    MarkerData.BasePosition = MarkerRequest.BasePosition;
    MarkerData.BasePositionOffset = MarkerRequest.BasePositionOffset;
    MarkerData.WorldNormal = MarkerRequest.WorldNormal;
#endif
}

// The squad's bots hear of a marker (AFortAthenaAIBotController::OnServerMarkerAdded, 11.11 0x10C0940): an enemy that a
// squadmate, player or bot, marked is a threat to them. Its sender is this component's native event (+0xE0), which went
// with the server half too.
static void TellSquadBots(AFortPlayerState* MarkerOwner, const FFortClientMarkerRequest& MarkerRequest)
{
#if WITH_SERVER_CODE
    static UClass* const BotClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotController");
    static UFunction* const OnServerMarkerAdded = BotClass ? BotClass->FindFunctionByName(FName(L"OnServerMarkerAdded", FNAME_Find)) : nullptr;
    const AFortPlayerStateAthena* const OwnerState = OnServerMarkerAdded && FCoreAthenaBotManager::HasNativePlayerBots() ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(MarkerOwner)) : nullptr;
    // For an enemy marker without a live actor the bot goes on to its owner's AI controller, unchecked (11.11 0x10C0940
    // reads +0x430 of it): a player has none.
    AActor* const MarkedActor = MarkerRequest.MarkedActor;
    if (OwnerState && MarkerRequest.MarkerType == EFortWorldMarkerType::GetEnemy() && (!MarkedActor || reinterpret_cast<UObject*>(MarkedActor)->IsPendingKill())
        && !Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(MarkerOwner->GetOwner())))
    {
        return;
    }
    // An AI that isn't one of the match's players has squad 0 (a Marauder has its own). 🟡 That 0 means no squad is Core's
    // reading, not Epic's text (the server half is stripped on 12.61 too): the men near it are alerted by
    // UFortAthenaAIBotEvaluator_PropagateAwareness (intact on 12.61, 13.20, 13.40 and 14.00, there 0x1E3C980), which asks
    // for no squad. Taken as a squad, one henchman's marker alerted every henchman of the map.
    if (OwnerState && static_cast<uint8_t>(OwnerState->SquadId) == 0 && UFortServerBotManagerAthena::IsNonParticipant(reinterpret_cast<const UObject*>(OwnerState->GetOwner())))
    {
        return;
    }
    UWorld* const World = OwnerState ? MarkerOwner->GetWorld() : nullptr;
    AGameStateBase* const GameState = World ? World->GetGameState() : nullptr;
    if (!GameState)
    {
        return;
    }
    const TArray<APlayerState*>& PlayerArray = GameState->PlayerArray;
    for (APlayerState* PlayerState : PlayerArray)
    {
        const AFortPlayerStateAthena* const Other = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (!Other || Other == OwnerState || Other->TeamIndex != OwnerState->TeamIndex || Other->SquadId != OwnerState->SquadId)
        {
            continue;
        }
        UObject* const Bot = reinterpret_cast<UObject*>(Other->GetOwner());
        // A Decoy Grenade's copy isn't its thrower's squadmate; a Marauder is another Marauder's.
        if (Bot && Bot->IsA(BotClass) && (!UFortServerBotManagerAthena::IsNonParticipant(Bot) || UFortServerBotManagerAthena::IsNonParticipant(reinterpret_cast<const UObject*>(OwnerState->GetOwner()))))
        {
            Reflection::FParams Params(OnServerMarkerAdded, true);
            if (FFortWorldMarkerData* const MarkerData = static_cast<FFortWorldMarkerData*>(Params.GetAddress(L"MarkerData")))
            {
                FillMarkerData(*MarkerData, MarkerRequest, MarkerOwner);
                Params.Call(Bot);
            }
        }
    }
#endif
}

// 11.00's "Mark an Uncommon, Rare and Epic item" (Quest_S11_W02_06: mark_item_uncommon/rare/epic, Type AthenaMarker, target
// Rarity.Uncommon/Rare/VeryRare) has no sender left: none of the build's typed stat event calls is AthenaMarker (CL-9603448's
// 20 calls of the stripped wrapper +0x1BD44F0 carry Kill, KillContribution, Visit, Land, Interact, Heal, PlaceTrap,
// DownOrElim, StormPhase, WaveComplete, DistanceTraveled, the vehicle ones and ComplexCustom). 🟡 Epic's went with the
// stripped server half above: a marked pickup is the target, its item's tags (the rarity among them) the target tags; any
// other marked actor is the target with its own tags (10.30's "Mark a chest": Building.Type.Container.TreasureChest).
static void SendMarkerStatEvent(AFortPlayerControllerAthena* Controller, const FFortClientMarkerRequest& MarkerRequest)
{
#if WITH_SERVER_CODE
    static const EFortQuestObjectiveStatEvent AthenaMarker{ EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"AthenaMarker") };
    AActor* MarkedActor = MarkerRequest.MarkedActor;
    AFortPickup* Pickup = MarkedActor ? Cast<AFortPickup>(reinterpret_cast<UObject*>(MarkedActor)) : nullptr;
    UFortItemDefinition* ItemDefinition = Pickup ? static_cast<UFortItemDefinition*>(Pickup->PrimaryPickupItemEntry.ItemDefinition) : nullptr;
    UFortRegisteredPlayerInfo* PlayerInfo = Controller->MyPlayerInfo;
    UFortQuestManager* QuestManager = PlayerInfo && Configuration::Get().IsBattleRoyale() ? PlayerInfo->GetAthenaQuestManager() : nullptr;
    if (static_cast<uint8_t>(AthenaMarker) == Reflection::InvalidEnumValue || !MarkedActor || (Pickup && !ItemDefinition) || !QuestManager)
    {
        return;
    }
    FGameplayTagContainer TargetTags;
    if (ItemDefinition)
    {
        TargetTags = ItemDefinition->GameplayTags;
    }
    else
    {
        UFortQuestManager::AppendOwnedGameplayTags(reinterpret_cast<UObject*>(MarkedActor), TargetTags);
    }
    FGameplayTagContainer SourceTags;
    FGameplayTagContainer ContextTags;
    QuestManager->GetSourceAndContextTags(SourceTags, ContextTags);
    QuestManager->SendStatEvent(AthenaMarker, reinterpret_cast<UObject*>(MarkedActor), TargetTags, SourceTags, ContextTags, 1, false);
#endif
}

void UAthenaMarkerComponent::ServerRemoveMapMarker_Implementation(FMarkerID MarkerID, uint32_t CancelReason)
{
#if WITH_SERVER_CODE
    // A bot's marker stays, as on 12.30 (nothing to tell a squad of players). On 12.40 its entry holds the marker object:
    // dropped uncancelled, the marker would cancel itself from its destructor (0x19F19D0) inside garbage collection.
    // 12.40's senders of the request are the player's marker UI (0x19F9A40, 0x1A0D4C0), not the bots' tasks.
    if (Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(GetOwner())))
    {
        return;
    }
    const AFortPlayerControllerAthena* const Controller = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(GetOwner()));
    if (FCoreAthenaBotManager* const BotManager = Controller && !FCoreAthenaBotManager::HasNativePlayerBots() ? FCoreAthenaBotManager::Get() : nullptr)
    {
        BotManager->OnSquadMarkerRemoved(Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))), MarkerID.InstanceID);
    }
    if (HasMarkerContainer())
    {
        RemoveReplicatedMarker(this, MarkerID);
        for (UAthenaMarkerComponent* Squadmate : GetSquadMarkerComponents(this))
        {
            RemoveReplicatedMarker(Squadmate, MarkerID);
        }
        return;
    }
    // By id: the client may take the old marker back after it placed the next one.
    PlayerLocationMarkers.RemoveAll([this, &MarkerID](const FPlayerLocationMarker& Placed) { return Placed.MarkerComponent.Get() == this && Placed.InstanceID == MarkerID.InstanceID; });
    for (UAthenaMarkerComponent* Squadmate : GetSquadMarkerComponents(this))
    {
        Squadmate->ClientCancelMarker(MarkerID);
    }
#endif
}

TOptional<FVector> UAthenaMarkerComponent::GetCurrentLocationMarkerPosition()
{
#if WITH_SERVER_CODE
    if (!HasMarkerContainer())
    {
        const FPlayerLocationMarker* const Placed = PlayerLocationMarkers.FindByPredicate([this](const FPlayerLocationMarker& Marker) { return Marker.MarkerComponent.Get() == this; });
        return Placed ? TOptional<FVector>(Placed->Position) : TOptional<FVector>();
    }
    const AController* const Controller = Cast<AController>(reinterpret_cast<UObject*>(GetOwner()));
    const UObject* const PlayerState = Controller ? reinterpret_cast<const UObject*>(static_cast<APlayerState*>(Controller->PlayerState)) : nullptr;
    FFortWorldMarkerContainer& Container = MarkerStream;
    TStructArray<FFortWorldMarkerData>& Entries = Container.Markers;
    // The newest first.
    for (int32_t Index = Entries.Num() - 1; PlayerState && Index >= 0; --Index)
    {
        const FFortWorldMarkerData& Entry = Entries[Index];
        if (Entry.MarkerType == EFortWorldMarkerType::GetLocation() && reinterpret_cast<const UObject*>(static_cast<AFortPlayerState*>(Entry.Owner)) == PlayerState)
        {
            return TOptional<FVector>(Entry.BasePosition);
        }
    }
#endif
    return {};
}

// The squadmates' marker components: the other human players of the owner's team and squad.
static TArray<UAthenaMarkerComponent*> GetSquadMarkerComponents(const UAthenaMarkerComponent* MarkerComponent)
{
    TArray<UAthenaMarkerComponent*> Components;
    AFortPlayerControllerAthena* Controller = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(MarkerComponent->GetOwner()));
    AFortPlayerStateAthena* OwnerState = Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    UWorld* World = Controller ? Controller->GetWorld() : nullptr;
    AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
    if (!OwnerState || !GameState)
    {
        return Components;
    }

    const TArray<APlayerState*>& PlayerArray = GameState->PlayerArray;
    for (APlayerState* PlayerState : PlayerArray)
    {
        AFortPlayerStateAthena* Other = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (!Other || Other == OwnerState || Other->TeamIndex != OwnerState->TeamIndex || Other->SquadId != OwnerState->SquadId)
        {
            continue;
        }
        // A bot's player state belongs to its AI controller, which has no marker component.
        AFortPlayerControllerAthena* OtherController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Other->GetOwner()));
        if (UAthenaMarkerComponent* Markers = OtherController ? static_cast<UAthenaMarkerComponent*>(OtherController->MarkerComponent) : nullptr)
        {
            Components.Add(Markers);
        }
    }
    return Components;
}

// The squadmate's copy of the marker as the owner's client filled it: the owner and its id, the request's type and
// vectors, the marked actor and its class, and the item when it is a pickup.
static void FillMarkerData(FFortWorldMarkerData& MarkerData, const FFortClientMarkerRequest& MarkerRequest, AFortPlayerState* MarkerOwner)
{
    MarkerData.MarkerID = FMarkerID{ reinterpret_cast<APlayerState*>(MarkerOwner)->PlayerId, MarkerRequest.InstanceID };
    MarkerData.Owner = MarkerOwner;
    MarkerData.MarkerType = MarkerRequest.MarkerType;
    MarkerData.BasePosition = MarkerRequest.BasePosition;
    MarkerData.BasePositionOffset = MarkerRequest.BasePositionOffset;
    MarkerData.WorldNormal = MarkerRequest.WorldNormal;
    MarkerData.bIncludeSquad = MarkerRequest.bIncludeSquad;
    MarkerData.bUseHoveredMarkerDetail = MarkerRequest.bUseHoveredMarkerDetail;
    if (AActor* MarkedActor = MarkerRequest.MarkedActor)
    {
        MarkerData.SetMarkedActor(MarkedActor);
        MarkerData.GetMember_MarkedActorClass().SetPath(MarkedActor->GetClass()->GetPathName());
        if (AFortPickup* Pickup = Cast<AFortPickup>(reinterpret_cast<UObject*>(MarkedActor)))
        {
            MarkerData.ItemDefinition = Pickup->PrimaryPickupItemEntry.ItemDefinition;
            MarkerData.ItemCount = Pickup->PrimaryPickupItemEntry.Count;
        }
    }
}

// 12.40+: the marked actor's own part of the marker, as the owner's client added it before sending the request
// (UAthenaMarkerComponent::BuildMarkerDataForActor, 12.50 CL-13137020 0x1A42630, ends with the actor's
// IFortMarkableActorInterface::SetupMarkerFor): ABuildingProp's (0x1B910C0) sets its BasePositionOffset and its display
// info (FFortWorldMarkerData::SetCustomDisplayInfo 0x1A5D7C0: bHasCustomDisplayInfo, CustomDisplayInfo), ABuildingContainer's
// (0x19F79C0) its display info, AFortPickup's (21.40 0x14A2AFDB0) its item and count. A squadmate's client names the marker
// from them (UFortMarkerDetailsTable::GetDisplayInfoForMarkerData, 0x1A4B1F0): without them a phone booth is the type's
// default, "Item" (#1193). 🟡 Epic's server half is stripped in every build (21.40's request carries ItemDefinition but no
// display info, so its server too must have asked the actor): most likely it called SetupMarkerFor as the client does.
static void SetupMarkerForMarkedActor(FFortWorldMarkerData& MarkerData, const FFortClientMarkerRequest& MarkerRequest, AFortPlayerControllerAthena* Marker)
{
    AActor* const MarkedActor = MarkerRequest.MarkedActor;
    UClass* const MarkableActorInterface = MarkedActor && Marker && Natives::IFortMarkableActorInterface_SetupMarkerForIndex >= 0 && Natives::UObject_GetInterfaceAddress
        ? UFortMarkableActorInterface::StaticClass() : nullptr;
    if (!MarkableActorInterface || reinterpret_cast<UObject*>(MarkedActor)->IsPendingKill())
    {
        return;
    }
    if (IFortMarkableActorInterface* const Markable = static_cast<IFortMarkableActorInterface*>(Natives::UObject_GetInterfaceAddress(reinterpret_cast<UObject*>(MarkedActor), MarkableActorInterface)))
    {
        Markable->SetupMarkerFor(Marker, MarkerData);
    }
}

void UAthenaMarkerComponent::ClientAddMarker(const FFortClientMarkerRequest& MarkerRequest, AFortPlayerState* MarkerOwner)
{
    Reflection::FParams Params(StaticFunction_ClientAddMarker(), true);
    if (FFortWorldMarkerData* MarkerData = static_cast<FFortWorldMarkerData*>(Params.GetAddress(L"MarkerData")))
    {
        FillMarkerData(*MarkerData, MarkerRequest, MarkerOwner);
        Params.Call(this);
    }
}

void UAthenaMarkerComponent::ClientCancelMarker(FMarkerID MarkerID)
{
    Reflection::FParams Params(StaticFunction_ClientCancelMarker(), true);
    if (Params.Set(L"MarkerID", MarkerID))
    {
        Params.Call(this);
    }
}

static void ServerAddMapMarker_ImplementationHK(UAthenaMarkerComponent* This, const FFortClientMarkerRequest& MarkerRequest)
{
    This->ServerAddMapMarker_Implementation(MarkerRequest);
}

static void ServerRemoveMapMarker_ImplementationHK(UAthenaMarkerComponent* This, FMarkerID MarkerID, uint32_t CancelReason)
{
    This->ServerRemoveMapMarker_Implementation(MarkerID, CancelReason);
}

void UAthenaMarkerComponent::HookVTables()
{
#if WITH_SERVER_CODE
    // 8.20+ only: 8.00's ServerAddMapMarker takes the whole FFortWorldMarkerData and its ClientAddMarker an owner too.
    // 12.40+ has no client RPCs but the replicated container.
    const bool bClientRPCs = FindStaticFunction_ClientAddMarker() && FindStaticFunction_ClientCancelMarker();
    if (!StaticClass() || !FFortClientMarkerRequest::StaticStruct() || !FFortWorldMarkerData::StaticStruct() || !FindStaticFunction_ServerAddMapMarker()
        || !FindStaticFunction_ServerRemoveMapMarker() || (!bClientRPCs && !HasMarkerContainer()))
    {
        return;
    }
    UObject* Default = StaticClass()->GetDefaultObject(false);
    void** VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const int32_t AddIndex = Finder::ImplementationIndex(FindStaticFunction_ServerAddMapMarker());
    const int32_t RemoveIndex = Finder::ImplementationIndex(FindStaticFunction_ServerRemoveMapMarker());
    if (!VTable || AddIndex < 0 || RemoveIndex < 0)
    {
        UE_LOG(LogFort, Error, TEXT("Finder: UAthenaMarkerComponent's ServerAddMapMarker/ServerRemoveMapMarker slots not found (0x%X, 0x%X)"), AddIndex, RemoveIndex);
        return;
    }
    if (VTable[AddIndex] != Natives::SharedEmptyFunction || VTable[RemoveIndex] != Natives::SharedEmptyFunction)
    {
        UE_LOG(LogFort, Log, TEXT("Finder: UAthenaMarkerComponent::ServerAddMapMarker (slot 0x%X) and ServerRemoveMapMarker (slot 0x%X) are native in this build"), AddIndex, RemoveIndex);
        return;
    }
    // UAthenaMarkerComponent is final (no subclasses), so its own vtable is the one to swap.
    Hooks::SwapVTable(L"UAthenaMarkerComponent::ServerAddMapMarker_Implementation", VTable, AddIndex, reinterpret_cast<void*>(&ServerAddMapMarker_ImplementationHK));
    Hooks::SwapVTable(L"UAthenaMarkerComponent::ServerRemoveMapMarker_Implementation", VTable, RemoveIndex, reinterpret_cast<void*>(&ServerRemoveMapMarker_ImplementationHK));
    UE_LOG(LogFort, Log, TEXT("Finder: UAthenaMarkerComponent::ServerAddMapMarker (slot 0x%X) and ServerRemoveMapMarker (slot 0x%X) are stripped, restored: squad markers reach the squad"), AddIndex, RemoveIndex);
    AddMarkedActorNatives();
    // Found now rather than at a bot's first marker: a string search in a match would stall the server.
    if (HasMarkerContainer())
    {
        Finder::AthenaMarkerComponentCreateMarkerInstance(FFortWorldMarkerData::GetMarkerInstanceOffset());
        Finder::FortMarkableActorInterfaceSetupMarkerForIndex(UFortMarkableActorInterface::StaticClass(), FFortWorldMarkerData::GetMarkerTypeOffset());
    }
#endif
}
