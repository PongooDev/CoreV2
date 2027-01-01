#include "pch.h"
#include "AI/FortQueryTests.h"
#include "AI/FortAIDirector.h"
#include "AI/FortAIGoalManager.h"
#include "AI/FortQueryContexts.h"
#include "Building/BuildingSMActor.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "FortTeamInfo.h"
#include "HAL/PlatformTime.h"
#include "Hooks.h"
#include "Math/Vector.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Pawns/FortAIPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

#include <cfloat>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortAI, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortAI)

// FEnvQueryInstance::ItemIterator as the build's constructor fills it (16.00 0x60A8360).
struct FEnvQueryItemIterator
{
    uint8_t* Instance;
    int32_t CurrentItem;
    double Deadline;
    float ItemScore;
    uint16_t NumPassedForItem;
    uint16_t NumTestsForItem;
    // EEnvTestFilterOperator and EEnvTestScoreOperator.
    uint8_t CachedFilterOp;
    uint8_t CachedScoreOp;
    uint8_t bPassed : 1;
    uint8_t bForced : 1;
    uint8_t bIsFiltering : 1;
    uint8_t Rest[0x35];

    FEnvQueryItemIterator(const UEnvQueryTest* Test, uint8_t* QueryInstance)
    {
        FMemory::Memzero(this, sizeof(*this));
        Natives::FEnvQueryItemIterator_Construct(this, Test, QueryInstance);
    }

    explicit operator bool() const
    {
        // The Items array comes first. The build's clock is this much ahead (FWindowsPlatformTime::Seconds).
        constexpr double PlatformSecondsOffset = 16777216.0;
        return CurrentItem < *reinterpret_cast<const int32_t*>(Instance + sizeof(void*)) && !(Instance[Natives::FEnvQueryInstance_bFoundSingleResult] & 1)
            && (Deadline < 0.0 || FPlatformTime::Seconds() + PlatformSecondsOffset < Deadline);
    }

    FEnvQueryItemIterator& operator++()
    {
        Natives::FEnvQueryItemIterator_Increment(this);
        return *this;
    }

    // Where the test goes on after a time slice, after the last item.
    void StoreProgress() const { *reinterpret_cast<int32_t*>(Instance + Natives::FEnvQueryInstance_CurrentTestStartingItem) = CurrentItem; }

    // ForceItemState(Passed, UEnvQueryTypes::SkippedItemValue).
    void Skip()
    {
        bPassed = 1;
        bForced = 1;
        ItemScore = -FLT_MAX;
    }

    void SetScore(uint8_t TestPurpose, uint8_t FilterType, bool bScore, bool bExpected) { Natives::FEnvQueryItemIterator_SetScoreBool(this, TestPurpose, FilterType, bScore, bExpected); }

    // The float one (15.21 0x1E15ED0), which 16.00 has inlined.
    void SetScore(uint8_t TestPurpose, uint8_t FilterType, float Score, float Min, float Max)
    {
        if (bForced)
        {
            return;
        }
        // EEnvTestPurpose::Score; EEnvTestFilterType::Match fails a float.
        const bool bItemPassed = TestPurpose == 1 || (FilterType == 0 && Score >= Min) || (FilterType == 1 && Score <= Max) || (FilterType == 2 && Score >= Min && Score <= Max);
        if (bItemPassed)
        {
            switch (CachedScoreOp)
            {
            case 0:
                ItemScore += Score;
                break;
            case 1:
                ItemScore = NumPassedForItem == 0 || Score < ItemScore ? Score : ItemScore;
                break;
            case 2:
                ItemScore = NumPassedForItem == 0 || Score > ItemScore ? Score : ItemScore;
                break;
            case 3:
                ItemScore *= Score;
                break;
            default:
                break;
            }
            ++NumPassedForItem;
        }
        ++NumTestsForItem;
    }
};
static_assert(offsetof(FEnvQueryItemIterator, Deadline) == 0x10);
static_assert(offsetof(FEnvQueryItemIterator, CachedScoreOp) == 0x21);
static_assert(sizeof(FEnvQueryItemIterator) == 0x58);

static UObject* QueryOwnerOf(const uint8_t* Instance)
{
    return reinterpret_cast<const FWeakObjectPtr*>(Instance + Natives::FEnvQueryInstance_Owner)->Get();
}

static float BindValue(FAIDataProviderFloatValue& Value, const uint8_t* Instance)
{
    // QueryID is right before Owner.
    Natives::FAIDataProviderValue_BindData(&Value, QueryOwnerOf(Instance), *reinterpret_cast<const int32_t*>(Instance + Natives::FEnvQueryInstance_Owner - sizeof(int32_t)));
    return Natives::FAIDataProviderFloatValue_GetValue(&Value);
}

static bool BindValue(FAIDataProviderBoolValue& Value, const uint8_t* Instance)
{
    Natives::FAIDataProviderValue_BindData(&Value, QueryOwnerOf(Instance), *reinterpret_cast<const int32_t*>(Instance + Natives::FEnvQueryInstance_Owner - sizeof(int32_t)));
    return Natives::FAIDataProviderBoolValue_GetValue(&Value);
}

// UFortQueryItemType_Goal::GetItemAssignmentGoalInfo; null for an item of another type.
static const FFortAIAssignmentGoalInfo* GetItemAssignmentGoalInfo(const uint8_t* Instance, int32_t ItemIndex)
{
    // FEnvQueryItem: its score, then DataOffset (31 bits) and bIsDiscarded.
    const uint8_t* const Items = *reinterpret_cast<const uint8_t* const*>(Instance);
    const uint32_t DataOffset = *reinterpret_cast<const uint32_t*>(Items + static_cast<size_t>(ItemIndex) * 8 + 4);
    if (*reinterpret_cast<const uint16_t*>(Instance + Natives::FEnvQueryInstance_ValueSize) < sizeof(FFortAIAssignmentGoalInfo))
    {
        return nullptr;
    }
    return reinterpret_cast<const FFortAIAssignmentGoalInfo*>(*reinterpret_cast<uint8_t* const*>(Instance + Natives::FEnvQueryInstance_RawData) + (static_cast<int32_t>(DataOffset << 1) >> 1));
}

static const FFortAIGoalInfo& GoalOf(const FFortAIAssignmentGoalInfo& Item)
{
    return *reinterpret_cast<const FFortAIGoalInfo*>(Item.GoalInfo);
}

static AActor* GoalActorOf(const FFortAIGoalInfo& Goal)
{
    return reinterpret_cast<AActor*>(static_cast<const FWeakObjectPtr&>(Goal.Actor).Get());
}

// The AI a query is for, its world's goal manager and the AI's goals there. All null where one of the first two is missing.
struct FGoalQueryAI
{
    AFortAIPawn* Pawn = nullptr;
    AFortAIController* Controller = nullptr;
    AFortAIGoalManager* GoalManager = nullptr;
    FAIAssignmentInfo* AssignmentInfo = nullptr;
    float TimeSeconds = 0.0f;

    explicit FGoalQueryAI(const uint8_t* Instance)
    {
        UObject* const Owner = QueryOwnerOf(Instance);
        APawn* const OwnerPawn = Cast<APawn>(Owner);
        AFortAIController* const AI = Cast<AFortAIController>(OwnerPawn ? reinterpret_cast<UObject*>(static_cast<AController*>(OwnerPawn->Controller)) : Owner);
        UWorld* const World = AI ? AI->GetWorld() : nullptr;
        AFortAIGoalManager* const Manager = World ? AFortAIGoalManager::GetCurrent(World) : nullptr;
        if (!Manager || !AI->GetGoalUser(nullptr))
        {
            return;
        }
        Pawn = Cast<AFortAIPawn>(Owner);
        Controller = AI;
        GoalManager = Manager;
        AssignmentInfo = Manager->GetAssignmentInfo(AI);
        TimeSeconds = World->GetTimeSeconds();
    }

    UFortAIAssignment* GetCurrentAssignment() const { return AssignmentInfo ? static_cast<UFortAIAssignment*>(static_cast<const FWeakObjectPtr&>(AssignmentInfo->CurrentAssignment).Get()) : nullptr; }
    // Epic takes the goal's location from the AI's goal component, which keeps a copy of the goal (16.00 0x40AAA10).
    const FFortAIGoalInfo* GetCurrentGoal() const { return AssignmentInfo ? &AssignmentInfo->GetMember_CurrentGoal() : nullptr; }
};

static UObject* QueryEncounterInfoOf(UObject* Owner)
{
    void* const EncounterInfoOwner = Owner ? Natives::UObject_GetInterfaceAddress(Owner, UFortAIEncounterInfoOwnerInterface::StaticClass()) : nullptr;
    return EncounterInfoOwner ? CallVirtual<UObject*>(EncounterInfoOwner, Natives::IFortAIEncounterInfoOwnerInterface_GetEncounterInfoIndex) : nullptr;
}

void UFortQueryTest_HasNearbyEncounterGoals::RunTest(void* QueryInstance) const
{
#if WITH_SERVER_CODE
    uint8_t* const Instance = static_cast<uint8_t*>(QueryInstance);
    AFortAIDirector* const AIDirector = AFortAIDirector::GetCurrent(QueryOwnerOf(Instance));
    if (!AIDirector)
    {
        return;
    }
    const bool bWantsNearby = BindValue(BoolValue, Instance);
    const float Distance = BindValue(TestDistance, Instance);
    FEnvQueryItemIterator It(this, Instance);
    for (; It; ++It)
    {
        FVector ItemLocation;
        Natives::UEnvQueryTest_GetItemLocation(this, &ItemLocation, Instance, It.CurrentItem);
        It.SetScore(0, FilterType, AIDirector->IsAnyEncounterGoalWithinDistance(ItemLocation, Distance, bOnlyActiveEncounters), bWantsNearby);
    }
    It.StoreProgress();
#endif
}

void UFortQueryTest_HasNearbyEncounterGoals::RunTestHK(UFortQueryTest_HasNearbyEncounterGoals* This, void* QueryInstance)
{
    This->RunTest(QueryInstance);
}

void UFortQueryTest_HasNearbyEncounterGoals::HookVTables()
{
#if WITH_SERVER_CODE
    // After UFortQueryGenerator_Enemies::HookVTables, which finds the query owner's offset.
    if (!AFortAIGoalManager::IsFolded() || !StaticClass() || Natives::FEnvQueryInstance_Owner < 0)
    {
        return;
    }
    // An intact test of the game with the same loop.
    UClass* const IntactClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortQueryTest_IsCloseToHotspotSlot");
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    UObject* const IntactDefault = IntactClass ? IntactClass->GetDefaultObject(false) : nullptr;
    if (!Default || !IntactDefault || !Finder::ResolveQueryTestLive(*reinterpret_cast<void***>(IntactDefault)))
    {
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    const int32_t Index = Natives::UEnvQueryTest_RunTestIndex;
    const uintptr_t RunTest = reinterpret_cast<uintptr_t>(VTable[Index]);
    if (!Finder::BodyIs(RunTest, { 0xC2, 0x00, 0x00 }) && !Finder::BodyIs(RunTest, { 0xC3 }))
    {
        UE_LOG(LogFortAI, Log, TEXT("UFortQueryTest_HasNearbyEncounterGoals::RunTest (0x%llX) isn't empty, left as the build has it"), RunTest - Finder::ImageBase());
        return;
    }
    Hooks::SwapVTable(L"UFortQueryTest_HasNearbyEncounterGoals::RunTest", VTable, Index, reinterpret_cast<void*>(&RunTestHK));
#endif
}

bool UFortQueryTest_GoalBase::ScoresAssignmentType(EAssignmentType Type) const
{
    return Type == EAssignmentType::GetEncounter() ? bScoreEncounterGoals : Type == EAssignmentType::GetWorld() ? bScoreWorldGoals : Type == EAssignmentType::GetEnemy() && bScoreEnemies;
}

static bool ContainsIdentifier(const TStructArray<FFortAIAssignmentIdentifier>& Identifiers, const FFortAIAssignmentIdentifier& Identifier)
{
    for (int32_t Index = 0; Index < Identifiers.Num(); ++Index)
    {
        if (Identifiers[Index] == Identifier)
        {
            return true;
        }
    }
    return false;
}

bool UFortQueryTest_GoalBase::CanProcessAssignment(const FFortAIAssignmentIdentifier& Identifier) const
{
    return !ContainsIdentifier(ProhibitedAssignmentIDs, Identifier) && (ScoresAssignmentType(Identifier.AssignmentType) || (bScoreSpecificAssignments && ContainsIdentifier(AssignmentIDs, Identifier)));
}

// 15.21 0x1DE8160.
bool UFortQueryTest_GoalBase::CanProcessItem(const FFortAIAssignmentGoalInfo& Item) const
{
    const UFortAIAssignment* const Assignment = static_cast<UFortAIAssignment*>(Item.Assignment.Get());
    return Assignment ? CanProcessAssignment(Assignment->AssignmentIdentifier) : ScoresAssignmentType(EAssignmentType::GetEnemy());
}

#if WITH_SERVER_CODE
// Runs Score on every item it is asked about; an item Score says no to is skipped.
template <typename FScore>
static void ScoreItems(const UEnvQueryTest* Test, uint8_t* Instance, FScore&& Score)
{
    FEnvQueryItemIterator It(Test, Instance);
    for (; It; ++It)
    {
        const FFortAIAssignmentGoalInfo* const Item = GetItemAssignmentGoalInfo(Instance, It.CurrentItem);
        if (!Item || !Score(It, *Item))
        {
            It.Skip();
        }
    }
    It.StoreProgress();
}
#endif

static float LerpOverTime(float Elapsed, float Duration, float Start, float End)
{
    return Elapsed >= Duration ? End : Start + Elapsed / Duration * (End - Start);
}

// 0x1E06510.
void UFortQueryTest_AssignmentTypeInterest::RunTest(void* QueryInstance) const
{
#if WITH_SERVER_CODE
    uint8_t* const Instance = static_cast<uint8_t*>(QueryInstance);
    const FGoalQueryAI AI(Instance);
    if (!AI.GoalManager)
    {
        return;
    }
    const float Min = BindValue(FloatValueMin, Instance);
    const float Max = BindValue(FloatValueMax, Instance);
    const UFortAIAssignment* const CurrentAssignment = AI.GetCurrentAssignment();
    const EAssignmentType CurrentType = CurrentAssignment ? static_cast<EAssignmentType>(static_cast<const FFortAIAssignmentIdentifier&>(CurrentAssignment->AssignmentIdentifier).AssignmentType) : EAssignmentType::GetInvalid();
    const bool bValid = CurrentAssignment && ScoresAssignmentType(CurrentType);
    const float StartInterest = BindValue(bValid ? ValidTypeStartInterest : InvalidTypeStartInterest, Instance);
    const float EndInterest = BindValue(bValid ? ValidTypeEndInterest : InvalidTypeEndInterest, Instance);
    const float TimeBeforeLerp = BindValue(bValid ? ValidTypeTimeBeforeLerp : InvalidTypeTimeBeforeLerp, Instance);
    const float LerpDuration = BindValue(bValid ? ValidTypeLerpDuration : InvalidTypeLerpDuration, Instance);

    // Since the AI was last at a type the test doesn't ask for while it is at one the test does, and the other way around.
    float Elapsed = FLT_MAX;
    for (const EAssignmentType Type : { EAssignmentType::GetEncounter(), EAssignmentType::GetWorld(), EAssignmentType::GetEnemy() })
    {
        if (!AI.AssignmentInfo || ScoresAssignmentType(Type) == bValid)
        {
            continue;
        }
        const float TimeExited = (&AI.AssignmentInfo->GetMember_TimeExitedLastAssignmentOfType())[static_cast<uint8_t>(Type)];
        const float Since = CurrentAssignment && CurrentType == Type ? 0.0f : TimeExited < 0.0f ? FLT_MAX : AI.TimeSeconds - TimeExited;
        Elapsed = FMath::Min(Elapsed, Since);
    }
    const float Interest = Elapsed < TimeBeforeLerp ? StartInterest : LerpOverTime(Elapsed - TimeBeforeLerp, LerpDuration, StartInterest, EndInterest);
    ScoreItems(this, Instance, [&](FEnvQueryItemIterator& It, const FFortAIAssignmentGoalInfo& Item)
    {
        if (!AI.AssignmentInfo || !CanProcessItem(Item))
        {
            return false;
        }
        It.SetScore(TestPurpose, FilterType, Interest, Min, Max);
        return true;
    });
#endif
}

// 0x1E0A9A0.
void UFortQueryTest_GoalNumberOfAIAssigned::RunTest(void* QueryInstance) const
{
#if WITH_SERVER_CODE
    uint8_t* const Instance = static_cast<uint8_t*>(QueryInstance);
    const FGoalQueryAI AI(Instance);
    if (!AI.GoalManager)
    {
        return;
    }
    const float Min = BindValue(FloatValueMin, Instance);
    const float Max = BindValue(FloatValueMax, Instance);
    const FFortAIGoalInfo* const CurrentGoal = AI.GetCurrentGoal();
    const AActor* const CurrentActor = CurrentGoal ? GoalActorOf(*CurrentGoal) : nullptr;
    const UFortAIAssignment* const CurrentAssignment = AI.GetCurrentAssignment();
    const uint8_t Match = TypeOfMatchToCount;
    ScoreItems(this, Instance, [&](FEnvQueryItemIterator& It, const FFortAIAssignmentGoalInfo& Item)
    {
        UFortAIAssignment* const Assignment = CanProcessItem(Item) ? static_cast<UFortAIAssignment*>(Item.Assignment.Get()) : nullptr;
        if (!Assignment)
        {
            return false;
        }
        const FFortAIGoalInfo& Goal = GoalOf(Item);
        const AActor* const Actor = GoalActorOf(Goal);
        int32_t Count = 0;
        // The AI itself doesn't count.
        bool bOwn = false;
        if (Match == 2)
        {
            Count = Assignment->GoalComponentsOnAssignment.Num();
            bOwn = Assignment == CurrentAssignment;
        }
        else if (Match == 0 || (Match == 1 && Actor))
        {
            TStructArray<FFortAIGoal>& Goals = Assignment->Goals;
            for (int32_t Index = 0; Index < Goals.Num(); ++Index)
            {
                if (Match == 0 ? Goals[Index].GetGoalInfo() == Goal : GoalActorOf(Goals[Index].GetGoalInfo()) == Actor)
                {
                    Count += Goals[Index].GoalComponentsAssignedToGoal.Num();
                }
            }
            bOwn = CurrentGoal && (Match == 0 ? *CurrentGoal == Goal : CurrentActor == Actor);
        }
        It.SetScore(TestPurpose, FilterType, static_cast<float>(Count > 0 && bOwn ? Count - 1 : Count), Min, Max);
        return true;
    });
#endif
}

// 0x1E09D30.
void UFortQueryTest_GoalFrustrationDiscouragement::RunTest(void* QueryInstance) const
{
#if WITH_SERVER_CODE
    uint8_t* const Instance = static_cast<uint8_t*>(QueryInstance);
    const FGoalQueryAI AI(Instance);
    if (!AI.GoalManager)
    {
        return;
    }
    const float Min = BindValue(FloatValueMin, Instance);
    const float Max = BindValue(FloatValueMax, Instance);
    ScoreItems(this, Instance, [&](FEnvQueryItemIterator& It, const FFortAIAssignmentGoalInfo& Item)
    {
        if (!CanProcessItem(Item))
        {
            return false;
        }
        const FFortAIGoalInfo& Goal = GoalOf(Item);
        uint32_t Times = 0;
        const int32_t NumTimers = AI.AssignmentInfo ? AI.AssignmentInfo->GetDiscouragedGoalTimers().Num() : 0;
        for (int32_t Index = 0; Index < NumTimers; ++Index)
        {
            const FAIDiscouragedGoalTimer& Timer = AI.AssignmentInfo->GetDiscouragedGoalTimers()[Index];
            if (static_cast<const FWeakObjectPtr&>(Timer.DiscouragedGoalInfo.Actor) == static_cast<const FWeakObjectPtr&>(Goal.Actor))
            {
                Times = AI.TimeSeconds < Timer.ExpirationTime ? static_cast<uint32_t>(Timer.NumberOfTimesMarkedForDiscouragement) : 0;
                break;
            }
        }
        const float Range = Max - Min;
        It.SetScore(TestPurpose, FilterType, Range > 0.0f ? (static_cast<float>(Times) - Min) / Range : Times ? 1.0f : 0.0f, Min, Max);
        return true;
    });
#endif
}

// 0x1E09390.
void UFortQueryTest_GoalDiscouragement::RunTest(void* QueryInstance) const
{
#if WITH_SERVER_CODE
    uint8_t* const Instance = static_cast<uint8_t*>(QueryInstance);
    const FGoalQueryAI AI(Instance);
    if (!AI.AssignmentInfo)
    {
        return;
    }
    const bool bDisabled = BindValue(DisableDiscouragementWhenUndermining, Instance) && AI.Controller->CurrentHotSpot.IsUsingHotSpot();
    const UFortAIAssignment* const CurrentAssignment = AI.GetCurrentAssignment();
    const bool bScores = !bDisabled && CurrentAssignment && CanProcessAssignment(CurrentAssignment->AssignmentIdentifier);
    const bool bWantsOther = BindValue(BoolValue, Instance);
    ScoreItems(this, Instance, [&](FEnvQueryItemIterator& It, const FFortAIAssignmentGoalInfo& Item)
    {
        if (!bScores || !CanProcessItem(Item))
        {
            return false;
        }
        const bool bOther = !(GoalOf(Item) == *AI.GetCurrentGoal());
        if (bOther != bWantsOther)
        {
            return false;
        }
        It.SetScore(TestPurpose, FilterType, bOther, bWantsOther);
        return true;
    });
#endif
}

// 0x1E0B870.
void UFortQueryTest_GoalStickiness::RunTest(void* QueryInstance) const
{
#if WITH_SERVER_CODE
    uint8_t* const Instance = static_cast<uint8_t*>(QueryInstance);
    const FGoalQueryAI AI(Instance);
    if (!AI.GoalManager)
    {
        return;
    }
    const float Min = BindValue(FloatValueMin, Instance);
    const float Max = BindValue(FloatValueMax, Instance);
    const float StartValue = BindValue(StartValueForGoal, Instance);
    const float EndValue = BindValue(EndValueForGoal, Instance);
    const float TimeBeforeLerp = BindValue(TimeBeforeValueLerp, Instance);
    const float LerpDuration = BindValue(ValueLerpDuration, Instance);
    const bool bSameActorSticks = BindValue(ApplyStickinessToAllGoalsWithSameActor, Instance);
    const FFortAIGoalInfo* const CurrentGoal = AI.GetCurrentGoal();
    const AActor* const CurrentActor = CurrentGoal ? GoalActorOf(*CurrentGoal) : nullptr;
    // Epic's doesn't take the time before the lerp off what has passed.
    const float Elapsed = AI.AssignmentInfo ? AI.TimeSeconds - AI.AssignmentInfo->TimeCurrentGoalWasChosen : 0.0f;
    const float Stickiness = Elapsed < TimeBeforeLerp ? StartValue : LerpOverTime(Elapsed, LerpDuration, StartValue, EndValue);
    ScoreItems(this, Instance, [&](FEnvQueryItemIterator& It, const FFortAIAssignmentGoalInfo& Item)
    {
        if (!CanProcessItem(Item))
        {
            return false;
        }
        const FFortAIGoalInfo& Goal = GoalOf(Item);
        const bool bSticks = CurrentGoal && Goal.IsValid() && (Goal == *CurrentGoal || (bSameActorSticks && CurrentActor && GoalActorOf(Goal) == CurrentActor));
        It.SetScore(TestPurpose, FilterType, bSticks ? Stickiness : 0.0f, Min, Max);
        return true;
    });
#endif
}

// 0x1E0F120.
void UFortQueryTest_IsGoalForAssignment::RunTest(void* QueryInstance) const
{
#if WITH_SERVER_CODE
    uint8_t* const Instance = static_cast<uint8_t*>(QueryInstance);
    UObject* const Owner = QueryOwnerOf(Instance);
    const bool bWantsGoal = BindValue(BoolValue, Instance);
    AFortAIGoalManager* const GoalManager = Owner ? AFortAIGoalManager::GetCurrent(Owner) : nullptr;
    // IFortAIRootAssignmentProviderInterface's, which this goal provider alone implements.
    const UFortAIGoalProvider_EnvQuery* const Provider = bRetrieveRootAssignmentFromOwner ? Cast<UFortAIGoalProvider_EnvQuery>(Owner) : nullptr;
    const FFortAIAssignmentIdentifier* const Identifier = !bRetrieveRootAssignmentFromOwner ? &GetMember_RootAssignmentID() : Provider ? &Provider->GetRootAssignmentIdentifier() : nullptr;
    UFortAIAssignment* const Assignment = GoalManager && Identifier ? static_cast<UFortAIAssignment*>(GoalManager->FindAssignment(*Identifier, QueryEncounterInfoOf(Owner))) : nullptr;
    ScoreItems(this, Instance, [&](FEnvQueryItemIterator& It, const FFortAIAssignmentGoalInfo& Item)
    {
        if (!Assignment)
        {
            return false;
        }
        TStructArray<FFortAIGoal>& Goals = Assignment->Goals;
        bool bIsGoal = false;
        for (int32_t Index = 0; Index < Goals.Num() && !bIsGoal; ++Index)
        {
            bIsGoal = Goals[Index].GetGoalInfo() == GoalOf(Item);
        }
        It.SetScore(TestPurpose, FilterType, bIsGoal, bWantsGoal);
        return true;
    });
#endif
}

// 0x1E0A5E0.
void UFortQueryTest_GoalMarkedByPlayer::RunTest(void* QueryInstance) const
{
#if WITH_SERVER_CODE
    uint8_t* const Instance = static_cast<uint8_t*>(QueryInstance);
    const FGoalQueryAI AI(Instance);
    const AFortTeamInfo* const TeamInfo = AI.GoalManager && AI.Pawn ? UFortKismetLibrary::GetActorTeamInfo(reinterpret_cast<AActor*>(AI.Pawn)) : nullptr;
    if (!TeamInfo)
    {
        return;
    }
    const bool bWantsMarked = BindValue(BoolValue, Instance);
    ScoreItems(this, Instance, [&](FEnvQueryItemIterator& It, const FFortAIAssignmentGoalInfo& Item)
    {
        if (!CanProcessItem(Item))
        {
            return false;
        }
        It.SetScore(TestPurpose, FilterType, TeamInfo->IsActorSpotted(GoalActorOf(GoalOf(Item))), bWantsMarked);
        return true;
    });
#endif
}

// The box round the pawn's spawn spot (15.21 0x2B8A1B0), an IFortAITetheringBoxBoundsInterface.
static bool GetTetheredBounds(AFortAIPawn* Pawn, FVector& OutMin, FVector& OutMax)
{
    AActor* const SpawnSpot = Pawn && AFortPawn::HasSpawnSpot() ? static_cast<AActor*>(Pawn->SpawnSpot) : nullptr;
    UFunction* const GetCenter = SpawnSpot ? SpawnSpot->FindFunction(FName(L"GetTetheredBoxBoundsCenter", FNAME_Find)) : nullptr;
    UFunction* const GetWidth = SpawnSpot ? SpawnSpot->FindFunction(FName(L"GetTetheredBoxBoundsWidth", FNAME_Find)) : nullptr;
    UFunction* const GetHeight = SpawnSpot ? SpawnSpot->FindFunction(FName(L"GetTetheredBoxBoundsHeight", FNAME_Find)) : nullptr;
    Reflection::FParams Center(GetCenter);
    Reflection::FParams Width(GetWidth);
    Reflection::FParams Height(GetHeight);
    UObject* const Spot = reinterpret_cast<UObject*>(SpawnSpot);
    if (!GetCenter || !GetWidth || !GetHeight || !Center.Call(Spot) || !Width.Call(Spot) || !Height.Call(Spot))
    {
        return false;
    }
    const FVector Origin = SpawnSpot->GetTransform().GetLocation() + Center.Take<FVector>(L"ReturnValue");
    const float HalfWidth = Width.Take<float>(L"ReturnValue");
    const float HalfHeight = Height.Take<float>(L"ReturnValue");
    OutMin = FVector(Origin.X - HalfWidth, Origin.Y - HalfWidth, Origin.Z - HalfHeight);
    OutMax = FVector(Origin.X + HalfWidth, Origin.Y + HalfWidth, Origin.Z + HalfHeight);
    return true;
}

// 0x1E0C2A0.
void UFortQueryTest_GoalWithinTetheredBounds::RunTest(void* QueryInstance) const
{
#if WITH_SERVER_CODE
    uint8_t* const Instance = static_cast<uint8_t*>(QueryInstance);
    const FGoalQueryAI AI(Instance);
    if (!AI.GoalManager)
    {
        return;
    }
    FVector Min;
    FVector Max;
    const bool bTethered = GetTetheredBounds(AI.Pawn, Min, Max);
    const bool bWantsWithin = BindValue(BoolValue, Instance);
    ScoreItems(this, Instance, [&](FEnvQueryItemIterator& It, const FFortAIAssignmentGoalInfo& Item)
    {
        if (!CanProcessItem(Item))
        {
            return false;
        }
        const FFortAIGoalInfo& Goal = GoalOf(Item);
        const AActor* const Actor = GoalActorOf(Goal);
        const FVector Location = Actor ? Actor->GetTransform().GetLocation() : static_cast<const FVector&>(Goal.Location);
        const bool bWithin = bTethered && Location.X > Min.X && Location.X < Max.X && Location.Y > Min.Y && Location.Y < Max.Y && Location.Z > Min.Z && Location.Z < Max.Z;
        It.SetScore(TestPurpose, FilterType, bWithin, bWantsWithin);
        return true;
    });
#endif
}

// 0x1E0EE00.
void UFortQueryTest_IsCloseToPatrolWard::RunTest(void* QueryInstance) const
{
#if WITH_SERVER_CODE
    uint8_t* const Instance = static_cast<uint8_t*>(QueryInstance);
    const AFortAIDirector* const AIDirector = AFortAIDirector::GetCurrent(QueryOwnerOf(Instance));
    if (!AIDirector)
    {
        return;
    }
    const bool bWantsClose = BindValue(BoolValue, Instance);
    FEnvQueryItemIterator It(this, Instance);
    for (; It; ++It)
    {
        FVector ItemLocation;
        Natives::UEnvQueryTest_GetItemLocation(this, &ItemLocation, Instance, It.CurrentItem);
        It.SetScore(TestPurpose, FilterType, AIDirector->IsPointTooCloseToPatrolWards(ItemLocation, WardEffectTypeFilter), bWantsClose);
    }
    It.StoreProgress();
#endif
}

// 0x1E06C10.
void UFortQueryTest_BuildingCriteria::RunTest(void* QueryInstance) const
{
#if WITH_SERVER_CODE
    uint8_t* const Instance = static_cast<uint8_t*>(QueryInstance);
    const FGoalQueryAI AI(Instance);
    if (!AI.Controller)
    {
        return;
    }
    const float Min = BindValue(FloatValueMin, Instance);
    const float Max = BindValue(FloatValueMax, Instance);
    const float MinDistance = BindValue(MinDistanceForDistanceScoring, Instance);
    const float MaxDistance = BindValue(MaxDistanceForDistanceScoring, Instance);
    const float DistanceScore = MaxDistance != MinDistance ? BindValue(ScoreForDistanceFromClosestRootAssignmentGoal, Instance) : 0.0f;
    const float WallScore = BindValue(ScoreForWalls, Instance);
    const float OpeningScore = BindValue(ScoreForNavigableOpening, Instance);
    const float TrapScore = BindValue(ScoreForTraps, Instance);
    const float FloorScore = BindValue(ScoreForGroundSupportedFloor, Instance);
    const float GroundScore = BindValue(ScoreForBeingGroundSupported, Instance);
    const bool bCloser = BindValue(bPreferCloserToRootAssignment, Instance);
    const bool bHigherHealth = BindValue(bPreferHigherHealth, Instance);
    const float MaxHealth = BindValue(ClampMaxHealthValue, Instance);
    const float MinHealth = BindValue(ClampMinHealthValue, Instance);
    const float HealthScore = MaxHealth - MinHealth > 0.0f ? BindValue(MaxHealthScore, Instance) : 0.0f;
    const bool bHigherPercentage = BindValue(bPreferHigherHealthPercentage, Instance);
    const float PercentageScore = BindValue(MaxHealthPercentageScore, Instance);

    TArray<FVector> RootGoals;
    UObject* const Owner = QueryOwnerOf(Instance);
    if (DistanceScore != 0.0f && Natives::UObject_GetInterfaceAddress(Owner, UFortAIEncounterInfoOwnerInterface::StaticClass()))
    {
        if (UFortAIAssignment* const Root = static_cast<UFortAIAssignment*>(AI.GoalManager->FindAssignment(RootAssignmentID, QueryEncounterInfoOf(Owner))))
        {
            Root->GetGoalLocations(RootGoals);
        }
    }

    static UClass* const FloorClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.BuildingEditModeMetadata_Floor");
    static UClass* const WallClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.BuildingEditModeMetadata_Wall");
    ScoreItems(this, Instance, [&](FEnvQueryItemIterator& It, const FFortAIAssignmentGoalInfo& Item)
    {
        const ABuildingSMActor* const Building = CanProcessItem(Item) ? Cast<ABuildingSMActor>(reinterpret_cast<UObject*>(GoalActorOf(GoalOf(Item)))) : nullptr;
        if (!Building)
        {
            return false;
        }
        UObject* const Metadata = Building->EditModePatternData;
        float Score = 0.0f;
        if ((FloorScore != 0.0f || GroundScore != 0.0f) && Building->IsSupportedDirectly())
        {
            Score += Metadata && FloorClass && Metadata->IsA(FloorClass) ? FloorScore : GroundScore;
        }
        if (TrapScore != 0.0f && Building->HasAttachedTrap())
        {
            Score += TrapScore;
        }
        if ((WallScore != 0.0f || OpeningScore != 0.0f) && Metadata)
        {
            if (static_cast<UBuildingEditModeMetadata*>(Metadata)->bHasNavigableOpening)
            {
                Score += OpeningScore;
            }
            else if (WallClass && Metadata->IsA(WallClass))
            {
                Score += WallScore;
            }
        }
        if (RootGoals.Num() > 0)
        {
            const FVector Location = Building->GetTransform().GetLocation();
            float Closest = FLT_MAX;
            for (const FVector& RootGoal : RootGoals)
            {
                const FVector Offset = Location - RootGoal;
                Closest = FMath::Min(Closest, Offset.X * Offset.X + Offset.Y * Offset.Y + Offset.Z * Offset.Z);
            }
            const float Distance = FMath::Min(FMath::Max(FMath::Sqrt(Closest), MinDistance), MaxDistance);
            const float Alpha = (Distance - MinDistance) / (MaxDistance - MinDistance);
            Score += (bCloser ? 1.0f - Alpha : Alpha) * DistanceScore;
        }
        if (HealthScore != 0.0f)
        {
            const float Alpha = (FMath::Min(FMath::Max(Building->GetHealth(), MinHealth), MaxHealth) - MinHealth) / (MaxHealth - MinHealth);
            Score += (bHigherHealth ? Alpha : 1.0f - Alpha) * HealthScore;
        }
        if (PercentageScore != 0.0f)
        {
            const float Percentage = Building->GetHealthPercent();
            Score += (bHigherPercentage ? Percentage : 1.0f - Percentage) * PercentageScore;
        }
        It.SetScore(TestPurpose, FilterType, Score, Min, Max);
        return true;
    });
#endif
}

template <typename T>
static void RunTestHK(T* This, void* QueryInstance)
{
    This->RunTest(QueryInstance);
}

template <typename T>
static void HookRunTest(const wchar_t* Name)
{
    UObject* const Default = T::StaticClass() ? T::StaticClass()->GetDefaultObject(false) : nullptr;
    void** const VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const int32_t Index = Natives::UEnvQueryTest_RunTestIndex;
    if (!VTable)
    {
        return;
    }
    // A body that scores a bool has the call; the float ones without theirs were read on 16.00.
    const uintptr_t RunTest = reinterpret_cast<uintptr_t>(VTable[Index]);
    for (const auto& [Call, Target] : Finder::DecodedDirectCalls(RunTest))
    {
        if (Target == reinterpret_cast<uintptr_t>(Natives::FEnvQueryItemIterator_SetScoreBool))
        {
            UE_LOG(LogFortAI, Log, TEXT("%s (0x%llX) is the build's own"), Name, RunTest - Finder::ImageBase());
            return;
        }
    }
    Hooks::SwapVTable(Name, VTable, Index, reinterpret_cast<void*>(&RunTestHK<T>));
}

void UFortQueryTest_GoalBase::HookVTables()
{
#if WITH_SERVER_CODE
    if (!AFortAIGoalManager::IsFolded() || Natives::UEnvQueryTest_RunTestIndex < 0 || Natives::FEnvQueryInstance_ValueSize < 0 || Natives::FEnvQueryInstance_RawData < 0 || !Natives::UObject_GetInterfaceAddress
        || Natives::IFortAIEncounterInfoOwnerInterface_GetEncounterInfoIndex < 0)
    {
        return;
    }
    HookRunTest<UFortQueryTest_AssignmentTypeInterest>(L"UFortQueryTest_AssignmentTypeInterest::RunTest");
    HookRunTest<UFortQueryTest_GoalNumberOfAIAssigned>(L"UFortQueryTest_GoalNumberOfAIAssigned::RunTest");
    HookRunTest<UFortQueryTest_GoalFrustrationDiscouragement>(L"UFortQueryTest_GoalFrustrationDiscouragement::RunTest");
    HookRunTest<UFortQueryTest_GoalDiscouragement>(L"UFortQueryTest_GoalDiscouragement::RunTest");
    HookRunTest<UFortQueryTest_GoalStickiness>(L"UFortQueryTest_GoalStickiness::RunTest");
    HookRunTest<UFortQueryTest_IsGoalForAssignment>(L"UFortQueryTest_IsGoalForAssignment::RunTest");
    HookRunTest<UFortQueryTest_GoalMarkedByPlayer>(L"UFortQueryTest_GoalMarkedByPlayer::RunTest");
    HookRunTest<UFortQueryTest_GoalWithinTetheredBounds>(L"UFortQueryTest_GoalWithinTetheredBounds::RunTest");
    HookRunTest<UFortQueryTest_IsCloseToPatrolWard>(L"UFortQueryTest_IsCloseToPatrolWard::RunTest");
    HookRunTest<UFortQueryTest_BuildingCriteria>(L"UFortQueryTest_BuildingCriteria::RunTest");
#endif
}
