#include "pch.h"
#include "FortCheatManager_Vendetta.h"
#include "Finder.h"
#include "FortAthenaMutator_Vendetta.h"
#include "GameFramework/Pawn.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Natives.h"
#include "Player/FortCheatManager.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"
#include "Templates/Tuple.h"

DEFINE_LOG_CATEGORY_STATIC(LogVendettaCheat, Log, All);

AFortPlayerController* UFortCheatManager_Vendetta::GetPlayerController() const
{
    const UFortCheatManager* const CheatManager = Cast<UFortCheatManager>(GetOuter());
    return CheatManager ? CheatManager->GetPlayerController() : nullptr;
}

// To the player who typed the command, as UFortCheatManager's.
void UFortCheatManager_Vendetta::Reply(const FString& Message) const
{
    AFortPlayerController* const PlayerController = UFortCheatManager::ReplyTo ? UFortCheatManager::ReplyTo : GetPlayerController();
    UE_LOG(LogVendettaCheat, Log, TEXT("%s: %s"), *GetNameSafe(PlayerController), *Message);
    if (PlayerController)
    {
        PlayerController->ClientMessage(Message);
    }
}

static AFortAthenaMutator_Vendetta* MutatorOf(const AFortPlayerController* PlayerController)
{
    return PlayerController ? AFortAthenaMutator_Vendetta::GetCurrent(PlayerController->GetWorld()) : nullptr;
}

void UFortCheatManager_Vendetta::SpawnAI(UClass* SpawnerData, float Distance) const
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = GetPlayerController();
    AFortAthenaMutator_Vendetta* const Mutator = MutatorOf(PlayerController);
    APawn* const Pawn = PlayerController ? static_cast<APawn*>(PlayerController->Pawn) : nullptr;
    if (!Mutator || !Pawn || !SpawnerData)
    {
        Reply(TEXT("Mando's Bounty isn't on, or you have no pawn"));
        return;
    }
    const FTransform Transform = Pawn->GetTransform();
    const FVector Forward = Transform.Rotation.Rotator().Vector();
    const FVector Location = Transform.GetLocation() + FVector(Forward.X, Forward.Y, 0.0f) * (Distance > 0.0f ? Distance : 1000.0f);
    Reply(Mutator->SpawnHunterAI(SpawnerData, Location) ? TEXT("The hunter is in") : TEXT("The hunter couldn't be spawned"));
#endif
}

void UFortCheatManager_Vendetta::VendettaSpawnCloserAI(float Distance)
{
    AFortAthenaMutator_Vendetta* const Mutator = MutatorOf(GetPlayerController());
    SpawnAI(Mutator ? static_cast<UClass*>(Mutator->CloserAISpawnerData) : nullptr, Distance);
}

void UFortCheatManager_Vendetta::VendettaSpawnSniperAI(float Distance)
{
    AFortAthenaMutator_Vendetta* const Mutator = MutatorOf(GetPlayerController());
    SpawnAI(Mutator ? static_cast<UClass*>(Mutator->SniperAISpawnerData) : nullptr, Distance);
}

void UFortCheatManager_Vendetta::VendettaSpawnTankAI(float Distance)
{
    AFortAthenaMutator_Vendetta* const Mutator = MutatorOf(GetPlayerController());
    SpawnAI(Mutator ? static_cast<UClass*>(Mutator->TankAISpawnerData) : nullptr, Distance);
}

void UFortCheatManager_Vendetta::VendettaSpawnMasterAI(float Distance)
{
    AFortAthenaMutator_Vendetta* const Mutator = MutatorOf(GetPlayerController());
    SpawnAI(Mutator ? static_cast<UClass*>(Mutator->MasterHunterAISpawnerData) : nullptr, Distance);
}

// The clients' OnReps show or hide them.
void UFortCheatManager_Vendetta::VendettaSetPuckValueVisibility(bool bVisible)
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_Vendetta* const Mutator = AFortAthenaMutator_Vendetta::HasCheatMembers() ? MutatorOf(GetPlayerController()) : nullptr;
    if (Mutator)
    {
        Mutator->bCheatPuckValueVisible = bVisible;
        Mutator->ForceNetUpdate();
    }
    Reply(Mutator ? TEXT("Done") : TEXT("Mando's Bounty isn't on"));
#endif
}

void UFortCheatManager_Vendetta::VendettaSetPlacementEffectVisibility(bool bVisible)
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_Vendetta* const Mutator = AFortAthenaMutator_Vendetta::HasCheatMembers() ? MutatorOf(GetPlayerController()) : nullptr;
    if (Mutator)
    {
        Mutator->bCheatPlacementEffectVisible = bVisible;
        Mutator->ForceNetUpdate();
    }
    Reply(Mutator ? TEXT("Done") : TEXT("Mando's Bounty isn't on"));
#endif
}

DEFINE_FUNCTION(UFortCheatManager_Vendetta::execVendettaSpawnCloserAI)
{
    P_GET_PROPERTY(UFloatProperty, Distance);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager_Vendetta*>(Context)->VendettaSpawnCloserAI(Distance);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager_Vendetta::execVendettaSpawnSniperAI)
{
    P_GET_PROPERTY(UFloatProperty, Distance);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager_Vendetta*>(Context)->VendettaSpawnSniperAI(Distance);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager_Vendetta::execVendettaSpawnTankAI)
{
    P_GET_PROPERTY(UFloatProperty, Distance);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager_Vendetta*>(Context)->VendettaSpawnTankAI(Distance);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager_Vendetta::execVendettaSpawnMasterAI)
{
    P_GET_PROPERTY(UFloatProperty, Distance);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager_Vendetta*>(Context)->VendettaSpawnMasterAI(Distance);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager_Vendetta::execVendettaSetPuckValueVisibility)
{
    P_GET_UBOOL(bVisible);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager_Vendetta*>(Context)->VendettaSetPuckValueVisibility(bVisible);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortCheatManager_Vendetta::execVendettaSetPlacementEffectVisibility)
{
    P_GET_UBOOL(bVisible);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortCheatManager_Vendetta*>(Context)->VendettaSetPlacementEffectVisibility(bVisible);
    P_NATIVE_END;
}

void UFortCheatManager_Vendetta::HookNatives()
{
    if (!StaticClass() || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    // Each UFunction gets its own native: the execs are shared.
    for (const auto& [Function, Native, Name] : {
             MakeTuple(FindStaticFunction_VendettaSpawnCloserAI(), &execVendettaSpawnCloserAI, L"UFortCheatManager_Vendetta::VendettaSpawnCloserAI"),
             MakeTuple(FindStaticFunction_VendettaSpawnSniperAI(), &execVendettaSpawnSniperAI, L"UFortCheatManager_Vendetta::VendettaSpawnSniperAI"),
             MakeTuple(FindStaticFunction_VendettaSpawnTankAI(), &execVendettaSpawnTankAI, L"UFortCheatManager_Vendetta::VendettaSpawnTankAI"),
             MakeTuple(FindStaticFunction_VendettaSpawnMasterAI(), &execVendettaSpawnMasterAI, L"UFortCheatManager_Vendetta::VendettaSpawnMasterAI"),
             MakeTuple(FindStaticFunction_VendettaSetPuckValueVisibility(), &execVendettaSetPuckValueVisibility, L"UFortCheatManager_Vendetta::VendettaSetPuckValueVisibility"),
             MakeTuple(FindStaticFunction_VendettaSetPlacementEffectVisibility(), &execVendettaSetPlacementEffectVisibility, L"UFortCheatManager_Vendetta::VendettaSetPlacementEffectVisibility"),
         })
    {
        if (Function)
        {
            Function->SetNativeFunc(Native);
            UE_LOG(LogVendettaCheat, Log, TEXT("Hook %s: native"), Name);
        }
    }
}
