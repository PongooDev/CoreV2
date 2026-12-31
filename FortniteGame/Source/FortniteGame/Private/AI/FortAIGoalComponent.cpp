#include "pch.h"
#include "AI/FortAIGoalManager.h"
#include "Finder.h"
#include "Hooks.h"
#include "Natives.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortAI, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortAI)

// 15.50 0x204B020 and 0x2059840; 16.00 (CL-15685441) keeps one body for both, 0x40A3940, that only gets the world.
void UAIGoalComponent::RegisterForGoalDetection()
{
#if WITH_SERVER_CODE
    if (AFortAIGoalManager* const GoalManager = AFortAIGoalManager::GetCurrent(this))
    {
        GoalManager->RegisterGoalComponent(this);
    }
#endif
}

void UAIGoalComponent::UnregisterForGoalDetection()
{
#if WITH_SERVER_CODE
    if (AFortAIGoalManager* const GoalManager = AFortAIGoalManager::GetCurrent(this))
    {
        GoalManager->UnregisterGoalComponent(this);
    }
#endif
}

void UAIGoalComponent::RegisterForGoalDetectionHK(UAIGoalComponent* This)
{
    This->RegisterForGoalDetection();
}

void UAIGoalComponent::UnregisterForGoalDetectionHK(UAIGoalComponent* This)
{
    This->UnregisterForGoalDetection();
}

// 15.50 0x20391A0: leaves the goal manager, then UActorComponent's.
void UAIGoalComponent::EndPlayHK(UAIGoalComponent* This, EEndPlayReason::Type EndPlayReason)
{
    This->UnregisterForGoalDetection();
    EndPlayOG(This, EndPlayReason);
}

void UAIGoalComponent::HookVTables()
{
#if WITH_SERVER_CODE
    if (!AFortAIGoalManager::IsFolded())
    {
        return;
    }
    UObject* const Default = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const int32_t RegisterIndex = Natives::UAIGoalComponent_RegisterForGoalDetectionIndex;
    const int32_t EndPlayIndex = Natives::UAIGoalComponent_EndPlayIndex;
    if (!VTable || RegisterIndex < 0 || EndPlayIndex < 0)
    {
        UE_LOG(LogFortAI, Error, TEXT("Finder: UAIGoalComponent's registration with the goal manager isn't found (slots 0x%X, 0x%X), no AI takes goals"), RegisterIndex, EndPlayIndex);
        return;
    }
    void* const Register = VTable[RegisterIndex];
    void* const EndPlay = VTable[EndPlayIndex];
    EndPlayOG = reinterpret_cast<decltype(EndPlayOG)>(EndPlay);
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UObject* const ClassDefault = (*It)->IsChildOf(StaticClass()) ? (*It)->GetDefaultObject(false) : nullptr;
        void** const ClassVTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (!ClassVTable || ClassVTable[RegisterIndex] != Register || ClassVTable[RegisterIndex + 1] != Register || ClassVTable[EndPlayIndex] != EndPlay)
        {
            continue;
        }
        Hooks::SwapVTable(L"UAIGoalComponent::RegisterForGoalDetection", ClassVTable, RegisterIndex, reinterpret_cast<void*>(&RegisterForGoalDetectionHK));
        Hooks::SwapVTable(L"UAIGoalComponent::UnregisterForGoalDetection", ClassVTable, RegisterIndex + 1, reinterpret_cast<void*>(&UnregisterForGoalDetectionHK));
        Hooks::SwapVTable(L"UAIGoalComponent::EndPlay", ClassVTable, EndPlayIndex, reinterpret_cast<void*>(&EndPlayHK));
    }
#endif
}
