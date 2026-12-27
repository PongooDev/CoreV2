#pragma once

#include "Components/ActorComponent.h"
#include "Engine/NetSerialization.h"
#include "StructArray.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "UObject/Stack.h"
#include "UObject/AssetPtr.h"

class AFortAthenaAIBotController;
class AFortPlayerControllerAthena;
class AFortPickup;
class AFortPlayerState;
class UFortItemDefinition;
class UFortWorldMarker;

class EFortWorldMarkerType
{
    DefineUnrealEnum(EFortWorldMarkerType, FortniteGame)
    DefineUEnumValue(Location)
    DefineUEnumValue(Enemy)
};

// A marker's id: its owner's PlayerId and the owner's running count of markers (8.00+, 8 bytes).
struct FMarkerID
{
    int32_t PlayerID = -1;
    int32_t InstanceID = -1;

    bool operator==(const FMarkerID& Other) const { return PlayerID == Other.PlayerID && InstanceID == Other.InstanceID; }
};
static_assert(sizeof(FMarkerID) == 8);

// What a player's client asks the server to mark (8.20+; 0x38 bytes, 12.40 0x40): the client keeps the rest of
// FFortWorldMarkerData.
struct FFortClientMarkerRequest
{
    DefineUnrealStruct(FFortClientMarkerRequest, FortniteGame)

public:
    DefineUProperty(int32_t, InstanceID)
    DefineUProperty(uint8_t, MarkerType)
    // WorldPosition / WorldPositionOffset up to 12.30.
    DefineRenamedUProperty(FVector, BasePosition, WorldPosition)
    DefineRenamedUProperty(FVector, BasePositionOffset, WorldPositionOffset)
    DefineUProperty(FVector, WorldNormal)
    DefineUProperty(AActor*, MarkedActor)
    // 12.40+: whether the squad sees it.
    DefineOptionalUProperty(bool, bIncludeSquad)
    DefineOptionalUProperty(bool, bUseHoveredMarkerDetail)
};

// A marker as every client of the squad shows it (8.20 to 9.10: 0x100 bytes, 9.20+: 0x108; 12.40: 0x100, an item of
// the component's FFortWorldMarkerContainer). Only the members the server fills are declared; the rest stay as
// InitializeStruct leaves them, or as the marked actor's IFortMarkableActorInterface::SetupMarkerFor fills them (12.40+:
// CustomDisplayInfo and bHasCustomDisplayInfo, 12.50 +0x90 and +0x89). The FFastArraySerializerItem members are only
// there from 12.40.
struct FFortWorldMarkerData : public FFastArraySerializerItem
{
    DefineUnrealStruct(FFortWorldMarkerData, FortniteGame)

public:
    DefineUProperty(FMarkerID, MarkerID)
    DefineUProperty(AFortPlayerState*, Owner)
    DefineUProperty(uint8_t, MarkerType)
    static int32_t GetMarkerTypeOffset() { return Member_MarkerType.IsAvailable() ? Member_MarkerType.GetOffsetChecked() : -1; }
    // WorldPosition / WorldPositionOffset up to 12.30.
    DefineRenamedUProperty(FVector, BasePosition, WorldPosition)
    DefineRenamedUProperty(FVector, BasePositionOffset, WorldPositionOffset)
    DefineUProperty(FVector, WorldNormal)
    DefineUProperty(UFortItemDefinition*, ItemDefinition)
    DefineOptionalUProperty(int32_t, ItemCount) // 9.20+
    DefineUProperty(TAssetPtr<UClass>, MarkedActorClass)
    // MarkedActor is a soft pointer up to 12.30 and an AActor* from 12.40: the second name reaches the 12.40 member
    // (MarkedActorObject isn't reflected, so the lookup falls through to MarkedActor). Each is missing where the other is.
    DefineUProperty(TAssetPtr<AActor>, MarkedActor)
    DefineRenamedUProperty(AActor*, MarkedActorObject, MarkedActor)
    DefineOptionalUProperty(bool, bIncludeSquad) // 12.40+
    DefineOptionalUProperty(bool, bUseHoveredMarkerDetail) // 12.40+
    // 12.40+: the entry's marker object (Transient, RepSkip), which the build's own marker code reads.
    DefineOptionalUProperty(UFortWorldMarker*, MarkerInstance)
    static int32_t GetMarkerInstanceOffset() { return Member_MarkerInstance.IsAvailable() ? Member_MarkerInstance.GetOffsetChecked() : -1; }

    // The marked actor, by whichever member the build has.
    void SetMarkedActor(AActor* Actor);
    // 12.40+ (up to 12.30 the member is a path, which isn't looked up here).
    bool IsMarkedActor(const AActor* Actor);
};

// 12.40+: the component's markers, replicated to its owning client as a fast array (MarkerStream). The client's
// PostReplicatedAdd (12.40 0x1A0C040) shows each new one through the local add (0x1A072B0), which swaps out its own
// local copy of the same owner and MarkerID.
struct FFortWorldMarkerContainer : public FFastArraySerializer
{
    DefineUnrealStruct(FFortWorldMarkerContainer, FortniteGame)

public:
    DefineUStructArrayProperty(FFortWorldMarkerData, Markers)

    // 21.40's names. The entry with MarkerID, else a new one (the caller fills it and marks it dirty).
    FFortWorldMarkerData& AddOrGetMarker(FMarkerID MarkerID);
    bool RemoveMarker(FMarkerID MarkerID);
};

class UAthenaMarkerComponent;

// A marker as its component keeps it in MarkerStream.
class UFortWorldMarker : public UObject
{
    DefineUnrealClass(UFortWorldMarker, FortniteGame)

public:
    DefineUProperty(UAthenaMarkerComponent*, MarkerComponent)
    // Data up to 12.30.
    DefineRenamedUStructProperty(FFortWorldMarkerData, MarkerDataCache, Data)
    static bool IsAvailable() { return StaticClass() && Member_MarkerComponent.IsAvailable() && Member_MarkerDataCache.IsAvailable(); }
};

// Battle Royale's map and world markers (8.00+), a component of each AFortPlayerControllerAthena (MarkerComponent).
// The owner's client places a marker itself and asks the server to show it to the squad: ServerAddMapMarker, then
// ClientAddMarker on each squadmate's component; ServerRemoveMapMarker, then ClientCancelMarker. 12.40 drops both client
// RPCs: the server adds the marker to each squadmate's MarkerStream instead and takes it out again.
class UAthenaMarkerComponent : public UActorComponent
{
    DefineUnrealClass(UAthenaMarkerComponent, FortniteGame)
    DefineUFunction(ServerAddMapMarker)
    DefineUFunction(ServerRemoveMapMarker)
    DefineUFunction(ClientAddMarker)
    DefineUFunction(ClientCancelMarker)

public:
    void ServerAddMapMarker_Implementation(const FFortClientMarkerRequest& MarkerRequest);
    void ServerRemoveMapMarker_Implementation(FMarkerID MarkerID, uint32_t CancelReason);
    // Core's name: the server marks an actor for the component's player, and for the squad with bIncludeSquad (12.40+).
    void AddServerMarker(AActor* MarkedActor, bool bIncludeSquad, bool bUseHoveredMarkerDetail);

    // The server's half of a marked actor going away: the marker goes from this component's player (see the .cpp).
    void PickedUp(AFortPickup* Pickup, AActor* InteractingPawn);
    void ActorDestroyed(AActor* DestroyedActor);
    DECLARE_FUNCTION(execPickedUp);
    DECLARE_FUNCTION(execActorDestroyed);

    // Where the build strips them (8.20+): their _Implementation slots hold the shared empty function.
    static void HookVTables();

private:
    // Up to 12.30 MarkerStream is the array of marker objects (MarkerObjects isn't reflected: the lookup falls through to
    // MarkerStream, which from 12.40 is the container and so missing here).
    DefineRenamedUProperty(TArray<UFortWorldMarker*>, MarkerObjects, MarkerStream)
    DefineUStructProperty(FFortWorldMarkerContainer, MarkerStream)

public:
    // 12.40+.
    static bool HasMarkerContainer() { return FFortWorldMarkerContainer::StaticStruct() && Member_MarkerStream.IsAvailable(); }
    static bool HasMarkerObjects() { return Member_MarkerObjects.IsAvailable(); }
    // The RPCs to a squadmate's client (up to 12.30).
    void ClientAddMarker(const FFortClientMarkerRequest& MarkerRequest, AFortPlayerState* MarkerOwner);
    void ClientCancelMarker(FMarkerID MarkerID);

    // Epic's GetCurrentLocationMarker (21.40 0x1492319F0: the Location marker of MarkerStream whose Owner is the
    // component's player) and FFortWorldMarkerData::GetCurrentPosition in one: the server's entries have no
    // UFortWorldMarker to return.
    TOptional<FVector> GetCurrentLocationMarkerPosition();
};
