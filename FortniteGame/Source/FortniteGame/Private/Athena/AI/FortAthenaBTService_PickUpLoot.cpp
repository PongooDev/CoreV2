#include "pch.h"
#include "Athena/AI/FortAthenaBTService_PickUpLoot.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Building/BuildingContainer.h"
#include "Components/ActorComponent.h"
#include "GameFramework/Pawn.h"
#include "Hooks.h"
#include "Items/FortInventoryOwnerInterface.h"
#include "Items/FortPickup.h"
#include "Log.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

namespace
{
#if WITH_SERVER_CODE
    class EExecutionStatus
    {
        DefineUnrealEnum(EExecutionStatus, FortniteGame)
        DefineUEnumValue(ExecutionSuccess)
    };

    // UBlackboardComponent::GetValueAsEnum (-1 without the function).
    int32_t BlackboardEnum(UObject* Blackboard, const FName& KeyName)
    {
        UFunction* const GetValueAsEnum = Blackboard ? Blackboard->FindFunction(FName(L"GetValueAsEnum")) : nullptr;
        Reflection::FParams Params(GetValueAsEnum, true);
        return GetValueAsEnum && Params.Set(L"KeyName", KeyName) && Params.Call(Blackboard) ? static_cast<int32_t>(Params.Take<uint8_t>(L"ReturnValue")) : -1;
    }

    // UFortInteractContextInfo::ReceivingActor.
    AActor* ReceivingActorOf(UObject* ContextInfo)
    {
        static UClass* const ContextClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortInteractContextInfo");
        static UProperty* const ReceivingActor = ContextClass ? ContextClass->FindPropertyByName(FName(L"ReceivingActor", FNAME_Find)) : nullptr;
        return ContextInfo && ReceivingActor && ContextInfo->IsA(ContextClass) ? *ReceivingActor->ContainerPtrToValuePtr<AActor*>(ContextInfo) : nullptr;
    }
#endif
}

uint8_t UFortAthenaBTService_PickUpLoot::OnInteractionExecutionStatusChanged(UActorComponent* Blackboard, UObject* OwnerComp)
{
    constexpr uint8_t ContinueObserving = 1;
#if WITH_SERVER_CODE
    static const uint8_t ExecutionSuccess = EExecutionStatus::GetExecutionSuccess();
    if (!Blackboard || !FCoreAthenaBotManager::HasNativePlayerBots() || BlackboardEnum(reinterpret_cast<UObject*>(Blackboard), InteractionExecutionStatusName) != ExecutionSuccess)
    {
        return ContinueObserving;
    }
    AFortAthenaAIBotController* const Bot = Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(Blackboard->GetOwner()));
    AActor* const Target = Bot ? ReceivingActorOf(Bot->InteractContextInfo) : nullptr;
    AFortPawn* const BotPawn = Bot ? Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Bot->Pawn))) : nullptr;
    if (!Target || !BotPawn || Target->IsPendingKill())
    {
        return ContinueObserving;
    }

    static int32_t Searches = 0;
    static int32_t Pickups = 0;
    if (ABuildingContainer* const Container = Cast<ABuildingContainer>(reinterpret_cast<UObject*>(Target)))
    {
        const bool bLoot = Container->ServerOnAttemptInteract(BotPawn);
        if (Searches < 5)
        {
            ++Searches;
            Log::Info(L"Phoebe: {} searches {}{}", Bot->GetName().ToStdString(), Target->GetName().ToStdString(), bLoot ? L"" : L" (nothing came out: already searched)");
        }
    }
    else if (AFortPickup* const Pickup = Cast<AFortPickup>(reinterpret_cast<UObject*>(Target)))
    {
        UClass* const OwnerInterface = UFortInventoryOwnerInterface::StaticClass();
        IFortInventoryOwnerInterface* const InventoryOwner = OwnerInterface && Natives::UObject_GetInterfaceAddress
            ? static_cast<IFortInventoryOwnerInterface*>(Natives::UObject_GetInterfaceAddress(reinterpret_cast<UObject*>(Bot), OwnerInterface)) : nullptr;
        if (Pickup->bPickedUp || !InventoryOwner)
        {
            if (Pickups < 5)
            {
                ++Pickups;
                Log::Info(L"Phoebe: {} reached {}, {}", Bot->GetName().ToStdString(), Target->GetName().ToStdString(), InventoryOwner ? L"already picked up" : L"but the bot is no inventory owner");
            }
            return ContinueObserving;
        }
        static int32_t Given = 0;
        if (Given < 8)
        {
            ++Given;
            Log::Info(L"Phoebe: {} reached {} and takes it", Bot->GetName().ToStdString(), Target->GetName().ToStdString());
        }
        Pickup->GivePickupTo(InventoryOwner, true);
    }
#endif
    return ContinueObserving;
}

uint8_t UFortAthenaBTService_PickUpLoot::OnInteractionExecutionStatusChangedThunk(UFortAthenaBTService_PickUpLoot* This, UActorComponent* Blackboard, uint8_t ChangedKeyID, UObject* OwnerComp)
{
    return This->OnInteractionExecutionStatusChanged(Blackboard, OwnerComp);
}

void UFortAthenaBTService_PickUpLoot::HookObserver()
{
#if WITH_SERVER_CODE
    if (Natives::UFortAthenaBTService_PickUpLoot_InteractionStatusObserverLea)
    {
        Hooks::RedirectAddress(L"UFortAthenaBTService_PickUpLoot::OnInteractionExecutionStatusChanged", Natives::UFortAthenaBTService_PickUpLoot_InteractionStatusObserverLea,
            reinterpret_cast<void*>(&OnInteractionExecutionStatusChangedThunk));
    }
#endif
}
