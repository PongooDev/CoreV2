#pragma once

#include "Reflection.h"
#include "UObject/Object.h"

// Where the Mandalorian's spawn query (EQS_Vendetta_AISpawning_MasterHunter) looks around: the player he comes for.
class UEnvQueryContext_VendettaLeadingPlayerLocation : public UObject
{
    DefineUnrealClass(UEnvQueryContext_VendettaLeadingPlayerLocation, VendettaRuntime)

public:
    static void HookVTables();

private:
    void ProvideContext(void* QueryInstance, void* ContextData) const;
    static void ProvideContextHK(UEnvQueryContext_VendettaLeadingPlayerLocation* This, void* QueryInstance, void* ContextData);
};
