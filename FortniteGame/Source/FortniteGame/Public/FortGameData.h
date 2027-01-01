#pragma once

#include "Containers/Array.h"
#include "Engine/CurveTable.h"
#include "GameplayTagContainer.h"
#include "Items/FortQuickBars.h"
#include "StructArray.h"
#include "UObject/AssetPtr.h"
#include "UObject/Object.h"

class AActor;
class ABuildingFoundation;
class AFortAIDirector;
class UCurveVector;
class UCustomCharacterPart;
class UDataTable;
class UFortResourceItemDefinition;
struct FFortLootTierData;
class UEnvQuery;
class UFortAbilitySet;
class UFortCollectionsDataTable;
class UFortHomebaseManager;
class UFortItemsForEventMapping;
class UGameplayAbility;
class UGameplayEffect;
class UFortItemDefinition;
class UFortWorldItemDefinition;

struct FItemDefinitionAndCount
{
    DefineUnrealStruct(FItemDefinitionAndCount, FortniteGame)
    DefineUProperty(int32_t, Count)
    DefineUProperty(TAssetPtr<UFortItemDefinition>, ItemDefinition)
};

struct FFortPlayerSpawnPadPlacementData
{
    DefineUnrealStruct(FFortPlayerSpawnPadPlacementData, FortniteGame)
    DefineUProperty(UEnvQuery*, PlacementQuery)
    DefineUProperty(TAssetSubclassOf<AActor>, ActorToPlace)
    DefineBitfieldUProperty(bSnapToGrid)
    DefineBitfieldUProperty(bAdjustPlacementForFloors)
    DefineUProperty(FGameplayTagContainer, TagsToAddToChosenPlacementActor)
};

struct FConditionalFoundationQuotaTier
{
    DefineUnrealStruct(FConditionalFoundationQuotaTier, FortniteGame)
    DefineUProperty(TArray<TAssetSubclassOf<ABuildingFoundation>>, FoundationClasses)
    DefineUProperty(int32_t, MinFoundations)
    DefineUProperty(int32_t, MaxFoundations)
};

struct FConditionalFoundationQuota
{
    DefineUnrealStruct(FConditionalFoundationQuota, FortniteGame)
    DefineUStructArrayProperty(FConditionalFoundationQuotaTier, Tiers)
};

// A physical surface's gameplay tag (SurfaceTypeToSurfaceTypeTag), and whether an event for it may be sent again on it.
struct FFortSurfaceTypeToSurfaceTypeTag
{
    DefineUnrealStruct(FFortSurfaceTypeToSurfaceTypeTag, FortniteGame)
    // EPhysicalSurface
    DefineUProperty(uint8_t, SurfaceType)
    DefineUProperty(FGameplayTag, SurfaceTypeTag)
};

class UFortSurfaceTypeToSurfaceTypeTagMapping : public UObject
{
    DefineUnrealClass(UFortSurfaceTypeToSurfaceTypeTagMapping, FortniteGame)

public:
    DefineUStructArrayProperty(FFortSurfaceTypeToSurfaceTypeTag, TypeToTagMapping)
};

class UFortGameData : public UObject
{
    DefineUnrealClass(UFortGameData, FortniteGame)

public:
    DefineUStructProperty(FQuickBarData, QuickBarDefinitions)
    // What a building piece costs by resource type (wood, stone, metal; 3.0 on, four handles): a curve table row read at the
    // piece's level. The array's first element. UFortGameData::GetBuildingCost (10.40 CL-9380822 0x157E410) reads the handle
    // at 16 bytes per resource type, which AFortPlayerController's building cost slot (0x1990930) sums over the levels.
    DefineUStructProperty(FCurveTableRowHandle, BuildingCostHandles)
    static bool HasBuildingCostHandles() { return Member_BuildingCostHandles.IsAvailable(); }
    DefineUProperty(TArray<TAssetPtr<UFortWorldItemDefinition>>, HarvestingTools)
    DefineUProperty(TArray<TAssetPtr<UFortWorldItemDefinition>>, CheatInventoryItems)
    DefineUStructProperty(FFortPlayerSpawnPadPlacementData, DefaultPlayerSpawnPadPlacementData)
    DefineUProperty(TAssetPtr<UFortAbilitySet>, GenericPlayerAbilitySet)
    // 8.40 (CL-6005771) on: Battle Royale's player set (GAS_AthenaPlayer: the rift's skydive, slurp, grenade rethrow and
    // the rest), which InitializePlayerGameplayAbilities gives in the Athena sub game instead of GenericPlayerAbilitySet.
    DefineUProperty(TAssetPtr<UFortAbilitySet>, AthenaPlayerAbilitySet)
    static bool HasAthenaPlayerAbilitySet() { return Member_AthenaPlayerAbilitySet.IsAvailable(); }
    // The ability an emote plays through (its montage comes from the spec's source object, the emote item). From 1.8;
    // 1.7.2 has none (its emotes are AFortPlayerController::ServerEmote's, with no UFortMontageItemDefinitionBase).
    DefineUProperty(TAssetSubclassOf<UGameplayAbility>, EmoteGameplayAbility)
    static bool HasEmoteGameplayAbility() { return Member_EmoteGameplayAbility.IsAvailable(); }
    // The effect a vehicle's collisions deal their damage with (GET_DirectVehicleDamage, "EnvironmentDamage" set by the caller).
    DefineUProperty(TAssetSubclassOf<UGameplayEffect>, VehicleImpactDamageTemplateGE)
    static bool HasVehicleImpactDamageTemplateGE() { return StaticClass() && Member_VehicleImpactDamageTemplateGE.IsAvailable(); }
    // 4.0: the ability a spray plays through (GAB_Spray_Generic; the spray is the spec's source object).
    DefineUProperty(TAssetSubclassOf<UGameplayAbility>, SprayGameplayAbility)
    DefineUProperty(TAssetPtr<UFortWorldItemDefinition>, EditToolItem)
    // 12.00+ (the stencil indices' names, e.g. 12.21 +0x14F0): a UMaterialParameterCollection whose scalars are the custom
    // depth stencil values, read by name (UFortHighlightObjectInWorldComponent, the stenciled actors).
    DefineUProperty(TAssetPtr<UObject>, StencilDefinitionCollection)
    static bool HasStencilDefinitionCollection() { return Member_StencilDefinitionCollection.IsAvailable(); }
    DefineUStructArrayProperty(FItemDefinitionAndCount, DefaultInventoryList)
    DefineUProperty(TArray<TAssetSubclassOf<AFortAIDirector>>, AIDirectors)
    DefineUProperty(UClass*, SharedMissionListsClass)

private:
    // 4.2 keeps SharedMissionListsClass as a soft class pointer (a TSoftClassPtr) where earlier builds hold the class.
    static inline Reflection::FMemberInfo Member_SharedMissionListsClassPath{ &StaticReflectionOwner, TEXT("SharedMissionListsClass"), sizeof(TAssetSubclassOf<UObject>), Reflection::EMemberKind::Value, nullptr, Reflection::SoftPathGrowth<TAssetSubclassOf<UObject>> };

public:
    // The shared mission lists' class, loading it from its path on 4.2+; null when the game data names none.
    UClass* GetSharedMissionListsClass() const;

    DefineUProperty(TAssetPtr<UFortHomebaseManager>, HomebaseManager)
    // 9.20 to 10.0: the calendar events' named loot weights (UGameDataBR's from 10.10).
    DefineUProperty(TAssetPtr<UFortItemsForEventMapping>, FortItemsForEventMapping)
    static bool HasFortItemsForEventMapping() { return StaticClass() && Member_FortItemsForEventMapping.IsAvailable(); }
    // 14.00+: the collections there are to complete, the fish's the only one in 14.x.
    DefineUProperty(TAssetPtr<UFortCollectionsDataTable>, CollectionsDataTable)
    static bool HasCollectionsDataTable() { return StaticClass() && Member_CollectionsDataTable.IsAvailable(); }
    DefineUProperty(TAssetPtr<UFortSurfaceTypeToSurfaceTypeTagMapping>, SurfaceTypeToSurfaceTypeTagMapping)
    static bool HasSurfaceTypeToSurfaceTypeTagMapping() { return StaticClass() && Member_SurfaceTypeToSurfaceTypeTagMapping.IsAvailable(); }
    DefineUStructProperty(FConditionalFoundationQuota, ConditionalFoundationQuota)
    DefineUProperty(TArray<TAssetPtr<UDataTable>>, LootTierDataTables)
    DefineUProperty(TArray<TAssetPtr<UDataTable>>, LootPackageDataTables)
    // Save the World's perk tables, until UGameDataSTW has them (FAlterationSlotsLoadout, FAlterationSlotDefinition,
    // FAlterationGroup and FAlterationNamedExclusions rows).
    DefineUProperty(TAssetPtr<UDataTable>, AlterationSlotsLoadouts)
    DefineUProperty(TAssetPtr<UDataTable>, AlterationSlotDefinitions)
    DefineUProperty(TAssetPtr<UDataTable>, AlterationGroups)
    DefineUProperty(TAssetPtr<UDataTable>, AlterationNamedExclusions)
    static bool HasAlterationTables()
    {
        return StaticClass() && Member_AlterationSlotsLoadouts.IsAvailable() && Member_AlterationSlotDefinitions.IsAvailable() && Member_AlterationGroups.IsAvailable() && Member_AlterationNamedExclusions.IsAvailable();
    }
    DefineUProperty(UDataTable*, LootQuotaData)
    DefineUProperty(float, PickupSplineRandomMax)
    DefineUProperty(UCurveVector*, PickupSplineCurve)
    DefineUProperty(TAssetPtr<UCustomCharacterPart>, DefaultBackpackCharacterPart)
    DefineUProperty(UFortWorldItemDefinition*, StoneItemDefinition)
    DefineUProperty(UFortWorldItemDefinition*, WoodItemDefinition)
    DefineUProperty(UFortWorldItemDefinition*, MetalItemDefinition)
    DefineUProperty(UFortWorldItemDefinition*, PermaniteItemDefinition)
    // 11.20 (CL-10297577): Chapter 2's gold bars (EFortResourceType::GoldCurrency), a soft pointer like the others.
    DefineUProperty(UFortWorldItemDefinition*, GoldCurrencyItemDefinition)
    // Save the World's BluGlo (BluGloWorldItemData, a never-persist world item).
    DefineUProperty(UFortWorldItemDefinition*, BluGloItemDefinition)

private:
    // 6.30 (CL-4573096) keeps these as soft pointers (TSoftObjectPtr) where earlier builds hold the object, like
    // SharedMissionListsClass on 4.2. The getters below read whichever the build has.
    // 6.30 (CL-4573096) keeps the pickups' toss curve as a TSoftObjectPtr<UCurveVector> too (+0x1380).
    static inline Reflection::FMemberInfo Member_PickupSplineCurvePath{ &StaticReflectionOwner, TEXT("PickupSplineCurve"), sizeof(TAssetPtr<UCurveVector>), Reflection::EMemberKind::Value, nullptr, Reflection::SoftPathGrowth<TAssetPtr<UCurveVector>> };
    static inline Reflection::FMemberInfo Member_LootQuotaDataPath{ &StaticReflectionOwner, TEXT("LootQuotaData"), sizeof(TAssetPtr<UDataTable>), Reflection::EMemberKind::Value, nullptr, Reflection::SoftPathGrowth<TAssetPtr<UDataTable>> };
    static inline Reflection::FMemberInfo Member_StoneItemDefinitionPath{ &StaticReflectionOwner, TEXT("StoneItemDefinition"), sizeof(TAssetPtr<UFortWorldItemDefinition>), Reflection::EMemberKind::Value, nullptr, Reflection::SoftPathGrowth<TAssetPtr<UFortWorldItemDefinition>> };
    static inline Reflection::FMemberInfo Member_WoodItemDefinitionPath{ &StaticReflectionOwner, TEXT("WoodItemDefinition"), sizeof(TAssetPtr<UFortWorldItemDefinition>), Reflection::EMemberKind::Value, nullptr, Reflection::SoftPathGrowth<TAssetPtr<UFortWorldItemDefinition>> };
    static inline Reflection::FMemberInfo Member_MetalItemDefinitionPath{ &StaticReflectionOwner, TEXT("MetalItemDefinition"), sizeof(TAssetPtr<UFortWorldItemDefinition>), Reflection::EMemberKind::Value, nullptr, Reflection::SoftPathGrowth<TAssetPtr<UFortWorldItemDefinition>> };
    static inline Reflection::FMemberInfo Member_PermaniteItemDefinitionPath{ &StaticReflectionOwner, TEXT("PermaniteItemDefinition"), sizeof(TAssetPtr<UFortWorldItemDefinition>), Reflection::EMemberKind::Value, nullptr, Reflection::SoftPathGrowth<TAssetPtr<UFortWorldItemDefinition>> };
    static inline Reflection::FMemberInfo Member_GoldCurrencyItemDefinitionPath{ &StaticReflectionOwner, TEXT("GoldCurrencyItemDefinition"), sizeof(TAssetPtr<UFortWorldItemDefinition>), Reflection::EMemberKind::Value, nullptr, Reflection::SoftPathGrowth<TAssetPtr<UFortWorldItemDefinition>> };
    static inline Reflection::FMemberInfo Member_BluGloItemDefinitionPath{ &StaticReflectionOwner, TEXT("BluGloItemDefinition"), sizeof(TAssetPtr<UFortWorldItemDefinition>), Reflection::EMemberKind::Value, nullptr, Reflection::SoftPathGrowth<TAssetPtr<UFortWorldItemDefinition>> };
    // Before 10.10 the mission reward gift is the single game data's, in whichever form the build keeps (UGameDataSTW's
    // after the split); neither member on a build without it.
    static inline Reflection::FMemberInfo Member_MissionRewardPackItemDefinitionPath{ &StaticReflectionOwner, TEXT("MissionRewardPackItemDefinition"), sizeof(TAssetPtr<UFortWorldItemDefinition>), Reflection::EMemberKind::Value, nullptr, Reflection::SoftPathGrowth<TAssetPtr<UFortWorldItemDefinition>> };
    static inline Reflection::FMemberInfo Member_MissionRewardPackItemDefinition{ &StaticReflectionOwner, TEXT("MissionRewardPackItemDefinition"), sizeof(UFortWorldItemDefinition*), Reflection::EMemberKind::Value };

    UFortWorldItemDefinition* GetItemDefinitionMember(Reflection::FMemberInfo& SoftMember, Reflection::FMemberInfo& ObjectMember) const;

public:
    // The game data's resource and BluGlo items, loading them from their paths on 6.30+.
    UFortWorldItemDefinition* GetStoneItemDefinition() const { return GetItemDefinitionMember(Member_StoneItemDefinitionPath, Member_StoneItemDefinition); }
    UFortWorldItemDefinition* GetWoodItemDefinition() const { return GetItemDefinitionMember(Member_WoodItemDefinitionPath, Member_WoodItemDefinition); }
    UFortWorldItemDefinition* GetMetalItemDefinition() const { return GetItemDefinitionMember(Member_MetalItemDefinitionPath, Member_MetalItemDefinition); }
    UFortWorldItemDefinition* GetPermaniteItemDefinition() const { return GetItemDefinitionMember(Member_PermaniteItemDefinitionPath, Member_PermaniteItemDefinition); }
    UFortWorldItemDefinition* GetGoldCurrencyItemDefinition() const { return GetItemDefinitionMember(Member_GoldCurrencyItemDefinitionPath, Member_GoldCurrencyItemDefinition); }
    UFortWorldItemDefinition* GetBluGloItemDefinition() const { return GetItemDefinitionMember(Member_BluGloItemDefinitionPath, Member_BluGloItemDefinition); }
    UFortWorldItemDefinition* GetMissionRewardPackItemDefinition() const { return GetItemDefinitionMember(Member_MissionRewardPackItemDefinitionPath, Member_MissionRewardPackItemDefinition); }
    // The curve a tossed pickup flies along (AFortPickup::GetFlyTime), loaded from its path on 6.30+.
    UCurveVector* GetPickupSplineCurve() const;
    // LootQuotaData as the game data holds it (loaded from its path on 6.30+), without GetLootQuotaData's fallbacks.
    UDataTable* GetLootQuotaDataMember() const;
    // Points LootQuotaData at Table (on 6.30+ at its path; the table must stay loaded, as Core's rooted ones do).
    void SetLootQuotaDataMember(UDataTable* Table);

    TArray<UDataTable*> GetLootTierDataTables();
    TArray<UDataTable*> GetLootPackageDataTables();
    bool HasLootTierDataTables();
    bool HasLootPackageDataTables();
    UDataTable* GetLootQuotaData();
    FFortLootTierData* FindLootTierDataRow(FName LootTierKey, const wchar_t* ContextString);

    static ptrdiff_t ConditionalFoundationQuotaOffset() { return Member_ConditionalFoundationQuota.GetOffsetChecked(); }
    static bool HasLootTierDataTablesMember() { return Member_LootTierDataTables.IsAvailable(); }
    static ptrdiff_t LootTierDataTablesOffset() { return Member_LootTierDataTables.GetOffsetChecked(); }

    const FQuickBarData& GetQuickBarDefinition(EFortQuickBars InQuickBar) const
    {
        const FQuickBarData& Definitions = QuickBarDefinitions;
        const uint8_t* Definition = reinterpret_cast<const uint8_t*>(&Definitions) + static_cast<size_t>(InQuickBar) * FQuickBarData::StaticStruct()->GetStructureSize();
        return *reinterpret_cast<const FQuickBarData*>(Definition);
    }
};
