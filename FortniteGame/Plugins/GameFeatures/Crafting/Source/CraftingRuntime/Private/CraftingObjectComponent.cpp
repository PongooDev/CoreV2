#include "pch.h"
#include "CraftingObjectComponent.h"
#include "CraftingLibrary.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortGameModeZone.h"
#include "FortKismetLibrary.h"
#include "GameFramework/Actor.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortPlayerController.h"
#include "Quests/FortQuestManager.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/StructOnScope.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCrafting, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortCrafting)

// The build's own functions and the state timer's unreflected handle (StateChangeTimerHandle).
static Finder::FCraftingSites CraftingSites;

bool UCraftingObjectComponent::IsAvailable()
{
    return CraftingSites.StartCrafting != 0;
}

ECraftingObjectState UCraftingObjectComponent::GetCraftingObjectState() const
{
    return ECraftingObjectState{ static_cast<uint8_t>(static_cast<FCraftingObjectRepStateData&>(CraftingObjectRepStateData).CraftingObjectState) };
}

void UCraftingObjectComponent::StartCrafting(AFortPlayerController* Instigator, const FName& FormulaRow)
{
#if WITH_SERVER_CODE
    reinterpret_cast<void (*)(UCraftingObjectComponent*, AFortPlayerController*, const FName*)>(CraftingSites.StartCrafting)(this, Instigator, &FormulaRow);
    UE_LOG(LogFortCrafting, Log, TEXT("StartCrafting: %s, %s: %s"), Instigator ? *Instigator->GetName() : TEXT("None"), *FormulaRow.ToString(), *GetCraftingObjectState().ToString());
#endif
}

void UCraftingObjectComponent::PickupItemAndStartCrafting(AFortPlayerController* Instigator, AFortPickup* Pickup, const FName& FormulaRow)
{
#if WITH_SERVER_CODE
    // Best guess: no build has the body. The component keeps a pickup that flies to the player (HandlePickupCraftingItemPickedUp
    // starts the craft on its OnPickup) and an item that is in the craft itself, for which GatherAndHoldItemsToCraftFormula
    // (16.00 0x34DEDD8) counts what the formula takes: here the one a full inventory has no room for.
    AFortPlayerPawn* const Pawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(static_cast<AFortPawn*>(Instigator->MyFortPawn)));
    AFortInventory* const Inventory = Instigator->WorldInventory;
    if (!Pawn || !Inventory)
    {
        return;
    }
    FFortItemEntry& Entry = Pickup->PrimaryPickupItemEntry;
    if (Inventory->GetOverflowAmount(Entry, true) <= 0)
    {
        PendingPickupCraftingItem = Pickup;
        PendingPickupCraftingFormula = FormulaRow;
        Pickup->OnPickup.AddUniqueDynamic(this, FindStaticFunction_HandlePickupCraftingItemPickedUp()->GetFName());
        Pawn->ServerHandlePickup_Implementation(Pickup, Pickup->GetFlyTime(), FVector(0.0f, 0.0f, 1.0f), true);
        return;
    }
    FFortItemEntry::StaticStruct()->CopyScriptStruct(&PendingPickupCraftingItemEntry, &Entry);
    PendingPickupHeldCount = 0;
    Pickup->K2_DestroyActor();
    StartCrafting(Instigator, FormulaRow);
    // A start that fails on the spot goes through no reset, which gives the item back.
    if (GetCraftingObjectState() == ECraftingObjectState::GetIdle())
    {
        GiveCraftingIngredientsHK(this);
    }
#endif
}

void UCraftingObjectComponent::CancelCrafting()
{
#if WITH_SERVER_CODE
    // 21.40's, but for the timer: 21.40 leaves it running, and it would end the player's next craft early.
    FTimerHandle& StateChangeTimerHandle = *reinterpret_cast<FTimerHandle*>(reinterpret_cast<uint8_t*>(this) + CraftingSites.StateChangeTimerHandle);
    if (GetCraftingObjectState() != ECraftingObjectState::GetCrafting() || !StateChangeTimerHandle.IsValid())
    {
        return;
    }
    if (UWorld* const World = GetOwner()->GetWorld())
    {
        World->GetTimerManager().ClearTimer(StateChangeTimerHandle);
    }
    const FGameplayTag Cancelled{ FName(L"Event.Athena.Crafting.CraftingCancelled") };
    reinterpret_cast<int32_t (*)(UCraftingObjectComponent*, FGameplayTag, float)>(CraftingSites.SendGameplayEvent)(this, Cancelled, 0.0f);
    reinterpret_cast<void (*)(UCraftingObjectComponent*)>(CraftingSites.HandleCratingObjectResetting)(this);
    reinterpret_cast<void (*)(UCraftingObjectComponent*, uint8_t)>(CraftingSites.SetCraftingObjectState)(this, ECraftingObjectState::GetResetting());
    UE_LOG(LogFortCrafting, Log, TEXT("CancelCrafting: %s"), *GetOwner()->GetName());
#endif
}

void UCraftingObjectComponent::ClaimCraftingResults()
{
#if WITH_SERVER_CODE
    // 21.40's, and the timer as in CancelCrafting: a player's crafts have no Ready state (ReadyTimeLength 0).
    const ECraftingObjectState State = GetCraftingObjectState();
    if (State != ECraftingObjectState::GetReady() && State != ECraftingObjectState::GetOverCrafting())
    {
        return;
    }
    if (UWorld* const World = GetOwner()->GetWorld())
    {
        World->GetTimerManager().ClearTimer(*reinterpret_cast<FTimerHandle*>(reinterpret_cast<uint8_t*>(this) + CraftingSites.StateChangeTimerHandle));
    }
    reinterpret_cast<void (*)(UCraftingObjectComponent*)>(CraftingSites.HandleCratingObjectResetting)(this);
    reinterpret_cast<void (*)(UCraftingObjectComponent*, uint8_t)>(CraftingSites.SetCraftingObjectState)(this, ECraftingObjectState::GetResetting());
#endif
}

void UCraftingObjectComponent::GiveCraftingResults()
{
#if WITH_SERVER_CODE
    AActor* const Owner = GetOwner();
    TStructArray<FItemAndCount>& Results = CraftingResults;
    if (!Owner || Owner->Role != ROLE_Authority || Results.Num() == 0)
    {
        return;
    }
    // 21.40's order: the crafting object's inventory, the instigator's, the ground. The object with one is the player.
    AFortPlayerController* const Instigator = static_cast<TWeakObjectPtr<AFortPlayerController>>(CraftingInstigator).Get();
    AFortPlayerController* Receiver = bGiveToCraftingObject ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Owner)) : nullptr;
    if (!Receiver && bGiveResultToInstigator)
    {
        Receiver = Instigator;
    }
    FGameplayTagContainer ResultTags;
    for (int32_t Index = 0; Index < Results.Num(); ++Index)
    {
        UFortWorldItemDefinition* const Item = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Results[Index].Item));
        const int32_t Count = Results[Index].Count;
        if (!Item || Count <= 0)
        {
            continue;
        }
        ResultTags.AppendTags(Item->GameplayTags);
        if (Receiver)
        {
            UFortKismetLibrary::K2_GiveItemToPlayer(Receiver, Item, Count, true, 1, true, true);
        }
        else
        {
            UFortKismetLibrary::K2_SpawnPickupInWorld(reinterpret_cast<UObject*>(Owner), Item, Count, Owner->GetTransform().GetLocation(), FVector(0.0f, 0.0f, 1.0f), 0);
        }
        UE_LOG(LogFortCrafting, Log, TEXT("GiveCraftingResults: %s crafts %d %s (%s)"), *Owner->GetName(), Count, *Item->GetName(), *static_cast<FName>(CraftingFormulaRow).ToString());
    }
    UpdateQuestManager(CraftingInstigator, ResultTags);
    UCraftingLibrary::ReportCraftingSuccess(Instigator, Owner);
#endif
}

void UCraftingObjectComponent::GiveCraftingIngredients()
{
#if WITH_SERVER_CODE
    AActor* const Owner = GetOwner();
    if (!Owner || Owner->Role != ROLE_Authority)
    {
        return;
    }
    AFortPlayerController* Receiver = bGiveIngredientsToCraftingObject ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Owner)) : nullptr;
    if (!Receiver && bGiveIngredientsToInstigator)
    {
        Receiver = static_cast<TWeakObjectPtr<AFortPlayerController>>(CraftingInstigator).Get();
    }
    const auto Give = [&](const FFortItemEntry& Entry)
    {
        UFortItemDefinition* const Item = Entry.ItemDefinition;
        if (!Item || Entry.Count <= 0)
        {
            return;
        }
        UE_LOG(LogFortCrafting, Log, TEXT("GiveCraftingIngredients: %s gets %d %s back"), *Owner->GetName(), static_cast<int32_t>(Entry.Count), *Item->GetName());
        const FVector Location = Owner->GetTransform().GetLocation();
        if (Receiver)
        {
            AFortPickup::GiveItemEntryToPlayer(Receiver, Entry);
        }
        else if (AFortPickup* const Pickup = AFortPickup::CreatePickup(Owner->GetWorld(), Entry, &Location))
        {
            Pickup->TossPickup(Location, nullptr, 0);
        }
    };
    TStructArray<FFortItemEntry>& Ingredients = IngredientItems;
    for (int32_t Index = 0; Index < Ingredients.Num(); ++Index)
    {
        Give(Ingredients[Index]);
    }
    // The build's function, which runs next, only moves it to IngredientItems and empties both.
    Give(PendingPickupCraftingItemEntry);
#endif
}

void UCraftingObjectComponent::UpdateQuestManager(const TWeakObjectPtr<AFortPlayerController>& Instigator, const FGameplayTagContainer& ResultTags) const
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = Instigator.Get();
    UFortQuestManager* const QuestManager = PlayerController ? PlayerController->GetQuestManager(ESubGame::GetAthena()) : nullptr;
    if (!QuestManager)
    {
        return;
    }
    // Season 16's crafting quests: the result's tags as target (Item.Weapon, Weapon.Ranged.Bow), the crafting object's as
    // source (Crafting.Object.Player). Quest_S16_W1_Epic_Q02 and _Q06 also want a used ingredient's tag as source
    // (Item.Ingredient.AnimalBones, Item.Ingredient.MechanicalParts), and _Q02 the crafted item itself.
    FGameplayTagContainer SourceTags;
    SourceTags.AddTag(CraftingObjectTag);
    TStructArray<FFortItemEntry>& Ingredients = IngredientItems;
    for (int32_t Index = 0; Index < Ingredients.Num(); ++Index)
    {
        if (UFortItemDefinition* const Ingredient = Ingredients[Index].ItemDefinition)
        {
            SourceTags.AppendTags(Ingredient->GameplayTags);
        }
    }
    TStructArray<FItemAndCount>& Results = CraftingResults;
    UObject* const Crafted = Results.Num() > 0 ? static_cast<UFortItemDefinition*>(Results[0].Item) : nullptr;
    QuestManager->SendNamedStatEvent(L"AthenaCraft", Crafted, ResultTags, SourceTags, 1, false);
#endif
}

void UCraftingObjectComponent::GiveCraftingResultsHK(UCraftingObjectComponent* This)
{
    This->GiveCraftingResults();
    GiveCraftingResultsOG(This);
}

void UCraftingObjectComponent::GiveCraftingIngredientsHK(UCraftingObjectComponent* This)
{
    This->GiveCraftingIngredients();
    GiveCraftingIngredientsOG(This);
}

void UCraftingObjectComponent::HookCallSites()
{
#if WITH_SERVER_CODE
    // 16.00. The two gives (0x34E0D64, 0x34E0A38) still move and empty the lists, but have lost the giving itself: Core's
    // runs before each, at their one caller.
    UClass* const Class = StaticClass();
    UFunction* const PickedUp = Class ? FindStaticFunction_HandlePickupCraftingItemPickedUp() : nullptr;
    UFunction* const OnRep = PickedUp ? FindStaticFunction_OnRep_CraftingObjectRepStateData() : nullptr;
    if (!OnRep || IsAvailable())
    {
        return;
    }
    Reflection::FMemberInfo* const Members[] = { &Member_CraftingObjectRepStateData, &Member_CraftingFormulaRow, &Member_CraftingInstigator, &Member_IngredientItems,
        &Member_CraftingResults, &Member_CraftingObjectTag, &Member_CraftingFailedTags, &Member_PendingPickupCraftingItem,
        &Member_PendingPickupCraftingFormula, &Member_PendingPickupCraftingItemEntry, &Member_PendingPickupHeldCount, &Member_bGiveToCraftingObject,
        &Member_bGiveResultToInstigator, &Member_bGiveIngredientsToCraftingObject, &Member_bGiveIngredientsToInstigator };
    bool bComplete = AFortPickup::HasOnPickup();
    for (Reflection::FMemberInfo* const Member : Members)
    {
        if (!Member->IsAvailable())
        {
            UE_LOG(LogFortCrafting, Error, TEXT("Finder: UCraftingObjectComponent::%s isn't in this build or isn't of its type"), Member->GetName());
            bComplete = false;
        }
    }
    if (!bComplete)
    {
        UE_LOG(LogFortCrafting, Error, TEXT("Finder: crafting stays off%s"), AFortPickup::HasOnPickup() ? TEXT("") : TEXT(" (no AFortPickup::OnPickup)"));
        return;
    }
    Finder::FCraftingSites Found;
    if (!Finder::ResolveCraftingLive(PickedUp, OnRep, Member_CraftingResults.GetOffsetChecked(), Member_IngredientItems.GetOffsetChecked(), Class->GetStructureSize(), Found))
    {
        return;
    }
    GiveCraftingResultsOG = reinterpret_cast<decltype(GiveCraftingResultsOG)>(Found.GiveCraftingResults);
    GiveCraftingIngredientsOG = reinterpret_cast<decltype(GiveCraftingIngredientsOG)>(Found.GiveCraftingIngredients);
    if (Hooks::RedirectCall(L"UCraftingObjectComponent::GiveCraftingResults", Found.GiveCraftingResultsCall, reinterpret_cast<void*>(&GiveCraftingResultsHK))
        && Hooks::RedirectCall(L"UCraftingObjectComponent::GiveCraftingIngredients", Found.GiveCraftingIngredientsCall, reinterpret_cast<void*>(&GiveCraftingIngredientsHK)))
    {
        CraftingSites = Found;
    }
#endif
}
