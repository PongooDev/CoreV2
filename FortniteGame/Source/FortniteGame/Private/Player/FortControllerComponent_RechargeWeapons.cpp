#include "pch.h"
#include "Player/FortControllerComponent_RechargeWeapons.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/GameStateBase.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Weapons/FortWeapon.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerController, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPlayerController)

UFortControllerComponent_RechargeWeapons* UFortControllerComponent_RechargeWeapons::Get(const AFortPlayerController* Controller)
{
    if (!Controller || !TickComponentOG)
    {
        return nullptr;
    }
    const TArray<UActorComponent*> Components = Controller->GetComponentsByClass(StaticClass());
    return Components.Num() > 0 ? reinterpret_cast<UFortControllerComponent_RechargeWeapons*>(Components[0]) : nullptr;
}

void UFortControllerComponent_RechargeWeapons::OnWeaponConsumedAmmo(const FGuid& ItemGuid)
{
    OnWeaponConsumedAmmoNative(this, ItemGuid);
    ResumeRecharge(ItemGuid);
}

const FScriptMapLayout& UFortControllerComponent_RechargeWeapons::GetRechargeDataLayout()
{
    static const FScriptMapLayout Layout = FScriptMap::GetScriptLayout(sizeof(FGuid), alignof(FGuid), FCachedRechargeAmmoData::StaticStruct()->GetStructureSize(), FCachedRechargeAmmoData::StaticStruct()->GetMinAlignment());
    return Layout;
}

FCachedRechargeAmmoData* UFortControllerComponent_RechargeWeapons::GetRechargeData(const FGuid& ItemGuid) const
{
    const FScriptMap& Map = WeaponToRechargeDataMap;
    for (int32_t Index = 0; Index < Map.GetMaxIndex(); ++Index)
    {
        uint8_t* const Pair = Map.IsValidIndex(Index) ? Map.GetData(Index, GetRechargeDataLayout()) : nullptr;
        if (Pair && *reinterpret_cast<const FGuid*>(Pair) == ItemGuid)
        {
            return reinterpret_cast<FCachedRechargeAmmoData*>(Pair + GetRechargeDataLayout().ValueOffset);
        }
    }
    return nullptr;
}

void UFortControllerComponent_RechargeWeapons::ResumeRecharge(const FGuid& ItemGuid)
{
    if (!GetRechargeData(ItemGuid))
    {
        return;
    }
    int32_t MaxStackSize = 0;
    int32_t Count = 0;
    GetAmmoStackInfo(this, ItemGuid, MaxStackSize, Count);
    if (Count < MaxStackSize)
    {
        // The component's tick starts disabled (13.00 constructor 0x2100740), as RefreshDataForItem (0x211A1D0) turns it on.
        SetComponentTickEnabled(true);
    }
}

void UFortControllerComponent_RechargeWeapons::TickComponent()
{
#if WITH_SERVER_CODE
    AFortPlayerController* const Controller = Cast<AFortPlayerController>(GetOwner());
    UWorld* const World = Controller ? Controller->GetWorld() : nullptr;
    const AGameStateBase* const GameState = World ? World->GetGameState() : nullptr;
    if (!GameState || Controller->Role != ROLE_Authority)
    {
        return;
    }

    // A recharge updates the inventory, which may change the map.
    TArray<FGuid> ItemGuids;
    const FScriptMap& Map = WeaponToRechargeDataMap;
    for (int32_t Index = 0; Index < Map.GetMaxIndex(); ++Index)
    {
        if (Map.IsValidIndex(Index))
        {
            ItemGuids.Add(*reinterpret_cast<const FGuid*>(Map.GetData(Index, GetRechargeDataLayout())));
        }
    }

    const float Now = GameState->GetServerWorldTimeSeconds();
    bool bRecharging = false;
    for (const FGuid& ItemGuid : ItemGuids)
    {
        const FCachedRechargeAmmoData* const Data = GetRechargeData(ItemGuid);
        const bool bCharged = Data && Data->ServerStartTime >= 0.0f && Now - Data->ServerStartTime >= Data->ChargeRate;
        if (bCharged)
        {
            HandleRechargeAmmo(ItemGuid);
        }
        bRecharging |= StartRecharge(this, ItemGuid, bCharged);
    }
    if (!bRecharging)
    {
        SetComponentTickEnabled(false);
    }
#endif
}

void UFortControllerComponent_RechargeWeapons::HandleRechargeAmmo(const FGuid& ItemGuid)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const Controller = Cast<AFortPlayerController>(GetOwner());
    AFortInventory* const Inventory = Controller ? static_cast<AFortInventory*>(Controller->WorldInventory) : nullptr;
    UFortWorldItem* const WorldItem = Inventory ? Inventory->FindWorldItem(ItemGuid) : nullptr;
    const FCachedRechargeAmmoData* const Data = GetRechargeData(ItemGuid);
    if (!WorldItem || !Data)
    {
        return;
    }
    int32_t MaxStackSize = 0;
    int32_t Count = 0;
    GetAmmoStackInfo(this, ItemGuid, MaxStackSize, Count);
    const int32_t NewCount = FMath::Min(Count + Data->AmountToRecharge, MaxStackSize);
    if (NewCount <= Count)
    {
        return;
    }
    if (Data->ShouldRechargeAmmoToClip())
    {
        // A weapon the pawn has out keeps its own count, and its ModAmmo passes it on to the item.
        AFortWeapon* Weapon = nullptr;
        if (const AFortPlayerPawn* const Pawn = Cast<AFortPlayerPawn>(Controller->GetPawn()))
        {
            for (AFortWeapon* const Candidate : static_cast<const TArray<AFortWeapon*>&>(Pawn->CurrentWeaponList))
            {
                if (Candidate && Candidate->ItemEntryGuid == ItemGuid)
                {
                    Weapon = Candidate;
                    break;
                }
            }
        }
        if (Weapon)
        {
            Weapon->ModAmmo(NewCount - Count);
        }
        if (static_cast<FFortItemEntry&>(WorldItem->ItemEntry).LoadedAmmo != NewCount)
        {
            Inventory->UpdateWorldItemLoadedAmmo(WorldItem, NewCount);
        }
    }
    else
    {
        Inventory->UpdateWorldItemCount(WorldItem, NewCount);
    }
    const UFortItemDefinition* const ItemDefinition = static_cast<FFortItemEntry&>(WorldItem->ItemEntry).ItemDefinition;
    UE_LOG(LogFortPlayerController, Log, TEXT("HandleRechargeAmmo: %s's %s is back at %d of %d"), *Controller->GetName(), ItemDefinition ? *ItemDefinition->GetName() : TEXT("None"), NewCount, MaxStackSize);
#endif
}

void UFortControllerComponent_RechargeWeapons::TickComponentHK(UFortControllerComponent_RechargeWeapons* This, float DeltaTime, int32_t TickType, void* ThisTickFunction)
{
    TickComponentOG(This, DeltaTime, TickType, ThisTickFunction);
    This->TickComponent();
}

void UFortControllerComponent_RechargeWeapons::ClientItemStartedRecharging(const FGuid& ItemGuid, float ServerStartTime)
{
    Reflection::FParams Params(StaticFunction_ClientItemStartedRecharging(), true);
    if (Params.Set(L"ItemGuid", ItemGuid) && Params.Set(L"InServerStartTime", ServerStartTime))
    {
        Params.Call(this);
    }
}

void UFortControllerComponent_RechargeWeapons::GetAmmoStackInfoBody(const UFortControllerComponent_RechargeWeapons* This, const FGuid& ItemGuid, int32_t& OutMaxStackSize, int32_t& OutCount)
{
    AFortPlayerController* const Controller = Cast<AFortPlayerController>(This->GetOwner());
    AFortInventory* const Inventory = Controller ? static_cast<AFortInventory*>(Controller->WorldInventory) : nullptr;
    UFortWorldItem* const WorldItem = Inventory ? Inventory->FindWorldItem(ItemGuid) : nullptr;
    if (!WorldItem)
    {
        return;
    }
    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    OutMaxStackSize = Inventory->GetMaxStackSize(ItemEntry.ItemDefinition);
    OutCount = ItemEntry.Count;
}

bool UFortControllerComponent_RechargeWeapons::StartRechargeBody(UFortControllerComponent_RechargeWeapons* This, const FGuid& ItemGuid, bool bForce)
{
    UWorld* const World = This->GetWorld();
    const AGameStateBase* const GameState = World ? World->GetGameState() : nullptr;
    FCachedRechargeAmmoData* const Data = This->GetRechargeData(ItemGuid);
    if (!GameState || !Data)
    {
        return false;
    }
    int32_t MaxStackSize = 0;
    int32_t Count = 0;
    GetAmmoStackInfoBody(This, ItemGuid, MaxStackSize, Count);
    if (Count >= MaxStackSize)
    {
        if (bForce)
        {
            Data->ServerStartTime = -1.0f;
        }
        return false;
    }
    const float Now = GameState->GetServerWorldTimeSeconds();
    if (bForce || Data->ServerStartTime < 0.0f || Now - Data->ServerStartTime >= Data->ChargeRate)
    {
        Data->ServerStartTime = Now;
        This->ClientItemStartedRecharging(ItemGuid, Now);
    }
    return true;
}

void UFortControllerComponent_RechargeWeapons::OnWeaponConsumedAmmoBody(UFortControllerComponent_RechargeWeapons* This, const FGuid& ItemGuid)
{
    int32_t MaxStackSize = 0;
    int32_t Count = 0;
    GetAmmoStackInfoBody(This, ItemGuid, MaxStackSize, Count);
    // The use that took the item off its full stack; a later one leaves the running recharge alone.
    if (Count == MaxStackSize - 1)
    {
        StartRechargeBody(This, ItemGuid, true);
    }
}

bool UFortControllerComponent_RechargeWeapons::UseCoreBodies(uintptr_t Consumed)
{
    UFunction* const ClientStarted = FindStaticFunction_ClientItemStartedRecharging();
    if (!Finder::IsStubFunction(Consumed) || !ClientStarted || !ClientStarted->FindPropertyByName(FName(L"ItemGuid", FNAME_Find)) || !ClientStarted->FindPropertyByName(FName(L"InServerStartTime", FNAME_Find)))
    {
        return false;
    }
    OnWeaponConsumedAmmoNative = &OnWeaponConsumedAmmoBody;
    GetAmmoStackInfo = &GetAmmoStackInfoBody;
    StartRecharge = &StartRechargeBody;
    return true;
}

void UFortControllerComponent_RechargeWeapons::HookVTables()
{
#if WITH_SERVER_CODE
    UObject* const Default = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    UObject* const ComponentDefault = UActorComponent::StaticClass() ? UActorComponent::StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default || !ComponentDefault)
    {
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    void** const ComponentVTable = *reinterpret_cast<void***>(ComponentDefault);

    // OnWeaponConsumedAmmo is the virtual before ClientItemStartedRecharging_Implementation (slots 133 and 134 on 12.61, 13.00
    // and 13.20). Its three calls: GetOwnerRole, GetAmmoStackInfo and, with bForce (mov r8b, 1), the start of the recharge.
    UFunction* const ClientStarted = FindStaticFunction_ClientItemStartedRecharging();
    int32_t ConsumedIndex = ClientStarted ? Finder::ImplementationIndex(ClientStarted) - 1 : -1;
    uintptr_t Consumed = ConsumedIndex > 0 ? reinterpret_cast<uintptr_t>(VTable[ConsumedIndex]) : 0;
    const auto GetCalls = [](uintptr_t Function)
    {
        const bool bInText = Function >= Finder::TextBegin() && Function < Finder::TextEnd();
        return bInText ? Finder::DecodedDirectCalls(Function) : decltype(Finder::DecodedDirectCalls(Function)){};
    };
    const auto IsStartForced = [](const auto& Calls, size_t Count)
    {
        const uint8_t* const Start = Calls.size() == Count ? reinterpret_cast<const uint8_t*>(Calls.back().first) : nullptr;
        return Start && Start[-9] == 0x41 && Start[-8] == 0xB0 && Start[-7] == 0x01;
    };
    const bool bInText = Consumed >= Finder::TextBegin() && Consumed < Finder::TextEnd();
    auto Calls = GetCalls(Consumed);
    bool bStartForced = IsStartForced(Calls, 3);
    // 16.00 (0x454EE00) on has it among the component's other virtuals, slot 0x8B on 16.20 (0x47AEA50) and 16.30 (0x487CA88),
    // those two with the role read in place, so two calls; the slot before the client's is another, empty one.
    for (int32_t Index = ConsumedIndex - 1; !bStartForced && Index >= 0x40 && Index >= ConsumedIndex - 0x10; --Index)
    {
        const uintptr_t Candidate = reinterpret_cast<uintptr_t>(VTable[Index]);
        auto CandidateCalls = GetCalls(Candidate);
        if (IsStartForced(CandidateCalls, 2) || IsStartForced(CandidateCalls, 3))
        {
            Calls = CandidateCalls;
            Consumed = Candidate;
            ConsumedIndex = Index;
            bStartForced = true;
        }
    }
    const UScriptStruct* const DataStruct = FCachedRechargeAmmoData::StaticStruct();
    const bool bCoreBodies = !bStartForced && bInText && UseCoreBodies(Consumed);
    if ((!bStartForced && !bCoreBodies) || !DataStruct || !FCachedRechargeAmmoData::IsAvailable() || !Member_WeaponToRechargeDataMap.IsAvailable()
        || !FindStaticFunction_SetComponentTickEnabled())
    {
        UE_LOG(LogFortPlayerController, Error, TEXT("Finder: UFortControllerComponent_RechargeWeapons::OnWeaponConsumedAmmo (slot 0x%X) isn't as expected, no item recharges"), ConsumedIndex);
        return;
    }

    // TickComponent: the only override that is just a jump to UActorComponent's own (13.00 slot 103 0x211EAA0).
    int32_t TickIndex = -1;
    int32_t Matches = 0;
    for (int32_t Index = 0x40; Index < ConsumedIndex; ++Index)
    {
        const uintptr_t Function = reinterpret_cast<uintptr_t>(VTable[Index]);
        if (VTable[Index] != ComponentVTable[Index] && Function >= Finder::TextBegin() && Function < Finder::TextEnd() && *reinterpret_cast<const uint8_t*>(Function) == 0xE9
            && Finder::RelativeTarget(Function, 1, 5) == reinterpret_cast<uintptr_t>(ComponentVTable[Index]))
        {
            TickIndex = Index;
            ++Matches;
        }
    }
    if (Matches != 1)
    {
        UE_LOG(LogFortPlayerController, Error, TEXT("Finder: UFortControllerComponent_RechargeWeapons::TickComponent not found as a stripped override (%d candidates), no item recharges"), Matches);
        return;
    }

    if (bCoreBodies)
    {
        UE_LOG(LogFortPlayerController, Log, TEXT("Finder: UFortControllerComponent_RechargeWeapons::OnWeaponConsumedAmmo (slot 0x%X) is stripped, restored"), ConsumedIndex);
    }
    else
    {
        OnWeaponConsumedAmmoNative = reinterpret_cast<decltype(OnWeaponConsumedAmmoNative)>(Consumed);
        GetAmmoStackInfo = reinterpret_cast<decltype(GetAmmoStackInfo)>(Calls[Calls.size() - 2].second);
        StartRecharge = reinterpret_cast<decltype(StartRecharge)>(Calls.back().second);
    }
    void* const Stripped = VTable[TickIndex];
    TickComponentOG = reinterpret_cast<decltype(TickComponentOG)>(Stripped);
    int32_t Classes = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* const Class = *It;
        UObject* const ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** const ClassVTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (ClassVTable && ClassVTable[TickIndex] == Stripped)
        {
            Hooks::SwapVTable(L"UFortControllerComponent_RechargeWeapons::TickComponent", ClassVTable, TickIndex, reinterpret_cast<void*>(&TickComponentHK));
            ++Classes;
        }
    }
    UE_LOG(LogFortPlayerController, Log, TEXT("Finder: UFortControllerComponent_RechargeWeapons::TickComponent (slot 0x%X) is stripped, restored in %d classes; OnWeaponConsumedAmmo is slot 0x%X"), TickIndex, Classes, ConsumedIndex);
#endif
}
