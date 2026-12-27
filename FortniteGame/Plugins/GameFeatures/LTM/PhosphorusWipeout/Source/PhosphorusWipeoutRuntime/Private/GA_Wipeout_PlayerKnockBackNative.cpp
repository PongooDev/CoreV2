#include "pch.h"
#include "GA_Wipeout_PlayerKnockBackNative.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogPhosphorusWipeout, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogPhosphorusWipeout)

void AFortAthenaMutator_PhosphorusWipeout::SaveKnockBackData(AActor* Pawn, float KnockBackMultiplier)
{
#if WITH_SERVER_CODE
    TStructArray<FPhosphorusWipeoutKnockBackData>& AllData = AllPlayersKnockBackData;
    int32_t Found = -1;
    for (int32_t Index = AllData.Num() - 1; Index >= 0; --Index)
    {
        AActor* const Known = AllData[Index].Pawn;
        if (Known == Pawn)
        {
            Found = Index;
        }
        else if (!Known)
        {
            // Its pawn is gone.
            AllData.RemoveAt(Index);
            Found = Found > Index ? Found - 1 : Found;
        }
    }
    FPhosphorusWipeoutKnockBackData& Data = Found >= 0 ? AllData[Found] : AllData.AddDefaulted();
    Data.Pawn = Pawn;
    Data.KnockBackMultiplier = KnockBackMultiplier;
    ForceNetUpdate();
    UE_LOG(LogPhosphorusWipeout, Log, TEXT("Shockwave: %s flies %.2f times as far"), *Pawn->GetName(), KnockBackMultiplier);
#endif
}

// (const FPhosphorusWipeoutKnockBackData&): only the ability's Blueprint calls it, on the server and the clients.
DEFINE_FUNCTION(UGA_Wipeout_PlayerKnockBackNative::execSaveKnockBackData)
{
    struct FKnockBackData
    {
        AActor* Pawn;
        float KnockBackMultiplier;
    };
    P_GET_STRUCT(FKnockBackData, KnockBackData);
    P_FINISH;
    P_NATIVE_BEGIN;
    if (KnockBackData.Pawn && KnockBackData.Pawn->Role == ROLE_Authority)
    {
        const TArray<AActor*> Mutators = UGameplayStatics::GetAllActorsOfClass(KnockBackData.Pawn, AFortAthenaMutator_PhosphorusWipeout::StaticClass());
        if (Mutators.Num() > 0)
        {
            reinterpret_cast<AFortAthenaMutator_PhosphorusWipeout*>(Mutators[0])->SaveKnockBackData(KnockBackData.Pawn, KnockBackData.KnockBackMultiplier);
        }
    }
    P_NATIVE_END;
}

void UGA_Wipeout_PlayerKnockBackNative::HookNatives()
{
#if WITH_SERVER_CODE
    // 15.10's exec (0xFA1630) steps its parameter and calls the shared empty function.
    UFunction* const Function = AFortAthenaMutator_PhosphorusWipeout::IsAvailable() && StaticClass() ? FindStaticFunction_SaveKnockBackData() : nullptr;
    if (Function && Function->NumParms == 1 && Finder::ExecRunsStub(Function) && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        Function->SetNativeFunc(&execSaveKnockBackData);
        UE_LOG(LogPhosphorusWipeout, Log, TEXT("Finder: UGA_Wipeout_PlayerKnockBackNative::SaveKnockBackData is stripped, restored"));
    }
#endif
}
