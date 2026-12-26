#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/Box.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Misc/Guid.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/ScriptDelegates.h"
#include "Templates/SharedPointer.h"
#include "Weapons/FortWeapon.h"

class AActor;
class AFortPlayerController;
class AFortVolume;
class AFortVolumeManager;
class AFortPlayerControllerAthena;
class UFortCreativeUserPrefabItemDefinition;
class UFortPlaysetItemDefinition;
class ULevel;
struct FCreativeUserContent;

// Core's: where a player stands and looks, as the server knows it.
struct FCreativeMoveToolView
{
    FVector Pawn;
    // The origin where the server has no camera of the client's.
    FVector Camera;
    FRotator Rotation;
};

// The phone's ways of moving a selection (Creative, from 7.00).
class UObjectInteractionBehavior : public UActorComponent
{
    DefineUnrealClass(UObjectInteractionBehavior, FortniteGame)
    DefineUFunction(StartCreativeInteractionOnServer)
    DefineUFunction(PlayGameplayAbility)

public:
    DefineUProperty(UClass*, FailAbility)
    DefineUProperty(int32_t, Priority)

    void StartCreativeInteractionOnServer();
    void PlayGameplayAbility(UClass* ActivatedAbilityClass);
};

class UMoveObjectsFreely : public UObjectInteractionBehavior
{
    DefineUnrealClass(UMoveObjectsFreely, FortniteGame)
};

class UMoveBuildingsOnGrid : public UObjectInteractionBehavior
{
    DefineUnrealClass(UMoveBuildingsOnGrid, FortniteGame)
};

struct FCreativeSelectedActorInfo
{
    DefineUnrealStruct(FCreativeSelectedActorInfo, FortniteGame)

public:
    DefineUProperty(AActor*, Actor)
    // Renamed in 14.00 (CL-14211474). The value is the same: its drag (0x2CBFA60) composes it with the selection's transform as
    // 13.40's does (0x2C577D0).
    DefineRenamedUProperty(FTransform, UnscaledActorToSelectionAtDragStart, ActorToSelectionAtDragStart)
    DefineUProperty(FVector, DragStartGridSnapPoint)
    DefineUProperty(float, OriginalRelevancyDistance)
    DefineUProperty(bool, bWasCollisionEnabled)
    DefineUProperty(bool, bWasDormant)
};

// 0x10 up to 12.30; 12.40 (CL-12837456) appends bSpawnedActorIsForPreview (0x18), so NewlyPlacedActors is walked with the
// build's size (#1150: a 0x10 stride gave the replicated array's second pair from past its allocation).
struct FOriginalAndSpawnedPair
{
    DefineUnrealStruct(FOriginalAndSpawnedPair, FortniteGame)

public:
    DefineUProperty(AActor*, OriginalActor)
    DefineUProperty(AActor*, SpawnedActor)
    DefineOptionalUProperty(bool, bSpawnedActorIsForPreview)
};

struct FFlashCountedActorInfo
{
    DefineUnrealStruct(FFlashCountedActorInfo, FortniteGame)

public:
    DefineUStructArrayProperty(FCreativeSelectedActorInfo, Actors)
    DefineUProperty(int8_t, FlashCounter)
};

// The level save's copy of an actor (Epic's FActorTemplateRecord, unreflected): its class, its components' and its own
// SaveGame properties, as ULevelSaveRecord's CreateTemplate writes it (9.00 0x152B510, 8.51 0x1484DE0).
// 10.40 (CL-9380822, CreateTemplate 0x17262F0) appends each record's DataHash (FActorTemplateRecord::CalculateRecordHash):
// a component record is 0x48 there (Natives::LevelSave_ComponentRecordSize), so the components are walked with the
// build's size rather than as a TArray<FComponentRecord>.
struct FActorTemplateRecord
{
    struct FComponentRecord
    {
        FName ComponentName;
        int32_t ComponentClassWeak[2];
        int32_t ComponentClassTag;
        int32_t Padding;
        FName ComponentClassPath;
        FString ComponentClassSubPath;
        TArray<uint8_t> ComponentData;
    };

    FActorTemplateRecord() = default;
    FActorTemplateRecord(const FActorTemplateRecord&) = delete;
    FActorTemplateRecord& operator=(const FActorTemplateRecord&) = delete;
    ~FActorTemplateRecord();

    // The class the record spawns (its TSoftClassPtr, set from a live class by CreateTemplate).
    UClass* GetActorClass() const;

    int64_t ID = 0;
    int32_t ActorClassWeak[2] = { -1, 0 };
    int32_t ActorClassTag = 0;
    int32_t Padding = 0;
    FName ActorClassPath;
    FString ActorClassSubPath;
    FScriptArray ActorComponents;
    TArray<uint8_t> ActorData;
    // 10.40+ only; older builds' CreateTemplate leaves it alone.
    uint32_t DataHash = 0;
};

// A level save record's actor: the template it spawns and where, from the record's centre (11.10 CL-9901083's spawner
// 0x18CAA60 steps by 0x60 and reads TemplateRecordID, ActorId and the transform).
struct alignas(16) FActorInstanceRecord
{
    uint64_t RecordID = 0;
    int32_t TemplateRecordID = 0;
    int32_t Padding = 0;
    FName ActorId;
    uint64_t Unknown = 0;
    FTransform RelativeTransform;
    uint64_t UnknownTail[2] = {};
};

static_assert(offsetof(FActorInstanceRecord, ActorId) == 0x10 && offsetof(FActorInstanceRecord, RelativeTransform) == 0x20 && sizeof(FActorInstanceRecord) == 0x60);

// 12.00 (CL-11556442) keys ULevelSaveRecord::ActorInstanceRecords by FGuid and grows the record to 0x70: its spawner
// (0x1E56090) steps by 0x70 and reads TemplateRecordID +0x8, the FGuid ActorId +0x18 and the transform +0x30 (rotation,
// translation, scale). The struct has no reflected members, so the layout is taken by its reflected size.
struct alignas(16) FActorInstanceRecordGuid
{
    uint64_t RecordID = 0;
    int32_t TemplateRecordID = 0;
    int32_t Padding = 0;
    uint64_t Unknown = 0;
    FGuid ActorId;
    FTransform RelativeTransform;
    uint64_t UnknownTail[2] = {};
};

static_assert(offsetof(FActorInstanceRecordGuid, ActorId) == 0x18 && offsetof(FActorInstanceRecordGuid, RelativeTransform) == 0x30 && sizeof(FActorInstanceRecordGuid) == 0x70);
static_assert(sizeof(FActorTemplateRecord::FComponentRecord) == 0x40);
static_assert(sizeof(FActorTemplateRecord) == 0x58);

// The Creative phone (Epic's AFortCreativeMoveTool, Creative/FortCreativeMoveTool.cpp). 9.00 (CL-6337466) compiled its
// selection and spawning server code out; Core restores it from 8.51's (CL-6165369).
class AFortCreativeMoveTool : public AFortWeapon
{
    DefineUnrealClass(AFortCreativeMoveTool, FortniteGame)
    DefineUFunction(ServerStartInteracting)
    DefineUFunction(ServerDuplicateStartInteracting)
    DefineUFunction(ServerSpawnActorWithTransform)
    DefineUFunction(ServerSpawnSelectedActorsWithTransform)
    DefineUFunction(ServerAddToQuickBar)
    DefineUFunction(ServerClearMovementMode)
    DefineUFunction(ClientStartInteracting)
    DefineUFunction(ClientAddToQuickBarComplete)
    DefineUFunction(ServerClearQuickBarSlot)
    DefineUFunction(ClientClearQuickBarSlotComplete)
    DefineUFunction(RemoteClientsUpdateSelectedActors)
    DefineUFunction(MulticastSetCollisionForActor)
    DefineUFunction(MulticastRestoreCutActors)
    DefineUFunction(HandleCopyPickupPressed)
    DefineUFunction(ClientAddItemToMoveToolComplete)
    DefineUFunction(ServerAddItemToMoveTool)
    DefineUFunction(OnPlaysetSelected)

public:
    DefineUFunction(MulticastForceMoveActor)
    DefineUProperty(UObjectInteractionBehavior*, ActiveMovementMode)
    // UPlaysetPreview (12.50 +0xC80): the box a prefab placed with a volume is held as.
    DefineUProperty(UObjectInteractionBehavior*, PlaysetPreviewInteractionBehavior)
    DefineUProperty(bool, bIsPreviewingMove)
    DefineUProperty(TArray<UObjectInteractionBehavior*>, InteractionBehaviors)
    DefineUStructArrayProperty(FCreativeSelectedActorInfo, SelectedActors)
    DefineUProperty(FVector, ScaleModifier)
    DefineUProperty(FTransform, SelectionToWorld)
    DefineUProperty(FBox, SelectionSpaceActorsBounds)
    DefineUProperty(uint8_t, SelectionProperty)
    DefineUProperty(bool, bIsQuickbarEnabled)
    DefineUProperty(bool, bIsPushPressed)
    DefineUProperty(bool, bIsPullPressed)
    DefineUProperty(bool, bIsAutoTractorBeamRunning)
    DefineUProperty(bool, bIsRotateClockwisePressed)
    DefineUProperty(bool, bIsRotateCounterclockwisePressed)
    DefineUProperty(bool, bIsScalingInsteadOfRotating)
    DefineUProperty(FQuat, TargetRotationOffset)
    DefineUProperty(FQuat, RotationOffset)
    DefineUStructArrayProperty(FOriginalAndSpawnedPair, NewlyPlacedActors)
    DefineUStructProperty(FFlashCountedActorInfo, CutActors)
    DefineUProperty(bool, bShouldDestroyPropsWhenPlacing)
    DefineUProperty(bool, bAllowGravityOnPlace)
    DefineUProperty(bool, bClientNeedsToProcessNewlyPlacedActors)
    DefineUProperty(FMulticastScriptDelegate, OnSelectionPropertyChanged)
    DefineUProperty(FMulticastScriptDelegate, OnFinishedSpawningSelectedActors)
    DefineUProperty(TArray<UFortCreativeUserPrefabItemDefinition*>, QuickbarSlotItemDefinitions)

    // The RPCs' server halves (the slots 9.00 left as the shared empty function).
    void ServerStartInteracting_Implementation(const TArray<AActor*>& Actors, const FTransform& DragStart);
    void ServerDuplicateStartInteracting_Implementation(const TArray<AActor*>& Actors, const FTransform& DragStart);
    void ServerSpawnActorWithTransform_Implementation(AActor* ActorToSpawn, const FTransform& TargetTransform, bool bAllowOverlap, bool bAllowGravity,
        bool bIgnoreStructuralIssues, bool bForPreviewing);
    void ServerSpawnSelectedActorsWithTransform_Implementation(bool bAllowOverlap, bool bAllowGravity, bool bIgnoreStructuralIssues, bool bForPreviewing);
    void ServerAddToQuickBar_Implementation(const TArray<AActor*>& Actors, int32_t DesiredSlotIndex);
    // The selection as a quickbar slot's content (what the client's own, 11.10 0x1DD9CE0, writes to a ULevelSaveRecord), or
    // null when the phone couldn't copy it.
    TSharedPtr<FCreativeUserContent> SaveActorsToContent(AFortPlayerControllerAthena* FortPC, const TArray<AActor*>& Actors);
    // Core's: what the phone holds let go as if it was put away: a copy goes, a cut original comes back (the game's own
    // ServerClearMovementMode with bExited).
    void CancelMovement();
    // Restored with the server's use of the slots: the content's actors spawned before the player and taken as a copied
    // selection is (ServerDuplicateStartInteracting), then ClientAddItemToMoveToolComplete (11.00+).
    // View: the player's as they asked for the content, where that was some frames ago; null for now.
    bool AddContentToMoveTool(AFortPlayerControllerAthena* FortPC, const FCreativeUserContent& Content, const FCreativeMoveToolView* RequestView = nullptr);
    // 11.00+: a prefab from the Creative menu, spawned and taken the same way; one sent with bUseVolume (the slot item's
    // bUseVolumeToSpawn, 12.50) is held as its playset's preview box instead (OnPlaysetSelected).
    void ServerAddItemToMoveTool_Implementation(AFortPlayerControllerAthena* FortPC, UObject* PlaysetToSpawn, bool bUseVolume);
    // The game's own (intact, 12.50 exec 0x...2580D8E0): the playset preview becomes the movement mode with SelectedPlayset
    // to place, and the client starts it. Nothing happens on builds without it.
    void OnPlaysetSelected(UFortPlaysetItemDefinition* SelectedPlayset);
    // 9.10+.
    void ServerClearQuickBarSlot_Implementation(int32_t DesiredSlotIndex);

    // 9.00: swaps the stubs for the restored bodies. Nothing happens on builds without ServerSpawnSelectedActorsWithTransform.
    static void RestoreStrippedServerFunctions();

private:
    void StartInteracting(const TArray<AActor*>& Actors);
    void CalculateBounds(FTransform& OutSelectionToWorld, FBox& OutSelectionSpaceActorsBounds);
    AActor* SpawnActorWithTransform(AActor* ActorToSpawn, FTransform TargetTransform, bool bAllowGravity, bool bAllowOverlap, bool bIgnoreStructuralIssues,
        bool bForPreviewing);
    UObjectInteractionBehavior* DetermineActorMoveMode(const TArray<AActor*>& Actors);
    UObjectInteractionBehavior* GetInteractionBehaviorForActor(AActor* Actor);
    uint8_t GetSelectionPropertyForActors();
    bool IsOverlappingIdenticalActor(AActor* Actor, const FTransform& Transform);
    AFortPlayerController* GetOwningFortPlayerController() const;

    // Unreflected, next to reflected members (9.00 offsets, the same distance from them on 8.51, but for the beam's
    // floats: see TargetTractorBeamOffset).
    bool& bClientNeedsToWaitForReplication() const;
    int32_t& NumberOfReplicatedSelectedActors() const;
    bool& bIsFirstDragTick() const;
    FTransform& CameraToWorldAtDragStart() const;
    float& TargetTractorBeamOffset() const;
    float& TractorBeamOffset() const;
    uint8_t* CachedMoveToolSettings() const;
};
