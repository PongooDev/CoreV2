#include "pch.h"
#include "NitrogenPickup.h"
#include "Athena/FortAthenaVehicle.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortAthenaMutator_Nitrogen.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Logging/LogMacros.h"
#include "NitrogenPlayerComponent.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogNitrogenPickup, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogNitrogenPickup)

bool ANitrogenPickup::IsAvailable()
{
    static const bool bAvailable = StaticClass() && FindStaticFunction_OnNitrogenPickupOverlapped() && Member_AutoPickupTouchComponent.IsAvailable() && Member_ScoreReason.IsAvailable()
        && Member_TeamHidden.IsAvailable() && AFortPickup::HasPickedUp();
    return bAvailable;
}

void ANitrogenPickup::OnNitrogenPickupOverlapped(AActor* OtherActor)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || bPickedUp)
    {
        return;
    }
    AFortPlayerStateAthena* PlayerState = nullptr;
    if (const AFortAthenaVehicle* const Vehicle = Cast<AFortAthenaVehicle>(reinterpret_cast<UObject*>(OtherActor)))
    {
        PlayerState = AFortAthenaMutator_Nitrogen::GetDriverOf(Vehicle);
    }
    else if (AFortPlayerPawnAthena* const Pawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(OtherActor)); Pawn && !Pawn->IsDead())
    {
        PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(static_cast<APawn*>(Pawn)->PlayerState)));
    }
    // The passengers are pawns too: only a player has the component.
    UNitrogenPlayerComponent* const Component = UNitrogenPlayerComponent::FindFor(PlayerState);
    AFortAthenaMutator_Nitrogen* const Mutator = Component ? static_cast<TWeakObjectPtr<AFortAthenaMutator_Nitrogen>&>(Component->CachedMutator).Get() : nullptr;
    if (!Mutator || Mutator->NitrogenGamePhase != ENitrogenGamePhase::Active || static_cast<uint8_t>(PlayerState->TeamIndex) == TeamHidden)
    {
        return;
    }
    bPickedUp = true;
    FFortItemEntry& Entry = PrimaryPickupItemEntry;
    Mutator->AddTeamScore(PlayerState, FMath::Max(static_cast<int32_t>(Entry.Count), 1), ScoreReason);
    // The Blueprint plays the effects of its end as the actor goes.
    Destroy();
#endif
}

ANitrogenPickup* ANitrogenPickup::Spawn(UWorld* World, UClass* PickupClass, UFortItemDefinition* ItemDefinition, int32_t Count, const FVector& Location, const FVector& FinalLocation, bool bToss)
{
#if WITH_SERVER_CODE
    if (!World || !ItemDefinition || Count <= 0 || !IsAvailable() || !PickupClass || !PickupClass->IsChildOf(StaticClass()))
    {
        return nullptr;
    }
    UScriptStruct* const EntryStruct = FFortItemEntry::StaticStruct();
    TArray<uint8_t> EntryStorage;
    EntryStorage.AddZeroed(EntryStruct->GetStructureSize());
    FFortItemEntry* const ItemEntry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
    FFortItemEntry::Construct(ItemEntry, ItemDefinition, Count, 0);
    ANitrogenPickup* const Pickup = static_cast<ANitrogenPickup*>(AFortPickup::CreatePickup(World, *ItemEntry, &Location, nullptr, nullptr, PickupClass));
    EntryStruct->DestroyStruct(ItemEntry);
    if (!Pickup)
    {
        return nullptr;
    }
    // Best guess: PostInitializeComponents (13.40 0x1233F50) binds this only with bAutoAllowInteraction, which is off in the
    // constructor and in both Blueprints, and nothing else takes a star, so Epic's spawn turned it on.
    UPrimitiveComponent* const Touch = Pickup->AutoPickupTouchComponent;
    if (Touch && AActor::HasOnDestroyed() && UPrimitiveComponent::HasOnComponentBeginOverlap())
    {
        Touch->OnComponentBeginOverlap.AddUniqueDynamic(Pickup, FindStaticFunction_OnNitrogenPickupOverlapped()->GetFName());
    }
    Pickup->TossPickup(FinalLocation, nullptr, 0, bToss);
    return Pickup;
#else
    return nullptr;
#endif
}

DEFINE_FUNCTION(ANitrogenPickup::execOnNitrogenPickupOverlapped)
{
    // Called by the broadcast only: the parameters are the signature's struct at P_STACK.Locals.
    static const UProperty* const OtherActorProperty = FindStaticFunction_OnNitrogenPickupOverlapped()->FindPropertyByName(FName(L"OtherActor", FNAME_Find));
    const uint8_t* const Parameters = P_STACK.Locals;
    P_FINISH;
    if (!Parameters || !OtherActorProperty)
    {
        return;
    }
    P_NATIVE_BEGIN;
    static_cast<ANitrogenPickup*>(Context)->OnNitrogenPickupOverlapped(*reinterpret_cast<AActor* const*>(Parameters + OtherActorProperty->GetOffset_ForInternal()));
    P_NATIVE_END;
}

void ANitrogenPickup::HookNatives()
{
#if WITH_SERVER_CODE
    if (!IsAvailable() || !Finder::ExecRunsStub(FindStaticFunction_OnNitrogenPickupOverlapped()))
    {
        UE_LOG(LogNitrogenPickup, Log, TEXT("Finder: ANitrogenPickup::OnNitrogenPickupOverlapped isn't in the build or isn't stripped, left alone"));
        return;
    }
    FindStaticFunction_OnNitrogenPickupOverlapped()->SetNativeFunc(&execOnNitrogenPickupOverlapped);
    UE_LOG(LogNitrogenPickup, Log, TEXT("Finder: ANitrogenPickup::OnNitrogenPickupOverlapped is stripped, restored"));
#endif
}
