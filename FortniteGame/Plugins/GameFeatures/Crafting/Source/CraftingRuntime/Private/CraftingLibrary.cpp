#include "pch.h"
#include "CraftingLibrary.h"
#include "CraftingObjectComponent.h"
#include "FortControllerComponent_CraftingNetworkEvents.h"
#include "FortGameModeZone.h"
#include "GameFramework/Actor.h"
#include "Items/FortPickup.h"
#include "Pawns/FortPawn.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCrafting, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortCrafting)

bool UCraftingLibrary::IsAvailable()
{
    return StaticClass() && FindStaticFunction_GetKnownCraftingFormulas() && FindStaticFunction_CanCraftFormula() && FindStaticFunction_CanCraftFormulaWithAdditionalItems();
}

UCraftingObjectComponent* UCraftingLibrary::GetCraftingObjectComponent(const AActor* CraftingObject)
{
    UClass* const Class = UCraftingObjectComponent::StaticClass();
    const TArray<UActorComponent*> Components = CraftingObject && Class ? CraftingObject->GetComponentsByClass(Class) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UCraftingObjectComponent*>(Components[0]) : nullptr;
}

UFortControllerComponent_CraftingNetworkEvents* UCraftingLibrary::GetCraftingNetworkEventsComponent(const AFortPlayerController* PlayerController)
{
    UClass* const Class = UFortControllerComponent_CraftingNetworkEvents::StaticClass();
    const TArray<UActorComponent*> Components = PlayerController && Class ? PlayerController->GetComponentsByClass(Class) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UFortControllerComponent_CraftingNetworkEvents*>(Components[0]) : nullptr;
}

#if WITH_SERVER_CODE
// Core's: the crafting object a request may name. 16.00's only ones are the players' own controllers.
static UCraftingObjectComponent* RequestedComponent(AFortPlayerController* Instigator, AActor* CraftingObject)
{
    return Instigator && Instigator->Role == ROLE_Authority && CraftingObject == static_cast<AActor*>(Instigator) ? UCraftingLibrary::GetCraftingObjectComponent(CraftingObject) : nullptr;
}

// Core's: whether the player knows the formula (enabled, for this crafting object) and has its ingredients, Pickup's item
// among them when there is one: the build's own checks, which the client's crafting tab asks before it sends the request.
static bool CanCraft(AFortPlayerController* Instigator, AActor* CraftingObject, const FName& FormulaRow, AFortPickup* Pickup)
{
    UObject* const Library = UCraftingLibrary::StaticClass()->GetDefaultObject();
    Reflection::FParams Known(UCraftingLibrary::StaticFunction_GetKnownCraftingFormulas(), true);
    if (!Known.Set(L"FortPC", Instigator) || !Known.Set(L"CraftingObject", CraftingObject) || !Known.Call(Library))
    {
        return false;
    }
    const TArray<FName>* const Formulas = Known.Get<TArray<FName>>(L"OutFormulas");
    if (!Formulas || !Formulas->Contains(FormulaRow))
    {
        UE_LOG(LogFortCrafting, Log, TEXT("%s asks for %s, which isn't one of its %d formulas"), *Instigator->GetName(), *FormulaRow.ToString(), Formulas ? Formulas->Num() : 0);
        return false;
    }
    Reflection::FParams Params(Pickup ? UCraftingLibrary::StaticFunction_CanCraftFormulaWithAdditionalItems() : UCraftingLibrary::StaticFunction_CanCraftFormula(), true);
    if (!Params.Set(L"FortPC", Instigator) || !Params.Set(L"CraftingObject", CraftingObject) || !Params.Set(L"CraftingFormulaRow", FormulaRow))
    {
        return false;
    }
    if (Pickup)
    {
        TStructArray<FItemAndCount>* const AdditionalItems = static_cast<TStructArray<FItemAndCount>*>(Params.GetAddress(L"AdditionalItems"));
        if (!AdditionalItems)
        {
            return false;
        }
        const FFortItemEntry& Entry = Pickup->PrimaryPickupItemEntry;
        FItemAndCount& Item = AdditionalItems->AddDefaulted();
        Item.Item = Entry.ItemDefinition;
        Item.Count = Entry.Count;
    }
    return Params.Call(Library) && Params.Take<bool>(L"ReturnValue");
}

static void NotifyCraftingFailed(AFortPlayerController* Instigator, AActor* CraftingObject, const UCraftingObjectComponent* Component)
{
    if (UFortControllerComponent_CraftingNetworkEvents* const NetworkEvents = UCraftingLibrary::GetCraftingNetworkEventsComponent(Instigator))
    {
        NetworkEvents->ClientNotifyCraftingFailed(CraftingObject, Component->CraftingFailedTags);
    }
}
#endif

void UCraftingLibrary::StartCrafting(AFortPlayerController* Instigator, AActor* CraftingObject, const FName& CraftingFormulaRow)
{
#if WITH_SERVER_CODE
    UCraftingObjectComponent* const Component = RequestedComponent(Instigator, CraftingObject);
    if (!Component || Component->GetCraftingObjectState() != ECraftingObjectState::GetIdle())
    {
        return;
    }
    if (!CanCraft(Instigator, CraftingObject, CraftingFormulaRow, nullptr))
    {
        NotifyCraftingFailed(Instigator, CraftingObject, Component);
        return;
    }
    Component->StartCrafting(Instigator, CraftingFormulaRow);
#endif
}

void UCraftingLibrary::PickupItemAndStartCrafting(AFortPlayerController* Instigator, AActor* CraftingObject, AFortPickup* Pickup, const FName& CraftingFormulaRow)
{
#if WITH_SERVER_CODE
    // Core's: farther than any player can reach a pickup; the client's own reach (its interaction trace) isn't on the server.
    constexpr float MaxPickupDistance = 1000.0f;

    UCraftingObjectComponent* const Component = RequestedComponent(Instigator, CraftingObject);
    if (!Component || Component->GetCraftingObjectState() != ECraftingObjectState::GetIdle())
    {
        return;
    }
    AFortPawn* const Pawn = Instigator->MyFortPawn;
    const bool bTaken = !Pickup || Pickup->IsPendingKill() || Pickup->bPickedUp || static_cast<FFortPickupLocationData&>(Pickup->PickupLocationData).PickupTarget;
    if (bTaken || !Pawn || FVector::DistSquared(Pawn->GetTransform().GetLocation(), Pickup->GetTransform().GetLocation()) > MaxPickupDistance * MaxPickupDistance
        || !CanCraft(Instigator, CraftingObject, CraftingFormulaRow, Pickup))
    {
        NotifyCraftingFailed(Instigator, CraftingObject, Component);
        return;
    }
    Component->PickupItemAndStartCrafting(Instigator, Pickup, CraftingFormulaRow);
#endif
}

void UCraftingLibrary::CancelCrafting(AFortPlayerController* Instigator, AActor* CraftingObject)
{
#if WITH_SERVER_CODE
    if (UCraftingObjectComponent* const Component = RequestedComponent(Instigator, CraftingObject))
    {
        Component->CancelCrafting();
    }
#endif
}

void UCraftingLibrary::ClaimCraftingResults(AFortPlayerController* Instigator, AActor* CraftingObject)
{
#if WITH_SERVER_CODE
    if (UCraftingObjectComponent* const Component = RequestedComponent(Instigator, CraftingObject))
    {
        Component->ClaimCraftingResults();
    }
#endif
}

void UCraftingLibrary::ReportCraftingSuccess(AFortPlayerController* Instigator, AActor* CraftingObject)
{
#if WITH_SERVER_CODE
    UCraftingObjectComponent* const Component = GetCraftingObjectComponent(CraftingObject);
    UFortControllerComponent_CraftingNetworkEvents* const NetworkEvents = Component ? GetCraftingNetworkEventsComponent(Instigator) : nullptr;
    if (NetworkEvents)
    {
        NetworkEvents->ClientNotifyCraftingSuccess(CraftingObject, Component->CraftingFormulaRow);
    }
#endif
}
