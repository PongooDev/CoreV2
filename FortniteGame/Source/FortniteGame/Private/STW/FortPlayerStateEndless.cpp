#include "pch.h"
#include "STW/FortPlayerStateEndless.h"
#include "Finder.h"
#include "Logging/LogMacros.h"
#include "Math/Vector.h"
#include "Natives.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);

void AFortPlayerStateEndless::AddBluGloActivityScoreForPlayer(const FVector& BurnerLocation)
{
#if WITH_SERVER_CODE
    // Best guess: the body is gone from every build. BluGloActivityScore is the class's one own member, and nothing else in
    // 15.10 counts the BluGloActivity stat. ModifyStat (15.10 0x2CA98E0) adds the score and shows it at BurnerLocation.
    if (Role != ROLE_Authority)
    {
        return;
    }
    ModifyStat(EFortReplicatedStat::GetBluGloActivity(), 1, BluGloActivityScore, BurnerLocation);
#endif
}

DEFINE_FUNCTION(AFortPlayerStateEndless::execAddBluGloActivityScoreForPlayer)
{
    P_GET_STRUCT(FVector, Z_Param_BurnerLocation);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerStateEndless*>(Context)->AddBluGloActivityScoreForPlayer(Z_Param_BurnerLocation);
    P_NATIVE_END;
}

void AFortPlayerStateEndless::HookNatives()
{
    if (!StaticClass() || !Member_BluGloActivityScore.IsAvailable() || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    // 15.10's exec (0x3359A70) is shared with AFortPlayerController::SetClientPawnNewRotation, so the function gets its own.
    UFunction* const Function = FindStaticFunction_AddBluGloActivityScoreForPlayer();
    if (!Function || (!Finder::ExecRunsStub(Function) && !Finder::StrippedBodyCall(Function, &Finder::IsStubFunction)))
    {
        return;
    }
    Function->SetNativeFunc(&execAddBluGloActivityScoreForPlayer);
    UE_LOG(LogFort, Log, TEXT("Hook AFortPlayerStateEndless::AddBluGloActivityScoreForPlayer: native"));
}
