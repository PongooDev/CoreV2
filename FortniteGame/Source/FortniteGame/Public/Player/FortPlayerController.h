#pragma once

#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "Engine/NetSerialization.h"
#include "FortRewardReport.h"
#include "GameFramework/PlayerController.h"
#include "Items/FortQuickBars.h"
#include "UObject/Stack.h"
#include "Misc/Guid.h"
#include "StructArray.h"
#include "Templates/SubclassOf.h"
#include "UObject/AssetPtr.h"

struct FUniqueNetIdRepl;

class AFortInventory;
class AFortPawn;
class AFortPlayerPawn;
class AFortPickup;
class AFortWeapon;
class APawn;
class IFortInventoryOwnerInterface;
class AFortQuickBars;
class AFortSprayDecalInstance;
class UFortControllerComponent_Collections;
class UFortHero;
class UFortItem;
class UFortItemDefinition;
class UFortMcpProfileCampaign;
class UFortMinigameManager;
class UFortMontageItemDefinitionBase;
class UFortPersonalVehicleItem;
class UFortQuestManager;
class EFortCollectedVariantClientUpdate;
class ESubGame;
class EFortResourceType;
class EStatMod;
class UFortRegisteredPlayerInfo;
class UFortSchematicItem;
class UAthenaSprayItemDefinition;
class UFortWorldItem;
class UMcpProfile;
class UStatManager;
struct FFortMcpCollectedItemProperties;
struct FFortItemEntry;
struct FGameplayTagContainer;
struct FFortPickupTossOverrideData;
struct FItemDefinitionAndCount;
struct FItemAndCount;
struct FRotator;
struct FTransform;
struct FVector;

class ABuildingActor;
class ABuildingSMActor;

// The class to build and the levels it is built at (ServerCreateBuildingActor's first parameter).
struct FBuildingClassData
{
    DefineUnrealStruct(FBuildingClassData, FortniteGame)

    UClass* BuildingClass = nullptr;
    int32_t PreviousBuildingLevel = -1;
    int32_t UpgradeLevel = 0;

    // UpgradeLevel of a struct the game filled: 8.30 (CL-5793395) made it a uint8 and leaves the three bytes after it
    // as they were (AFortDecoTool::ServerCreateBuildingAndSpawnDeco_Implementation 0x17D2C8D writes one byte).
    int32_t GetGameUpgradeLevel() const;
};

static_assert(sizeof(FBuildingClassData) == 0x10);

// 8.30 (CL-5793395): ServerCreateBuildingActor's one parameter. Its NetSerialize (0x162B4B0) carries BuildingClassHandle
// (an index into AFortGameStateZone::AllPlayerBuildableClasses), BuildLoc, the yaw, bMirrored, SyncKey and
// BuildingClassData's UpgradeLevel (a uint8 from 8.30); BuildingClassData's class is the server's to fill.
struct FCreateBuildingActorData
{
    DefineUnrealStruct(FCreateBuildingActorData, FortniteGame)
    DefineUProperty(uint32_t, BuildingClassHandle)
    DefineUProperty(FVector, BuildLoc)
    DefineUProperty(FRotator, BuildRot)
    DefineUProperty(bool, bMirrored)
    DefineUProperty(FBuildingClassData, BuildingClassData)
};

// 7.40 (CL-5046157): a change the server queues for the client's quickbars (EFortDelayedQuickBarAction Add, Remove or
// Replace an item), kept in the controller's replicated DelayedQuickBarActions until the client acknowledges its ActionId.
struct FDelayedQuickBarAction
{
    DefineUnrealStruct(FDelayedQuickBarAction, FortniteGame)

public:
    // ActionId is a uint16 on 7.40 and a uint32 from 8.00 (CL-5203069), where the struct is a FFastArraySerializerItem.
    uint32_t GetActionId() const;
};

class EFortDelayedQuickBarAction
{
    DefineUnrealEnum(EFortDelayedQuickBarAction, FortniteGame)
    DefineUEnumValue(Add)
};

// 8.00 (CL-5203069) on: the fast array DelayedQuickBarActions became (Items holds the queue).
struct FDelayedQuickBarActionContainer : public FFastArraySerializer
{
    DefineUnrealStruct(FDelayedQuickBarActionContainer, FortniteGame)
    DefineUStructArrayProperty(FDelayedQuickBarAction, Items)
};

class AFortPlayerController : public APlayerController
{
    DefineUnrealClass(AFortPlayerController, FortniteGame)

public:
    // The server's quickbars, up to 7.30. 7.40 (CL-5046157) has none: AFortQuickBars is client-only there (the client's
    // ClientQuickBars, built from the replicated inventory), so QuickBars reads as null and Core's quickbar upkeep skips.
    DefineOptionalUProperty(AFortQuickBars*, QuickBars)
    static bool HasQuickBars() { return Member_QuickBars.IsAvailable(); }
    // 7.40's client-side quickbars: the layout records the server and the client keep (the client sends its own with
    // ServerUpdateQuickBarRecordsCache, the server hands the saved ones over with ClientUpdateQuickBarRecordsCache), and
    // the changes the server queues for them (ServerAcknowledgeDelayedQuickBarAction takes the done ones out).
    // 8.20 (CL-5625478) moves the records and both RPCs to AFortPlayerControllerPvE: use GetQuickBarRecordsCache.
    DefineUStructProperty(FQuickBar, CachedPrimaryQuickBarRecord)
    DefineUStructProperty(FQuickBar, CachedSecondaryQuickBarRecord)
    static bool HasQuickBarRecordsCache();
    bool GetQuickBarRecordsCache(FQuickBar*& OutPrimary, FQuickBar*& OutSecondary);
    DefineUStructArrayProperty(FDelayedQuickBarAction, DelayedQuickBarActions)
    static bool HasDelayedQuickBarActions() { return Member_DelayedQuickBarActions.IsAvailable(); }
    // DelayedQuickBarActions' offset in either form: the TArray of 7.40 or, from 8.00 (CL-5203069), the
    // FDelayedQuickBarActionContainer fast array holding it (Items); -1 before 7.40.
    static ptrdiff_t DelayedQuickBarActionsOffset();
    // From 8.00: the FDelayedQuickBarActionContainer itself; null on 7.40 (a plain TArray there) and before.
    static bool HasDelayedQuickBarActionContainer();
    FDelayedQuickBarActionContainer* GetDelayedQuickBarActionContainer() const;
    // Replicated (RepNotify UpdateQuickBars). From 7.40 the client builds its quickbars once both are set and it has the
    // records (AFortPlayerController's virtual 0x1409670, which its quickbar setup 0x1431460 asks); nothing in 7.30's or
    // 7.40's client exe sets them (the server code that did is stripped).
    DefineBitfieldUProperty(bHasInitializedWorldInventory)
    DefineBitfieldUProperty(bHasInitializedHeroInventory)
    static bool HasInitializedInventoryFlags() { return Member_bHasInitializedWorldInventory.IsAvailable() && Member_bHasInitializedHeroInventory.IsAvailable(); }
    // Set as the controller is destroyed on the server (AFortPlayerController::SetIsDisconnecting, 7.10 0x12F10F0, from its
    // Destroyed 0x12B8B90), before APlayerController::Destroyed's PawnLeavingGame kills the pawn.
    DefineBitfieldUProperty(bIsDisconnecting)
    bool IsDisconnecting() const { return Member_bIsDisconnecting.IsAvailable() && bIsDisconnecting; }
    // Set by OnReadyToStartMatch (ServerReadyToStartMatch): the player's client is ready for its pawn.
    DefineBitfieldUProperty(bReadyToStartMatch)
    static bool HasReadyToStartMatch() { return Member_bReadyToStartMatch.IsAvailable(); }
    DefineUProperty(AFortInventory*, WorldInventory)
    DefineUProperty(AFortInventory*, OutpostInventory)
    DefineUProperty(AFortPawn*, MyFortPawn)
    // 7.30+: broadcast with the new pawn as the player possesses it (the minigame's OnPlayerPawnPossessed and
    // PutPlayerIntoStasis, Athena_PlayerController's ReactToPawnPossession for the Creative devices).
    DefineUProperty(FMulticastScriptDelegate, OnPlayerPawnPossessed)
    static bool HasOnPlayerPawnPossessed() { return Member_OnPlayerPawnPossessed.IsAvailable(); }
    // From 7.00: the player's creative profile on the server, copied from their registration (UFortRegisteredPlayerInfo
    // +0x108 on 7.00, 0x12AB7FF), which ServerLoadPlotForPortal finds their plot items in.
    DefineUProperty(UObject*, CreativeModeProfile)
    static bool HasCreativeModeProfile() { return StaticClass() && Member_CreativeModeProfile.IsAvailable(); }
    // The player's athena profile (UFortMcpProfileAthena), which the XP component's OnProfileUpdated reads.
    DefineUProperty(UObject*, AthenaProfile)
    static bool HasAthenaProfile() { return StaticClass() && Member_AthenaProfile.IsAvailable(); }
    // The player's gameplay stats (SelfRevives, RevivesFromTeammate, TeammateRevives, the damage, shots, distance and
    // materials the end-of-match screen shows, ...).
    DefineUProperty(UStatManager*, StatManager)
    // 13.30+: the player's collections, and the profile that has them.
    DefineUProperty(UFortControllerComponent_Collections*, CollectionsComponent)
    static bool HasCollectionsComponent() { return StaticClass() && Member_CollectionsComponent.IsAvailable(); }
    DefineUProperty(UMcpProfile*, CollectionsMcpProfile)
    static bool HasCollectionsMcpProfile() { return StaticClass() && Member_CollectionsMcpProfile.IsAvailable(); }
    // CraftFree's flag, replicated: crafting costs nothing.
    DefineBitfieldUProperty(bCraftFree)
    static bool HasCraftFreeFlag() { return Member_bCraftFree.IsAvailable(); }
    // BuildFree's flag, replicated: placing, editing and repairing pieces cost nothing (the controller's own cost checks
    // read it).
    DefineBitfieldUProperty(bBuildFree)
    static bool HasBuildFreeFlag() { return Member_bBuildFree.IsAvailable(); }
    DefineBitfieldUProperty(bInfiniteDurability)
    static bool HasInfiniteDurabilityFlag() { return Member_bInfiniteDurability.IsAvailable(); }
    // ToggleInfiniteAmmo's flag, replicated to the player's client: GetRemainingAmmo is then unlimited (the reserve never
    // runs out; 1.9 0x6B5150, 1.10 0x6F2E60). "cheat infiniteammo" sets it on its own and "cheat infinitemag" with the
    // magazine kept full; Core's client keeps its own count of the magazine full only while the server's is (#155).
    DefineBitfieldUProperty(bInfiniteAmmo)
    static bool HasInfiniteAmmoFlag() { return Member_bInfiniteAmmo.IsAvailable(); }
    // Replicated: OnRep_HoldingObject (21.40 0x14AB79830, 16.00 0x4E332BC, 14.60 0x329CD30, 12.60 0x239D940) pushes the owning
    // client's HeldObjectsInputComponent, the only one that binds "AlternateInteractPlace" (the put-down key the HUD shows; 14.60
    // 0x2B7D320 sends Event.PlaceHeldObject, GA_HeldObject_Place_Component's trigger). 14.60's and 16.00's DropCarriedObject
    // sends ServerDropCarriedObject only while it is set.
    DefineBitfieldUProperty(bHoldingObject)
    static bool HasHoldingObject() { return Member_bHoldingObject.IsAvailable(); }
    DefineBitfieldUProperty(bCheatGhost)
    DefineBitfieldUProperty(bCheatFly)
    // ToggleNoCoolDown's flag, replicated; nothing in these shipping builds reads it (CheckCooldown's test of it is
    // compiled out). "cheat nocooldown" sets it along with clearing the cooldowns itself.
    DefineBitfieldUProperty(bNoCoolDown)
    static bool HasNoCoolDownFlag() { return Member_bNoCoolDown.IsAvailable(); }
    // 8.00+: while set, the owning client's UpdateRotation (9.00 0x17CCBA0) eases the control rotation's roll back to 0
    // (InitializeZeroingCameraRoll 0x179B040 -> timer -> StartZeroingCameraRoll 0x17C4F00, from the camera modes that roll).
    DefineBitfieldUProperty(bZeroingCameraRoll)
    static bool HasZeroingCameraRoll() { return Member_bZeroingCameraRoll.IsAvailable(); }
    DefineUProperty(bool, bShouldReceiveCriticalMatchBonus)
    DefineUProperty(UFortRegisteredPlayerInfo*, MyPlayerInfo)
    // The player's profile0 (the server queries it for each player as the dedicated server).
    DefineUProperty(UFortMcpProfileCampaign*, MainMcpProfile)
    DefineUProperty(int32_t, OverriddenBackpackSize)
    static bool HasOverriddenBackpackSize() { return Member_OverriddenBackpackSize.IsAvailable(); }
    DefineUStructProperty(FFortRewardReport, LatestRewardReport)
    DefineUProperty(TAssetPtr<UObject>, StartRepairSound)
    // The building material (EFortResourceType) and level (EFortResourceLevel, 0-based) this machine's build tool places,
    // and the class it places. Transient and not replicated: the client picks the class it sends in
    // ServerCreateBuildingActor, so the game's BuildWith only changes the pieces of the machine it runs on. A build with
    // ServerOnMaterialSelection (10.40 has it, 7.40 doesn't) sends the server the material and level as the player changes them.
    DefineUProperty(uint8_t, CurrentResourceType)
    DefineUProperty(uint8_t, CurrentResourceLevel)
    DefineUProperty(UClass*, CurrentBuildableClass)
    // The building piece the player has in edit mode, on their client; null once they leave it.
    DefineUProperty(ABuildingSMActor*, EditBuildingActor)
    static bool HasEditBuildingActor() { return Member_EditBuildingActor.IsAvailable(); }
    // 4.0: the player's sprays still on the map, oldest first (fort.NumSpraysAlivePerPlayer of them at most).
    DefineUProperty(TArray<AFortSprayDecalInstance*>, ActiveSprayInstances)
    // 5.0: the player's toys still on the map, oldest first (fort.NumToysAlivePerPlayer of them at most), and how many
    // times each toy class has been summoned (the number InitializeToyInstance hands the toy).
    DefineUProperty(TArray<AActor*>, ActiveToyInstances)
    // A TMap can't be copied, so it has no DefineUProperty accessors.
    using FToySummonCounts = TMap<UClass*, int32_t>;
    static inline Reflection::FMemberInfo Member_ToySummonCounts{ &StaticReflectionOwner, TEXT("ToySummonCounts"), sizeof(FToySummonCounts), Reflection::EMemberKind::Value };
    FToySummonCounts& GetToySummonCounts() { return Reflection::AccessMember<FToySummonCounts>(this, Member_ToySummonCounts); }
    static bool HasBuildResourceSelection() { return Member_CurrentResourceType.IsAvailable() && Member_CurrentResourceLevel.IsAvailable() && Member_CurrentBuildableClass.IsAvailable(); }
    // Whether the server has finished loading for this player (replicated, OnRep_bHasServerFinishedLoading): the
    // client's CheckFinishedLoading waits for it before its SetHasFinishedLoading and OnReadyToStartMatch.
    DefineUProperty(bool, bHasServerFinishedLoading)
    // Where AFortGameMode::SpawnDefaultPawnFor_Implementation spawns the player's pawn (the start spot raised by the
    // pawn's half height and 24), and whether that spawn failed (replicated).
    DefineUProperty(FVector, SpawnLoc)
    DefineBitfieldUProperty(bFailedToRespawn)
    // AssignStartSpawn sets it with the player's StartSpot, where the first spawn then goes.
    DefineBitfieldUProperty(bAssignedStartSpawn)
    static bool HasAssignedStartSpawn() { return StaticClass() && Member_bAssignedStartSpawn.IsAvailable(); }
    static bool HasSpawnLoc() { return Member_SpawnLoc.IsAvailable() && Member_bFailedToRespawn.IsAvailable(); }
    DefineUFunction(ServerExecuteInventoryItem)
    DefineUFunction(ServerSpawnInventoryDrop)
    // 3.2 renames it, with the same parameters.
    DefineUFunction(ServerAttemptInventoryDrop)
    DefineUFunction(ServerRemoveInventoryItem)
    DefineUFunction(ServerDropAllItems)
    // A Blueprint drops all of the player's items but one (GA_Blade_InitialEquip, the Infinity Blade's pull). 7.00 adds
    // bIgnoreBuildingMaterials.
    DefineUFunction(DropAllItems)
    // From 7.00: a Blueprint drops one item of the player's by its definition (GA_Athena_Booty_Active's ForceDrop).
    DefineUFunction(DropSpecificItem)
    // From 9.20: the same with the toss's distance and cone (GA_Flag_Drop, the Creative flag's throw).
    DefineUFunction(TossSpecificItem)
    // From 5.10 (CL-4240749): the inventory's quick bar slotting puts a stack onto a slot that holds the same item.
    DefineUFunction(ServerCombineInventoryItems)
    // The player's collections (14.00's fish): the server RPC for a kind the player has looked at, and the client's copy.
    DefineUFunction(MarkCollectionItemSeen)
    DefineUFunction(UpdateClientCollection)
    DefineUFunction(ServerRemoveInventoryStateValue)
    DefineUFunction(ServerSpotActor)
    DefineUFunction(ServerDisassembleInventoryItem)
    DefineUFunction(ServerDisassembleInventoryItems)
    DefineUFunction(ServerModDurability)
    DefineUFunction(ActivateSlot)
    DefineUFunction(GivePlayerAmmo)
    DefineUFunction(SwapQuickBarFocus)
    DefineUFunction(ClientReportDamagedResourceBuilding)
    DefineUFunction(ClientReportGotResourceFromVehicle)
    // From 8.30: the server's answer to a gun's shot (UFortGameplayAbility_RangedWeapon::ConfirmTargetData).
    DefineUFunction(ClientConfirmTargetData)
    DefineUFunction(ClientExecuteInventoryItem)
    DefineUFunction(ClientEquipItem)
    DefineUFunction(SetRotatePawnToCamera)
    DefineUFunction(GetRotatePawnToCamera)
    DefineUFunction(Cheat)
    DefineUFunction(ServerCheat)
    DefineUFunction(ServerReturnToMainMenu)
    // Creative: a device's options and channels, picked in its menu.
    DefineUFunction(ServerUpdateActorOptions)
    DefineUFunction(ServerUpdateMessageComponents)
    // BlueprintCallable. Called on the server, it runs ServerReturnToMainMenu there (10.40 0x19C4BE0 ends in its ProcessEvent).
    DefineUFunction(ReturnToMainMenu)
    // Suicide's RPC: the exec Suicide (BlueprintCallable) sends it while the controller is in the Playing state.
    DefineUFunction(ServerSuicide)
    DefineUFunction(ServerUpdateQuickBarRecordsCache)
    DefineUFunction(ClientUpdateQuickBarRecordsCache)
    DefineUFunction(ServerAcknowledgeDelayedQuickBarAction)
    DefineUFunction(ServerSetPartyOwner)
    DefineUFunction(ClientFinishedInteractionInZone)
    DefineUFunction(OnRep_CheatMovement)
    DefineUFunction(ServerCreateBuildingActor)
    DefineUFunction(ServerEditBuildingActor)
    DefineUFunction(ServerBeginEditingBuildingActor)
    DefineUFunction(ServerClientPawnLoaded)
    DefineUFunction(ServerEndEditingBuildingActor)
    DefineUFunction(ServerRepairBuildingActor)
    DefineUFunction(ServerUpgradeBuildingActor)
    DefineUFunction(ServerOnMaterialSelection)
    DefineUFunction(FortClientPlaySoundAtLocation)
    DefineUFunction(ClientFailedToBeginEditingBuildingActor)
    DefineUFunction(ServerPlayEmoteItem)
    DefineUFunction(ServerEmote)
    DefineUFunction(ServerPlaySprayItem)
    DefineUFunction(SpawnToyInstance)
    DefineUFunction(SetClientPawnNewRotation)
    DefineUFunction(ServerModifyStat)
    DefineUFunction(TogglePersonalVehicle)
    DefineUFunction(IsPersonalVehicleAvailable)
    DefineUFunction(GetQuestManager)
    DefineUFunction(GetMinigameManager)

    bool InitializeMcpProfile(const void* OnComplete);
    void ActivateSlot(EFortQuickBars InQuickBar, int32_t Slot, float ActivateDelay, bool bUpdatePreviousFocusedSlot, bool bForceExecution = false);
    void GivePlayerAmmo(int32_t AmmoCount);
    void SwapQuickBarFocus(EFortQuickBars InQuickBar, int32_t SlotOverride = -1, bool bForceExecution = false);
    // The client shows the hit markers of its shot UniqueId, all but those at HitReplaces' indices.
    void ClientConfirmTargetData(uint16_t UniqueId, bool bSuccess, const TArray<uint8_t>& HitReplaces);
    void ClientReportDamagedResourceBuilding(ABuildingSMActor* BuildingSMActor, EFortResourceType PotentialResourceType, int32_t PotentialResourceCount, bool bDestroyed, bool bJustHitWeakspot);
    // 13.00+; nothing on the older builds.
    void ClientReportGotResourceFromVehicle(AActor* Vehicle, int32_t ResourceCount);
    // bActivateSlotAfterSettingFocused (3.5): the client sends ServerExecuteInventoryItem for the item it focused and
    // equipped. A server slot activation sets it (ServerActivateSlotInternal_Implementation 3.5.2 0xD08860 -> 0xD09920
    // -> AFortPlayerController::ExecuteInventoryItem 0xECE9F0).
    void ClientExecuteInventoryItem(FGuid ItemGuid, float Delay, bool bForceExecute, bool bActivateSlotAfterSettingFocused = false);
    // The client focuses the item's slot on its own quickbar and equips it, or keeps the guid and does it on the next
    // inventory update when it doesn't have the item yet (AFortPlayerControllerAthena's, 7.40 0xD7FE90).
    void ClientEquipItem(const FGuid& ItemGuid, bool bForceExecution);
    void SetRotatePawnToCamera(bool bNewRotatePawnToCamera);
    bool GetRotatePawnToCamera() const;
    void ServerSetPartyOwner(const FUniqueNetIdRepl& PartyOwnerUniqueId);
    void Possess(APawn* InPawn);
    // Whether Possess and TrySetHeroImplementation can run here (the server found and hooked the natives).
    static bool CanPossess() { return PossessOG != nullptr; }
    static bool CanTrySetHero() { return TrySetHeroImplementationOG != nullptr; }
    void SpawnQuickBars();
    void SetupQuickBars();
    void InitializeInventory(const TStructArray<FItemDefinitionAndCount>& Items);
    // A rejoining player's world (or storm shield) inventory, kept by their world profile since they left, becomes this
    // controller's again (UFortMcpProfileWorld::BindToPlayerController hands it over).
    void ReconnectWorldInventory(AFortInventory* InWorldInventory);
    // The World entry of Epic's InventoryChangedEvents (one per EFortInventoryType): the game broadcasts it with the items
    // added, removed and changed, from inside every AFortInventory::HandleInventoryLocalUpdate that has any. Null where the
    // member wasn't found.
    using FInventoryChangedEvent = TMulticastDelegate<const TArray<const UFortItem*>&, const TArray<const UFortItem*>&, const TArray<const UFortItem*>&>;
    FInventoryChangedEvent* GetWorldInventoryChangedEvent();
    static bool ResolveInventoryChangedEvents();
    void ReconnectOutpostInventory(AFortInventory* InOutpostInventory);
    void GiveStartingItems(const TStructArray<FItemAndCount>& Items);
    void TryAddToQuickBar(UFortWorldItem* Item);
    // 7.40: queues a change for the client's quickbars in DelayedQuickBarActions (the game's own, 0x13EB8B0). QuickBar
    // Max_None lets the client pick the bar and slot (its TryAddToQuickBar).
    void AddDelayedQuickBarAction(EFortDelayedQuickBarAction Action, const UFortItem* Item, EFortQuickBars QuickBar, int32_t Slot);
    // 7.40 (CL-5046157), Save the World's quickbar layout with client-side quickbars: the client sends its layout when it
    // changes (HandleQuickBarChanged, 0x14082A0), and the server keeps it here and in the player's saved layout
    // (AFortWorldManager::UpdatePlayerQuickBarRecords). The _Implementation is stripped (slot 0x20F).
    void ServerUpdateQuickBarRecordsCache_Implementation(const FQuickBar& PrimaryQuickBarRecord, const FQuickBar& SecondaryQuickBarRecord);
    // Hands the saved layout to the client (its _Implementation, 0x13F4D20, keeps the first it gets and builds the
    // quickbars). Nothing in the client exe sends it: the server's caller is stripped. False where the controller has no
    // such RPC (8.20+ declares it on AFortPlayerControllerPvE only).
    bool ClientUpdateQuickBarRecordsCache(const FQuickBar& PrimaryQuickBarRecord, const FQuickBar& SecondaryQuickBarRecord);
    // 7.40: the client acknowledges the queued quickbar changes it has carried out (0x141FF90), and the server takes them
    // out of DelayedQuickBarActions. The _Implementation is stripped (slot 0x212).
    void ServerAcknowledgeDelayedQuickBarAction_Implementation(const TArray<uint16_t>& ProcessedActionIds);
    // 8.00 (CL-5203069) on: the ids are uint32 and the queue is the fast array container.
    void ServerAcknowledgeDelayedQuickBarAction_Implementation(const TArray<uint32_t>& ProcessedActionIds);
    // 21.40's signature (slot 914, 0x14ABB9AF0). 1.7.2's body (0x829740) returns void, but by 7.40 (+0x1439170) it
    // returns whether the hero was set and AFortPlayerControllerAthena's override (+0xDB2BB0) reads that to set
    // StrongMyHero, so the detour must hand the original's result back. On a void build the callers ignore it.
    bool TrySetHeroImplementation(const UFortHero* NewHero, bool bUserRequested, bool bForceRespawn);
    void ApplyHeroAbilityKitItems(const UFortHero* Hero);
    // bReplace: a tool the player already has is given anew, so that its weapon takes the attribute's stats again.
    void ApplyHarvestingTool(bool bReplace = false);
    void ServerExecuteInventoryItem_Implementation(FGuid ItemGuid);
    // bTrash: 11.10's ServerAttemptInventoryDrop (CL-9901083) can ask for the item to be destroyed instead.
    void ServerSpawnInventoryDrop_Implementation(const FGuid& ItemGuid, int32_t Count, bool bTrash = false);
    // The stripped drop's body, Core's split of it: DropInventoryItem takes Count of the item out of the inventory and
    // tosses it, bIgnoreCanBeDropped skipping the definition's bCanBeDropped (cheat forcedrop); TossDropPickup is the
    // part after the item has left the inventory, a pickup of DropEntry tossed from the pawn as the player's drop, or the
    // actor the item drops as (UFortItemEntryComponent::SpawnDroppedActor)
    // (cheat spawnpickup, which never puts the item in the inventory). A valid TossOverrideData sets the toss's
    // distance and cone (TossSpecificItem).
    bool DropInventoryItem(const FGuid& ItemGuid, int32_t Count, bool bIgnoreCanBeDropped, const FFortPickupTossOverrideData* TossOverrideData = nullptr);
    AActor* TossDropPickup(const FFortItemEntry& DropEntry, const FFortPickupTossOverrideData* TossOverrideData = nullptr);
    // A gadget with bDropAllOnEquip (4.1's Infinity Gauntlet) makes its taker drop everything else (#297): the pickup's
    // LocalOnAttemptInteract sends ServerDropAllItems(the gadget) before ServerHandlePickup, and the gadget's
    // ApplyGadgetData calls DropAllItems on the server. 4.1 strips both bodies.
    void DropAllItems(const UFortItemDefinition* IgnoreItemDef, const UFortItemDefinition* AdditionalIgnoreItemDef = nullptr, bool bIgnoreBuildingMaterials = false, bool bSpawnPickups = true);
    void ServerDropAllItems_Implementation(const UFortItemDefinition* IgnoreItemDef);
    void DropSpecificItem(const UFortItemDefinition* DropItemDef);
    void TossSpecificItem(const UFortItemDefinition* DropItemDef, const FFortPickupTossOverrideData& TossOverrideData);
    void ServerCombineInventoryItems_Implementation(FGuid TargetItemGuid, FGuid SourceItemGuid);
    void MarkCollectionItemSeen_Implementation(const FString& CollectionType, const FString& Category, const FString& Variant);
    void UpdateClientCollection(const FString& CollectionType, const FString& Category, const FFortMcpCollectedItemProperties& Properties, EFortCollectedVariantClientUpdate UpdateKind);
    // The game's own virtual (from 6.01, CL-4424678 slot 0x31D; the mutators' side of it is 21.40's
    // FortGameStateAthena_ShouldDropItem): whether the player's death drops an item of this definition, bShouldDrop
    // being what it would do otherwise. AFortPlayerController's returns that; AFortPlayerControllerAthena's (0xC26970)
    // asks the game state's active mutators, the first to override deciding (AFortAthenaMutator_ItemDropOverride,
    // 0xC78A90: its DropAllItemsOverride, else the one of the item's type, ForceDrop or ForceKeep, for ammo,
    // consumables, ingredients, Battle Royale gadgets, traps, weapons and resources). The death's item drop that called
    // it is stripped, so Core's asks. bShouldDrop where the build has no such virtual. From 9.30 it also answers whether
    // the item is destroyed (EAthenaLootDropOverride::ForceDestroy, ForceDestroyUnlessRespawning), which isn't a drop.
    bool ShouldDropItem(const UFortWorldItemDefinition* ItemDefinition, bool bShouldDrop, bool& bOutShouldDestroy);
    void ServerSpotActor_Implementation(AActor* NewlySpottedActor);
    void ServerDisassembleInventoryItem_Implementation(const FGuid& ItemGuid);
    void ServerDisassembleInventoryItems_Implementation(const TArray<FGuid>& ItemGuids, const TArray<int32_t>& ItemCounts);
    void ServerRemoveInventoryStateValue_Implementation(FGuid ItemGuid, EFortItemEntryState StateType);
    void Cheat(const FString& Msg);
    void ServerCheat(const FString& Msg);
    void ServerCheat_Implementation(const FString& Msg);
    // Runs a cheat this player may use (CoreV2 #138: ServerCheat_Implementation asks the backend first).
    void RunServerCheat(const FString& Msg);
    void OnRep_CheatMovement();
    // Building (FortPlayerControllerBuilding.cpp): 1.8.1 strips these server RPCs' bodies; Core's follow 1.8's.
    void ServerCreateBuildingActor_Implementation(const FBuildingClassData& BuildingClassData, const FVector& BuildLoc, const FRotator& BuildRot, bool bMirrored);
    // 8.30 on: the same build, from the one FCreateBuildingActorData parameter.
    void ServerCreateBuildingActor_Implementation(const FCreateBuildingActorData& CreateBuildingData);
    // ServerCreateBuildingActorInternal's call, stripped where AFortGameMode::ProcessContestedBuildingRequests calls it.
    static ABuildingSMActor* ServerCreateBuildingActorInternalHK(AFortPlayerController* This, const FBuildingClassData& BuildingClassData, const FVector& BuildLoc, const FRotator& BuildRot, bool bMirrored,
        float SyncKey, bool bIgnoreInteractBuildCheck, bool bIgnoreCost, bool bIgnoreBuildingValidity);
    // The piece ServerCreateBuildingActor_Implementation places, returned; from 7.40 AFortDecoTool::
    // ServerCreateBuildingAndSpawnDeco_Implementation calls it for a trap's floor. The bIgnore flags are a trap's, false for
    // a piece the player builds. SyncKey pairs the client's predicted piece with the server's; Core's aren't predicted.
    ABuildingSMActor* ServerCreateBuildingActorInternal(const FBuildingClassData& BuildingClassData, const FVector& BuildLoc, const FRotator& BuildRot, bool bMirrored, float SyncKey,
        bool bIgnoreInteractBuildCheck, bool bIgnoreCost, bool bIgnoreBuildingValidity);
    // 21.40 takes TSubclassOf<ABuildingSMActor> and uint8; kept UClass* and int32 (old builds' UFunction): the builds'
    // exec (3.5.1 0x118A7A0) steps the class with no IsChildOf, so a TSubclassOf would add a filter they don't run.
    void ServerEditBuildingActor_Implementation(ABuildingSMActor* BuildingActorToEdit, UClass* NewBuildingClass, int32_t RotationIterations, bool bMirrored);
    void ServerBeginEditingBuildingActor_Implementation(ABuildingSMActor* BuildingActorToEdit);
    void ServerEndEditingBuildingActor_Implementation(ABuildingSMActor* BuildingActorToStopEditing);
    void ServerRepairBuildingActor_Implementation(ABuildingSMActor* BuildingActorToRepair);
    void ServerUpgradeBuildingActor_Implementation(ABuildingActor* BuildingActorToUpgrade, int32_t NewUpgradeLevel);
    // 10.40 has it, 7.40 doesn't. NewResourceLevel is 21.40's EFortResourceLevel::Type, a byte like CurrentResourceLevel.
    void ServerOnMaterialSelection_Implementation(EFortResourceType NewResourceType, uint8_t NewResourceLevel);
    void FortClientPlaySoundAtLocation(UObject* Sound, const FVector& Location, float VolumeMultiplier, float PitchMultiplier);
    void ClientFailedToBeginEditingBuildingActor(ABuildingSMActor* BuildingActorToStopEditing);
    // Emotes (FortPlayerControllerEmote.cpp): 1.9 strips the emote RPC's play body; Core's follows 1.8.2's.
    // EmoteRandomNumber: 11.10's (CL-9901083); the client's PlayEmoteItem (0x1B604A0) draws it, keeps it in its pawn's
    // EmoteRandomNum and sends it, for the emote ability's pick of a montage section (PickCosmeticDrivenSectionByName).
    void ServerPlayEmoteItem_Implementation(const UFortMontageItemDefinitionBase* EmoteAsset, float EmoteRandomNumber = 0.0f);
    // Save the World's emotes (/dance, the emote wheel): 1.9 strips ServerEmote's load callback; Core's plays the emote.
    void ServerEmote_Implementation(const FName& AssetName);
    // Sprays (4.0): the emote wheel's sprays send ServerPlaySprayItem, whose body 4.0 strips; Core's plays the spray's
    // ability, fades the player's oldest spray out past fort.NumSpraysAlivePerPlayer and sends the Spray stat event.
    // 4.5 drops the RPC and sends sprays as ServerPlayEmoteItem, whose body calls this for them.
    void ServerPlaySprayItem_Implementation(UAthenaSprayItemDefinition* SprayAsset);
    // Toys (5.0): the toy's ability (GAB_ToyThrow_Base) asks the controller for its toy actor through the native
    // SpawnToyInstance, whose body 5.0 strips. Core's spawns the toy, or moves the player's toy of that class, and fades
    // the oldest out past fort.NumToysAlivePerPlayer.
    AActor* SpawnToyInstance(TSubclassOf<AActor> ToyClass, const FTransform& SpawnPosition);
    // Creative teleports (12.21 GA_Creative_Teleport, GA_TeleportPlayerToActor) turn the player through this native after
    // TeleportPlayerPawn; 11.40 and 12.21 compile its body out.
    void SetClientPawnNewRotation(const FRotator& NewRotation);
    // Personal vehicles (FortPlayerControllerPersonalVehicle.cpp): 3.0 strips the hoverboard's server RPC; Core's grants
    // and activates the vehicle's ability.
    void TogglePersonalVehicle_Implementation(bool bOn);
    // 9.10+ (21.40's name and signature; stripped): puts a usable weapon in the pawn's hands when the held one goes, as
    // UFortVehicleSeatWeaponComponent::UnEquipVehicleWeapon asks once it takes the seat's weapon back.
    bool ForceEquipValidWeapon();
    UFortPersonalVehicleItem* GetCurrentlySelectedPersonalVehicle() const;
    // bForceRemoval (3.2 added it to IFortInventoryOwnerInterface::RemoveInventoryItem) takes an item whose definition
    // persists it at 0 (UFortWorldItemDefinition::ShouldPersistInInventoryWhenFinalStackEmpty) out of the inventory too.
    // bForcePersistWhenEmpty (12.00) leaves a used up item in it at 0; bForceRemoval goes first.
    bool RemoveInventoryItem(const FGuid& ItemGuid, int32_t Count, bool bForceRemoveFromQuickBars, bool bForceRemoval = false, bool bForcePersistWhenEmpty = false);
    // 21.40's (0x14AB8A5B0, a return-0 stub there as in 10.40 to 12.50): takes AmountToRemove of the item's stack, all of
    // it for a negative amount, and returns what it took. UFortKismetLibrary::K2_RemoveFortItemFromPlayer and
    // UFortCreativeCostComponent::TakeWorldResourcesFromPlayer call it.
    int32_t RemoveFortItemFromPlayer(const UFortItem* Item, int32_t AmountToRemove, bool bForceRemoval);
    AFortPickup* SpawnDropPickup(const FFortItemEntry& ItemEntry, const FVector* SpawnLocation, const FRotator* SpawnRotation);
    // 21.40's AFortPlayerController::EPawnDestructionReason.
    enum class EPawnDestructionReason : uint8_t
    {
        Death,
        Logout,
    };
    // 21.40's virtual (slot 886; 11.20 slot 0x358), the shared empty function in every client build. Save the World's
    // death drop; Battle Royale's controllers drop their own way (AFortPlayerControllerAthena::DropInventoryOnDeath).
    void DropItemsOnPawnDestruction(EPawnDestructionReason Reason, const FGameplayTagContainer* DamageTags, AFortPawn* Pawn, bool* bOutDroppedBackpack);
    // The build's own (intact) virtual the drop asks; true where the build's slot isn't known.
    bool ShouldDropItemsBasedOnTags(EPawnDestructionReason Reason, const FGameplayTagContainer* DamageTags);
    bool ModDurability(const FGuid& ItemGuid, float DurabilityMod, bool bForceSet);
    bool HandleItemZeroDurability(FGuid ItemGuid);
    bool DisassembleInventoryItem(const FGuid& ItemGuid, int32_t Count = 1);
    int32_t GetItemQuantity(const UFortItemDefinition* ItemDefinition);
    // The player's quest manager of a sub game, or with ESubGame::Invalid of the current one (Battle Royale's in Battle
    // Royale), as the game's own stat event senders ask for it.
    UFortQuestManager* GetQuestManager(ESubGame SubGame) const;
    // The player's island game stat sender of a sub game (6.20+, null before), as AFortGameMode::Killed asks for it.
    UFortMinigameManager* GetMinigameManager(ESubGame SubGame) const;
    UFortSchematicItem* GetSchematicForItem(const UFortItemDefinition* ItemDefinition);
    // Match stats (FortPlayerControllerMatchStats.cpp): the player's end-of-match screen gets their stats once they are
    // out of the match (1.10: once their place is final, which its stats hold), and from 1.11 their team's place once
    // it is final (21.40's AFortPlayerController::SendMatchStatsForPlayer; 1.10's is stripped). Each goes once.
    void SendMatchStatsForPlayer();
    // Then their rewards, which end the screen's wait: the match's XP as the backend gave it (battleroyale/recordresults'
    // answer for the player, RewardResultJson), or none when it gave nothing.
    void SendEndBattleRoyaleMatchForPlayer(const FString& RewardResultJson);
    // The build's own AFortPlayerController::ServerModifyStat_Implementation (1.11 0x8AF900, 2.1 0x8B4C00): the
    // StatManager's UStatManager::ModifyStat(StatName, Amount, ModType), then a save of the stats if bForceStatSave.
    void ServerModifyStat_Implementation(FName StatName, int32_t Amount, EStatMod ModType, bool bForceStatSave);
    // Server, before each frame's replication (UNetDriver::AddPreReplicationCallback): a joining player's
    // bHasServerFinishedLoading goes out only once their client has the game state, so that their match report exists
    // when their client is ready to start the match (#296).
    static void ReplicateServerFinishedLoadingAfterGameState();

    // 21.40 0x14AB35B20, empty there too: items the caller has chosen leave Inventory as pickups tossed onto the floor
    // around DestructionPawn, as a player's death drop (AFortPlayerControllerAthena::DropInventoryOnDeath). The bot
    // controller's pawn-death handler calls it (AFortAthenaAIBotController::DropItemsOnDeathCall). Epic's also takes the
    // player controller, two counts (-1 there) and a delegate for each pickup. Returns the pickups (15.30+).
    static TArray<AFortPickup*> DropItemsAsPickups(const TArray<UFortWorldItem*>& ItemsToDropViaPickup, AFortPawn* DestructionPawn, AFortInventory* Inventory);

    // The game's own removals from a player's inventory (IFortInventoryOwnerInterface::RemoveInventoryItem) reach Core.
    static bool HasInventoryRemovalHook() { return RemoveInventoryItemOG != nullptr; }
    static ptrdiff_t CriticalMatchBonusOffset();
    static ptrdiff_t QuickBarsOffset();
    static ptrdiff_t MyFortPawnOffset() { return Member_MyFortPawn.GetOffsetChecked(); }
    static ptrdiff_t MyPlayerInfoOffset() { return Member_MyPlayerInfo.IsAvailable() ? Member_MyPlayerInfo.GetOffsetChecked() : -1; }
    static bool ResolveDurability();
    // The RPC 8.00 dropped; from there on Core restores the wear itself, for Save the World.
    static bool HasServerModDurability();

    static void Hook();
    static void HookVTables();
    // After UFortMcpProfileWorld::HookVTables resolves the bind's reconnect slots.
    static void HookReconnectVTables();
    // The stripped death drop in AFortPlayerControllerZone's pawn-death handler (both modes).
    static void HookDropItemsOnPawnDestruction();
    static void HookBuildingVTables();
    static void HookPostPlaceDecoActor();
    static void HookEmoteVTables();
    static void HookSprayVTables();
    static void HookToyNatives();
    static void HookClientPawnRotationNatives();
    static void HookPersonalVehicleVTables();
    // After UFortVehicleSeatWeaponComponent::HookVTables: only where it restored EquipVehicleWeapon.
    static void HookForceEquipValidWeaponVTables();
    // Client: Fortnite's push to talk key (PushToTalk, Y) talks through engine voice chat instead of Vivox, and with the
    // player's open microphone setting (3.0 on) the microphone is open while the server asks for it.
    static void HookVoice();
    // Client, only with the launcher's Edit on Release or Reset on Release on (FCoreConfiguration).
    static void HookEditActions();
    static void HookClientNatives();

    // After the finders that read the two requests' natives (UFortActorOptionsComponent::HookCallSites,
    // UFortGameplayMessageDispatcherComponent::HookMessageComponents). See the .cpp.
    static void HookActorOptionsNatives();
    DECLARE_FUNCTION(execServerUpdateActorOptions);
    DECLARE_FUNCTION(execServerUpdateMessageComponents);
    DECLARE_FUNCTION(execActivateSlot);
    DECLARE_FUNCTION(execGivePlayerAmmo);
    DECLARE_FUNCTION(execDropSpecificItem);
    DECLARE_FUNCTION(execTossSpecificItem);
    DECLARE_FUNCTION(execDropAllItems);
    DECLARE_FUNCTION(execSwapQuickBarFocus);
    DECLARE_FUNCTION(execCheat);
    DECLARE_FUNCTION(execOnRep_CheatMovement);
    DECLARE_FUNCTION(execSpawnToyInstance);
    DECLARE_FUNCTION(execSetClientPawnNewRotation);

private:
    static inline bool (*InitializeMcpProfileOG)(AFortPlayerController* This, const void* OnComplete) = nullptr;
    // Whether the build's CanRestartPlayer refuses a pawn while the player's profiles are still being fetched.
    static inline bool bMcpLoginBlocksRestart = false;
    static bool InitializeMcpProfileHK(AFortPlayerController* This, const void* OnComplete);
    static inline void (*PossessOG)(AFortPlayerController* This, APawn* InPawn) = nullptr;
    static inline void (*AthenaPossessOG)(AFortPlayerController* This, APawn* InPawn) = nullptr;
    // 8.20+ (CL-5625478): AFortPlayerControllerZone overrides it (it calls this class's, then its own part), and 8.40's
    // Save the World classes override that in turn. Each such class's own, by its vtable.
    using FPossessFunction = void (*)(AFortPlayerController* This, APawn* InPawn);
    static inline TMap<void**, FPossessFunction> ZonePossessOGs;
    static void PossessHK(AFortPlayerController* This, APawn* InPawn);
    static bool ForceEquipValidWeaponHK(AFortPlayerController* This);
    static void SetupInputComponentHK(AFortPlayerController* This);
    static void PushToTalkPressedHK(AFortPlayerController* This);
    static void PushToTalkReleasedHK(AFortPlayerController* This);
    static inline bool (*TrySetHeroImplementationOG)(AFortPlayerController* This, const UFortHero* NewHero, bool bUserRequested, bool bForceRespawn) = nullptr;
    static bool TrySetHeroImplementationHK(AFortPlayerController* This, const UFortHero* NewHero, bool bUserRequested, bool bForceRespawn);
    static void ServerExecuteInventoryItem_ImplementationHK(AFortPlayerController* This, FGuid ItemGuid);
    static void ServerSpawnInventoryDrop_ImplementationHK(AFortPlayerController* This, const FGuid& ItemGuid, int32_t Count);
    static void ServerAttemptInventoryDrop_ImplementationHK(AFortPlayerController* This, const FGuid& ItemGuid, int32_t Count, bool bTrash);
    static void ServerDropAllItems_ImplementationHK(AFortPlayerController* This, const UFortItemDefinition* IgnoreItemDef);
    // UFortGadgetItemDefinition::ApplyGadgetData's stripped DropAllItems call.
    static void ApplyGadgetDataDropAllItemsCall(AFortPlayerController* This, UFortItemDefinition* IgnoreItemDef);
    // The FGuids by value: the caller's copies, passed by address.
    static void ServerCombineInventoryItems_ImplementationHK(AFortPlayerController* This, FGuid TargetItemGuid, FGuid SourceItemGuid);
    static void MarkCollectionItemSeen_ImplementationHK(AFortPlayerController* This, const FString& CollectionType, const FString& Category, const FString& Variant);
    bool HasRequiredBuildingLevel(int32_t BuildingLevel, EFortResourceType ResourceType);
    // Whether a piece the player places destroys the props in its way (true unless a mutator answers for the match or the
    // player's volume, as a Creative island's setting does; intact in the build).
    bool ShouldDestroyBuildingsOnPlacement() const;
    static void ServerCreateBuildingActor_ImplementationHK(AFortPlayerController* This, const FBuildingClassData& BuildingClassData, const FVector& BuildLoc, const FRotator& BuildRot, bool bMirrored);
    static void ServerCreateBuildingActor_ImplementationHK(AFortPlayerController* This, const FCreateBuildingActorData& CreateBuildingData);
    // ... and where AFortDecoTool::ServerCreateBuildingAndSpawnDeco_Implementation does (16.00: where it did).
    friend class AFortDecoTool;
    static ABuildingSMActor* ServerCreateBuildingAndSpawnDecoCreateBuildingCall(AFortPlayerController* This, const FBuildingClassData& BuildingClassData, const FVector& BuildLoc, const FRotator& BuildRot, bool bMirrored, float SyncKey,
        bool bIgnoreInteractBuildCheck, bool bIgnoreCost, bool bIgnoreBuildingValidity);
    // Empty in every build (21.40's name): AFortDecoTool::SpawnDeco calls it with the actor it placed and the item.
    static void PostPlaceDecoActorHK(AFortPlayerController* This, ABuildingActor* DecoActor, const UFortItemDefinition* DecoItemDef);
    static void ServerEditBuildingActor_ImplementationHK(AFortPlayerController* This, ABuildingSMActor* BuildingActorToEdit, UClass* NewBuildingClass, int32_t RotationIterations, bool bMirrored);
    // 16.00 (CL-15685441): RotationIterations is a byte, and the caller leaves the rest of its register as it was.
    static void ServerEditBuildingActor_ImplementationHK(AFortPlayerController* This, ABuildingSMActor* BuildingActorToEdit, UClass* NewBuildingClass, uint8_t RotationIterations, bool bMirrored);
    static void ServerBeginEditingBuildingActor_ImplementationHK(AFortPlayerController* This, ABuildingSMActor* BuildingActorToEdit);
    static void ServerEndEditingBuildingActor_ImplementationHK(AFortPlayerController* This, ABuildingSMActor* BuildingActorToStopEditing);
    static void ServerRepairBuildingActor_ImplementationHK(AFortPlayerController* This, ABuildingSMActor* BuildingActorToRepair);
    static void ServerUpgradeBuildingActor_ImplementationHK(AFortPlayerController* This, ABuildingActor* BuildingActorToUpgrade, int32_t NewUpgradeLevel);
    static void ServerOnMaterialSelection_ImplementationHK(AFortPlayerController* This, uint8_t NewResourceType, uint8_t NewResourceLevel);
    // EmoteRandomNumber is only there on 11.10+: older builds pass nothing in its register.
    static inline void (*ServerPlayEmoteItem_ImplementationOG)(AFortPlayerController* This, const UFortMontageItemDefinitionBase* EmoteAsset, float EmoteRandomNumber) = nullptr;
    static void ServerPlayEmoteItem_ImplementationHK(AFortPlayerController* This, const UFortMontageItemDefinitionBase* EmoteAsset, float EmoteRandomNumber);
    static void ServerEmote_ImplementationHK(AFortPlayerController* This, const FName& AssetName);
    static void ServerPlaySprayItem_ImplementationHK(AFortPlayerController* This, UAthenaSprayItemDefinition* SprayAsset);
    static void TogglePersonalVehicle_ImplementationHK(AFortPlayerController* This, bool bOn);
    static void ServerSpotActor_ImplementationHK(AFortPlayerController* This, AActor* NewlySpottedActor);
    static void ServerCheat_ImplementationHK(AFortPlayerController* This, const FString& Msg);
    static void ServerRemoveInventoryStateValue_ImplementationHK(AFortPlayerController* This, FGuid ItemGuid, EFortItemEntryState StateType);
    static inline void (*ServerRemoveInventoryStateValue_ImplementationOG)(AFortPlayerController* This, FGuid ItemGuid, EFortItemEntryState StateType) = nullptr;
    static bool RemoveInventoryItemHK(void* InventoryOwner, const FGuid& ItemGuid, int32_t Count, bool bForceRemoveFromQuickBars, bool bForceRemoval, bool bForcePersistWhenEmpty);
    static int32_t RemoveFortItemFromPlayerHK(AFortPlayerController* This, const UFortItem* Item, int32_t AmountToRemove, bool bForceRemoval);
    static inline bool (*RemoveInventoryItemOG)(void* InventoryOwner, const FGuid& ItemGuid, int32_t Count, bool bForceRemoveFromQuickBars, bool bForceRemoval, bool bForcePersistWhenEmpty) = nullptr;
    static bool ModDurabilityHK(void* InventoryOwner, const FGuid& ItemGuid, float DurabilityMod, bool bForceSet);
    static void ServerDisassembleInventoryItem_ImplementationHK(AFortPlayerController* This, const FGuid& ItemGuid);
    static void ServerDisassembleInventoryItems_ImplementationHK(AFortPlayerController* This, const TArray<FGuid>& ItemGuids, const TArray<int32_t>& ItemCounts);
    static inline bool (*ModDurabilityOG)(void* InventoryOwner, const FGuid& ItemGuid, float DurabilityMod, bool bForceSet) = nullptr;
    static void ReconnectWorldInventoryHK(AFortPlayerController* This, AFortInventory* InWorldInventory);
    static void ReconnectOutpostInventoryHK(AFortPlayerController* This, AFortInventory* InOutpostInventory);
    // 7.40's quickbar RPCs, swapped in where their slot is a stub.
    static void HookQuickBarRecordVTables();
    static void DropItemsOnPawnDestructionCall(AFortPlayerController* Controller, EPawnDestructionReason Reason, const FGameplayTagContainer* DamageTags, AFortPawn* Pawn, bool* bOutDroppedBackpack);
    static void ServerUpdateQuickBarRecordsCache_ImplementationHK(AFortPlayerController* This, const FQuickBar& PrimaryQuickBarRecord, const FQuickBar& SecondaryQuickBarRecord);
    static void ServerAcknowledgeDelayedQuickBarAction_ImplementationHK(AFortPlayerController* This, const TArray<uint16_t>& ProcessedActionIds);
    static void ServerAcknowledgeDelayedQuickBarActionContainer_ImplementationHK(AFortPlayerController* This, const TArray<uint32_t>& ProcessedActionIds);
};
