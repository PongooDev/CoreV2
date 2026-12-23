#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Titanium.h"
#include "AbilitySystemComponent.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Creative/CreativeQuickbarComponent.h"
#include "FortKismetLibrary.h"
#include "GameFramework/PlayerController.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Pawns/FortPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "Weapons/FortWeapon.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortTitanium, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortTitanium)

static UFunction* AbilitySystemFunction(const wchar_t* Name)
{
    UClass* const Class = UAbilitySystemComponent::StaticClass();
    return Class ? Class->FindFunctionByName(FName(Name, FNAME_Find)) : nullptr;
}

static bool ApplyGameplayEffectToSelf(UAbilitySystemComponent* AbilitySystem, UClass* EffectClass)
{
    Reflection::FParams Context(AbilitySystemFunction(L"MakeEffectContext"), true);
    if (!AbilitySystem || !EffectClass || !Context.Call(AbilitySystem))
    {
        return false;
    }
    Reflection::FParams Apply(AbilitySystemFunction(L"BP_ApplyGameplayEffectToSelf"), true);
    return Apply.Set(L"GameplayEffectClass", EffectClass) && Apply.Set(L"Level", 1.0f) && Apply.CopyStruct(L"EffectContext", Context.GetAddress(L"ReturnValue"))
        && Apply.Call(AbilitySystem);
}

void UTitaniumPlayerComponent::Client_PlayerEarnedElimination(UFortWeaponItemDefinition* UpgradedWeapon)
{
    Reflection::FParams Params(FindStaticFunction_Client_PlayerEarnedElimination(), true);
    if (UpgradedWeapon && Params.Set(L"UpgradedWeapon", UpgradedWeapon))
    {
        Params.Call(this);
    }
}

void AFortAthenaMutator_Titanium::HandleInitNewPlayer(APlayerController* NewPlayer)
{
#if WITH_SERVER_CODE
    UClass* const ComponentClass = UTitaniumPlayerComponent::StaticClass();
    if (!NewPlayer || !ComponentClass || NewPlayer->GetComponentsByClass(ComponentClass).Num() > 0)
    {
        return;
    }
    const bool bCreated = UCreativeQuickbarComponent::CreateFor(NewPlayer, ComponentClass) != nullptr;
    UE_LOG(LogFortTitanium, Log, TEXT("Rags to Riches: %s %s its player component"), *NewPlayer->GetName(), bCreated ? TEXT("gets") : TEXT("doesn't get"));
#endif
}

void AFortAthenaMutator_Titanium::HandleInitNewPlayerForAll(APlayerController* NewPlayer)
{
#if WITH_SERVER_CODE
    if (!StaticClass() || !NewPlayer)
    {
        return;
    }
    for (AActor* const Mutator : UGameplayStatics::GetAllActorsOfClass(NewPlayer, StaticClass()))
    {
        static_cast<AFortAthenaMutator_Titanium*>(reinterpret_cast<UObject*>(Mutator))->HandleInitNewPlayer(NewPlayer);
    }
#endif
}

UFortWeaponItemDefinition* AFortAthenaMutator_Titanium::GetUpgradedWeapon(UFortWeaponItemDefinition* Weapon) const
{
    const FGameplayTagContainer& WeaponTags = Weapon->GameplayTags;
    const FGameplayTagContainer& ValidTags = ValidWeaponTags;
    if (!WeaponTags.HasAny(ValidTags))
    {
        return nullptr;
    }
    const uint8_t Vertical = static_cast<uint8_t>(EFortWeaponUpgradeDirection::GetVertical());
    for (auto& Pair : static_cast<UDataTable*>(UpgradeTable)->GetRowMap())
    {
        const FWeaponUpgradeItemRow* const Row = reinterpret_cast<const FWeaponUpgradeItemRow*>(Pair.Value);
        if (Row && Row->CurrentWeaponDef == Weapon && Row->Direction == Vertical)
        {
            UFortWeaponItemDefinition* const Upgraded = Row->UpgradedWeaponDef;
            return Upgraded && Upgraded->GetRarity() <= HighestUpgradeTier ? Upgraded : nullptr;
        }
    }
    return nullptr;
}

void AFortAthenaMutator_Titanium::OnPlayerEarnedElimination(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !PlayerState || !Member_UpgradeTable.IsAvailable() || !UpgradeTable || !Member_ValidWeaponTags.IsAvailable() || !Member_HighestUpgradeTier.IsAvailable()
        || !FWeaponUpgradeItemRow::IsAvailable() || !UFortItemDefinition::HasRarity())
    {
        return;
    }
    // A player, or one of Epic's player bots.
    UObject* const Owner = reinterpret_cast<UObject*>(PlayerState->GetOwner());
    AFortPlayerControllerAthena* const PlayerController = Cast<AFortPlayerControllerAthena>(Owner);
    AFortAthenaAIBotController* const Bot = !PlayerController && AFortAthenaAIBotController::HasInventory() ? Cast<AFortAthenaAIBotController>(Owner) : nullptr;
    AFortInventory* const Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : Bot ? static_cast<AFortInventory*>(Bot->Inventory) : nullptr;
    if (!Inventory)
    {
        return;
    }

    TArray<UFortWorldItem*> Candidates;
    TArray<UFortWorldItem*>& Instances = static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        const FFortItemEntry* const Entry = Instances[Index] ? &static_cast<const FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        UFortWeaponItemDefinition* const Weapon = Entry ? Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition)) : nullptr;
        if (Weapon && GetUpgradedWeapon(Weapon))
        {
            Candidates.Add(Instances[Index]);
        }
    }
    if (Candidates.Num() == 0)
    {
        UE_LOG(LogFortTitanium, Log, TEXT("Rags to Riches: %s earned an elimination and holds no weapon to upgrade"), *PlayerState->GetPlayerName());
        return;
    }
    const FFortItemEntry& Chosen = Candidates[FMath::RandHelper(Candidates.Num())]->ItemEntry;
    const FGuid ItemGuid = Chosen.ItemGuid;
    UFortWeaponItemDefinition* const Weapon = Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(Chosen.ItemDefinition));
    UFortWeaponItemDefinition* const Upgraded = GetUpgradedWeapon(Weapon);

    AFortPawn* const Pawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Cast<AController>(Owner)->Pawn)));
    AFortWeapon* const HeldWeapon = Pawn ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
    const FGuid HeldGuid = HeldWeapon ? static_cast<FGuid>(HeldWeapon->ItemEntryGuid) : FGuid();
    bool bHeld = HeldWeapon && HeldGuid == ItemGuid;

    // As the upgrade bench swaps a weapon (ABuildingItemWeaponUpgradeActor): the old one goes, the new one comes loaded.
    if (PlayerController)
    {
        if (UFortKismetLibrary::K2_RemoveItemFromPlayerByGuid(PlayerController, ItemGuid, -1, true) <= 0)
        {
            UE_LOG(LogFortTitanium, Warning, TEXT("Rags to Riches: %s's %s can't be taken, not upgraded"), *PlayerState->GetPlayerName(), *Weapon->GetName());
            return;
        }
        TArray<UFortWorldItem*> Before = Instances;
        UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, Upgraded, 1, true, 1, true);
        // The client's focus leaves the taken weapon's slot, so a weapon in hand is followed by its upgrade, as a pickup's
        // swap does (AFortPickup::GivePickupToPlayer). Any other weapon in hand stays there.
        for (int32_t Index = 0; bHeld && Index < Instances.Num(); ++Index)
        {
            const FFortItemEntry* const Entry = Instances[Index] && !Before.Contains(Instances[Index]) ? &static_cast<const FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
            if (Entry && static_cast<UFortItemDefinition*>(Entry->ItemDefinition) == Upgraded && AFortPlayerController::FindStaticFunction_ClientEquipItem())
            {
                PlayerController->ClientEquipItem(Entry->ItemGuid, true);
                break;
            }
        }
    }
    else
    {
        TArray<UFortWeaponItemDefinition*> Removed;
        Removed.Add(Weapon);
        TArray<UFortWeaponItemDefinition*> Given;
        Given.Add(Upgraded);
        // The swap takes every item of the weapon: the others of it are given back.
        for (UFortWorldItem* const Item : Candidates)
        {
            const FFortItemEntry& Entry = Item->ItemEntry;
            if (static_cast<UFortItemDefinition*>(Entry.ItemDefinition) == Weapon)
            {
                const FGuid Guid = Entry.ItemGuid;
                bHeld = bHeld || (HeldWeapon && HeldGuid == Guid);
                if (!(Guid == ItemGuid))
                {
                    Given.Add(Weapon);
                }
            }
        }
        Bot->SwapGrantedItems(Removed, Given, bHeld);
    }

    // GE_Titanium_WeaponUpgraded: only the upgrade's cue (GameplayCue.Athena.Titanium.UpgradeCue).
    UClass* const EffectClass = Member_UpgradedGameplayEffect.IsAvailable() ? static_cast<UClass*>(UpgradedGameplayEffect) : nullptr;
    const bool bEffect = ApplyGameplayEffectToSelf(PlayerState->AbilitySystemComponent, EffectClass);
    UClass* const ComponentClass = UTitaniumPlayerComponent::StaticClass();
    const TArray<UActorComponent*> Components = PlayerController && ComponentClass ? PlayerController->GetComponentsByClass(ComponentClass) : TArray<UActorComponent*>();
    if (Components.Num() > 0)
    {
        static_cast<UTitaniumPlayerComponent*>(Components[0])->Client_PlayerEarnedElimination(Upgraded);
    }
    UE_LOG(LogFortTitanium, Log, TEXT("Rags to Riches: %s's elimination upgrades %s to %s (one of %d, %s; effect %s, component %s)"), *PlayerState->GetPlayerName(), *Weapon->GetName(), *Upgraded->GetName(),
        Candidates.Num(), bHeld ? TEXT("in hand") : TEXT("not in hand"), bEffect ? TEXT("applied") : TEXT("not applied"), Components.Num() > 0 ? TEXT("told") : TEXT("none"));
#endif
}
