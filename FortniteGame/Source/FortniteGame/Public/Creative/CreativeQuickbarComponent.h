#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "Reflection.h"

class AActor;
class AFortPlayerControllerAthena;
class UFortCreativeUserPrefabItemDefinition;
class UWorld;

// The Creative prefab quickbar, moved off AFortCreativeMoveTool into this component of the player controller in 9.40
// (CL-7315705, AFortPlayerControllerGameplay::CreativeQuickbarComponent). Its server half is stripped as the phone's was.
class UCreativeQuickbarComponent : public UActorComponent
{
    DefineUnrealClass(UCreativeQuickbarComponent, FortniteGame)
    DefineUFunction(ServerAddToQuickBar)
    DefineUFunction(ClientAddToQuickBarComplete)

public:
    // By slot, as the Creative quickbar's: the phone's slot 0 is null, then FortCreativeQuickbarSlot1 to 8ItemDefinition.
    DefineUProperty(TArray<UFortCreativeUserPrefabItemDefinition*>, QuickbarSlotItemDefinitions)

    // The selection saved as the slot's content, and the slot's item given with its CreativeUserPrefabHasContent state: the
    // client puts an item of that type in its PreferredQuickbarSlot itself (AFortQuickBars::AddItemInternal).
    void ServerAddToQuickBar_Implementation(const TArray<AActor*>& Actors, int32_t DesiredSlotIndex);

    // 9.40+: swaps the stub for the restored body. Nothing happens on builds without the component.
    static void RestoreStrippedServerFunctions();

    // The items of the slots with content, given as creative mode comes on and taken as it goes off (the content stays).
    void UpdateSlotItems(bool bGive);

    // A component of Class for Controller, replicated to its client and registered. Null where it couldn't be made.
    static UActorComponent* CreateFor(AActor* Controller, UClass* Class);

private:
    // Why the slot can't take Actors, or null once it has them.
    const wchar_t* AddToSlot(const TArray<AActor*>& Actors, int32_t SlotIndex);
    static void GiveSlotItem(AFortPlayerControllerAthena* FortPC, UFortCreativeUserPrefabItemDefinition* Definition);
    // UActorComponent::RegisterComponentWithWorld (11.10 CL-9901083 0x31A7FA0): the world, and from 4.24 a register context
    // that may be null.
    static inline void (*RegisterComponentWithWorld)(UActorComponent* This, UWorld* World, void* Context) = nullptr;
    static void ServerAddToQuickBar_ImplementationHK(UCreativeQuickbarComponent* This, const TArray<AActor*>& Actors, int32_t DesiredSlotIndex);
};
