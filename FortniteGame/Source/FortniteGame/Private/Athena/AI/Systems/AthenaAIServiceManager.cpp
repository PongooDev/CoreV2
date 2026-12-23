#include "pch.h"
#include "Athena/AI/Systems/AthenaAIServiceManager.h"
#include "Athena/AI/AthenaAISystem.h"
#include "Engine/World.h"
#include "UObject/Class.h"

UAthenaAIServiceManager* UAthenaAIServiceManager::GetCurrent(UWorld* World)
{
    if (!StaticClass() || !Member_AIServices.IsAvailable() || !UAthenaAISystem::HasAIServiceManager())
    {
        return nullptr;
    }
    UAthenaAISystem* const System = UAthenaAISystem::Get(World);
    return System ? static_cast<UAthenaAIServiceManager*>(System->AIServiceManager) : nullptr;
}

UAthenaAIService* UAthenaAIServiceManager::GetAIService(const UClass* Class) const
{
    const TArray<UAthenaAIService*>& Services = AIServices;
    for (UAthenaAIService* const Service : Services)
    {
        if (Class && Service && Service->IsA(Class))
        {
            return Service;
        }
    }
    return nullptr;
}
