#pragma once

#include "Reflection.h"
#include "Templates/Function.h"
#include "UObject/Object.h"

class UCurveFloat;

// The slow motion at the end of a mutator's round (12.x's Operation: Payload, 13.40's Knockout, 15.10's Shockwave): the
// world's time dilation follows a curve. 15.10 keeps the way back to normal time alone (BeginDestroy, 0x2219B60 and
// 0x2221D60); StartTimeDilation, TickTimeDilation and EndTimeDilation are 21.40's (0x14924B780, 0x14924CD10).
class UFortAthenaCustomTimeDilationManager : public UObject
{
    DefineUnrealClass(UFortAthenaCustomTimeDilationManager, FortniteGame)

public:
    DefineUProperty(const UCurveFloat*, TimeDilationCurve)

    static bool IsAvailable();

    // Core's: Epic's writes of the mutators' TimeDilationManager are stripped. Null where the build lacks something.
    static UFortAthenaCustomTimeDilationManager* FindOrCreate(UObject* Mutator, UFortAthenaCustomTimeDilationManager*& Manager);

    // The curve is stretched over Duration real seconds; 0 leaves it its own length. OnTimeDilationEnded is Core's
    // parameter, for 21.40's OnTimeDilationEndedDelegate, which 15.10's class has no member for. False if nothing starts.
    bool StartTimeDilation(const UCurveFloat* Curve, float Duration, TFunction<void()> OnTimeDilationEnded);
    void EndTimeDilation();

private:
    // 21.40's names, not reflected. 15.10's EndTimeDilation clears the same four right after the curve.
    struct FTimeDilationState
    {
        float TimeDilationDuration;
        float TimeDilationStartTime;
        float TimeDilationCurveMinTime;
        float NormalizeMultiplier;
    };
    FTimeDilationState& GetState() const;

    void TickTimeDilation();
};
