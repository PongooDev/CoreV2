#include "pch.h"
#include "FortControllerComponent_ConsumePickups.h"
#include "AbilitySystemComponent.h"
#include "Finder.h"
#include "FortAthenaMutator_ConsumePickups.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogConsumePickups, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogConsumePickups)

UFortControllerComponent_ConsumePickups* UFortControllerComponent_ConsumePickups::FindFor(AController* Controller)
{
    const TArray<UActorComponent*> Components = Controller && IsAvailable() ? reinterpret_cast<AActor*>(Controller)->GetComponentsByClass(StaticClass()) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UFortControllerComponent_ConsumePickups*>(Components[0]) : nullptr;
}

bool UFortControllerComponent_ConsumePickups::ConsumesPickups(const AFortPlayerPawn* Pawn)
{
    const UFortControllerComponent_ConsumePickups* const Component = Pawn && IsAvailable() ? FindFor(static_cast<AController*>(Pawn->Controller)) : nullptr;
    return Component && Component->bConsumePickups;
}

void UFortControllerComponent_ConsumePickups::SetConsumePickups(bool bInConsumePickups)
{
#if WITH_SERVER_CODE
    if (static_cast<bool>(bConsumePickups) == bInConsumePickups)
    {
        return;
    }
    bConsumePickups = bInConsumePickups;
    // Not only the client's (14.40 0x13B8810): it has the controller's interaction component ask this one, and takes the tag
    // that keeps the feeding ability off the player state's ability system.
    if (UFunction* const OnRep = FindStaticFunction_OnRep_ConsumePickups())
    {
        ProcessEvent(OnRep, nullptr);
    }
    GetOwner()->ForceNetUpdate();
#endif
}

bool UFortControllerComponent_ConsumePickups::TryConsumePickup(AFortPlayerPawn* Pawn, AFortPickup* Pickup)
{
#if WITH_SERVER_CODE
    if (!ConsumesPickups(Pawn))
    {
        return false;
    }
    FindFor(static_cast<AController*>(Pawn->Controller))->ConsumePickup(Pawn, Pickup);
    return true;
#else
    return false;
#endif
}

void UFortControllerComponent_ConsumePickups::ConsumePickup(AFortPlayerPawn* Pawn, AFortPickup* Pickup)
{
#if WITH_SERVER_CODE
    const TWeakObjectPtr<AFortAthenaMutator_ConsumePickups> WeakMutator = ConsumePickupsMutator;
    AFortAthenaMutator_ConsumePickups* const Mutator = WeakMutator.Get();
    // bPickedUp: the client's interaction reaches the server twice, as the pickup's own request and as an interaction.
    if (!Mutator || !Pickup || Pickup->IsPendingKill() || (AFortPickup::HasPickedUp() && Pickup->bPickedUp) || !Mutator->CanPawnConsumePickup(Pawn, Pickup))
    {
        return;
    }
    UClass* const EffectClass = Mutator->GetGameplayEffectClassToApplyToConsumingPlayer(Pickup);
    if (UAbilitySystemComponent* const AbilitySystem = Pawn->AbilitySystemComponent)
    {
        if (EffectClass)
        {
            // Level 0: the mode's rows (Arsenic.Consume.*, Arsenic.ConsumeDuration.*) hold 0 from level 1 on.
            AbilitySystem->BP_ApplyGameplayEffectToSelf(EffectClass, 0.0f);
        }
    }
    const FFortItemEntry& Entry = Pickup->PrimaryPickupItemEntry;
    const UFortWorldItemDefinition* const Definition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Entry.ItemDefinition));
    UFortWorldItem* const Item = Definition ? static_cast<UFortWorldItem*>(Definition->CreateTemporaryItemInstanceBP(Entry.Count, Entry.Level)) : nullptr;
    if (Item)
    {
        FFortItemEntry& ItemEntry = Item->ItemEntry;
        ItemEntry.LoadedAmmo = static_cast<int32_t>(Entry.LoadedAmmo);
        if (Definition->bCanBeDropped)
        {
            TArray<UFortItem*>& Items = ItemsToDropOnDeath;
            Items.Add(Item);
            const int32_t MaxItems = Mutator->GetMaxConsumedItemsToDropOnDeath();
            while (Items.Num() > MaxItems)
            {
                Items.RemoveSingle(Mutator->GetItemToDiscardFromDropOnDeathItems(Items));
            }
        }
    }
    UE_LOG(LogConsumePickups, Log, TEXT("ConsumePickup: %s feeds on %d %s (%s), %d items to drop"), *Pawn->GetName(), static_cast<int32_t>(Entry.Count), Definition ? *Definition->GetName() : TEXT("None"),
        EffectClass ? *EffectClass->GetName() : TEXT("no effect"), static_cast<TArray<UFortItem*>&>(ItemsToDropOnDeath).Num());
    PickupActorThatWasLastConsumed = reinterpret_cast<AActor*>(Pickup);
    PickupActorBeingConsumed = nullptr;
    if (AFortPickup::HasPickedUp())
    {
        Pickup->bPickedUp = true;
    }
    // The Blueprint's: the quests read the tags of the item (a UFortWorldItem; the engine ends the process over any other object).
    UFunction* const Event = FindStaticFunction_OnItemConsumed();
    if (UFunction* const Function = Event && Item ? FindFunction(Event->GetFName()) : nullptr)
    {
        Reflection::FParams Params(Function, true);
        Params.Set(L"ConsumedItem", Item);
        Params.Call(this);
    }
    GetOwner()->ForceNetUpdate();
    Pickup->K2_DestroyActor();
#endif
}

// The pickups have no ServerOnAttemptInteract that does anything (14.40: false): a held interaction with one is only its
// player's request to take it, and that is where ServerHandlePickup_Implementation feeds a Shadow. This is for the other
// way in, UFortControllerComponent_Interaction::ServerAttemptInteract.
bool UFortControllerComponent_ConsumePickups::ServerOnAttemptInteractHK(void* Interface, const void* InteractType)
{
    static UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortInteractInterface:ServerOnAttemptInteract");
    static UScriptStruct* const Struct = static_cast<UStructProperty*>(Function->FindPropertyByName(FName(L"InteractType", FNAME_Find)))->Struct;
    static const int32_t PawnOffset = Struct->FindPropertyByName(FName(L"RequestingPawn", FNAME_Find))->GetOffset_ForInternal();
    static const ptrdiff_t InterfaceOffset = reinterpret_cast<uint8_t*>(Natives::UObject_GetInterfaceAddress(AFortPickup::StaticClass()->GetDefaultObject(), FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortInteractInterface")))
        - reinterpret_cast<uint8_t*>(AFortPickup::StaticClass()->GetDefaultObject());
    AFortPickup* const Pickup = reinterpret_cast<AFortPickup*>(static_cast<uint8_t*>(Interface) - InterfaceOffset);
    FWeakObjectPtr RequestingPawn;
    FMemory::Memcpy(&RequestingPawn, static_cast<const uint8_t*>(InteractType) + PawnOffset, sizeof(RequestingPawn));
    AFortPlayerPawn* const Pawn = Cast<AFortPlayerPawn>(RequestingPawn.Get());
    return (Pawn && Pickup->Role == ROLE_Authority && TryConsumePickup(Pawn, Pickup)) || ServerOnAttemptInteractOG(Interface, InteractType);
}

void UFortControllerComponent_ConsumePickups::HookInteract()
{
#if WITH_SERVER_CODE
    if (ServerOnAttemptInteractOG || !IsAvailable() || !Finder::ResolveServerOnAttemptInteractLive())
    {
        return;
    }
    UClass* const InteractInterface = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortInteractInterface");
    UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortInteractInterface:ServerOnAttemptInteract");
    UProperty* const Param = Function ? Function->FindPropertyByName(FName(L"InteractType", FNAME_Find)) : nullptr;
    UScriptStruct* const Struct = Param && Param->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty) ? static_cast<UStructProperty*>(Param)->Struct : nullptr;
    // The pickups the game spawns: their own vtable of the interface, not AFortPickup's.
    UClass* const PickupClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortPickupAthena");
    void* const Pickups = PickupClass && InteractInterface ? Natives::UObject_GetInterfaceAddress(PickupClass->GetDefaultObject(), InteractInterface) : nullptr;
    if (!Pickups || !Struct || !Struct->FindPropertyByName(FName(L"RequestingPawn", FNAME_Find)))
    {
        UE_LOG(LogConsumePickups, Warning, TEXT("Finder: the pickups' ServerOnAttemptInteract not found, Shadows only feed through ServerHandlePickup"));
        return;
    }
    Hooks::SwapVTable(L"AFortPickupAthena::ServerOnAttemptInteract", *static_cast<void***>(Pickups), Natives::IFortInteractInterface_ServerOnAttemptInteractIndex, reinterpret_cast<void*>(&ServerOnAttemptInteractHK),
        reinterpret_cast<void**>(&ServerOnAttemptInteractOG));
#endif
}
