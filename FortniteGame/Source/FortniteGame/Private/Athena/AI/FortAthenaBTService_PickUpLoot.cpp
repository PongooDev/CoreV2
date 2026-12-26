#include "pch.h"
#include "Athena/AI/FortAthenaBTService_PickUpLoot.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/FortAthenaSupplyDrop.h"
#include "Building/BuildingContainer.h"
#include "Components/ActorComponent.h"
#include "Finder.h"
#include "GameFramework/Pawn.h"
#include "Hooks.h"
#include "Items/FortInventoryOwnerInterface.h"
#include "Items/FortPickup.h"
#include "Log.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "Pawns/FortPlayerPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"
#if WITH_SERVER_CODE
#include "FortControllerComponent_ConsumePickups.h"
#endif

#include <cstring>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogAthenaAI, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogAthenaAI)

#if WITH_SERVER_CODE
namespace
{
    class EExecutionStatus
    {
        DefineUnrealEnum(EExecutionStatus, FortniteGame)
        DefineUEnumValue(ExecutionSuccess)
    };
}

// UBlackboardComponent::GetValueAsEnum (-1 without the function).
static int32_t BlackboardEnum(UObject* Blackboard, const FName& KeyName)
{
    UFunction* const GetValueAsEnum = Blackboard ? Blackboard->FindFunction(FName(L"GetValueAsEnum")) : nullptr;
    Reflection::FParams Params(GetValueAsEnum, true);
    return GetValueAsEnum && Params.Set(L"KeyName", KeyName) && Params.Call(Blackboard) ? static_cast<int32_t>(Params.Take<uint8_t>(L"ReturnValue")) : -1;
}

// UFortInteractContextInfo::ReceivingActor.
static AActor* ReceivingActorOf(UObject* ContextInfo)
{
    static UClass* const ContextClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortInteractContextInfo");
    static UProperty* const ReceivingActor = ContextClass ? ContextClass->FindPropertyByName(FName(L"ReceivingActor", FNAME_Find)) : nullptr;
    return ContextInfo && ReceivingActor && ContextInfo->IsA(ContextClass) ? *ReceivingActor->ContainerPtrToValuePtr<AActor*>(ContextInfo) : nullptr;
}

// A UFortInteractContextInfo member's address (null without the member).
template <typename T>
static const T* ContextMember(UObject* ContextInfo, const wchar_t* Name)
{
    UProperty* const Property = ContextInfo ? ContextInfo->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    return Property ? Property->ContainerPtrToValuePtr<T>(ContextInfo) : nullptr;
}

// The interaction a player's AFortPlayerController::ServerAttemptInteract builds from the same UFortInteractContextInfo:
// IT_LongPress for a held one (RequiredDuration > 0), else IT_Simple; the context's component and point.
static bool ServerAttemptInteract(ABuildingActor* ReceivingActor, AFortPawn* InteractingPawn, UObject* ContextInfo)
{
    const float* const RequiredDuration = ContextMember<float>(ContextInfo, L"RequiredDuration");
    UObject* const* const InteractComponent = ContextMember<UObject*>(ContextInfo, L"InteractComponent");
    return ReceivingActor->ServerOnAttemptInteract(InteractingPawn, RequiredDuration && *RequiredDuration > 0.0f, InteractComponent ? *InteractComponent : nullptr, ContextMember<FVector>(ContextInfo, L"InteractPoint"));
}
#endif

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
            UE_LOG(LogAthenaAI, Log, TEXT("Phoebe: %s searches %s%s"), *Bot->GetName(), *Target->GetName(), bLoot ? L"" : L" (nothing came out: already searched)");
        }
    }
    else if (UClass* const SupplyDropClass = AFortAthenaSupplyDrop::StaticClass(); SupplyDropClass && reinterpret_cast<UObject*>(Target)->IsA(SupplyDropClass))
    {
        // A supply drop (or Supply Llama) is no container: the player's interaction opens it through the drop's
        // ABuildingActor interact, BlueprintOnInteract -> OpenSupplyDrop (which ignores an already opened drop).
        static int32_t SupplyDrops = 0;
        const bool bOpened = ServerAttemptInteract(reinterpret_cast<ABuildingActor*>(Target), BotPawn, Bot->InteractContextInfo);
        if (SupplyDrops < 8)
        {
            ++SupplyDrops;
            UE_LOG(LogAthenaAI, Log, TEXT("Phoebe: %s opens supply drop %s%s"), *Bot->GetName(), *Target->GetName(), bOpened ? L"" : L" (the drop refused the interaction)");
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
                UE_LOG(LogAthenaAI, Log, TEXT("Phoebe: %s reached %s, %s"), *Bot->GetName(), *Target->GetName(), InventoryOwner ? L"already picked up" : L"but the bot is no inventory owner");
            }
            return ContinueObserving;
        }
        // A Shadow of Midas' Revenge (14.40) feeds on it, as a player's does (AFortPlayerPawn::ServerHandlePickup): its loot
        // evaluator (UFortAthenaAIBotEvaluator_Loot_ArsenicCore, 0x13B76A0) picks what to go to by rarity and its own health.
        // Taken, a gun put the claws out of their slot (the ghosts' InventorySlotPreference ranks it higher) and onto the ground,
        // where each was a white square on the map (AGID_ArsenicCore_Wasabi_Claws' MiniMapIconBrush has no image).
        if (UFortControllerComponent_ConsumePickups::TryConsumePickup(Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(BotPawn)), Pickup))
        {
            return ContinueObserving;
        }
        static int32_t Given = 0;
        if (Given < 8)
        {
            ++Given;
            UE_LOG(LogAthenaAI, Log, TEXT("Phoebe: %s reached %s and takes it"), *Bot->GetName(), *Target->GetName());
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
