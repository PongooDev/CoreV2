#pragma once

#include "Building/BuildingActor.h"
#include "Items/FortLootPackage.h"
#include "StructArray.h"
#include "UObject/Stack.h"

class AFortConstructorBASE;
class AFortPawn;
class AFortPlayerController;
class AFortPlayerStateZone;
class AFortWorldManager;
class UFortResourceItemDefinition;
class UFortWorldItemDefinition;
class UMaterialInstanceDynamic;
class UStaticMeshComponent;

class EFortResourceType
{
    DefineUnrealEnum(EFortResourceType, FortniteGame)
    DefineUEnumValue(Wood)
    DefineUEnumValue(Stone)
    DefineUEnumValue(Metal)
    DefineUEnumValue(Permanite)
    DefineUEnumValue(None)
};

struct FMeshSet
{
    DefineUnrealStruct(FMeshSet, FortniteGame)
};

struct FTierMeshSets
{
    DefineUnrealStruct(FTierMeshSets, FortniteGame)

public:
    DefineUProperty(int32_t, Tier)
    DefineUStructArrayProperty(FMeshSet, MeshSets)
};

// The world manager's pre-rolled lists (filled from its world generation stream), read round-robin, 0 when empty.
struct FFortBuildingRandomList
{
    float Next()
    {
        if (Num <= 0)
        {
            return 0.0f;
        }
        if (Index >= Num)
        {
            Index = 0;
        }
        return Values[Index++];
    }

    float* Values;
    int32_t ArrayNum;
    int32_t ArrayMax;
    int32_t Index;
    int32_t Num;
};

class UBuildingEditModeMetadata : public UObject
{
    DefineUnrealClass(UBuildingEditModeMetadata, FortniteGame)

public:
    DefineBitfieldUProperty(bHasNavigableOpening)
};

class ABuildingSMActor : public ABuildingActor
{
    DefineUnrealClass(ABuildingSMActor, FortniteGame)

public:
    // Core's: whether an edit of this piece can end in NewBuildingClass.
    bool CanBeEditedInto(UClass* NewBuildingClass) const;

    DefineUStructArrayProperty(FTierMeshSets, AlternateMeshes)
    DefineUProperty(int32_t, AltMeshIdx)
    DefineUProperty(EFortResourceType, ResourceType)
    // The tile pattern the piece is edited from (a UBuildingEditModeMetadata): SupportsEditing (15.10 0x23D2E40) needs one.
    DefineUProperty(UObject*, EditModePatternData)
    DefineUProperty(ELootQuotaLevel, MaximumQuotaLevelBound)
    DefineBitfieldUProperty(bCanSpawnAtLowerQuotaLevels)
    DefineUProperty(FName, DestructionLootTierGroup)
    DefineUStructProperty(FChosenQuotaInfo, DestructionLootTierChosenQuotaInfo)
    DefineUProperty(FName, DestructionLootTierKey)
    DefineUProperty(int32_t, MaxResourcesToSpawn)
    DefineBitfieldUProperty(bAllowResourceDrop)
    DefineBitfieldUProperty(bAllowWeakSpots)
    // What a pickaxe hit can make a weak spot on (ShouldGenerateWeakSpots); false where the build lacks the flag.
    bool AllowsWeakSpots() const { return Member_bAllowWeakSpots.IsAvailable() && bAllowWeakSpots; }
    DefineBitfieldUProperty(bClearMIDWhenReturningToUndamagedState)
    // Set while a newly placed piece builds up (InitializeBuildingActor sets it when the piece has a BuildTime and animating
    // materials, 4.1 0xAFE680; Tick clears it at full health, 0xB11BF0).
    DefineBitfieldUProperty(bIsInitiallyBuilding)
    static bool HasIsInitiallyBuilding() { return Member_bIsInitiallyBuilding.IsAvailable(); }
    DefineUProperty(TArray<UMaterialInstanceDynamic*>, AnimatingMIDs)
    DefineUProperty(UStaticMeshComponent*, StaticMeshComponent)
    // How much the piece draws a zone's ambient enemies (AFortAIDirector::BuildInfluenceMap).
    DefineOptionalUProperty(float, InfluenceMapWeight)
    DefineBitfieldUProperty(bMirrored)
    DefineBitfieldUProperty(bRegisterWithStructuralGrid)
    DefineBitfieldUProperty(bIsForPreviewing)
    DefineUProperty(uint8_t, SavedDirectlySupportedStatus)
    DefineBitfieldUProperty(bSupportedDirectly)
    DefineBitfieldUProperty(bForciblyStructurallySupported)
    // The virtual a goal's score asks (15.21 0x23DBF90; the name is Core's): the piece stands on the ground or is made to hold.
    bool IsSupportedDirectly() const { return bSupportedDirectly || bForciblyStructurallySupported; }
    // Whether a trap is attached to the piece (15.21 0x23D91C0; the name is Core's).
    bool HasAttachedTrap() const;
    // The actors attached to this piece (not reflected in every build).
    DefineOptionalUProperty(TArray<ABuildingActor*>, AttachedBuildingActors)
    TArray<ABuildingActor*> GetAttachedBuildingActors() const { return Member_AttachedBuildingActors.IsAvailable() ? AttachedBuildingActors : TArray<ABuildingActor*>(); }
    // The B.A.S.E. whose effects the piece has (SetRelevantBASE).
    DefineOptionalUProperty(AFortConstructorBASE*, RelevantBASE)
    static bool HasRelevantBASE() { return Member_RelevantBASE.IsAvailable(); }
    // 12.21+ reflect it (12.30 execAddToGrid 0x2660A50 -> 0x1B31020); older builds may not.
    DefineUFunction(AddToGrid)
    DefineUFunction(FindDestructionLootTier)
    DefineUProperty(uint8_t, BuildingAnimation)
    static ptrdiff_t BuildingAnimationOffset() { return Member_BuildingAnimation.IsAvailable() ? Member_BuildingAnimation.GetOffsetChecked() : -1; }
    static ptrdiff_t SavedDirectlySupportedStatusOffset() { return Member_SavedDirectlySupportedStatus.IsAvailable() ? Member_SavedDirectlySupportedStatus.GetOffsetChecked() : -1; }
    // The world's time when the piece was destroyed (its death handler sets it, 13.00 0x2012BC0).
    DefineOptionalUProperty(float, DestroyedTime)
    static ptrdiff_t DestroyedTimeOffset() { return Member_DestroyedTime.IsAvailable() ? Member_DestroyedTime.GetOffsetChecked() : -1; }
    DefineUProperty(AFortPlayerStateZone*, EditingPlayer)
    // UBuildingTextureData* TextureData[4]: the textures painted on the piece (11.00's Bob-faced shipping containers carry
    // TD_Athena_Container_Bob*).
    DefineOptionalUProperty(UObject*, TextureData)
    static bool HasTextureData() { return Member_TextureData.IsAvailable(); }
    UObject* GetTextureData(int32_t Index) const { return HasTextureData() && Index >= 0 && Index < 4 ? (&Reflection::AccessMember<UObject*>(this, Member_TextureData))[Index] : nullptr; }

    void PostUpdate(EFortBuildingPersistentState State, FFortBuildingRandomList* RandomList);
    void SelectMeshSet(int32_t LootTier);
    void SelectMeshSet(FName LootTierKey);
    void SetMeshSet(const FMeshSet& MeshSet);
    void AttemptSpawnResources(AFortPawn* InstigatorPawn, float Damage, bool bJustHitWeakspot);
    // Core's name (not found in 21.40): Battle Royale's harvest goes straight into PlayerController's inventory, with its stat
    // and its report. The B.R.U.T.E.'s share calls the build's own, stripped, for each rider (10.40 0x11B5C7B), with the three
    // flags AttemptShareInventoryWithAllSeats was given, the resource and its type, the entry's count and -1.
    void GiveResourcesToPlayer(AFortPlayerController* PlayerController, UFortWorldItemDefinition* ResourceItem, int32_t ResourceCount, bool bDestroyed, bool bJustHitWeakspot);
    static void GiveResourcesToPlayerHK(ABuildingSMActor* This, AFortPlayerController* PlayerController, FFortItemEntry* ItemEntry, bool bDestroyed, bool bJustHitWeakspot, bool, UFortResourceItemDefinition* ResourceItemDefinition, uint8_t, int32_t ResourceCount, int32_t);
    float DetermineMaxResourcesToSpawn(bool bRandomize);
    const FName& GetQuotaLootTierGroup();
    bool CanSpawnAtLowerQuotaLevels();
    ELootQuotaLevel GetMaximumQuotaLevelBound();
    void SetChosenQuotaInfo(const FName& LootTierKey, int32_t LootTier);
    void OnQuotaNotChosen();
    // ILevelSaveSpawnable (12.21 strips it, see HookPostLevelSaveSpawnCleanup).
    void PostLevelSaveSpawnCleanup_Implementation();
    void DelayedRetestSupportedByWorld();
    void AddToGrid();
    int32_t FindDestructionLootTier();
    DECLARE_FUNCTION(execFindDestructionLootTier);

    static bool ResolveLootQuota();
    static ptrdiff_t EditingPlayerOffset() { return Member_EditingPlayer.GetOffsetChecked(); }
    static void HookVTables();
    static void HookClientVTables();

protected:
    AFortWorldManager* GetWorldManager() const;
    int32_t GetWorldLevel() const;
    void UpdateActorRecord(AFortWorldManager* WorldManager, EFortBuildingPersistentState State, bool bForce);

private:
    static bool ResolveHarvest();
    static void PostUpdateHK(ABuildingSMActor* This, uint8_t State, FFortBuildingRandomList* RandomList);
    static void AttemptSpawnResourcesHK(ABuildingSMActor* This, AFortPawn* InstigatorPawn, float Damage, bool bJustHitWeakspot);
    static void ClearAnimatingMIDsHK(ABuildingSMActor* This);
    static void HookPostLevelSaveSpawnCleanup();
    static void PostLevelSaveSpawnCleanup_ImplementationHK(void* LevelSaveSpawnable);
    static void PostLevelSaveSpawnCleanupOverrideHK(void* LevelSaveSpawnable);
};
