#include "pch.h"
#include "Player/FortControllerComponent_SpecialEvent.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/Mutators/FortAthenaMutator_SpecialEvent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogSpecialEventComponent, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogSpecialEventComponent)

void UFortControllerComponent_SpecialEvent::ServerHandleSpecialClientEvent_Implementation(const FGameplayTag& EventTag, int32_t Count)
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_SpecialEvent* const Mutator = SpecialEventMutator.Get();
    AActor* const Owner = GetOwner();
    UWorld* const World = Owner ? Owner->GetWorld() : nullptr;
    if (!Mutator || !World)
    {
        return;
    }
    FSpecialClientEvent ClientEvent;
    ClientEvent.PlayerController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Owner));
    ClientEvent.TimeSeconds = World->GetTimeSeconds();
    ClientEvent.EventTag = FPackedName(EventTag.TagName);
    ClientEvent.Count = Count;
    UE_LOG(LogSpecialEventComponent, Log, TEXT("[UFortControllerComponent_SpecialEvent::ServerHandleSpecialClientEvent] %s: %s %d"), *Owner->GetName(),
        *EventTag.TagName.ToString(), Count);
    Mutator->HandleSpecialClientEvent(ClientEvent);
#endif
}

void UFortControllerComponent_SpecialEvent::ServerHandleSpecialClientEvent_ImplementationHK(UFortControllerComponent_SpecialEvent* This, const FGameplayTag& EventTag, int32_t Count)
{
    This->ServerHandleSpecialClientEvent_Implementation(EventTag, Count);
}

void UFortControllerComponent_SpecialEvent::HookVTables()
{
#if WITH_SERVER_CODE
    if (!StaticClass() || !Member_SpecialEventMutator.IsAvailable() || !AFortAthenaMutator_SpecialEvent::HasSpecialClientEvent())
    {
        return;
    }
    UObject* const Default = StaticClass()->GetDefaultObject();
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const int32_t Index = Finder::ImplementationIndex(FindStaticFunction_ServerHandleSpecialClientEvent());
    if (!VTable || Index < 0)
    {
        UE_LOG(LogSpecialEventComponent, Warning, TEXT("Finder: UFortControllerComponent_SpecialEvent::ServerHandleSpecialClientEvent_Implementation's slot not found"));
        return;
    }
    if (Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])))
    {
        Hooks::SwapVTable(L"UFortControllerComponent_SpecialEvent::ServerHandleSpecialClientEvent_Implementation", VTable, Index,
            reinterpret_cast<void*>(&ServerHandleSpecialClientEvent_ImplementationHK));
    }
#endif
}
