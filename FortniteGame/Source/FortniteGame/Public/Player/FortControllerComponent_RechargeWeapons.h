#pragma once

#include "Containers/Map.h"
#include "Containers/ScriptMap.h"
#include "Misc/Guid.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"

class AFortPlayerController;
class UFortWorldItem;

// What a recharging item needs (12.21 to 13.20: 0x48; 12.21 has no ItemLevel and its WeaponItemGuid at +0xC), made from its definition's WeaponRechargeAmmoRate/Quantity.
struct FCachedRechargeAmmoData
{
    DefineUnrealStruct(FCachedRechargeAmmoData, FortniteGame)
    // Server world time; -1 while nothing recharges.
    DefineUProperty(float, ServerStartTime)
    DefineUProperty(float, ChargeRate)
    DefineUProperty(int32_t, AmountToRecharge)
    // 16.30 on: the uses are the clip's rounds, not the stack (WID_Ground_Hook_Gun_Recharge_VR_Ore_T03).
    DefineUProperty(bool, bShouldRechargeAmmoToClip)

public:
    bool ShouldRechargeAmmoToClip() const { return Member_bShouldRechargeAmmoToClip.IsAvailable() && bShouldRechargeAmmoToClip; }
    static bool IsAvailable() { return Member_ServerStartTime.IsAvailable() && Member_ChargeRate.IsAvailable() && Member_AmountToRecharge.IsAvailable(); }

private:
    // In the build's own size (0x48; 0x50 with 16.30's bShouldRechargeAmmoToClip), so it only lives in the map: GetRechargeData.
    FCachedRechargeAmmoData() = delete;
};

// The player controller's recharging items (Weapon.RechargeAmmo on the item or on the player): an item that gives its uses
// back over time and stays in the inventory at 0 meanwhile, as Ocean's Bottomless Chug Jug (CoreV2 #1202). 13.00
// (CL-13649278) keeps the data's making and removal, the start of a recharge and the client's cooldown display; the server's
// TickComponent is only its Super and HandleRechargeAmmo is gone, so nothing ever came back.
class UFortControllerComponent_RechargeWeapons : public UFortControllerComponent
{
    DefineUnrealClass(UFortControllerComponent_RechargeWeapons, FortniteGame)
    DefineUFunction(ClientItemStartedRecharging)
    // TMap<FGuid, FCachedRechargeAmmoData>: GetRechargeData, GetRechargeDataLayout.
    DefineUProperty(FScriptMap, WeaponToRechargeDataMap)

public:
    // Null where the build has no such component, or its pieces weren't found.
    static UFortControllerComponent_RechargeWeapons* Get(const AFortPlayerController* Controller);

    // The build's own (13.00 0x2116200): the first use off a full stack starts the recharge and tells the client.
    void OnWeaponConsumedAmmo(const FGuid& ItemGuid);
    // An item that comes in below its full count (a pickup dropped mid cooldown) goes on recharging. The build's
    // OnItemInstanceAdded has put its start time back from the entry's state by then.
    void ResumeRecharge(const FGuid& ItemGuid);
    void TickComponent();
    void HandleRechargeAmmo(const FGuid& ItemGuid);

    static void HookVTables();

private:
    static const FScriptMapLayout& GetRechargeDataLayout();
    FCachedRechargeAmmoData* GetRechargeData(const FGuid& ItemGuid) const;
    static void TickComponentHK(UFortControllerComponent_RechargeWeapons* This, float DeltaTime, int32_t TickType, void* ThisTickFunction);
    static inline void (*TickComponentOG)(UFortControllerComponent_RechargeWeapons* This, float DeltaTime, int32_t TickType, void* ThisTickFunction) = nullptr;
    static inline void (*OnWeaponConsumedAmmoNative)(UFortControllerComponent_RechargeWeapons* This, const FGuid& ItemGuid) = nullptr;
    static inline void (*GetAmmoStackInfo)(const UFortControllerComponent_RechargeWeapons* This, const FGuid& ItemGuid, int32_t& OutMaxStackSize, int32_t& OutCount) = nullptr;
    // 13.00 0x2124D50, name unknown: below the full count a recharge starts if none runs (always with bForce); at the full
    // count bForce clears the start time. Returns whether the item is below its full count.
    static inline bool (*StartRecharge)(UFortControllerComponent_RechargeWeapons* This, const FGuid& ItemGuid, bool bForce) = nullptr;

    // 12.21 (CL-12353830), where OnWeaponConsumedAmmo (slot 0x85) is empty and so nothing keeps the other two: Core's bodies
    // of the three, after 12.50's (0x1CD7A50, 0x1CD0400, 0x1CE5C00).
    static bool UseCoreBodies(uintptr_t Consumed);
    static void OnWeaponConsumedAmmoBody(UFortControllerComponent_RechargeWeapons* This, const FGuid& ItemGuid);
    static void GetAmmoStackInfoBody(const UFortControllerComponent_RechargeWeapons* This, const FGuid& ItemGuid, int32_t& OutMaxStackSize, int32_t& OutCount);
    static bool StartRechargeBody(UFortControllerComponent_RechargeWeapons* This, const FGuid& ItemGuid, bool bForce);
    void ClientItemStartedRecharging(const FGuid& ItemGuid, float ServerStartTime);
};
