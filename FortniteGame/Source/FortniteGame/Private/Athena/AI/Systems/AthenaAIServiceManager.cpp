#include "pch.h"
#include "Athena/AI/Systems/AthenaAIServiceManager.h"
#include "Athena/AI/AthenaAISystem.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Natives.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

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

bool UAthenaAIServiceManager::StartServices(UObject& Settings)
{
#if WITH_SERVER_CODE
    UProperty* const Property = Settings.GetClass()->FindPropertyByName(FName(L"AIServices", FNAME_Find));
    const TArray<UClass*>* const Classes = Property ? Property->ContainerPtrToValuePtr<TArray<UClass*>>(&Settings) : nullptr;
    const TArray<UAthenaAIService*>& Services = AIServices;
    if (!Classes || Classes->Num() == 0 || Services.Num() > 0 || !Finder::ResolveAthenaAIServiceManagerLive())
    {
        return false;
    }
    Natives::UAthenaAIServiceManager_CreateServices(this, Classes);
    Natives::UAthenaAIServiceManager_InitializeServices(this);
    return Services.Num() > 0;
#else
    return false;
#endif
}
