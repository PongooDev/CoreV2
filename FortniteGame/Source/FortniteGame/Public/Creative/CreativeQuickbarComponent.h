#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "Reflection.h"

class AActor;
class AFortPlayerControllerAthena;
class UFortCreativeUserPrefabItemDefinition;
class UFortItemDefinition;
class UFortWorldItemDefinition;
class UWorld;
struct FGuid;

// The Creative prefab quickbar, moved off AFortCreativeMoveTool into this component of the player controller in 9.40
// (CL-7315705, AFortPlayerControllerGameplay::CreativeQuickbarComponent). Its server half is stripped as the phone's was.
class UCreativeQuickbarComponent : public UActorComponent
{
    DefineUnrealClass(UCreativeQuickbarComponent, FortniteGame)
    DefineUFunction(ServerAddToQuickBar)
    DefineUFunction(ClientAddToQuickBarComplete)
    DefineUFunction(ServerAddItemToQuickBar)

public:
    // By slot, as the Creative quickbar's: the phone's slot 0 is null, then FortCreativeQuickbarSlot1 to 8ItemDefinition.
    DefineUProperty(TArray<UFortCreativeUserPrefabItemDefinition*>, QuickbarSlotItemDefinitions)
    // 11.20+: the item of a slot that holds a prefab or prop of the menu, whichever slot.
    DefineUProperty(UFortWorldItemDefinition*, QuickbarSlotPlaysetItemDefinition)
    static bool HasItemRequests() { return Member_QuickbarSlotPlaysetItemDefinition.IsAvailable() && FindStaticFunction_ServerAddItemToQuickBar() != nullptr; }

    // The selection saved as the slot's content, and the slot's item given with its CreativeUserPrefabHasContent state: the
    // client puts an item of that type in its PreferredQuickbarSlot itself (AFortQuickBars::AddItemInternal).
    void ServerAddToQuickBar_Implementation(const TArray<AActor*>& Actors, int32_t DesiredSlotIndex);
    // 11.20+; bUseVolumeToSpawn from 12.50 (the menu's prefab tab), false before.
    void ServerAddItemToQuickBar_Implementation(const UFortItemDefinition* ItemDefinition, int32_t DesiredSlotIndex, const FGuid& PreviousItemGuid, bool bUseVolumeToSpawn);
    // Core's: a prefab or prop of the menu into the first slot that holds nothing of the server's, or the first slot.
    void GiveItemToFreeSlot(const UFortItemDefinition* ItemDefinition);

    // 9.40+: swaps the stub for the restored body. Nothing happens on builds without the component.
    static void RestoreStrippedServerFunctions();

    // The items of the slots with content, given as creative mode comes on and taken as it goes off (the content stays).
    void UpdateSlotItems(bool bGive);

    // A component of Class for Controller, replicated to its client and registered. Null where it couldn't be made.
    static UActorComponent* CreateFor(AActor* Controller, UClass* Class, bool bReplicate = true);

private:
    // Why the slot can't take Actors, or null once it has them.
    const wchar_t* AddToSlot(const TArray<AActor*>& Actors, int32_t SlotIndex, FGuid& OutItemGuid);
    const wchar_t* GivePlaysetItem(const UFortItemDefinition* ItemDefinition, int32_t SlotIndex, bool bUseVolumeToSpawn, FGuid& OutItemGuid);
    static bool GiveSlotItem(AFortPlayerControllerAthena* FortPC, UFortCreativeUserPrefabItemDefinition* Definition, FGuid& OutItemGuid);
    void ClientAddToQuickBarComplete(int32_t SlotPutIn, const FGuid& ItemGuid, const UFortItemDefinition* Playset, bool bUseVolumeToSpawn = false);
    static void ServerAddItemToQuickBar_ImplementationHK(UCreativeQuickbarComponent* This, const UFortItemDefinition* ItemDefinition, int32_t DesiredSlotIndex, const FGuid& PreviousItemGuid,
        bool bUseVolumeToSpawn);
    // UActorComponent::RegisterComponentWithWorld (11.10 CL-9901083 0x31A7FA0): the world, and from 4.24 a register context
    // that may be null.
    static inline void (*RegisterComponentWithWorld)(UActorComponent* This, UWorld* World, void* Context) = nullptr;
    static void ServerAddToQuickBar_ImplementationHK(UCreativeQuickbarComponent* This, const TArray<AActor*>& Actors, int32_t DesiredSlotIndex);
};
