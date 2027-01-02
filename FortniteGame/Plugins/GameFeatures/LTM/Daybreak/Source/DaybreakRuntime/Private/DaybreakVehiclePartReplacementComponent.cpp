#include "pch.h"
#include "DaybreakVehiclePartReplacementComponent.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Logging/LogMacros.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogDaybreakVehiclePart, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogDaybreakVehiclePart)

// A player's, or one of the player bots'.
static AFortInventory* InventoryOf(UObject* Controller)
{
    if (const AFortPlayerController* const Player = Cast<AFortPlayerController>(Controller))
    {
        return Player->WorldInventory;
    }
    const AFortAthenaAIBotController* const Bot = Cast<AFortAthenaAIBotController>(Controller);
    return Bot ? static_cast<AFortInventory*>(Bot->Inventory) : nullptr;
}

static UFortWorldItem* FindItemOf(AFortInventory* Inventory, const UFortItemDefinition* Definition)
{
    const TArray<UFortWorldItem*> Items = Inventory ? static_cast<TArray<UFortWorldItem*>&>(Inventory->Inventory.ItemInstances) : TArray<UFortWorldItem*>();
    for (UFortWorldItem* const Item : Items)
    {
        if (Item && static_cast<UFortItemDefinition*>(Item->ItemEntry.ItemDefinition) == Definition)
        {
            return Item;
        }
    }
    return nullptr;
}

UDaybreakVehiclePartReplacementComponent* UDaybreakVehiclePartReplacementComponent::FindFor(AActor* Vehicle)
{
    const TArray<UActorComponent*> Components = Vehicle && IsAvailable() ? Vehicle->GetComponentsByClass(StaticClass()) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UDaybreakVehiclePartReplacementComponent*>(Components[0]) : nullptr;
}

int32_t UDaybreakVehiclePartReplacementComponent::GetTotalPartsNeeded() const
{
    const TArray<UFortItemDefinition*>& Items = ItemsRequiredToRepairVehicle;
    const TArray<UClass*>& HeldActors = HeldActorClassesRequiredtoRepairVehicle;
    return Items.Num() + HeldActors.Num();
}

bool UDaybreakVehiclePartReplacementComponent::AttemptInstallVehiclePart(AActor* PlayerState, UFortItemDefinition* VehicleItemDefinition)
{
#if WITH_SERVER_CODE
    TArray<UFortItemDefinition*>& Required = ItemsRequiredToRepairVehicle;
    UObject* const Controller = PlayerState ? reinterpret_cast<UObject*>(PlayerState->GetOwner()) : nullptr;
    AFortInventory* const Inventory = InventoryOf(Controller);
    UFortWorldItem* const Item = VehicleItemDefinition && Required.Contains(VehicleItemDefinition) ? FindItemOf(Inventory, VehicleItemDefinition) : nullptr;
    if (!Item || GetOwner()->Role != ROLE_Authority)
    {
        return false;
    }
    Inventory->RemoveWorldItemCount(Item, 1);
    Required.RemoveSingle(VehicleItemDefinition);
    GetOwner()->FlushNetDormancy();
    GetOwner()->ForceNetUpdate();
    const int32_t NumberOfPartsStillNeeded = GetTotalPartsNeeded();
    UE_LOG(LogDaybreakVehiclePart, Log, TEXT("Impossible Escape: %s installs %s in %s, %d parts to go"), *Controller->GetName(),
        *reinterpret_cast<UObject*>(VehicleItemDefinition)->GetName(), *reinterpret_cast<UObject*>(GetOwner())->GetName(), NumberOfPartsStillNeeded);
    // FDaybreakOnVehiclePartAdded: the helicopter's Blueprint repairs itself with the last part, the mutator tells the players.
    struct
    {
        UObject* Component;
        AActor* PlayerStateThatAddedPart;
        UFortItemDefinition* ItemDefinitionPartAdded;
        UClass* ActorClassPartAdded;
        int32_t NumberOfPartsStillNeeded;
    } Params{ this, PlayerState, VehicleItemDefinition, nullptr, NumberOfPartsStillNeeded };
    OnVehiclePartAdded.ProcessMulticastDelegate(&Params);
    return true;
#else
    return false;
#endif
}

// Best guess: every part still needed the player carries, one interaction for all. The seats only once none is needed, as the
// build's questions say (slot 0x81: without a part there is nothing to interact with).
bool UDaybreakVehiclePartReplacementComponent::HandleInteract(const void* InteractType)
{
#if WITH_SERVER_CODE
    if (GetTotalPartsNeeded() <= 0)
    {
        return false;
    }
    // FInteractionType's RequestingPawn, as the component's own questions read it (16.40 0x3CA27F4).
    const FWeakObjectPtr& RequestingPawn = *reinterpret_cast<const FWeakObjectPtr*>(static_cast<const uint8_t*>(InteractType) + 4);
    const APawn* const Pawn = Cast<APawn>(RequestingPawn.Get());
    AActor* const PlayerState = Pawn ? reinterpret_cast<AActor*>(static_cast<APlayerState*>(Pawn->PlayerState)) : nullptr;
    const TArray<UFortItemDefinition*> Required = ItemsRequiredToRepairVehicle;
    for (UFortItemDefinition* const Definition : Required)
    {
        AttemptInstallVehiclePart(PlayerState, Definition);
    }
#endif
    return true;
}

bool UDaybreakVehiclePartReplacementComponent::HandleInteractHK(UDaybreakVehiclePartReplacementComponent* This, bool& bOutHandled, const void* InteractType)
{
    const bool bHandled = InteractType && This->HandleInteract(InteractType);
    if (bHandled)
    {
        bOutHandled = true;
    }
    return bHandled;
}

// The Blueprint calls it as a player takes a seat (bOnlyDropStillNeededParts false).
void UDaybreakVehiclePartReplacementComponent::HavePlayerDropRepairParts(AFortPlayerController* PlayerController, bool bOnlyDropStillNeededParts)
{
#if WITH_SERVER_CODE
    AFortInventory* const Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    const TArray<UFortItemDefinition*> Parts = bOnlyDropStillNeededParts ? static_cast<TArray<UFortItemDefinition*>&>(ItemsRequiredToRepairVehicle) : static_cast<TArray<UFortItemDefinition*>&>(ItemsOriginallyRequiredToRepairVehicle);
    for (const UFortItemDefinition* const Part : Parts)
    {
        // A slot each: a dropped one leaves the list.
        for (int32_t Slot = 0; Slot < 16; ++Slot)
        {
            UFortWorldItem* const Item = FindItemOf(Inventory, Part);
            if (!Item)
            {
                break;
            }
            const FGuid ItemGuid = Item->ItemEntry.ItemGuid;
            PlayerController->ServerSpawnInventoryDrop_Implementation(ItemGuid, Item->ItemEntry.Count);
        }
    }
#endif
}

DEFINE_FUNCTION(UDaybreakVehiclePartReplacementComponent::execAttemptInstallVehiclePart)
{
    Reflection::FParams Params(StaticFunction_AttemptInstallVehiclePart(), true);
    Params.Step(TheStack);
    AActor** const PlayerState = Params.Get<AActor*>(L"PlayerState");
    UFortItemDefinition** const Definition = Params.Get<UFortItemDefinition*>(L"VehicleItemDefinition");
    *static_cast<bool*>(RESULT_PARAM) = PlayerState && Definition && static_cast<UDaybreakVehiclePartReplacementComponent*>(Context)->AttemptInstallVehiclePart(*PlayerState, *Definition);
}

DEFINE_FUNCTION(UDaybreakVehiclePartReplacementComponent::execHavePlayerDropRepairParts)
{
    Reflection::FParams Params(StaticFunction_HavePlayerDropRepairParts(), true);
    Params.Step(TheStack);
    AFortPlayerController** const PlayerController = Params.Get<AFortPlayerController*>(L"PlayerController");
    const bool* const bOnlyNeeded = Params.Get<bool>(L"bOnlyDropStillNeededParts");
    static_cast<UDaybreakVehiclePartReplacementComponent*>(Context)->HavePlayerDropRepairParts(PlayerController ? *PlayerController : nullptr, bOnlyNeeded && *bOnlyNeeded);
}

#if WITH_SERVER_CODE
// A function that is only "return true" or "return false".
static bool ReturnsConstant(const void* Function)
{
    const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Finder::Unthunk(reinterpret_cast<uintptr_t>(Function)));
    return (Code[0] == 0xB0 && Code[2] == 0xC3) || (Code[0] == 0x32 && Code[1] == 0xC0 && Code[2] == 0xC3);
}
#endif

bool UDaybreakVehiclePartReplacementComponent::HookVTables()
{
#if WITH_SERVER_CODE
    UObject* const Default = IsAvailable() ? StaticClass()->GetDefaultObject(false) : nullptr;
    UClass* const BaseClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortVehicleInteractionOverrideComponent");
    UObject* const BaseDefault = BaseClass ? BaseClass->GetDefaultObject(false) : nullptr;
    if (!Default || !BaseDefault)
    {
        return false;
    }
    FindStaticFunction_AttemptInstallVehiclePart()->SetNativeFunc(&execAttemptInstallVehiclePart);
    FindStaticFunction_HavePlayerDropRepairParts()->SetNativeFunc(&execHavePlayerDropRepairParts);
    // The interaction's five functions are the class's last: can interact (16.40 slot 0x81 0x3CA8808), the text, whether the
    // vehicle's own goes on, the interaction (0x84, the shared "return true") and the last question (0x85). The helicopter's
    // OnInteract (0x453D330) asks 0x84 first.
    void** const VTable = *reinterpret_cast<void***>(Default);
    void** const BaseVTable = *reinterpret_cast<void***>(BaseDefault);
    const auto Overrides = [VTable, BaseVTable](int32_t Index) { return VTable[Index] != BaseVTable[Index] && !ReturnsConstant(VTable[Index]); };
    for (int32_t Index = 0x60; Index < 0xA0; ++Index)
    {
        if (Overrides(Index) && Overrides(Index + 1) && Overrides(Index + 2) && ReturnsConstant(VTable[Index + 3]) && Overrides(Index + 4))
        {
            Hooks::SwapVTable(L"UDaybreakVehiclePartReplacementComponent's interaction", VTable, Index + 3, reinterpret_cast<void*>(&HandleInteractHK));
            return true;
        }
    }
    UE_LOG(LogDaybreakVehiclePart, Warning, TEXT("Finder: UDaybreakVehiclePartReplacementComponent's interaction not found, the helicopters can't be repaired"));
#endif
    return false;
}
