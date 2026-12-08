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
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"

#include <cstring>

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

    // A UFortInteractContextInfo member's address (null without the member).
    template <typename T>
    const T* ContextMember(UObject* ContextInfo, const wchar_t* Name)
    {
        UProperty* const Property = ContextInfo ? ContextInfo->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
        return Property ? Property->ContainerPtrToValuePtr<T>(ContextInfo) : nullptr;
    }

    // The actor's IFortInteractInterface::ServerOnAttemptInteract(const FInteractionType&), with the FInteractionType a
    // player's AFortPlayerController::ServerAttemptInteract builds from the same UFortInteractContextInfo: IT_LongPress
    // for a held interaction (RequiredDuration > 0), else IT_Simple; the pawn; the context's component and point. 11.20's
    // ABuildingActor implementation (0x1583200, interface slot 7) runs CanInteract (0x155DD20: an IT_Simple on an actor
    // whose interaction time is above 0 is refused) and then BlueprintOnInteract(Pawn). Both read the pawn from the
    // unreflected weak pointer just before InteractComponent (+0x14 on 11.20, after RequestingPlayerController), so it
    // goes there too. RequestingPlayerController stays null: a bot has no player controller.
    bool ServerAttemptInteract(AActor* ReceivingActor, AFortPawn* InteractingPawn, UObject* ContextInfo)
    {
        constexpr uint8_t InteractSimple = 1;
        constexpr uint8_t InteractLongPress = 2;
        static UClass* const InteractInterface = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortInteractInterface");
        static UScriptStruct* const InteractionStruct = []() -> UScriptStruct*
        {
            UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortInteractInterface:ServerOnAttemptInteract");
            UProperty* const Param = Function ? Function->FindPropertyByName(FName(L"InteractType", FNAME_Find)) : nullptr;
            return Param && Param->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty) ? static_cast<UStructProperty*>(Param)->Struct : nullptr;
        }();
        const auto Offset = [](const wchar_t* Name)
        {
            UProperty* const Member = InteractionStruct ? InteractionStruct->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
            return Member ? Member->GetOffset_ForInternal() : -1;
        };
        static const int32_t Size = InteractionStruct ? InteractionStruct->GetStructureSize() : -1;
        static const int32_t TypeOffset = Offset(L"InteractionType");
        static const int32_t PawnOffset = Offset(L"RequestingPawn");
        static const int32_t ControllerOffset = Offset(L"RequestingPlayerController");
        static const int32_t ComponentOffset = Offset(L"InteractComponent");
        static const int32_t PointOffset = Offset(L"InteractPoint");
        if (!InteractInterface || Size <= 0 || Size > 0x80 || TypeOffset < 0 || PawnOffset < 0 || ComponentOffset < 0 || !Natives::UObject_GetInterfaceAddress
            || !Finder::ResolveServerOnAttemptInteractLive())
        {
            return false;
        }
        void* const Interface = Natives::UObject_GetInterfaceAddress(reinterpret_cast<UObject*>(ReceivingActor), InteractInterface);
        if (!Interface)
        {
            return false;
        }

        const float* const RequiredDuration = ContextMember<float>(ContextInfo, L"RequiredDuration");
        UObject* const* const InteractComponent = ContextMember<UObject*>(ContextInfo, L"InteractComponent");
        const FVector* const InteractPoint = ContextMember<FVector>(ContextInfo, L"InteractPoint");

        alignas(8) uint8_t InteractType[0x80] = {};
        InteractType[TypeOffset] = RequiredDuration && *RequiredDuration > 0.0f ? InteractLongPress : InteractSimple;
        const FWeakObjectPtr Pawn(reinterpret_cast<UObject*>(InteractingPawn));
        FMemory::Memcpy(InteractType + PawnOffset, &Pawn, sizeof(Pawn));
        const int32_t UnreflectedPawnOffset = ComponentOffset - static_cast<int32_t>(sizeof(Pawn));
        const int32_t AfterReflectedPawn = (ControllerOffset > PawnOffset ? ControllerOffset : PawnOffset) + static_cast<int32_t>(sizeof(Pawn));
        if (UnreflectedPawnOffset >= AfterReflectedPawn)
        {
            FMemory::Memcpy(InteractType + UnreflectedPawnOffset, &Pawn, sizeof(Pawn));
        }
        const FWeakObjectPtr Component(InteractComponent ? *InteractComponent : nullptr);
        FMemory::Memcpy(InteractType + ComponentOffset, &Component, sizeof(Component));
        if (PointOffset >= 0 && InteractPoint)
        {
            FMemory::Memcpy(InteractType + PointOffset, InteractPoint, sizeof(FVector));
        }

        using FServerOnAttemptInteract = bool (*)(void* This, const void* InteractType);
        void** const VTable = *static_cast<void***>(Interface);
        return reinterpret_cast<FServerOnAttemptInteract>(VTable[Natives::IFortInteractInterface_ServerOnAttemptInteractIndex])(Interface, InteractType);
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
    else if (UClass* const SupplyDropClass = AFortAthenaSupplyDrop::StaticClass(); SupplyDropClass && reinterpret_cast<UObject*>(Target)->IsA(SupplyDropClass))
    {
        // A supply drop (or Supply Llama) is no container: the player's interaction opens it through the drop's
        // ABuildingActor interact, BlueprintOnInteract -> OpenSupplyDrop (which ignores an already opened drop).
        static int32_t SupplyDrops = 0;
        const bool bOpened = ServerAttemptInteract(Target, BotPawn, Bot->InteractContextInfo);
        if (SupplyDrops < 8)
        {
            ++SupplyDrops;
            Log::Info(L"Phoebe: {} opens supply drop {}{}", Bot->GetName().ToStdString(), Target->GetName().ToStdString(), bOpened ? L"" : L" (the drop refused the interaction)");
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
