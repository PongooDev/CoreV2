#include "pch.h"
#include "Building/BuildingTrapDefender.h"
#include "Components/ActorComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "Items/FortInventory.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Natives.h"
#include "Pawns/FortAIPawn.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"
#include "Weapons/FortWeapon.h"
#include "Templates/Tuple.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortTraps, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortTraps)

namespace
{
    struct FSuppliedDefender
    {
        TWeakObjectPtr<ABuildingTrapDefender> Trap;
        TWeakObjectPtr<AFortAIPawn> Defender;
    };
}

static TArray<FSuppliedDefender> SuppliedDefenders;
static bool bReturnQueued = false;

// Without Core's natives: how often the supplied defenders are looked at, on a timer on the world's timer manager,
// while there are any.
static constexpr float ReturnCheckInterval = 0.25f;

// The signature of Class's Blueprint delegate DelegateName, the parameters a native bound to it takes.
static const UFunction* DelegateSignature(const UClass* Class, const wchar_t* DelegateName)
{
    const UProperty* Property = Class ? Class->FindPropertyByName(FName(DelegateName)) : nullptr;
    return Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty)
        ? static_cast<const UFunction*>(static_cast<const UMulticastDelegateProperty*>(Property)->SignatureFunction) : nullptr;
}

static TArray<UFortWorldItem*> FindItems(AFortInventory* Inventory, bool (*Matches)(UFortItemDefinition* Definition))
{
    TArray<UFortWorldItem*> Items;
    TArray<UFortWorldItem*>& Instances = static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        UFortWorldItem* Item = Instances[Index];
        if (Item && Matches(static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Item->ItemEntry).ItemDefinition)))
        {
            Items.Add(Item);
        }
    }
    return Items;
}

static bool IsWeapon(UFortItemDefinition* Definition)
{
    return Cast<UFortWeaponItemDefinition>(Definition) != nullptr;
}

static bool IsAmmo(UFortItemDefinition* Definition)
{
    return Cast<UFortAmmoItemDefinition>(Definition) != nullptr;
}

void ABuildingTrapDefender::SupplyDefender(const UFortWorldItem* WeaponToGive, int32_t AmmoQuantity)
{
#if WITH_SERVER_CODE
    AFortAIPawn* Defender = DefenderPawn;
    AFortInventory* DefenderInventory = Defender ? Defender->GetWorldInventory() : nullptr;
    if (Role != ROLE_Authority || !Defender)
    {
        return;
    }
    if (!DefenderInventory)
    {
        UE_LOG(LogFortTraps, Warning, TEXT("Defender: %s at %s has no inventory to supply"), *Defender->GetName(), *GetName());
        return;
    }

    // A defender this one replaced gives its weapon and ammo back first, so its ammo can go to this one.
    ReturnLeftDefendersItems();
    TrackDefender(this, Defender);

    AFortPlayerController* Manager = Defender->GetPlayerManagerController();
    AFortInventory* ManagerInventory = Manager ? static_cast<AFortInventory*>(Manager->WorldInventory) : nullptr;

    // The weapon: the defender's own, or the player's, moved into the defender's inventory.
    UFortWorldItem* Weapon = const_cast<UFortWorldItem*>(WeaponToGive);
    AFortInventory* WeaponInventory = Weapon ? static_cast<AFortInventory*>(Weapon->OwnerInventory) : nullptr;
    UFortWeaponItemDefinition* WeaponDefinition = Weapon ? Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Weapon->ItemEntry).ItemDefinition)) : nullptr;
    if (Weapon && (!WeaponDefinition || (WeaponInventory != DefenderInventory && (!ManagerInventory || WeaponInventory != ManagerInventory))))
    {
        UE_LOG(LogFortTraps, Warning, TEXT("Defender: %s isn't a weapon of %s or of its player, %s gets none"), *Weapon->GetName(), *Defender->GetName(), *Defender->GetName());
        Weapon = nullptr;
        WeaponDefinition = nullptr;
    }
    else if (Weapon && WeaponInventory != DefenderInventory)
    {
        FFortItemEntry& Entry = Weapon->ItemEntry;
        const FGuid PlayerGuid = Entry.ItemGuid;
        TArray<UFortWorldItem*> NewItems;
        DefenderInventory->AddWorldItemCopy(nullptr, Entry, Entry.Count, 1, &NewItems);
        Weapon = NewItems.Num() == 0 ? nullptr : NewItems[0];
        if (Weapon)
        {
            Manager->RemoveInventoryItem(PlayerGuid, -1, true);
        }
    }

    // Any other weapon it held goes back to the player.
    for (UFortWorldItem* Item : FindItems(DefenderInventory, &IsWeapon))
    {
        if (Item != Weapon)
        {
            Defender->ReturnItemToPlayerManager(Item, static_cast<FFortItemEntry&>(Item->ItemEntry).Count);
        }
    }

    AFortWeapon* OldWeapon = Defender->CurrentWeapon;
    if (Weapon)
    {
        AFortWeapon* NewWeapon = Defender->EquipWeaponDefinition(WeaponDefinition, static_cast<FFortItemEntry&>(Weapon->ItemEntry).ItemGuid);
        if (NewWeapon && OldWeapon && NewWeapon != OldWeapon)
        {
            Defender->RemoveAbilityWeapon(OldWeapon);
        }
    }

    // The ammo: the weapon's own ammo up to AmmoQuantity; ammo for anything else goes back.
    UFortWorldItemDefinition* AmmoDefinition = WeaponDefinition ? static_cast<TAssetPtr<UFortWorldItemDefinition>&>(WeaponDefinition->AmmoData).LoadSynchronous() : nullptr;
    int32_t AmmoHeld = 0;
    for (UFortWorldItem* Item : FindItems(DefenderInventory, &IsAmmo))
    {
        FFortItemEntry& Entry = Item->ItemEntry;
        if (AmmoDefinition && static_cast<UFortItemDefinition*>(Entry.ItemDefinition) == AmmoDefinition)
        {
            AmmoHeld += Entry.Count;
        }
        else
        {
            Defender->ReturnItemToPlayerManager(Item, Entry.Count);
        }
    }

    const int32_t AmmoWanted = FMath::Max(AmmoQuantity, 0);
    if (AmmoDefinition && AmmoWanted > AmmoHeld && Manager)
    {
        const int32_t Taken = UFortKismetLibrary::K2_RemoveItemFromPlayer(Manager, AmmoDefinition, FMath::Min(AmmoWanted - AmmoHeld, Manager->GetItemQuantity(AmmoDefinition)));
        if (Taken > 0)
        {
            UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
            TArray<uint8_t> EntryStorage;
            EntryStorage.AddZeroed(static_cast<int32_t>(EntryStruct->GetStructureSize()));
            FFortItemEntry* AmmoEntry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
            FFortItemEntry::Construct(AmmoEntry, AmmoDefinition, Taken, 0);
            AmmoHeld += DefenderInventory->AddWorldItemCopy(nullptr, *AmmoEntry, Taken, -1);
            EntryStruct->DestroyStruct(AmmoEntry);
        }
    }
    else if (AmmoDefinition && AmmoWanted < AmmoHeld)
    {
        int32_t Excess = AmmoHeld - AmmoWanted;
        for (UFortWorldItem* Item : FindItems(DefenderInventory, &IsAmmo))
        {
            FFortItemEntry& Entry = Item->ItemEntry;
            if (Excess > 0 && static_cast<UFortItemDefinition*>(Entry.ItemDefinition) == AmmoDefinition)
            {
                const int32_t Returned = FMath::Min(Excess, static_cast<int32_t>(Entry.Count));
                Defender->ReturnItemToPlayerManager(Item, Returned);
                Excess -= Returned;
                AmmoHeld -= Returned;
            }
        }
    }

    UE_LOG(LogFortTraps, Log, TEXT("Defender: %s at %s holds %s and %d %s (asked for %d)"), *Defender->GetName(), *GetName(),
        WeaponDefinition && Weapon ? *WeaponDefinition->GetName() : TEXT("no weapon"), AmmoHeld,
        AmmoDefinition ? *AmmoDefinition->GetName() : TEXT("ammo"), AmmoQuantity);
#endif
}

UFortWorldItem* ABuildingTrapDefender::TakeWeaponAwayFromDefender(UFortWorldItem* WeaponToTakeAway)
{
#if WITH_SERVER_CODE
    AFortAIPawn* Defender = DefenderPawn;
    AFortInventory* DefenderInventory = Defender ? Defender->GetWorldInventory() : nullptr;
    if (Role != ROLE_Authority || !WeaponToTakeAway || !DefenderInventory || static_cast<AFortInventory*>(WeaponToTakeAway->OwnerInventory) != DefenderInventory)
    {
        return WeaponToTakeAway;
    }
    return Defender->ReturnItemToPlayerManager(WeaponToTakeAway, static_cast<FFortItemEntry&>(WeaponToTakeAway->ItemEntry).Count);
#else
    return WeaponToTakeAway;
#endif
}

void ABuildingTrapDefender::TrackDefender(ABuildingTrapDefender* Trap, AFortAIPawn* Defender)
{
    const TWeakObjectPtr<AFortAIPawn> WeakDefender(Defender);
    if (!SuppliedDefenders.ContainsByPredicate([&](const FSuppliedDefender& Supplied) { return Supplied.Defender == WeakDefender; }))
    {
        SuppliedDefenders.Add({ TWeakObjectPtr<ABuildingTrapDefender>(Trap), WeakDefender });
    }

    // The post letting it go, and it leaving play: each bound once, to the post, as the post's blueprint binds the
    // defender's OnEndPlay.
    if (Trap && Defender && HandleDefenderPawnOrItemSetFunction && HandleDefenderEndPlayFunction && HasDefenderPawnOrItemSet() && AActor::HasOnEndPlay())
    {
        FMulticastScriptDelegate& PawnOrItemSet = Trap->DefenderPawnOrItemSet;
        PawnOrItemSet.AddUniqueDynamic(Trap, HandleDefenderPawnOrItemSetFunction->GetFName());
        Defender->OnEndPlay.AddUniqueDynamic(Trap, HandleDefenderEndPlayFunction->GetFName());
        return;
    }
    QueueReturnCheck(Trap ? Trap->GetWorld() : nullptr);
}

void ABuildingTrapDefender::QueueReturnCheck(UWorld* World)
{
    if (bReturnQueued || !World)
    {
        return;
    }
    bReturnQueued = true;
    FTimerHandle ReturnTimerHandle;
    World->GetTimerManager().SetTimer(ReturnTimerHandle, FTimerDelegate::CreateLambda([]()
    {
        bReturnQueued = false;
        UWorld* StandingWorld = ReturnLeftDefendersItems();
        if (SuppliedDefenders.Num() > 0)
        {
            QueueReturnCheck(StandingWorld);
        }
    }), ReturnCheckInterval, false);
}

UWorld* ABuildingTrapDefender::ReturnLeftDefendersItems(const AActor* EndingDefender)
{
    UWorld* World = nullptr;
    for (int32_t Index = 0; Index < SuppliedDefenders.Num();)
    {
        const FSuppliedDefender* const It = &SuppliedDefenders[Index];
        // A defender destroyed this tick (its post's force kill) is still readable until garbage collection.
        AFortAIPawn* Defender = It->Defender.Get(true);
        ABuildingTrapDefender* Trap = It->Trap.Get();
        if (Defender && Trap && reinterpret_cast<const AActor*>(Defender) != EndingDefender && !Defender->IsPendingKill()
            && static_cast<AFortAIPawn*>(Trap->DefenderPawn) == Defender)
        {
            World = World ? World : Trap->GetWorld();
            ++Index;
            continue;
        }
        if (Defender)
        {
            Defender->ReturnInventoryToPlayerManager();
        }
        SuppliedDefenders.RemoveAt(Index);
    }
    return World;
}

DEFINE_FUNCTION(ABuildingTrapDefender::execHandleDefenderPawnOrItemSet)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    // The post set its DefenderPawn (or its item): a defender it no longer names has left it. Not while the engine shuts
    // down, when each post's EndPlay lets its defender go: the timer this replaced stopped with the world.
    if (!Natives::GIsRequestingExit || !*Natives::GIsRequestingExit)
    {
        ReturnLeftDefendersItems();
    }
    P_NATIVE_END;
}

DEFINE_FUNCTION(ABuildingTrapDefender::execHandleDefenderEndPlay)
{
    P_GET_OBJECT(AActor, Z_Param_Actor);
    P_GET_PROPERTY(UByteProperty, Z_Param_EndPlayReason);
    P_FINISH;
    P_NATIVE_BEGIN;
    // Destroyed (killed, unsummoned once it has teleported out, force-killed with its post): it has left its post. A
    // level or world going away gives nothing back, as the timer this replaced stopped with the world.
    if (Z_Param_EndPlayReason == EEndPlayReason::Destroyed)
    {
        ReturnLeftDefendersItems(Z_Param_Actor);
    }
    P_NATIVE_END;
}

DEFINE_FUNCTION(ABuildingTrapDefender::execSupplyDefender)
{
    P_GET_OBJECT(UFortWorldItem, Z_Param_WeaponToGive);
    P_GET_PROPERTY(UIntProperty, Z_Param_AmmoQuantity);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingTrapDefender*>(Context)->SupplyDefender(Z_Param_WeaponToGive, Z_Param_AmmoQuantity);
    P_NATIVE_END;
}

DEFINE_FUNCTION(ABuildingTrapDefender::execTakeWeaponAwayFromDefender)
{
    P_GET_OBJECT(UFortWorldItem, Z_Param_WeaponToTakeAway);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<UFortWorldItem**>(RESULT_PARAM) = static_cast<ABuildingTrapDefender*>(Context)->TakeWeaponAwayFromDefender(Z_Param_WeaponToTakeAway);
    P_NATIVE_END;
}

void ABuildingTrapDefender::HookNatives()
{
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        return;
    }
    for (const auto& [Function, Native, Name] : {
             MakeTuple(FindStaticFunction_SupplyDefender(), &execSupplyDefender, L"ABuildingTrapDefender::SupplyDefender"),
             MakeTuple(FindStaticFunction_TakeWeaponAwayFromDefender(), &execTakeWeaponAwayFromDefender, L"ABuildingTrapDefender::TakeWeaponAwayFromDefender") })
    {
        uint8_t* NativeCall = Function ? Finder::ImplementationCall(Function) : nullptr;
        if (!NativeCall || !Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5)))
        {
            UE_LOG(LogFortTraps, Log, TEXT("Finder: %s is native in this build"), Name);
            continue;
        }
        Function->SetNativeFunc(Native);
        UE_LOG(LogFortTraps, Log, TEXT("Hook %s: native"), Name);
    }

    // The post's DefenderPawnOrItemSet and its defender's OnEndPlay call these on the post, through the post's class's
    // FuncMap (a Trap_Floor_Defender_Master_C has no functions of these names), with their signatures' parameters.
    const UFunction* PawnOrItemSetSignature = Finder::ResolveClassFunctionMap() && HasDefenderPawnOrItemSet() ? DelegateSignature(StaticClass(), L"DefenderPawnOrItemSet") : nullptr;
    const UFunction* EndPlaySignature = PawnOrItemSetSignature && AActor::HasOnEndPlay() ? DelegateSignature(AActor::StaticClass(), L"OnEndPlay") : nullptr;
    HandleDefenderPawnOrItemSetFunction = EndPlaySignature ? StaticClass()->AddNativeFunction(L"HandleDefenderPawnOrItemSet", &execHandleDefenderPawnOrItemSet, PawnOrItemSetSignature) : nullptr;
    HandleDefenderEndPlayFunction = HandleDefenderPawnOrItemSetFunction ? StaticClass()->AddNativeFunction(L"HandleDefenderEndPlay", &execHandleDefenderEndPlay, EndPlaySignature) : nullptr;
}
