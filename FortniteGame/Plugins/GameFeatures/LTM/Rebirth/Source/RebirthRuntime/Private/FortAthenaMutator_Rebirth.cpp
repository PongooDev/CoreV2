#include "pch.h"
#include "FortAthenaMutator_Rebirth.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/Mutators/FortAthenaMutator_ItemPromotion.h"
#include "Athena/Mutators/FortAthenaMutator_PerkSystemMutator.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "ObjectLayout.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

#include <intrin.h>

DEFINE_LOG_CATEGORY_STATIC(LogFortRebirth, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortRebirth)

static uint8_t (*RebirthHandleRespawnPlayerAfterDeath)(AFortAthenaMutator_Rebirth* This, bool* bOutHandled, AController* Controller, bool bEnterSkydiving) = nullptr;
static UClass* (*PlayerStateClassOriginal)() = nullptr;

bool AFortAthenaMutator_Rebirth::IsAvailable()
{
    return StaticClass() && Member_ItemPromotionMutator.IsAvailable() && Member_PlayerRarities.IsAvailable() && Member_MaxItemRarity.IsAvailable() && Member_StartingItemRarity.IsAvailable()
        && FRebirthPlayerRarity::IsAvailable() && AFortAthenaMutator_ItemPromotion::IsAvailable();
}

void AFortAthenaMutator_Rebirth::SetupMutatorDependencies()
{
#if WITH_SERVER_CODE
    if (static_cast<AFortAthenaMutator_ItemPromotion*>(ItemPromotionMutator))
    {
        return;
    }
    const TArray<AActor*> Mutators = UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(this), AFortAthenaMutator_ItemPromotion::StaticClass());
    if (Mutators.Num() > 0)
    {
        ItemPromotionMutator = static_cast<AFortAthenaMutator_ItemPromotion*>(reinterpret_cast<UObject*>(Mutators[0]));
        reinterpret_cast<AActor*>(this)->ForceNetUpdate();
        UE_LOG(LogFortRebirth, Log, TEXT("Comeback: weapons change by %s, rarities %d to %d"), *reinterpret_cast<UObject*>(Mutators[0])->GetName(), static_cast<int32_t>(StartingItemRarity), static_cast<int32_t>(MaxItemRarity));
    }
#endif
}

void AFortAthenaMutator_Rebirth::HandleInitNewPlayerForAll(AFortPlayerController* NewPlayer)
{
#if WITH_SERVER_CODE
    UWorld* const World = NewPlayer && IsAvailable() ? NewPlayer->GetWorld() : nullptr;
    const TArray<AActor*> Mutators = World ? UGameplayStatics::GetAllActorsOfClass(World, StaticClass()) : TArray<AActor*>();
    const int32_t Index = Mutators.Num() > 0 ? AFortAthenaMutator_PerkSystemMutator::HandleInitNewPlayerIndex() : -1;
    if (Index >= 0)
    {
        AFortAthenaMutator_Rebirth* const Mutator = static_cast<AFortAthenaMutator_Rebirth*>(reinterpret_cast<UObject*>(Mutators[0]));
        Mutator->SetupMutatorDependencies();
        CallVirtual<void>(Mutator, Index, reinterpret_cast<AController*>(NewPlayer));
    }
#endif
}

FRebirthPlayerRarity* AFortAthenaMutator_Rebirth::FindPlayerRarity(AFortPlayerControllerAthena* PlayerController)
{
    const UObject* const PlayerState = PlayerController ? reinterpret_cast<const UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState)) : nullptr;
    TStructArray<FRebirthPlayerRarity>& Rarities = PlayerRarities;
    for (int32_t Index = 0; PlayerState && Index < Rarities.Num(); ++Index)
    {
        if (reinterpret_cast<const UObject*>(static_cast<AFortPlayerStateAthena*>(Rarities[Index].PlayerState)) == PlayerState)
        {
            return &Rarities[Index];
        }
    }
    return nullptr;
}

void AFortAthenaMutator_Rebirth::SetItemsToRarity(AFortPlayerControllerAthena* PlayerController)
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_ItemPromotion* const ItemPromotion = ItemPromotionMutator;
    AFortInventory* const Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    const FRebirthPlayerRarity* const PlayerRarity = ItemPromotion && Inventory ? FindPlayerRarity(PlayerController) : nullptr;
    if (!PlayerRarity)
    {
        return;
    }
    const uint8_t Rarity = PlayerRarity->Rarity;
    // A copy: each change takes an item out and puts another in.
    const TArray<UFortWorldItem*> Items = static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances;
    for (UFortWorldItem* const Item : Items)
    {
        ItemPromotion->SetItemToTier(PlayerController, Item, Rarity);
    }
#endif
}

// Best guess at the place, the class has no override of its own left: the mutators are asked once per respawn, and
// AFortAthenaMutator_ItemPromotion's answer to the same question promotes what the player kept.
uint8_t AFortAthenaMutator_Rebirth::FortGameModeAthena_HandleRespawnPlayerAfterDeathHK(AFortAthenaMutator_Rebirth* This, bool* bOutHandled, AController* Controller, bool bEnterSkydiving)
{
#if WITH_SERVER_CODE
    AFortPlayerControllerAthena* const PlayerController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller));
    FRebirthPlayerRarity* const PlayerRarity = reinterpret_cast<AActor*>(This)->Role == ROLE_Authority ? This->FindPlayerRarity(PlayerController) : nullptr;
    if (PlayerRarity && PlayerRarity->Rarity < This->MaxItemRarity)
    {
        PlayerRarity->Rarity = static_cast<uint8_t>(PlayerRarity->Rarity + 1);
        reinterpret_cast<AActor*>(This)->ForceNetUpdate();
        UE_LOG(LogFortRebirth, Log, TEXT("Comeback: %s comes back with rarity %d"), *PlayerController->GetName(), static_cast<int32_t>(PlayerRarity->Rarity));
    }
#endif
    return RebirthHandleRespawnPlayerAfterDeath(This, bOutHandled, Controller, bEnterSkydiving);
}

UClass* AFortAthenaMutator_Rebirth::InventoryChangedCall()
{
#if WITH_SERVER_CODE
    // 16.20 0x3C290AA: rdi is the mutator, rbx the player controller (its bound weak pointer, resolved).
    CONTEXT Registers;
    if (Hooks::CallerRegisters(_ReturnAddress(), Registers))
    {
        AFortAthenaMutator_Rebirth* const This = reinterpret_cast<AFortAthenaMutator_Rebirth*>(Registers.Rdi);
        AFortPlayerControllerAthena* const PlayerController = reinterpret_cast<AFortPlayerControllerAthena*>(Registers.Rbx);
        UWorld* const World = reinterpret_cast<AActor*>(This)->Role == ROLE_Authority ? This->GetWorld() : nullptr;
        if (World)
        {
            // On the next tick: the inventory is in the middle of an add or a removal here.
            const TWeakObjectPtr<AFortAthenaMutator_Rebirth> WeakThis(This);
            const TWeakObjectPtr<AFortPlayerControllerAthena> WeakController(PlayerController);
            World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis, WeakController]()
            {
                AFortAthenaMutator_Rebirth* const Mutator = WeakThis.Get();
                AFortPlayerControllerAthena* const Player = WeakController.Get();
                if (Mutator && Player)
                {
                    Mutator->SetItemsToRarity(Player);
                }
            }));
        }
    }
#endif
    return PlayerStateClassOriginal();
}

void AFortAthenaMutator_Rebirth::SetItemToTierCall(AFortAthenaMutator_ItemPromotion* ItemPromotion, AFortPlayerControllerAthena* PlayerController, UFortWorldItem* Item, uint8_t Tier, bool)
{
#if WITH_SERVER_CODE
    UWorld* const World = ItemPromotion && ItemPromotion->Role == ROLE_Authority ? ItemPromotion->GetWorld() : nullptr;
    if (World)
    {
        // On the next tick, as above. An item that left the inventory by then stays as it is.
        const TWeakObjectPtr<AFortAthenaMutator_ItemPromotion> WeakPromotion(ItemPromotion);
        const TWeakObjectPtr<AFortPlayerControllerAthena> WeakController(PlayerController);
        const TWeakObjectPtr<UFortWorldItem> WeakItem(Item);
        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakPromotion, WeakController, WeakItem, Tier]()
        {
            AFortAthenaMutator_ItemPromotion* const Promotion = WeakPromotion.Get();
            AFortPlayerControllerAthena* const Player = WeakController.Get();
            UFortWorldItem* const ChangedItem = WeakItem.Get();
            if (Promotion && Player && ChangedItem)
            {
                Promotion->SetItemToTier(Player, ChangedItem, Tier);
            }
        }));
    }
#endif
}

void AFortAthenaMutator_Rebirth::HookVTables()
{
#if WITH_SERVER_CODE
    UObject* const Default = IsAvailable() ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default || RebirthHandleRespawnPlayerAfterDeath)
    {
        return;
    }
    const int32_t Slot = AFortAthenaMutator_ItemPromotion::GetHandleRespawnPlayerAfterDeathIndex();
    uint8_t* const ItemCall = Finder::RebirthSetItemToTierCall();
    uint8_t* const Call = ItemCall ? ItemCall : Finder::RebirthInventoryChangedCall();
    if (Slot < 0 || !Call || !UFortItemDefinition::HasRarity())
    {
        UE_LOG(LogFortRebirth, Warning, TEXT("Finder: FortGameModeAthena_HandleRespawnPlayerAfterDeath's slot (%d) or OnInventoryChanged's last call (%d) not found, Comeback's items keep their rarity"), Slot, Call != nullptr);
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    RebirthHandleRespawnPlayerAfterDeath = reinterpret_cast<decltype(RebirthHandleRespawnPlayerAfterDeath)>(VTable[Slot]);
    Hooks::SwapVTable(L"AFortAthenaMutator_Rebirth::FortGameModeAthena_HandleRespawnPlayerAfterDeath", VTable, Slot, reinterpret_cast<void*>(&FortGameModeAthena_HandleRespawnPlayerAfterDeathHK));
    if (ItemCall)
    {
        Hooks::RedirectCall(L"AFortAthenaMutator_ItemPromotion::SetItemToTier (stripped, in AFortAthenaMutator_Rebirth::OnInventoryChanged)", ItemCall, reinterpret_cast<void*>(&SetItemToTierCall));
        return;
    }
    PlayerStateClassOriginal = reinterpret_cast<decltype(PlayerStateClassOriginal)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Call), 1, 5));
    Hooks::RedirectCall(L"AFortAthenaMutator_Rebirth::OnInventoryChanged's items (stripped)", Call, reinterpret_cast<void*>(&InventoryChangedCall));
#endif
}
