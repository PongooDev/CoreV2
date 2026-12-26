#include "pch.h"
#include "FortAthenaMutator_ConsumePickups.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Creative/CreativeQuickbarComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortControllerComponent_ConsumePickups.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Logging/LogMacros.h"
#include "Math/Transform.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogConsumePickupsMutator, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogConsumePickupsMutator)

static uint8_t (*ConsumePickupsOnPawnDeathNoRespawning)(AFortAthenaMutator_ConsumePickups* This, AFortPlayerPawnAthena* DeadPawn) = nullptr;

static const FFortItemEntry& EntryOf(const UFortItem* Item)
{
    return static_cast<const UFortWorldItem*>(Item)->ItemEntry;
}

static uint8_t RarityOf(const UFortItem* Item)
{
    const UFortItemDefinition* const Definition = Item ? static_cast<UFortItemDefinition*>(EntryOf(Item).ItemDefinition) : nullptr;
    return Definition ? Definition->GetRarity() : 0;
}

bool AFortAthenaMutator_ConsumePickups::IsAvailable()
{
    return StaticClass() && Member_ManagerObject.IsAvailable() && Member_ConsumePickupsControllerComponentClass.IsAvailable() && Member_GameplayEffectClassesToApplyByRarity.IsAvailable()
        && Member_DefinitiveDropOnDeathFilterRule.IsAvailable() && Member_DropOnDeathFilterRules.IsAvailable() && Member_MaxConsumedItemsToDropOnDeath.IsAvailable()
        && Member_bCanConsumeWhenHealthIsFull.IsAvailable() && FindStaticFunction_OnRep_ManagerObject() && UFortControllerComponent_ConsumePickups::IsAvailable();
}

void AFortAthenaMutator_ConsumePickups::HandleInitNewPlayer(AController* NewPlayer)
{
#if WITH_SERVER_CODE
    UClass* const ComponentClass = ConsumePickupsControllerComponentClass;
    if (!NewPlayer || !ComponentClass || !ComponentClass->IsChildOf(UFortControllerComponent_ConsumePickups::StaticClass()) || UFortControllerComponent_ConsumePickups::FindFor(NewPlayer))
    {
        return;
    }
    UFortControllerComponent_ConsumePickups* const Component = static_cast<UFortControllerComponent_ConsumePickups*>(UCreativeQuickbarComponent::CreateFor(reinterpret_cast<AActor*>(NewPlayer), ComponentClass));
    if (!Component)
    {
        UE_LOG(LogConsumePickupsMutator, Warning, TEXT("ConsumePickups: %s got no component"), *NewPlayer->GetName());
        return;
    }
    Component->ConsumePickupsMutator = TWeakObjectPtr<AFortAthenaMutator_ConsumePickups>(this);
#endif
}

void AFortAthenaMutator_ConsumePickups::SetManagerObject(UObject* InManagerObject)
{
#if WITH_SERVER_CODE
    if (static_cast<UObject*>(ManagerObject) == InManagerObject || !bFindAndSetManagerMutatorAutomatically)
    {
        return;
    }
    ManagerObject = InManagerObject;
    ProcessEvent(FindStaticFunction_OnRep_ManagerObject(), nullptr);
    ForceNetUpdate();
#endif
}

// 14.40 0x13B7990, which the pickups' prompt is asked through.
bool AFortAthenaMutator_ConsumePickups::CanPawnConsumePickup(AFortPlayerPawn* Pawn, AFortPickup* Pickup)
{
    return Pawn && Pickup && !Pawn->IsDead() && (bCanConsumeWhenHealthIsFull.GetValueAtLevel(0.0f) > 0.0f || Pawn->GetHealth() < Pawn->GetMaxHealth())
        && UFortControllerComponent_ConsumePickups::ConsumesPickups(Pawn);
}

UClass* AFortAthenaMutator_ConsumePickups::GetGameplayEffectClassToApplyToConsumingPlayer(AFortPickup* Pickup)
{
    const UFortItemDefinition* const Definition = Pickup ? static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Pickup->PrimaryPickupItemEntry).ItemDefinition) : nullptr;
    const uint8_t Rarity = Definition ? Definition->GetRarity() : 0;
    return Definition && Rarity < 8 ? (&GameplayEffectClassesToApplyByRarity)[Rarity] : nullptr;
}

int32_t AFortAthenaMutator_ConsumePickups::GetMaxConsumedItemsToDropOnDeath()
{
    return FMath::Max(static_cast<int32_t>(MaxConsumedItemsToDropOnDeath.GetValueAtLevel(0.0f)), 0);
}

// The build's own (14.40 0x13B5E10) is a virtual that takes both arrays by value.
UFortItem* AFortAthenaMutator_ConsumePickups::GetItemToDiscardFromDropOnDeathItems(const TArray<UFortItem*>& ItemCandidates)
{
    TArray<UFortItem*> Candidates = ItemCandidates;
    for (const EConsumePickupsDropOnDeathFilterRule Rule : static_cast<const TArray<EConsumePickupsDropOnDeathFilterRule>&>(DropOnDeathFilterRules))
    {
        TArray<UFortItem*> Passed;
        for (UFortItem* const Item : Candidates)
        {
            const int32_t Difference = Passed.Num() > 0 ? static_cast<int32_t>(RarityOf(Item)) - static_cast<int32_t>(RarityOf(Passed[0])) : 0;
            const int32_t Order = Rule == EConsumePickupsDropOnDeathFilterRule::DiscardLowestRarityItem ? Difference : -Difference;
            if (Order < 0)
            {
                Passed.Empty();
            }
            if (Order <= 0)
            {
                Passed.Add(Item);
            }
        }
        Candidates = Passed;
    }
    if (Candidates.Num() == 0)
    {
        return nullptr;
    }
    return DefinitiveDropOnDeathFilterRule == EConsumePickupsDropOnDeathFilterRule_Definitive::DiscardNewestItem ? Candidates[Candidates.Num() - 1] : Candidates[0];
}

// The body (14.40 0x13B0FA0) hands ItemsToDropOnDeath to the controller's IFortInventoryOwnerInterface::DropItems, the
// shared empty function on a player's controller, and empties it: dropped here first, as a player's death drop is.
void AFortAthenaMutator_ConsumePickups::AFortGameModeAthena_OnPawnDeathNoRespawning(AFortPlayerPawnAthena* DeadPawn)
{
#if WITH_SERVER_CODE
    UWorld* const World = DeadPawn && Role == ROLE_Authority ? GetWorld() : nullptr;
    UFortControllerComponent_ConsumePickups* const Component = World ? UFortControllerComponent_ConsumePickups::FindFor(static_cast<AController*>(DeadPawn->Controller)) : nullptr;
    if (!Component)
    {
        return;
    }
    TArray<UFortItem*>& Items = Component->ItemsToDropOnDeath;
    if (Items.Num() == 0)
    {
        return;
    }
    const FVector DeathLocation = DeadPawn->GetTransform().GetLocation();
    const TArray<FVector> Spots = AFortPlayerControllerAthena::GetInventoryDropSpots(reinterpret_cast<AActor*>(DeadPawn), DeathLocation, Items.Num());
    int32_t Dropped = 0;
    for (int32_t Index = 0; Index < Items.Num(); ++Index)
    {
        AFortPickup* const Pickup = Items[Index] ? AFortPickup::CreatePickup(World, EntryOf(Items[Index]), &DeathLocation) : nullptr;
        if (!Pickup)
        {
            continue;
        }
        Pickup->PawnWhoDroppedPickup = DeadPawn;
        if (Spots.Num() > 0)
        {
            Pickup->TossOntoFloor(Spots[Index % Spots.Num()], DeadPawn);
        }
        ++Dropped;
    }
    UE_LOG(LogConsumePickupsMutator, Log, TEXT("ConsumePickups: %s drops %d of the %d items it fed on"), *DeadPawn->GetName(), Dropped, Items.Num());
    Items.Empty();
#endif
}

uint8_t AFortAthenaMutator_ConsumePickups::OnPawnDeathNoRespawningHK(AFortAthenaMutator_ConsumePickups* This, AFortPlayerPawnAthena* DeadPawn)
{
    This->AFortGameModeAthena_OnPawnDeathNoRespawning(DeadPawn);
    return ConsumePickupsOnPawnDeathNoRespawning(This, DeadPawn);
}

void AFortAthenaMutator_ConsumePickups::HookVTables(int32_t DeathIndex)
{
#if WITH_SERVER_CODE
    if (ConsumePickupsOnPawnDeathNoRespawning || !IsAvailable())
    {
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(StaticClass()->GetDefaultObject(false));
    void** const MutatorVTable = *reinterpret_cast<void***>(AFortAthenaMutator::StaticClass()->GetDefaultObject(false));
    if (VTable[DeathIndex] == MutatorVTable[DeathIndex])
    {
        UE_LOG(LogConsumePickupsMutator, Warning, TEXT("Finder: AFortAthenaMutator_ConsumePickups has no AFortGameModeAthena_OnPawnDeathNoRespawning (slot 0x%X), a Shadow drops nothing"), DeathIndex);
        return;
    }
    Hooks::SwapVTable(L"AFortAthenaMutator_ConsumePickups::AFortGameModeAthena_OnPawnDeathNoRespawning", VTable, DeathIndex, reinterpret_cast<void*>(&OnPawnDeathNoRespawningHK),
        reinterpret_cast<void**>(&ConsumePickupsOnPawnDeathNoRespawning));
#endif
}

void AFortAthenaMutator_ConsumePickups_ArsenicCore::OnPlayerStatusChanged(AFortPlayerStateAthena* PlayerState, EArsenicCorePlayerStatus PlayerStatus)
{
#if WITH_SERVER_CODE
    AController* const Controller = PlayerState ? Cast<AController>(reinterpret_cast<UObject*>(reinterpret_cast<AActor*>(PlayerState)->GetOwner())) : nullptr;
    if (UFortControllerComponent_ConsumePickups* const Component = UFortControllerComponent_ConsumePickups::FindFor(Controller))
    {
        Component->SetConsumePickups(PlayerStatus == EArsenicCorePlayerStatus::Ghost);
    }
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_ConsumePickups_ArsenicCore::execOnPlayerStatusChanged)
{
    P_GET_OBJECT(AFortPlayerStateAthena, PlayerState);
    P_GET_PROPERTY(UByteProperty, PlayerStatus);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_ConsumePickups_ArsenicCore*>(Context)->OnPlayerStatusChanged(PlayerState, static_cast<EArsenicCorePlayerStatus>(PlayerStatus));
    P_NATIVE_END;
}

void AFortAthenaMutator_ConsumePickups_ArsenicCore::HookNatives()
{
#if WITH_SERVER_CODE
    if (UFunction* const Function = StaticClass() ? FindStaticFunction_OnPlayerStatusChanged() : nullptr)
    {
        Function->SetNativeFunc(&execOnPlayerStatusChanged);
    }
#endif
}
