#include "pch.h"
#include "Pawns/FortMovementComp_GroundSpline.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/GameStateBase.h"
#include "Log.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/StructOnScope.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortGroundSpline, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortGroundSpline)

void UFortMovementComp_GroundSpline::SetTargetSpeeds(const FGroundSplineSpeedData& NewTargetSpeeds)
{
#if WITH_SERVER_CODE
    // 12.30 (CL-12624643) 0x20259B0, which 12.40 strips: on authority only, and only once the world has a game state.
    AActor* Owner = GetOwner();
    if (!Owner || static_cast<ENetRole>(Owner->Role) != ROLE_Authority)
    {
        return;
    }
    UWorld* World = GetWorld();
    AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
    if (!GameState)
    {
        return;
    }
    FGroundSplineSpeedData& Speeds = TargetSpeeds;
    FGroundSplineSpeedData::StaticStruct()->CopyScriptStruct(&Speeds, &NewTargetSpeeds);
    Speeds.Timestamp = GameState->GetServerWorldTimeSeconds();
#endif
}

void UFortMovementComp_GroundSpline::SetSpline(UObject* NewTravelSpline, float NewDistanceOnSpline)
{
    UFunction* const Function = FindStaticFunction_SetSpline();
    if (!Function)
    {
        return;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"NewTravelSpline", NewTravelSpline);
    Params.Set(L"NewDistanceOnSpline", NewDistanceOnSpline);
    Params.Call(this);
}

DEFINE_FUNCTION(UFortMovementComp_GroundSpline::execSetTargetSpeeds)
{
    FStructOnScope Z_Param_NewTargetSpeeds(FGroundSplineSpeedData::StaticStruct());
    P_STACK.StepCompiledIn<UStructProperty>(Z_Param_NewTargetSpeeds.GetStructMemory());
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortMovementComp_GroundSpline*>(Context)->SetTargetSpeeds(*reinterpret_cast<const FGroundSplineSpeedData*>(Z_Param_NewTargetSpeeds.GetStructMemory()));
    P_NATIVE_END;
}

void UFortMovementComp_GroundSpline::HookNatives()
{
    // 12.40 (CL-12837456) strips SetTargetSpeeds: 12.41's exec (CL-12905909 0x2942BC0) steps the parameter and calls the
    // shared empty function (0x660750) where 12.30's (0x28F4BF0) called the body, so Ride the Lightning's vehicles never
    // got their speeds. Builds before 12.21's SDK may have no such class; intact builds keep their own.
    UFunction* Function = FindStaticFunction_SetTargetSpeeds();
    if (!Function || !FGroundSplineSpeedData::StaticStruct() || !Member_TargetSpeeds.IsAvailable())
    {
        return;
    }
    if (!Finder::StrippedBodyCall(Function, &Finder::IsStubFunction))
    {
        UE_LOG(LogFortGroundSpline, Log, TEXT("Finder: UFortMovementComp_GroundSpline::SetTargetSpeeds has no stripped body in this build, left alone"));
        return;
    }
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        UE_LOG(LogFortGroundSpline, Error, TEXT("Finder: FFrame::Step not found, UFortMovementComp_GroundSpline::SetTargetSpeeds isn't restored"));
        return;
    }
    Function->SetNativeFunc(&execSetTargetSpeeds);
    UE_LOG(LogFortGroundSpline, Log, TEXT("Hook UFortMovementComp_GroundSpline::SetTargetSpeeds: native"));
}
