#pragma once

#include "Components/ActorComponent.h"
#include "Math/Vector.h"
#include "UObject/AssetPtr.h"

class AFortPlayerControllerAthena;
class AFortPlayerState;
class UFortItemDefinition;

// A marker's id: its owner's PlayerId and the owner's running count of markers (8.00+, 8 bytes).
struct FMarkerID
{
    int32_t PlayerID = -1;
    int32_t InstanceID = -1;
};
static_assert(sizeof(FMarkerID) == 8);

// What a player's client asks the server to mark (8.20+; 0x38 bytes): the client keeps the rest of FFortWorldMarkerData.
struct FFortClientMarkerRequest
{
    DefineUnrealStruct(FFortClientMarkerRequest, FortniteGame)

public:
    DefineUProperty(int32_t, InstanceID)
    DefineUProperty(uint8_t, MarkerType)
    DefineUProperty(FVector, WorldPosition)
    DefineUProperty(FVector, WorldPositionOffset)
    DefineUProperty(FVector, WorldNormal)
    DefineUProperty(AActor*, MarkedActor)
};

// A marker as every client of the squad shows it (8.20 to 9.10: 0x100 bytes, 9.20+: 0x108). Only the members the
// server fills are declared; the rest stay as InitializeStruct leaves them.
struct FFortWorldMarkerData
{
    DefineUnrealStruct(FFortWorldMarkerData, FortniteGame)

public:
    DefineUProperty(FMarkerID, MarkerID)
    DefineUProperty(AFortPlayerState*, Owner)
    DefineUProperty(uint8_t, MarkerType)
    DefineUProperty(FVector, WorldPosition)
    DefineUProperty(FVector, WorldPositionOffset)
    DefineUProperty(FVector, WorldNormal)
    DefineUProperty(UFortItemDefinition*, ItemDefinition)
    DefineOptionalUProperty(int32_t, ItemCount) // 9.20+
    DefineUProperty(TAssetPtr<UClass>, MarkedActorClass)
    DefineUProperty(TAssetPtr<AActor>, MarkedActor)
};

// Battle Royale's map and world markers (8.00+), a component of each AFortPlayerControllerAthena (MarkerComponent).
// The owner's client places a marker itself and asks the server to show it to the squad: ServerAddMapMarker, then
// ClientAddMarker on each squadmate's component; ServerRemoveMapMarker, then ClientCancelMarker.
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

    // Where the build strips them (8.20+): their _Implementation slots hold the shared empty function.
    static void HookVTables();

private:
    // The squadmates' marker components: the other human players of the owner's team and squad.
    TArray<UAthenaMarkerComponent*> GetSquadMarkerComponents() const;
    void ClientAddMarker(const FFortClientMarkerRequest& MarkerRequest, AFortPlayerState* MarkerOwner, int32_t OwnerPlayerID);
    void ClientCancelMarker(FMarkerID MarkerID);
    // The marking player's AthenaMarker stat event, for a marked pickup.
    static void SendMarkerStatEvent(AFortPlayerControllerAthena* Controller, const FFortClientMarkerRequest& MarkerRequest);

    static void ServerAddMapMarker_ImplementationHK(UAthenaMarkerComponent* This, const FFortClientMarkerRequest& MarkerRequest);
    static void ServerRemoveMapMarker_ImplementationHK(UAthenaMarkerComponent* This, FMarkerID MarkerID, uint32_t CancelReason);
};
