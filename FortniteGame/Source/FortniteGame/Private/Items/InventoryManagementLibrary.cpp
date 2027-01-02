#include "pch.h"
#include "Items/InventoryManagementLibrary.h"

#include "Abilities/FortGameplayAbility.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Building/BuildingGameplayActor.h"
#include "Components/CapsuleComponent.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "GameFramework/Character.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Logging/LogMacros.h"
#include "Minigame/FortMinigame.h"
#include "Minigame/FortMinigameItemListComponent.h"
#include "Natives.h"
#include "Pawns/FortAIPawn.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortControllerComponent_InventoryService.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/StructOnScope.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "Weapons/FortProjectileMovementComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);

void UFortItemEntryComponent::SetOwnedItem(const FFortItemEntry& Item)
{
    Reflection::FParams Params(FindStaticFunction_SetOwnedItem(), true);
    if (Params.CopyStruct(L"Item", &Item))
    {
        Params.Call(this);
    }
}

#if WITH_SERVER_CODE
// The object member of ActorClass that holds a component of ComponentClass: a Blueprint keeps each of its components in one.
static UObjectProperty* FindComponentProperty(UClass* ActorClass, UClass* ComponentClass)
{
    for (TFieldIterator<UObjectProperty> It(ActorClass); It; ++It)
    {
        UClass* const PropertyClass = ComponentClass ? static_cast<UClass*>(It->PropertyClass) : nullptr;
        if (PropertyClass && PropertyClass->IsChildOf(ComponentClass))
        {
            return *It;
        }
    }
    return nullptr;
}

// The Gas Can (13.20 on): no pickup mesh, and its GA_Throw_Petrol_Pump_AsHeldObjectBGA's BGA_ToSpawn is BGA_Petrol_Pickup, whose
// UFortItemEntryComponent takes the thrown can.
static UClass* FindDroppedActorClass(const UFortItemDefinition* ItemDefinition)
{
    const UFortWeaponItemDefinition* const WeaponDefinition = UFortItemEntryComponent::FindStaticFunction_SetOwnedItem() && UFortWeaponItemDefinition::HasSecondaryFireAbility() ?
        Cast<UFortWeaponItemDefinition>(const_cast<UFortItemDefinition*>(ItemDefinition)) : nullptr;
    UClass* const ThrowAbility = WeaponDefinition && !WeaponDefinition->HasPickupMesh() ? WeaponDefinition->SecondaryFireAbility.LoadSynchronous() : nullptr;
    UProperty* const Property = ThrowAbility ? ThrowAbility->FindPropertyByName(FName(L"BGA_ToSpawn", FNAME_Find)) : nullptr;
    if (!Property || !Property->GetClass()->HasAnyCastFlag(UObjectProperty::StaticClassCastFlags))
    {
        return nullptr;
    }
    UClass* const ActorClass = static_cast<UClass*>(*Property->ContainerPtrToValuePtr<UObject*>(ThrowAbility->GetDefaultObject()));
    return FindComponentProperty(ActorClass, UFortItemEntryComponent::StaticClass()) ? ActorClass : nullptr;
}

// Whether a Creative device that takes dropped items lies under the toss while no game runs. 14.00's BP_Creative_ItemSpawner
// (HandleDropAreaOverlap) and PickupItemListComponent (AddItemToQueue) take an AFortPickupAthena and nothing else, and only
// between games. The reach is the toss itself and the device's own colliding bounds, seen from above.
static bool IsTossedOntoItemListDevice(AFortPawn* Dropper, const FVector& TossLocation)
{
    if (!UFortMinigameItemListComponent::StaticClass() || !AFortPlayerControllerAthena::IsCreativeMatch(Dropper))
    {
        return false;
    }
    const AFortPlayerControllerAthena* const PlayerController = Cast<AFortPlayerControllerAthena>(static_cast<AController*>(Dropper->Controller));
    const AFortMinigame* const Minigame = PlayerController ? PlayerController->GetMinigame() : nullptr;
    if (!PlayerController || (Minigame && AFortMinigame::HasCurrentState() && Minigame->CurrentState != EFortMinigameState::GetPreGame()))
    {
        return false;
    }
    const FVector Start = Dropper->GetTransform().GetLocation();
    const float TossX = TossLocation.X - Start.X;
    const float TossY = TossLocation.Y - Start.Y;
    const float TossSizeSquared = TossX * TossX + TossY * TossY;
    for (TObjectIterator<UFortMinigameItemListComponent> It(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)); It; ++It)
    {
        const AActor* const Device = It->GetOwner();
        if (!Device || reinterpret_cast<const UObject*>(Device)->GetWorld() != Dropper->GetWorld())
        {
            continue;
        }
        FVector Origin;
        FVector Extent;
        Device->GetActorBounds(true, Origin, Extent);
        const float Along = TossSizeSquared > 0.0f ? FMath::Clamp(((Origin.X - Start.X) * TossX + (Origin.Y - Start.Y) * TossY) / TossSizeSquared, 0.0f, 1.0f) : 0.0f;
        if (FMath::Abs(Start.X + TossX * Along - Origin.X) <= Extent.X && FMath::Abs(Start.Y + TossY * Along - Origin.Y) <= Extent.Y)
        {
            return true;
        }
    }
    return false;
}

// Lets a dropped actor go beside the pawn, not tossed (#1221). BGA_Petrol_Pickup's DropHeldItem can't be the drop: only a burning
// can calls it, it gives its item to nothing and stays IsAttachedToWeapon, and it isn't there for a can that isn't in hand.
// The side follows footage from the time: on the player's left, a little behind. Nothing in the build gives it:
// ServerAttemptInventoryDrop's body is in none of them (21.40 has its name only), and the weapon and the ability have no drop
// offset. Behind is how far players see the can held (ValetCone_NonTargeted_CMM); to the left it is just clear of the pawn.
static void PlaceBesideDropper(const AFortPawn* Dropper, AActor* Actor)
{
    constexpr float Behind = 15.0f;
    constexpr float Gap = 5.0f;
    const UCapsuleComponent* const Capsule = static_cast<const ACharacter*>(static_cast<const APawn*>(Dropper))->CapsuleComponent;
    const float DropperRadius = Capsule ? Capsule->GetScaledCapsuleRadius() : 0.0f;
    if (DropperRadius <= Behind)
    {
        return;
    }
    FVector Origin;
    FVector Extent;
    float SphereRadius = 0.0f;
    UKismetSystemLibrary::GetComponentBounds(Actor->GetRootComponent(), Origin, Extent, SphereRadius);
    const float Distance = DropperRadius + FMath::Max(Extent.X, Extent.Y) + Gap;
    // Swept from the pawn's middle, where its own capsule keeps the place free, with the actor's own shape and collision: a
    // wall, a vehicle or another player on the left stops it on the pawn's side. It ignores the pawn by now
    // (SetIgnoreInstigatorCollision adds it to the root component's MoveIgnoreActors).
    const FTransform Transform = Dropper->GetTransform();
    const FVector Offset(-Behind, -FMath::Sqrt(Distance * Distance - Behind * Behind), 0.0f);
    Actor->SetActorLocation(Transform.GetLocation() + FRotator(0.0f, Transform.Rotation.Rotator().Yaw, 0.0f).Quaternion().RotateVector(Offset), true);
}
#endif

AActor* UFortItemEntryComponent::SpawnDroppedActor(AFortPawn* Dropper, const FFortItemEntry& ItemEntry, const FVector& TossLocation, bool bOntoFloor)
{
#if WITH_SERVER_CODE
    // 14.00 (CL-14211474): the Gas Can's definition has no pickup mesh, and a pickup takes its mesh from nowhere else
    // (STAT_FortPickup_SetupPickupMesh_PostLoad, 0x26902B0), so the can lay on the ground unseen (#1221). Best guess: no call
    // is left that turns a dropped can into its prop, so the drop does what the throw's SpawnBGA(ServerOnly) and
    // UpdateSpawnedBGA(ServerOnly) do, without the throw. The item has left the inventory by now, so its
    // entry is handed over (SetOwnedItem) instead of taken (TakeItemFromInventoryOwner, which marks it dropped as here).
    const UFortItemDefinition* const ItemDefinition = ItemEntry.ItemDefinition;
    UClass* const ActorClass = Dropper ? FindDroppedActorClass(ItemDefinition) : nullptr;
    if (!ActorClass || IsTossedOntoItemListDevice(Dropper, TossLocation))
    {
        return nullptr;
    }

    // The can hits vehicles, which a pickup passes through: a rider's falls from above a spot beside the vehicle.
    constexpr float RiderDropHeight = 50.0f;
    const FTransform DropperTransform = Dropper->GetTransform();
    FVector Start = DropperTransform.GetLocation();
    const AFortPlayerPawn* const Rider = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Dropper));
    const bool bRider = Rider && Rider->GetVehicleActor();
    if (bRider)
    {
        Start = AFortPlayerControllerAthena::GetInventoryDropSpots(reinterpret_cast<AActor*>(Dropper), Start, 1)[0];
        Start.Z += RiderDropHeight;
    }
    FTransform SpawnTransform = DropperTransform;
    SpawnTransform.Translation = Start;
    SpawnTransform.Rotation = FRotator(0.0f, DropperTransform.Rotation.Rotator().Yaw, 0.0f).Quaternion();
    SpawnTransform.Scale3D = FVector(1.0f, 1.0f, 1.0f);
    ABuildingGameplayActor* const Actor = UFortKismetLibrary::SpawnBuildingGameplayActor(ActorClass, SpawnTransform, reinterpret_cast<AActor*>(Dropper));
    if (!Actor)
    {
        return nullptr;
    }
    UFortItemEntryComponent* const ItemComponent = static_cast<UFortItemEntryComponent*>(*FindComponentProperty(ActorClass, StaticClass())->ContainerPtrToValuePtr<UObject*>(Actor));
    if (!ItemComponent)
    {
        Actor->Destroy();
        return nullptr;
    }
    FStructOnScope OwnedStorage(FFortItemEntry::StaticStruct());
    FFortItemEntry* const OwnedItem = reinterpret_cast<FFortItemEntry*>(OwnedStorage.GetStructMemory());
    FFortItemEntry::StaticStruct()->CopyScriptStruct(OwnedItem, &ItemEntry);
    OwnedItem->SetStateValue(EFortItemEntryState::GetFromDroppedPickup(), 1);
    ItemComponent->SetOwnedItem(*OwnedItem);
    Actor->SetIgnoreInstigatorCollision(true);
    Actor->SetTeam(0);
    if (!bRider && !bOntoFloor)
    {
        PlaceBesideDropper(Dropper, Actor);
    }

    UObjectProperty* const MovementProperty = FindComponentProperty(ActorClass, UFortProjectileMovementComponent::StaticClass());
    UFortProjectileMovementComponent* const Movement = MovementProperty ? static_cast<UFortProjectileMovementComponent*>(*MovementProperty->ContainerPtrToValuePtr<UObject*>(Actor)) : nullptr;
    if (Movement)
    {
        // 1 up is what the can's own DropHeldItem gives it: it only falls.
        FVector Velocity(0.0f, 0.0f, 1.0f);
        const float Gravity = -Movement->GetGravityZ();
        if (bOntoFloor && !bRider && Gravity > 0.0f)
        {
            // Up Rise over the higher of the start and the landing and down onto it, as AFortPickup::TossOntoFloor.
            constexpr float Rise = 70.0f;
            const float Apex = FMath::Max(Start.Z, TossLocation.Z) + Rise;
            const float UpSpeed = FMath::Sqrt(2.0f * Gravity * (Apex - Start.Z));
            const float FlyTime = (UpSpeed + FMath::Sqrt(2.0f * Gravity * (Apex - TossLocation.Z))) / Gravity;
            Velocity = FVector((TossLocation.X - Start.X) / FlyTime, (TossLocation.Y - Start.Y) / FlyTime, UpSpeed);
        }
        // The can stays where it lands. It does not replicate its movement (bReplicateMovement is off on its class): each
        // client flies it itself from SetVelocity, and only the stop brings the server's place, as a teleport
        // (OnRep_FortStopSimulatingRepData). It slides down a player's ramp, but whether it starts to depends on the frame
        // time (it stops under 5 cm/s): a client's can may lie where it landed, out of reach, while the server's slides on.
        // BGA_HeldObject_Parent_C's own bounce handler stops it on its first floor (ImpactNormal.Z of WorldStopSlop, 0.71,
        // or more; not on a wall, a pawn or a NoStick surface), which the can's class turns off for its throw. Best guess:
        // Epic's own drop code is not in the build.
        if (UBoolProperty* const StopOnFlatSurface = Cast<UBoolProperty>(ActorClass->FindPropertyByName(FName(L"StopOnFlatSurface", FNAME_Find))))
        {
            StopOnFlatSurface->SetPropertyValue_InContainer(Actor, true);
        }
        Movement->SetVelocity(Velocity);
    }
    Actor->FlushNetDormancy();
    Actor->ForceNetUpdate();
    UE_LOG(LogFort, Log, TEXT("Drop: %s drops %d %s as %s (loaded %d)"), *Dropper->GetName(), static_cast<int32_t>(ItemEntry.Count), *ItemDefinition->GetName(), *Actor->GetName(),
        static_cast<int32_t>(ItemEntry.LoadedAmmo));
    return Actor;
#else
    return nullptr;
#endif
}

bool UInventoryManagementLibrary::GiveItemEntryToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface> InventoryOwner, const FFortItemEntry& ItemEntry)
{
#if WITH_SERVER_CODE
    // 14.10: a dying Gorger or Gatherer gives itself its loot before it drops everything (NPC_Pawn_Parent).
    if (AFortAIPawn* const AIPawn = Cast<AFortAIPawn>(InventoryOwner.GetObject()))
    {
        AFortInventory* const Inventory = AIPawn->GetWorldInventory();
        return Inventory && Inventory->AddWorldItemCopy(nullptr, ItemEntry, ItemEntry.Count, -1, nullptr) > 0;
    }
    AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(InventoryOwner.GetObject());
    return PlayerController && AFortPickup::GiveItemEntryToPlayer(PlayerController, ItemEntry);
#else
    return false;
#endif
}

bool UInventoryManagementLibrary::GiveItemEntryToInventoryOwnerHK(TScriptInterface<IFortInventoryOwnerInterface>* InventoryOwner, const FFortItemEntry* ItemEntry)
{
    return InventoryOwner && ItemEntry && GiveItemEntryToInventoryOwner(*InventoryOwner, *ItemEntry);
}

bool UInventoryManagementLibrary::RemoveItem(TScriptInterface<IFortInventoryOwnerInterface> InventoryOwner, const FGuid& ItemGuid, int32_t Count)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(InventoryOwner.GetObject());
    AFortInventory* const Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    UFortWorldItem* const Item = Inventory ? Inventory->FindWorldItem(ItemGuid) : nullptr;
    if (!Item)
    {
        return false;
    }
    // 15.00+: bars are paid, off the account too. Taken as any item, they are the account's again on the next tick
    // (UFortControllerComponent_InventoryService::OnInventoryUpdated). 16.40's Golden altar
    // (BP_Athena_PropQuestActor_Tribute) takes its 750 here. Best guess at the place: Epic's item manager told the service.
    const FFortItemEntry& Entry = Item->ItemEntry;
    UFortControllerComponent_InventoryService* const InventoryService = UFortControllerComponent_InventoryService::GetInventoryServiceComponent(PlayerController);
    if (InventoryService && static_cast<UFortItemDefinition*>(Entry.ItemDefinition) == UFortControllerComponent_InventoryService::GetDefaultGlobalCurrencyItemDefinition())
    {
        const int32_t Held = Entry.Count;
        const int32_t Paid = Count < 0 ? Held : FMath::Min(Count, Held);
        return Paid > 0 && InventoryService->ModifyGlobalCurrency(-Paid);
    }
    return UFortKismetLibrary::K2_RemoveItemFromPlayerByGuid(PlayerController, ItemGuid, Count, false) > 0;
#else
    return false;
#endif
}

bool UInventoryManagementLibrary::RemoveItemHK(TScriptInterface<IFortInventoryOwnerInterface>* InventoryOwner, const FGuid* ItemGuid, int32_t Count)
{
    return InventoryOwner && ItemGuid && RemoveItem(*InventoryOwner, *ItemGuid, Count);
}

DEFINE_FUNCTION(UInventoryManagementLibrary::execRemoveItem)
{
    P_GET_TINTERFACE(IFortInventoryOwnerInterface, Z_Param_InventoryOwner);
    P_GET_STRUCT(FGuid, Z_Param_ItemGuid);
    P_GET_PROPERTY(UIntProperty, Z_Param_Count);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<bool*>(RESULT_PARAM) = RemoveItem(Z_Param_InventoryOwner, Z_Param_ItemGuid, Z_Param_Count);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UInventoryManagementLibrary::execGiveItemEntryToInventoryOwner)
{
    P_GET_TINTERFACE(IFortInventoryOwnerInterface, Z_Param_InventoryOwner);
    FStructOnScope Z_Param_ItemInstanceTemp(FFortItemEntry::StaticStruct());
    const FFortItemEntry& Z_Param_Out_ItemInstance = P_STACK.StepCompiledInRef<UStructProperty, FFortItemEntry>(Z_Param_ItemInstanceTemp.GetStructMemory());
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<bool*>(RESULT_PARAM) = GiveItemEntryToInventoryOwner(Z_Param_InventoryOwner, Z_Param_Out_ItemInstance);
    P_NATIVE_END;
}

bool UFortItemEntryComponent::AddItemToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface> InventoryOwner)
{
    // As 13.40's body (0x2273930): nothing without an item.
    const FFortItemEntry& Item = OwnedItemEntry;
    return static_cast<UFortItemDefinition*>(Item.ItemDefinition) && UInventoryManagementLibrary::GiveItemEntryToInventoryOwner(InventoryOwner, Item);
}

DEFINE_FUNCTION(UFortItemEntryComponent::execAddItemToInventoryOwner)
{
    P_GET_TINTERFACE(IFortInventoryOwnerInterface, Z_Param_InventoryOwner);
    // 16.20 (CL-15987165) adds bUseItemPickupAnalyticEvent, for Epic's analytics.
    static const bool bHasUseItemPickupAnalyticEvent = FindStaticFunction_AddItemToInventoryOwner()->FindPropertyByName(FName(L"bUseItemPickupAnalyticEvent", FNAME_Find)) != nullptr;
    if (bHasUseItemPickupAnalyticEvent)
    {
        P_GET_UBOOL(Z_Param_bUseItemPickupAnalyticEvent);
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<bool*>(RESULT_PARAM) = static_cast<UFortItemEntryComponent*>(Context)->AddItemToInventoryOwner(Z_Param_InventoryOwner);
    P_NATIVE_END;
}

static bool CallsStub(uintptr_t Function)
{
    for (const auto& [Call, Target] : Finder::DecodedDirectCalls(Function))
    {
        if (Finder::IsStubFunction(Target))
        {
            return true;
        }
    }
    return false;
}

// 13.40 (CL-14113327): UFortItemEntryComponent::AddItemToInventoryOwner (0x2273930; 21.40 0x14983CDF0) checks that it has an item and calls
// GiveItemEntryToInventoryOwner, which the build stripped to the shared return stub (0x91DA70), as the UFunction's own exec does
// (0x3192790). The same on 13.20 (0x2181A80, 0x307B370) and 13.30 (0x21EB260, 0x30F7840). A thrown Gas Can keeps its item in that
// component: BGA_Petrol_Pickup, which doesn't read the result, destroyed the can and the item was gone.
void UInventoryManagementLibrary::HookNatives()
{
#if WITH_SERVER_CODE
    UFunction* const Give = FindStaticFunction_GiveItemEntryToInventoryOwner();
    UFunction* Add = UFortItemEntryComponent::FindStaticFunction_AddItemToInventoryOwner();
    // 16.00 (CL-15685441): the empty give is inlined in its exec (0x4EDE804) and in AddItemToInventoryOwner (0x4D89870), whose own
    // check of the item went with it.
    const bool bFrame = Natives::FFrame_Step || Finder::ResolveScriptFrame();
    if (bFrame && Finder::ExecHasNoBody(Give))
    {
        Give->SetNativeFunc(&execGiveItemEntryToInventoryOwner);
        UE_LOG(LogFort, Log, TEXT("Hook UInventoryManagementLibrary::GiveItemEntryToInventoryOwner: native"));
    }
    if (bFrame && UFortItemEntryComponent::HasOwnedItemEntry() && Finder::ExecHasNoBody(Add))
    {
        Add->SetNativeFunc(&UFortItemEntryComponent::execAddItemToInventoryOwner);
        UE_LOG(LogFort, Log, TEXT("Hook UFortItemEntryComponent::AddItemToInventoryOwner: native"));
        Add = nullptr;
    }
    if (uint8_t* const Call = Give ? Finder::StrippedBodyCall(Give, &Finder::IsStubFunction) : nullptr)
    {
        Hooks::RedirectCall(L"UInventoryManagementLibrary::GiveItemEntryToInventoryOwner", Call, reinterpret_cast<void*>(&GiveItemEntryToInventoryOwnerHK));
    }
    uint8_t* const AddCall = Add ? Finder::ImplementationCall(Add) : nullptr;
    const uintptr_t AddBody = AddCall ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(AddCall), 1, 5) : 0;
    if (uint8_t* const Call = AddBody && !Finder::IsStubFunction(AddBody) ? Finder::StrippedCallIn(AddBody, &Finder::IsStubFunction) : nullptr)
    {
        Hooks::RedirectCall(L"UFortItemEntryComponent::AddItemToInventoryOwner -> GiveItemEntryToInventoryOwner", Call, reinterpret_cast<void*>(&GiveItemEntryToInventoryOwnerHK));
    }
    else if (AddBody && !Finder::IsStubFunction(AddBody) && !CallsStub(AddBody))
    {
        UE_LOG(LogFort, Log, TEXT("UFortItemEntryComponent::AddItemToInventoryOwner gives its item itself, nothing to restore"));
    }
    else if (Add)
    {
        UE_LOG(LogFort, Error, TEXT("Finder: UFortItemEntryComponent::AddItemToInventoryOwner's stripped give not found, a thrown Gas Can is lost when it is picked up"));
    }

    // 14.00 (CL-14211474): RemoveItem's body (0x2654FE0; 13.40 0x25F1B60) reads neither the guid nor the count: it calls the
    // owner's slot 5 with a local, drops the answer and returns true. The removal itself is the owner's RemoveInventoryItem
    // (slot 26, as TakeItemFromInventoryOwner 0x22E4B40 calls it). A Gas Can set on fire in the player's hands takes itself out
    // of the inventory with it (BGA_Petrol_Pickup's DropHeldItem): it burned and the player still had it.
    // 16.00 (CL-15685441) inlines that body: its exec (0x4EDF064) calls the owner's slot 5 (+28h) itself and nothing else.
    UFunction* Remove = FindStaticFunction_RemoveItem();
    if (bFrame && Remove && Finder::HasColdPieces() && !Finder::ImplementationCall(Remove))
    {
        const std::vector<int32_t> OwnerCalls = Finder::DecodedVirtualCallDisplacements(reinterpret_cast<uintptr_t>(Remove->GetNativeFunc()));
        if (OwnerCalls.size() == 1 && OwnerCalls[0] == 5 * static_cast<int32_t>(sizeof(void*)))
        {
            Remove->SetNativeFunc(&execRemoveItem);
            UE_LOG(LogFort, Log, TEXT("Hook UInventoryManagementLibrary::RemoveItem: native"));
            Remove = nullptr;
        }
    }
    uint8_t* const RemoveCall = Remove ? Finder::ImplementationCall(Remove) : nullptr;
    const uintptr_t RemoveBody = RemoveCall ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(RemoveCall), 1, 5) : 0;
    const int32_t RemoveSlot = Natives::IFortInventoryOwnerInterface_RemoveInventoryItemIndex;
    if (RemoveBody && RemoveSlot >= 0)
    {
        bool bRemoves = Finder::DecodedDirectCalls(RemoveBody).size() > 0 && !Finder::IsStubFunction(RemoveBody);
        for (const int32_t Displacement : Finder::DecodedVirtualCallDisplacements(RemoveBody))
        {
            bRemoves = bRemoves || Displacement == RemoveSlot * static_cast<int32_t>(sizeof(void*));
        }
        if (!bRemoves)
        {
            Hooks::RedirectCall(L"UInventoryManagementLibrary::RemoveItem", RemoveCall, reinterpret_cast<void*>(&RemoveItemHK));
        }
    }
    else if (Remove)
    {
        UE_LOG(LogFort, Warning, TEXT("Finder: UInventoryManagementLibrary::RemoveItem's body not found, a Gas Can that burns in the hands stays in the inventory"));
    }
#endif
}
