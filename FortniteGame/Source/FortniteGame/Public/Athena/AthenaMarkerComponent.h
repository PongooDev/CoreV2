#pragma once

#include "Components/ActorComponent.h"
#include "Engine/NetSerialization.h"
#include "StructArray.h"
#include "Math/Vector.h"
#include "UObject/AssetPtr.h"

class AFortAthenaAIBotController;
class AFortPlayerControllerAthena;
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
// InitializeStruct leaves them. The FFastArraySerializerItem members are only there from 12.40.
struct FFortWorldMarkerData : public FFastArraySerializerItem
{
    DefineUnrealStruct(FFortWorldMarkerData, FortniteGame)

public:
    DefineUProperty(FMarkerID, MarkerID)
    DefineUProperty(AFortPlayerState*, Owner)
    DefineUProperty(uint8_t, MarkerType)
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

    // Where the build strips them (8.20+): their _Implementation slots hold the shared empty function.
    static void HookVTables();

private:
    // Up to 12.30 MarkerStream is the array of marker objects (MarkerObjects isn't reflected: the lookup falls through to
    // MarkerStream, which from 12.40 is the container and so missing here).
    DefineRenamedUProperty(TArray<UFortWorldMarker*>, MarkerObjects, MarkerStream)
    DefineUStructProperty(FFortWorldMarkerContainer, MarkerStream)
    // 12.40+.
    static bool HasMarkerContainer() { return FFortWorldMarkerContainer::StaticStruct() && Member_MarkerStream.IsAvailable(); }
    void AddReplicatedMarker(const FFortClientMarkerRequest& MarkerRequest, AFortPlayerState* MarkerOwner);
    void RemoveReplicatedMarker(FMarkerID MarkerID);
    // The squadmates' marker components: the other human players of the owner's team and squad.
    TArray<UAthenaMarkerComponent*> GetSquadMarkerComponents() const;
    // Epic's player bots (11.00+) lead their squads by map marker. The squad's leader (GetSquadLeader, 11.11 CL-10082788
    // 0x10B8F00) marks where it jumps (0x12671D0) and each place it goes next (0x1267D70), and the others read the marker of
    // type Location off its MarkerStream (0x10B9190) for their own jump, glide and next place. The local add that fills
    // MarkerStream (0x1417C90) is for player controllers only, so a bot's marker got there through the stripped server half
    // or not at all: every bot but the leader stayed on the bus until the drop's end and then went its own way (#921).
    void AddBotMarker(AFortAthenaAIBotController* Bot, const FFortClientMarkerRequest& MarkerRequest);
    void SetBotLocationMarker(const FFortClientMarkerRequest& MarkerRequest);
    // The squad's bots hear of a marker (AFortAthenaAIBotController::OnServerMarkerAdded, 11.11 0x10C0940): an enemy that a
    // squadmate, player or bot, marked is a threat to them. Its sender is this component's native event (+0xE0), which went
    // with the server half too.
    void TellSquadBots(AFortPlayerState* MarkerOwner, const FFortClientMarkerRequest& MarkerRequest) const;
    static void FillMarkerData(FFortWorldMarkerData& MarkerData, const FFortClientMarkerRequest& MarkerRequest, AFortPlayerState* MarkerOwner);
    void ClientAddMarker(const FFortClientMarkerRequest& MarkerRequest, AFortPlayerState* MarkerOwner);
    void ClientCancelMarker(FMarkerID MarkerID);
    // The marking player's AthenaMarker stat event, for a marked pickup.
    static void SendMarkerStatEvent(AFortPlayerControllerAthena* Controller, const FFortClientMarkerRequest& MarkerRequest);

    static void ServerAddMapMarker_ImplementationHK(UAthenaMarkerComponent* This, const FFortClientMarkerRequest& MarkerRequest);
    static void ServerRemoveMapMarker_ImplementationHK(UAthenaMarkerComponent* This, FMarkerID MarkerID, uint32_t CancelReason);
};
