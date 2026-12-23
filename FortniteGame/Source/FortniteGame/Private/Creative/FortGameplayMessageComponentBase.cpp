#include "pch.h"
#include "Creative/FortGameplayMessageComponentBase.h"
#include "Creative/FortGameplayMessageDispatcherComponent.h"
#include "Creative/FortGameplayReceiverMessageComponent.h"
#include "Creative/FortVolume.h"
#include "Templates/Casts.h"
#include "UObject/UnrealType.h"

void UFortGameplayMessageComponentBase::SetChannelId(const FGameplayTagContainer& NewChannelIds)
{
#if WITH_SERVER_CODE
    AActor* Owner = GetOwner();
    if (!Owner || Owner->Role != ROLE_Authority)
    {
        return;
    }
    ChannelIds = NewChannelIds;
    Owner->ForceNetUpdate();
    // A receiver moves to its new channels (21.40 tells the dispatcher through OnChannelIdUpdated); a trigger sends on its
    // ChannelIds as they are when it sends.
    if (UFortGameplayReceiverMessageComponent* Receiver = Cast<UFortGameplayReceiverMessageComponent>(this))
    {
        if (UFortGameplayMessageDispatcherComponent* Dispatcher = GetDispatcher())
        {
            Dispatcher->UnregisterReceiver(Receiver);
            Dispatcher->RegisterReceiver(Receiver);
        }
    }
#endif
}

void UFortGameplayMessageComponentBase::SetChannelIdCall(UFortGameplayMessageComponentBase* This, const FGameplayTagContainer& NewChannelIds)
{
    if (This)
    {
        This->SetChannelId(NewChannelIds);
    }
}

// BP_StormController_C's SpawnStormShield hands its own channels to the storm it spawns with this.
DEFINE_FUNCTION(UFortGameplayMessageComponentBase::execSetChannelId)
{
    FGameplayTagContainer Z_Param_NewChannelIdsTemp;
    const FGameplayTagContainer& Z_Param_Out_NewChannelIds = P_STACK.StepCompiledInRef<UStructProperty, FGameplayTagContainer>(&Z_Param_NewChannelIdsTemp);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortGameplayMessageComponentBase*>(Context)->SetChannelId(Z_Param_Out_NewChannelIds);
    P_NATIVE_END;
}

UFortGameplayMessageDispatcherComponent* UFortGameplayMessageComponentBase::GetDispatcher() const
{
    AActor* Owner = GetOwner();
    AFortVolumeManager* VolumeManager = Owner ? AFortVolumeManager::Get(Owner) : nullptr;
    AFortVolume* Volume = VolumeManager ? VolumeManager->GetVolumeForActor(Owner) : nullptr;
    // GetVolumeForActor wants the actor's whole bounds, non-colliding meshes too, inside the island's box (12.61
    // 0x1C6C7F0, 0x1C5A740). A storm's wall is a cylinder mesh scaled to the storm, so it can be larger than the island it
    // is on: a component with a channel then takes the island its owner's location is in.
    const FGameplayTagContainer& Channels = ChannelIds;
    if (!Volume && VolumeManager && Channels.Num() > 0)
    {
        Volume = VolumeManager->GetVolumeForLocation(Owner->GetTransform().Translation);
    }
    if (!Volume)
    {
        return nullptr;
    }
    // AFortMinigame's state changes look the dispatcher up on the minigame's Volume the same way (9.21 0x1644FE8).
    const TArray<UActorComponent*> Dispatchers = Volume->GetComponentsByClass(UFortGameplayMessageDispatcherComponent::StaticClass());
    return Dispatchers.Num() > 0 ? static_cast<UFortGameplayMessageDispatcherComponent*>(Dispatchers[0]) : nullptr;
}
