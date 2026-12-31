#include "pch.h"
#include "AI/FortAIGoalManager.h"
#include "AI/FortAIDirector.h"
#include "AI/FortQueryContexts.h"
#include "AI/Navigation/FortNavigationGraph.h"
#include "AI/Navigation/NavigationSystem.h"
#include "AI/Navigation/RecastNavMesh.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Finder.h"
#include "FortGameModeZone.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Pawns/FortAIPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "Containers/Map.h"
#include "Containers/ScriptArray.h"
#include "Containers/UnrealString.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/WeakObjectPtr.h"

#include <cmath>
#include <cstring>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortAI, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortAI)

AFortAIGoalManager* AFortAIGoalManager::GetCurrent(const UObject* WorldContextObject)
{
#if WITH_SERVER_CODE
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    AFortGameModeZone* GameMode = World ? Cast<AFortGameModeZone>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
    return GameMode ? GameMode->AIGoalManager : nullptr;
#else
    return nullptr;
#endif
}

// The encounter's assignments as its primary assignment lookup sees them: type, team and goals (the first goal's actor
// or location). Its spawn queries (EncounterMinDistanceNavGraph and the rest) generate around and measure from the
// primary assignment's goals (FortQueryContext_EncounterTargetObjective), so an encounter that spawns no husks shows
// here whether it had any.
static FString DescribeEncounterAssignments(const AFortAIGoalManager* GoalManager, UFortAIEncounterInfo* Encounter)
{
    TArray<UObject*>& Assignments = Encounter->EncounterAssignments;
    FString Description = FString::Printf(L"goal manager %s, %d assignments", *(GoalManager ? GoalManager->GetName() : FString(L"none")), Assignments.Num());
    const int32_t GoalSize = FFortAIGoal::StaticStruct() ? FFortAIGoal::StaticStruct()->GetStructureSize() : 0;
    for (UObject* Assignment : Assignments)
    {
        if (!Assignment)
        {
            Description += L"; null";
            continue;
        }
        Description += L"; " + Assignment->GetName();
        if (UFortAIAssignment::HasAssignmentIdentifier())
        {
            const FFortAIAssignmentIdentifier& Identifier = static_cast<UFortAIAssignment*>(Assignment)->AssignmentIdentifier;
            Description += FString::Printf(L" (%s, team %s)", *Identifier.AssignmentType.ToString(), *Identifier.AssignmentTeam.ToString());
        }
        if (Natives::UFortAIAssignment_Goals < 0 || GoalSize <= 0)
        {
            continue;
        }
        const FScriptArray& Goals = *reinterpret_cast<const FScriptArray*>(reinterpret_cast<uint8_t*>(Assignment) + Natives::UFortAIAssignment_Goals);
        Description += FString::Printf(L" %d goals", Goals.Num());
        if (Goals.Num() > 0)
        {
            const uint8_t* Goal = static_cast<const uint8_t*>(Goals.GetData());
            const UObject* Actor = reinterpret_cast<const FWeakObjectPtr*>(Goal)->Get();
            const FVector& Location = *reinterpret_cast<const FVector*>(Goal + 8);
            Description += Actor ? FString::Printf(L", first %s", *Actor->GetName()) : FString::Printf(L", first at (%.0f, %.0f, %.0f)", Location.X, Location.Y, Location.Z);
        }
    }
    return Description;
}

// Calls Object's reflected function by name and takes its ReturnValue; false when the build has no such function.
template <typename T>
static bool CallReflected(UObject* Object, const wchar_t* FunctionName, T& OutValue, TFunctionRef<void(Reflection::FParams&)> SetParameters, const wchar_t* OutName = L"ReturnValue")
{
    const FName Name(FunctionName, FNAME_Find);
    UFunction* Function = Object && !Name.IsNone() ? Object->FindFunction(Name) : nullptr;
    if (!Function)
    {
        return false;
    }
    Reflection::FParams Params(Function, true);
    SetParameters(Params);
    if (!Params.Call(Object))
    {
        return false;
    }
    OutValue = Params.Take<T>(OutName);
    return true;
}

template <typename T>
static bool CallReflected(UObject* Object, const wchar_t* FunctionName, T& OutValue)
{
    return CallReflected(Object, FunctionName, OutValue, [](Reflection::FParams&) {});
}

static UObject* ClassDefault(const wchar_t* ClassPath)
{
    UClass* Class = FindObject<UClass>(nullptr, ClassPath);
    return Class ? Class->GetDefaultObject() : nullptr;
}

static FString Named(const UObject* Object)
{
    return Object ? Object->GetName() : FString(L"none");
}

// The AI's blackboard value KeyName (GoalActorIsVisible, GoalActorAlwaysPerceived), as text.
static const wchar_t* BlackboardBool(UObject* Blackboard, const wchar_t* KeyName)
{
    bool bValue = false;
    const FName Key(KeyName, FNAME_Find);
    if (!Blackboard || Key.IsNone() || !CallReflected(Blackboard, L"GetValueAsBool", bValue, [&Key](Reflection::FParams& Params) { Params.Set(L"KeyName", Key); }))
    {
        return L"?";
    }
    return bValue ? L"yes" : L"no";
}

// An object pointer member of Object, by its reflected name (a property Core has no wrapper for).
static UObject* ObjectProperty(UObject* Object, const wchar_t* Name)
{
    UProperty* Property = Object ? Object->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    return Property && Property->ElementSize == sizeof(UObject*) ? *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(Object) + Property->GetOffset_ForInternal()) : nullptr;
}

// Whether NavData has anything at Point: K2_ProjectPointToNavigation within the data's default query extent (the zero
// extent the parameters start with is INVALID_NAVEXTENT).
static bool ProjectsToNavigation(APawn* Pawn, const FVector& Point, ANavigationData* NavData)
{
    bool bProjected = false;
    CallReflected(UNavigationSystem::StaticClass()->GetDefaultObject(), L"K2_ProjectPointToNavigation", bProjected, [&](Reflection::FParams& Params) {
        Params.Set(Params.Has(L"WorldContextObject") ? L"WorldContextObject" : L"WorldContext", reinterpret_cast<UObject*>(Pawn));
        Params.Set(L"Point", Point);
        Params.Set(L"NavData", NavData);
    });
    return bProjected;
}

// #469 diagnostics, where the navmesh has tiles around a point that doesn't project: the navmesh in the point's whole
// column (K2_ProjectPointToNavigation with the navmesh's default query extent across and 10000 uu up and down), and any navigable
// point within 3000 uu (K2_GetRandomPointInNavigableRadius), each with its height against the point's.
static FString DescribeNavMeshNear(UObject* WorldContext, const FVector& Point, ANavigationData* NavData)
{
    UObject* const NavSysDefault = UNavigationSystem::StaticClass()->GetDefaultObject();
    // Calls a reflected bool query and takes its FVector out parameter OutName.
    const auto Query = [&](const wchar_t* FunctionName, const wchar_t* OutName, TFunctionRef<void(Reflection::FParams&)> SetParameters, FVector& OutLocation) -> TOptional<bool>
    {
        UFunction* Function = NavSysDefault ? NavSysDefault->FindFunction(FName(FunctionName, FNAME_Find)) : nullptr;
        if (!Function)
        {
            return {};
        }
        Reflection::FParams Params(Function, true);
        SetParameters(Params);
        if (!Params.Call(NavSysDefault))
        {
            return {};
        }
        OutLocation = Params.Take<FVector>(OutName);
        return Params.Take<bool>(L"ReturnValue");
    };

    FString Text;
    // Core's #469 column (c9ea4b93), not an Epic query: NavData's DefaultQueryExtent across, 278 where the build doesn't
    // reflect it or no navigation data was given.
    FVector Across = NavData ? NavData->GetDefaultQueryExtent() : FVector(0.0f, 0.0f, 0.0f);
    if (Across.X <= 0.0f || Across.Y <= 0.0f)
    {
        Across = FVector(278.0f, 278.0f, 0.0f);
    }
    FVector Projected(0, 0, 0);
    const TOptional<bool> bInColumn = Query(L"K2_ProjectPointToNavigation", L"ProjectedLocation", [&](Reflection::FParams& Params) {
        Params.Set(Params.Has(L"WorldContextObject") ? L"WorldContextObject" : L"WorldContext", WorldContext);
        Params.Set(L"Point", Point);
        Params.Set(L"NavData", NavData);
        Params.Set(L"QueryExtent", FVector(Across.X, Across.Y, 10000.0f));
    }, Projected);
    if (bInColumn.IsSet())
    {
        Text += bInColumn.GetValue() ? FString::Printf(L"navmesh in the column at Z %.0f (%+.0f)", Projected.Z, Projected.Z - Point.Z) : FString(L"no navmesh in the column (+-10000)");
    }
    FVector Random(0, 0, 0);
    const TOptional<bool> bRandom = Query(L"K2_GetRandomPointInNavigableRadius", L"RandomLocation", [&](Reflection::FParams& Params) {
        Params.Set(L"WorldContextObject", WorldContext);
        Params.Set(L"Origin", Point);
        Params.Set(L"Radius", 3000.0f);
        Params.Set(L"NavData", NavData);
    }, Random);
    if (bRandom.IsSet())
    {
        const float Distance = FMath::Sqrt((Random.X - Point.X) * (Random.X - Point.X) + (Random.Y - Point.Y) * (Random.Y - Point.Y));
        Text += bRandom.GetValue() ? FString::Printf(L", a navigable point within 3000 at (%.0f, %.0f, %.0f), %.0f away, Z %+.0f", Random.X, Random.Y, Random.Z, Distance, Random.Z - Point.Z)
                         : FString(L", no navigable point within 3000");
    }
    return Text;
}

// Core's diagnostics (#408): the step of the pawn's way to its goal that fails.
// - The navigation data. The pawn's is its path following component's MyNavData (UNavigationSystem::GetNavDataForProps
//   for its agent: what its move requests and EQS_Hunting's grid projection and pathfinding test use), else the
//   system's main one. A husk's is FortNavMesh-Husk. Without the navmeshes GetNavDataForProps gives it the
//   best-fitting agent's data, the graph, or none: no navmesh to walk on. That is reported as the failure, with the
//   graph's cells under both ends (an empty graph region shows there).
// - Projecting the start, then the goal, onto the navmesh: no tile there yet, or off the navmesh.
// - The search itself (FindPathToLocationSynchronously on that navigation data). The engine's synchronous search
//   returns no path object, before searching at all, while the system has no main navigation data.
static FString DescribeHuntingPath(AFortAIController* AI, APawn* Pawn, AActor* GoalActor, const FVector& PawnLocation, UNavigationSystem* NavSys)
{
    if (!GoalActor)
    {
        return L"no goal actor";
    }
    if (!NavSys)
    {
        return L"fails at the navigation system (the world has none)";
    }

    UObject* PathFollowing = nullptr;
    CallReflected(AI, L"GetPathFollowingComponent", PathFollowing);
    ANavigationData* AgentNavData = reinterpret_cast<ANavigationData*>(ObjectProperty(PathFollowing, L"MyNavData"));
    ANavigationData* MainNavData = NavSys->GetDefaultNavDataInstance();
    ANavigationData* NavData = AgentNavData ? AgentNavData : MainNavData;
    FVector GoalLocation(0, 0, 0);
    CallReflected(GoalActor, L"K2_GetActorLocation", GoalLocation);

    AFortNavigationGraph* Graph = AFortNavigationGraph::GetCurrent(Pawn->GetWorld());
    bool bStartBuilt = false;
    bool bGoalBuilt = false;
    const FString GraphText = Graph ? FString::Printf(L"graph cells: start %s, goal %s", *Graph->DescribeCellAt(PawnLocation, bStartBuilt), *Graph->DescribeCellAt(GoalLocation, bGoalBuilt)) : FString(L"no graph");
    const FString DataText = FString::Printf(L"the agent's navigation data %s, main %s", *Named(reinterpret_cast<UObject*>(AgentNavData)), *Named(reinterpret_cast<UObject*>(MainNavData)));

    if (!NavData)
    {
        return FString::Printf(L"fails at the navigation data (none for the pawn's agent, no main one); %s", *GraphText);
    }
    if (!reinterpret_cast<UObject*>(NavData)->IsA(ARecastNavMesh::StaticClass()))
    {
        // Nothing is asked of it: the graph has no FindPathImplementation (6.00's constructor, 0xB0B170, sets none),
        // so a path request on it calls a null pointer.
        return FString::Printf(L"fails at %s; %s; %s", Graph && (!bStartBuilt || !bGoalBuilt) ? L"an empty graph region, and the pawn's navigation data is no navmesh (none for its agent)"
            : L"the navigation data (no navmesh for the pawn's agent)", *DataText, *GraphText);
    }

    const bool bStartProjected = ProjectsToNavigation(Pawn, PawnLocation, NavData);
    const bool bGoalProjected = ProjectsToNavigation(Pawn, GoalLocation, NavData);

    // #469 (6.31): with the grid right, every husk still failed to project both ends, everywhere and for minutes, so the
    // navmesh seems to have no tiles at all. Whether it builds at runtime (its RuntimeGeneration: 0 Static, 1
    // DynamicModifiersOnly, 2 Dynamic, 3 LegacyGeneration), whether the system is still building, and whether
    // UFortNavSystem::IsNavmeshInRadiusInitialized (a reflected static, 6.x) has tiles around the start.
    FString NavMeshText;
    if (const UProperty* Generation = !bStartProjected ? reinterpret_cast<UObject*>(NavData)->GetClass()->FindPropertyByName(FName(L"RuntimeGeneration", FNAME_Find)) : nullptr)
    {
        NavMeshText += FString::Printf(L", runtime generation %d", *Generation->ContainerPtrToValuePtr<uint8_t>(reinterpret_cast<UObject*>(NavData)));
    }
    if (!bStartProjected)
    {
        // Through the wrapper: UE 4.16 builds name the parameter WorldContext, and a null context crashed a 1.1 server
        // here (CL-3532353 +0x120C4E0, CoreV2 #747).
        NavMeshText += FString::Printf(L", being built %s", UNavigationSystem::IsNavigationBeingBuilt(reinterpret_cast<UObject*>(Pawn)) ? L"yes" : L"no");
    }
    bool bInitialized = false;
    if (!bStartProjected && CallReflected(ClassDefault(L"/Script/FortniteGame.FortNavSystem"), L"IsNavmeshInRadiusInitialized", bInitialized, [&](Reflection::FParams& Params) {
            Params.Set(L"WorldContext", reinterpret_cast<UObject*>(Pawn));
            Params.Set(L"TestLocation", PawnLocation);
            Params.Set(L"TestRadius", 500.0f);
        }))
    {
        NavMeshText += FString::Printf(L", navmesh initialized around the start %s", bInitialized ? L"yes" : L"no");
    }
    if (!bStartProjected)
    {
        NavMeshText += L" (" + DescribeNavMeshNear(reinterpret_cast<UObject*>(Pawn), PawnLocation, NavData) + L")";
    }

    FString SearchText = L"not run";
    bool bFound = false;
    bool bFoundPartial = false;
    UObject* Path = nullptr;
    if (MainNavData && CallReflected(UNavigationSystem::StaticClass()->GetDefaultObject(), L"FindPathToLocationSynchronously", Path, [&](Reflection::FParams& Params) {
            Params.Set(Params.Has(L"WorldContextObject") ? L"WorldContextObject" : L"WorldContext", reinterpret_cast<UObject*>(Pawn));
            Params.Set(L"PathStart", PawnLocation);
            Params.Set(L"PathEnd", GoalLocation);
            Params.Set(L"PathfindingContext", reinterpret_cast<AActor*>(NavData));
        }))
    {
        bool bValid = false;
        bool bPartial = false;
        float Length = 0.0f;
        CallReflected(Path, L"IsValid", bValid);
        CallReflected(Path, L"IsPartial", bPartial);
        CallReflected(Path, L"GetPathLength", Length);
        bFound = Path && bValid;
        bFoundPartial = bFound && bPartial;
        SearchText = !Path ? FString(L"no path object") : !bValid ? FString(L"no path") : FString::Printf(L"%s %.0f", bPartial ? L"partial" : L"complete", Length);
    }

    // A partial path ends short of the goal (12.60 STW: a husk at the end of one stood at speed 0 under a player's
    // skybase, the goal's graph cell without ground links), so it is no way to the goal either.
    const wchar_t* Failure = !bStartProjected ? L"projecting the start"
        : !bGoalProjected ? L"projecting the goal"
        : !MainNavData ? L"the search (not run: the system has no main navigation data)"
        : !bFound ? L"the search"
        : bFoundPartial ? L"the search (only a partial path, which ends short of the goal)"
        : L"nothing (a path exists)";
    return FString::Printf(L"fails at %s; %s%s, start projected %s, goal projected %s, search %s; %s", Failure, *DataText, *NavMeshText, bStartProjected ? L"yes" : L"no", bGoalProjected ? L"yes" : L"no", *SearchText, *GraphText);
}

void AFortAIGoalManager::LogFrustratedAI(AFortAIController* AI, const wchar_t* Reason)
{
#if WITH_SERVER_CODE
    // Core's diagnostics (#406), at the game's own frustration triggers: what an AI saw when it gave up on its goal, so a
    // match log shows whether the goal was perceived, whether the pawn moved and whether the navigation data had a path.
    // The first time an AI gives up on a goal, then every 20th time; at most 300 lines a server.
    struct FFrustration
    {
        const UObject* Goal = nullptr;
        int32_t Count = 0;
    };
    static TMap<const UObject*, FFrustration> Frustrations;
    static int32_t Lines = 0;
    APawn* Pawn = AI ? AI->GetPawn() : nullptr;
    if (!Pawn || Lines >= 300)
    {
        return;
    }

    AActor* GoalActor = nullptr;
    CallReflected(AI, L"GetGoalActor", GoalActor);
    FFrustration& Frustration = Frustrations.FindOrAdd(AI);
    Frustration.Count = Frustration.Goal == GoalActor ? Frustration.Count + 1 : 1;
    Frustration.Goal = GoalActor;
    if (Frustration.Count != 1 && Frustration.Count % 20 != 0)
    {
        return;
    }
    ++Lines;

    UObject* Blackboard = nullptr;
    if (UObject* Helpers = ClassDefault(L"/Script/AIModule.AIBlueprintHelperLibrary"))
    {
        CallReflected(Helpers, L"GetBlackboard", Blackboard, [AI](Reflection::FParams& Params) { Params.Set(L"Target", reinterpret_cast<AActor*>(static_cast<AController*>(AI))); });
    }
    UObject* Movement = nullptr;
    float MaxSpeed = -1.0f;
    CallReflected(Pawn, L"GetMovementComponent", Movement);
    CallReflected(Movement, L"GetMaxSpeed", MaxSpeed);
    uint8_t MoveStatus = 0xFF;
    CallReflected(AI, L"GetMoveStatus", MoveStatus);
    FVector PawnLocation(0, 0, 0);
    CallReflected(Pawn, L"K2_GetActorLocation", PawnLocation);

    UWorld* World = Pawn->GetWorld();
    UNavigationSystem* NavSys = World ? World->GetNavigationSystem() : nullptr;
    const FString PathText = DescribeHuntingPath(AI, Pawn, GoalActor, PawnLocation, NavSys);
    FString NavText = L"no navigation system";
    if (NavSys)
    {
        const TArray<ANavigationData*>& NavDataSet = NavSys->NavDataSet;
        NavText = FString::Printf(L"%d navigation data", NavDataSet.Num());
        for (ANavigationData* NavData : NavDataSet)
        {
            NavText += L" " + Named(reinterpret_cast<UObject*>(NavData));
        }
        // The build lock, not UNavigationSystem::IsNavigationBeingBuilt: that one crashed the server when it was asked
        // while a zone's navmesh was building (8f07680), which is when a husk gives up now that the navmeshes exist.
        if (Natives::UNavigationSystem_NavBuildingLockFlags >= 0)
        {
            NavText += FString::Printf(L", build lock 0x%X", static_cast<int32_t>(NavSys->NavBuildingLockFlags));
        }
    }

    int32_t TimesDiscouraged = 0;
    FAIAssignmentInfo* AssignmentInfo = GetCurrent(AI) ? GetCurrent(AI)->GetAssignmentInfo(AI) : nullptr;
    if (AssignmentInfo)
    {
        TStructArray<FAIDiscouragedGoalTimer>& Timers = AssignmentInfo->GetDiscouragedGoalTimers();
        for (int32_t Index = 0; Index < Timers.Num(); ++Index)
        {
            if (Timers[Index].DiscouragedGoalInfo.Actor.Get() == reinterpret_cast<UObject*>(GoalActor))
            {
                TimesDiscouraged = static_cast<int32_t>(Timers[Index].NumberOfTimesMarkedForDiscouragement);
            }
        }
    }

    UE_LOG(LogFortAI, Log, TEXT("AFortAIGoalManager: %s (%s) %s goal %s (%d times in a row): visible %s, always perceived %s, distance %.0f; pawn speed %.0f of %.0f, move status %d; path: %s; %s; discouraged %s"),
        *Named(reinterpret_cast<UObject*>(static_cast<AController*>(AI))), *Named(reinterpret_cast<UObject*>(Pawn)->GetClass()), Reason, *Named(reinterpret_cast<UObject*>(GoalActor)), Frustration.Count,
        BlackboardBool(Blackboard, L"GoalActorIsVisible"), BlackboardBool(Blackboard, L"GoalActorAlwaysPerceived"), GoalActor ? Pawn->GetDistanceTo(GoalActor) : -1.0f,
        Pawn->GetVelocity().Size(), MaxSpeed, static_cast<int32_t>(MoveStatus), *PathText, *NavText,
        *(AssignmentInfo ? FString::Printf(L"%d times", TimesDiscouraged) : FString(L"unavailable (no assignment info lookup)")));
#endif
}

// Whether the encounter's own goal manager lookups were folded away (from 14.10; HookCallSites).
static bool bEncounterSettingsFolded = false;

void AFortAIGoalManager::SetEncounterAssignmentSettings(UFortAIEncounterInfo* Encounter)
{
#if WITH_SERVER_CODE
    if (!UFortAIAssignment::HasAssignmentSettings() || !UFortAIAssignment::HasAssignmentIdentifier() || Natives::UFortAIAssignment_Goals < 0
        || !Member_DefaultEncounterAssignmentSettings.IsAvailable() || !Member_DefaultEnemyAssignmentSettings.IsAvailable())
    {
        return;
    }
    TArray<UObject*>& Assignments = Encounter->EncounterAssignments;
    for (UObject* Object : Assignments)
    {
        UFortAIAssignment* const Assignment = static_cast<UFortAIAssignment*>(Object);
        if (!Assignment)
        {
            continue;
        }
        const FFortAIAssignmentIdentifier& Identifier = Assignment->AssignmentIdentifier;
        const EAssignmentType Type = Identifier.AssignmentType;
        if (!(Type == EAssignmentType::GetEncounter()))
        {
            continue;
        }
        if (Assignment->GetAssignmentSettings())
        {
            return;
        }
        // The assignment's first goal decides, as in 14.00 (0x1BDA810): an FFortAIGoal starts with its actor.
        const FScriptArray& Goals = *reinterpret_cast<const FScriptArray*>(reinterpret_cast<uint8_t*>(Assignment) + Natives::UFortAIAssignment_Goals);
        const bool bHasGoal = Goals.Num() > 0 && static_cast<const FWeakObjectPtr*>(Goals.GetData())->Get();
        UFortAIAssignmentSettings* Settings = bHasGoal ? nullptr : static_cast<UFortAIAssignmentSettings*>(DefaultEnemyAssignmentSettings);
        if (!Settings && UFortAIEncounterInfo::HasDefaultEncounterAssignmentSettings())
        {
            Settings = Encounter->DefaultEncounterAssignmentSettings;
        }
        if (!Settings)
        {
            Settings = DefaultEncounterAssignmentSettings;
        }
        Assignment->AssignmentSettings = reinterpret_cast<UObject*>(Settings);
        UE_LOG(LogFortAI, Log, TEXT("AFortAIGoalManager: encounter %s primary assignment (%s) had no settings, now %s"), *Encounter->GetName(), bHasGoal ? L"with a goal" : L"no goal",
            Settings ? *reinterpret_cast<UObject*>(Settings)->GetName() : L"none");
        return;
    }
#endif
}

AFortAIGoalManager* AFortAIGoalManager::GetCurrentForEncounterAssignments(const UObject* EncounterInfo)
{
    AFortAIGoalManager* GoalManager = GetCurrent(EncounterInfo);
#if WITH_SERVER_CODE
    static TMap<const UObject*, FString> LastDescriptions;
    if (UFortAIEncounterInfo* Encounter = Cast<UFortAIEncounterInfo>(const_cast<UObject*>(EncounterInfo)))
    {
        // UFortAIEncounterInfo::InitializeEncounter and CreateEncounterAssignment (14.00 0x1BE01A0, 0x1BD2AE0) give an
        // assignment without settings the goal manager's: the enemies' without a goal, else the encounter's own default,
        // else the encounters'. 14.10 (0x1C8D250, 0x1C81FA0) folded the empty GetCurrent away there, so no call is left
        // to redirect. This lookup runs before an assignment is used: InitializeEncounter's own first, then the spawn
        // queries'. An encounter default the build did set is kept.
        if (GoalManager && bEncounterSettingsFolded)
        {
            GoalManager->SetEncounterAssignmentSettings(Encounter);
        }
        FString Description = DescribeEncounterAssignments(GoalManager, Encounter);
        FString& Last = LastDescriptions.FindOrAdd(EncounterInfo);
        if (!Last.Equals(Description))
        {
            UE_LOG(LogFortAI, Log, TEXT("AFortAIGoalManager: encounter %s primary assignment lookup: %s"), *Encounter->GetName(), *Description);
            Last = MoveTemp(Description);
        }
    }
#endif
    return GoalManager;
}

TStructArray<FAIDiscouragedGoalTimer>& FAIAssignmentInfo::GetDiscouragedGoalTimers() const
{
    return *reinterpret_cast<TStructArray<FAIDiscouragedGoalTimer>*>(reinterpret_cast<uintptr_t>(this) + Natives::FAIAssignmentInfo_DiscouragedGoalTimers);
}

void FAIAssignmentInfo::ClearExpiredFrustrationDiscouragements(double CurrentTime)
{
    TStructArray<FAIDiscouragedGoalTimer>& Timers = GetDiscouragedGoalTimers();
    for (int32_t Index = Timers.Num() - 1; Index >= 0; --Index)
    {
        if (Timers[Index].ExpirationTime <= CurrentTime)
        {
            Timers.RemoveAt(Index);
        }
    }
}

FAIAssignmentInfo* AFortAIGoalManager::GetAssignmentInfo(AFortAIController* AI)
{
    if (!AI || !Finder::ResolveGoalDiscouragementLive())
    {
        return nullptr;
    }
    // 10.20 (CL-8456527) keys ActiveAIAssignments by the AI's UAIGoalComponent.
    return static_cast<FAIAssignmentInfo*>(Natives::AFortAIGoalManager_GetAssignmentInfo(this, AI->GetGoalUser(reinterpret_cast<UObject*>(static_cast<AController*>(AI)))));
}

// IFortAIEncounterInfoOwnerInterface::GetEncounterInfo on Pawn, as the goal manager asks an AFortAIPawn for its
// encounter (6.20 CL-4497486 0xAC6B20 calls the interface's slot 2 at pawn +0x780).
static UFortAIEncounterInfo* GetEncounterInfoOf(AFortAIPawn* Pawn)
{
    if (!Pawn || !Natives::UObject_GetInterfaceAddress || Natives::IFortAIEncounterInfoOwnerInterface_GetEncounterInfoIndex < 0)
    {
        return nullptr;
    }
    void* EncounterInfoOwner = Natives::UObject_GetInterfaceAddress(reinterpret_cast<UObject*>(Pawn), UFortAIEncounterInfoOwnerInterface::StaticClass());
    return EncounterInfoOwner ? CallVirtual<UFortAIEncounterInfo*>(EncounterInfoOwner, Natives::IFortAIEncounterInfoOwnerInterface_GetEncounterInfoIndex) : nullptr;
}

static AFortAIController* AIControllerOf(AFortAIPawn* Pawn)
{
    return Pawn ? Cast<AFortAIController>(reinterpret_cast<UObject*>(static_cast<AController*>(Pawn->Controller))) : nullptr;
}

static UObject* AsObject(AFortAIController* AI)
{
    return reinterpret_cast<UObject*>(static_cast<AController*>(AI));
}

void AFortAIGoalManager::AddValidGoalsForAIToEQI(AFortAIPawn* Pawn, void* QueryInstance)
{
#if WITH_SERVER_CODE
    if (!Pawn)
    {
        return;
    }
    // 6.20 copies the encounter's assignments before it walks them; nothing on the way changes them.
    if (UFortAIEncounterInfo* EncounterInfo = GetEncounterInfoOf(Pawn))
    {
        AddValidGoalsForAIToEQI(Pawn, EncounterInfo->EncounterAssignments, QueryInstance);
    }
    AddValidGoalsForAIToEQI(Pawn, WorldAssignments, QueryInstance);
#endif
}

void AFortAIGoalManager::AddValidGoalsForAIToEQI(AFortAIPawn* Pawn, const TArray<UObject*>& Assignments, void* QueryInstance)
{
#if WITH_SERVER_CODE
    AFortAIController* AI = AIControllerOf(Pawn);
    if (!AI || !Natives::UFortAIAssignment_CanPawnUse)
    {
        return;
    }
    for (UObject* Assignment : Assignments)
    {
        if (Assignment && Natives::UFortAIAssignment_CanPawnUse(Assignment, AI->GetGoalUser(reinterpret_cast<UObject*>(Pawn))))
        {
            static_cast<UFortAIAssignment*>(Assignment)->AddValidGoalsForAIToEQI(AI, Pawn, QueryInstance);
        }
    }
#endif
}

void AFortAIGoalManager::AddValidGoalsForAI(AFortAIPawn* Pawn, TArray<FFortAIAssignmentGoalInfo>& OutGoals)
{
#if WITH_SERVER_CODE
    if (!Pawn)
    {
        return;
    }
    if (UFortAIEncounterInfo* EncounterInfo = GetEncounterInfoOf(Pawn))
    {
        AddValidGoalsForAI(Pawn, EncounterInfo->EncounterAssignments, OutGoals);
    }
    AddValidGoalsForAI(Pawn, WorldAssignments, OutGoals);
#endif
}

void AFortAIGoalManager::AddValidGoalsForAI(AFortAIPawn* Pawn, const TArray<UObject*>& Assignments, TArray<FFortAIAssignmentGoalInfo>& OutGoals)
{
#if WITH_SERVER_CODE
    AFortAIController* AI = AIControllerOf(Pawn);
    if (!AI || !Natives::UFortAIAssignment_CanPawnUse)
    {
        return;
    }
    for (UObject* Assignment : Assignments)
    {
        if (Assignment && Natives::UFortAIAssignment_CanPawnUse(Assignment, AI->GetGoalUser(reinterpret_cast<UObject*>(Pawn))))
        {
            static_cast<UFortAIAssignment*>(Assignment)->AddValidGoalsForAI(AI, Pawn, OutGoals);
        }
    }
#endif
}

void AFortAIGoalManager::SetSuppressGoalUpdatesForAI(AFortAIController* AI, bool bSuppress)
{
#if WITH_SERVER_CODE
    FAIAssignmentInfo* AssignmentInfo = GetAssignmentInfo(AI);
    if (!AssignmentInfo || Natives::FAIAssignmentInfo_LastQueryResult < 0)
    {
        return;
    }
    if (!bSuppress && AssignmentInfo->bSuppressGoalUpdates && AssignmentInfo->LastQueryResult.IsValid())
    {
        const TSharedPtr<FEnvQueryResult> LastQueryResult = AssignmentInfo->LastQueryResult;
        const bool bHasPawn = AFortAIController::HasMyFortPawn() ? AI->MyFortPawn != nullptr : AI->GetPawn() != nullptr;
        if (bHasPawn && Natives::AFortAIGoalManager_HandleGoalQueryResult)
        {
            Natives::AFortAIGoalManager_HandleGoalQueryResult(this, AI->GetGoalUser(AsObject(AI)), AssignmentInfo, &LastQueryResult);
        }
    }
    AssignmentInfo->bSuppressGoalUpdates = bSuppress;
    if (!bSuppress)
    {
        AssignmentInfo->LastQueryResult = TSharedPtr<FEnvQueryResult>();
    }
#endif
}

void AFortAIGoalManager::RegisterAIForGoalDetection(AFortAIController* AI)
{
    // 10.20+ (CL-8456527) registers the AI's UAIGoalComponent, which the AI may not have.
    UObject* User = AI ? AI->GetGoalUser(AsObject(AI)) : nullptr;
    if (User && Natives::AFortAIGoalManager_RegisterAIForGoalDetection)
    {
        Natives::AFortAIGoalManager_RegisterAIForGoalDetection(this, User);
    }
    else if (IsFolded())
    {
        if (UAIGoalComponent* const GoalComponent = Cast<UAIGoalComponent>(User))
        {
            RegisterGoalComponent(GoalComponent);
        }
    }
}

void AFortAIGoalManager::UnregisterAIForGoalDetection(AFortAIController* AI)
{
    UObject* User = AI ? AI->GetGoalUser(AsObject(AI)) : nullptr;
    if (User && Natives::AFortAIGoalManager_UnregisterAIForGoalDetection)
    {
        Natives::AFortAIGoalManager_UnregisterAIForGoalDetection(this, User);
    }
    else if (IsFolded())
    {
        if (UAIGoalComponent* const GoalComponent = Cast<UAIGoalComponent>(User))
        {
            UnregisterGoalComponent(GoalComponent);
        }
    }
}

bool AFortAIGoalManager::SetFrustrationDiscouragement(AFortAIController* AI, float DiscouragementDuration)
{
#if WITH_SERVER_CODE
    if (Natives::AFortAIGoalManager_SetFrustrationDiscouragement)
    {
        // 5.0+ keeps Epic's (it also passes the pawn's location to the world's UFortNavSystem first). 10.20's
        // (CL-8456527 0x1022280) takes the AI's UAIGoalComponent and calls its virtuals.
        return AI ? Natives::AFortAIGoalManager_SetFrustrationDiscouragement(this, AI->GetGoalUser(reinterpret_cast<UObject*>(static_cast<AController*>(AI))), DiscouragementDuration) : false;
    }

    FAIAssignmentInfo* AssignmentInfo = GetAssignmentInfo(AI);
    UWorld* World = AssignmentInfo ? GetWorld() : nullptr;
    if (!World)
    {
        return false;
    }

    const double CurrentTime = World->GetTimeSeconds();
    AssignmentInfo->ClearExpiredFrustrationDiscouragements(CurrentTime);

    FFortAIGoalInfo& CurrentGoal = AssignmentInfo->CurrentGoal;
    TStructArray<FAIDiscouragedGoalTimer>& Timers = AssignmentInfo->GetDiscouragedGoalTimers();
    for (int32_t Index = 0; Index < Timers.Num(); ++Index)
    {
        FAIDiscouragedGoalTimer& Timer = Timers[Index];
        FFortAIGoalInfo& DiscouragedGoalInfo = Timer.DiscouragedGoalInfo;
        if (DiscouragedGoalInfo.Actor == CurrentGoal.Actor)
        {
            // 15.50 0x1FEDD30 keeps the later end of the two.
            Timer.ExpirationTime = IsFolded() ? FMath::Max(static_cast<double>(Timer.ExpirationTime), CurrentTime + DiscouragementDuration) : CurrentTime + DiscouragementDuration;
            Timer.NumberOfTimesMarkedForDiscouragement = Timer.NumberOfTimesMarkedForDiscouragement + 1;
            return true;
        }
    }

    FAIDiscouragedGoalTimer& Timer = Timers.AddDefaulted();
    FFortAIGoalInfo& DiscouragedGoalInfo = Timer.DiscouragedGoalInfo;
    FMemory::Memcpy(&DiscouragedGoalInfo, &CurrentGoal, FFortAIGoalInfo::StaticStruct()->GetStructureSize());
    Timer.ExpirationTime = CurrentTime + DiscouragementDuration;
    Timer.NumberOfTimesMarkedForDiscouragement = 1;
    return true;
#else
    return false;
#endif
}

void AFortAIGoalManager::SetCurrentGoalDiscouragement(UObject* WorldContext, AFortAIController* AI)
{
#if WITH_SERVER_CODE
    // What the build keeps of Epic's body (12.60 CL-13315662: exec 0x7FF61813D3F0 -> 0x7FF61704C190 -> 0x7FF6170A2E20) is
    // only AI->FindComponentByClass<UAIGoalComponent>() (the goal user SetFrustrationDiscouragement takes from 10.20 on);
    // the rest was folded away past the stripped GetCurrent (21.40's body, 0x15338E850, is empty). So: GetCurrent, then
    // SetFrustrationDiscouragement on the AI. No build shows Epic's duration; Core's is UFortBTTask_SetFrustrationDiscouragement's
    // native default (BT_HuskBase's own task asks 10 s).
    constexpr float DefaultDiscouragementDuration = 60.f;
    if (AFortAIGoalManager* GoalManager = GetCurrent(WorldContext))
    {
        GoalManager->SetFrustrationDiscouragement(AI, DefaultDiscouragementDuration);
        // GAB_Hunting's call: the hunt found no way to its goal (the pawn or the goal distance stopped changing).
        LogFrustratedAI(AI, L"gave up hunting");
    }
#endif
}

DEFINE_FUNCTION(AFortAIGoalManager::execSetCurrentGoalDiscouragement)
{
    P_GET_OBJECT(UObject, Z_Param_WorldContext);
    P_GET_OBJECT(AFortAIController, Z_Param_AI);
    P_FINISH;
    P_NATIVE_BEGIN;
    AFortAIGoalManager::SetCurrentGoalDiscouragement(Z_Param_WorldContext, Z_Param_AI);
    P_NATIVE_END;
}

void AFortAIGoalManager::HookNatives()
{
    if (UFunction* Function = StaticFunction_SetCurrentGoalDiscouragement(); Function && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        Function->SetNativeFunc(&execSetCurrentGoalDiscouragement);
        UE_LOG(LogFortAI, Log, TEXT("Hook AFortAIGoalManager::SetCurrentGoalDiscouragement: native"));
    }
#if WITH_SERVER_CODE
    // 16.00 (CL-15685441, execs 0x4C69964 to 0x4C6B75C): what they call only gets the world.
    if (!IsFolded() || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    const auto SetNative = [](UFunction* Function, FNativeFuncPtr Native)
    {
        if (Function)
        {
            Function->SetNativeFunc(Native);
            UE_LOG(LogFortAI, Log, TEXT("Hook AFortAIGoalManager::%s: native"), *Function->GetName());
        }
    };
    SetNative(FindStaticFunction_AddGoalToWorldAssignment(), &execAddGoalToWorldAssignment);
    SetNative(FindStaticFunction_AddGoalsToWorldAssignment(), &execAddGoalsToWorldAssignment);
    SetNative(FindStaticFunction_CreateWorldAssignment(), &execCreateWorldAssignment);
    SetNative(FindStaticFunction_RemoveGoalFromWorldAssignment(), &execRemoveGoalFromWorldAssignment);
    SetNative(FindStaticFunction_RemoveGoalsFromWorldAssignment(), &execRemoveGoalsFromWorldAssignment);
    SetNative(FindStaticFunction_RemoveWorldAssignment(), &execRemoveWorldAssignment);
#endif
}

UObject* AFortAIController::GetEncounterInfo()
{
    Reflection::FParams Params(StaticFunction_GetEncounterInfo());
    return Params.Call(this) ? Params.Take<UObject*>(L"ReturnValue") : nullptr;
}

bool AFortAIGoalManager::IsFolded()
{
    return Natives::AFortAIGoalManager_bFolded;
}

// The map's values as it holds them: FAIAssignmentInfo's (15.50 and 16.00: 0x80 bytes) moved as bytes, as the engine moves them.
struct alignas(8) FActiveAIAssignment
{
    uint8_t Info[0x80];
};
using FActiveAIAssignments = TMap<UObject*, FActiveAIAssignment>;

static FActiveAIAssignments& ActiveAIAssignmentsOf(AFortAIGoalManager* GoalManager)
{
    return *reinterpret_cast<FActiveAIAssignments*>(reinterpret_cast<uint8_t*>(GoalManager) + Natives::AFortAIGoalManager_ActiveAIAssignments);
}

void AFortAIGoalManager::RegisterGoalComponent(UAIGoalComponent* GoalComponent)
{
#if WITH_SERVER_CODE
    if (!IsFolded() || !CallVirtual<bool>(GoalComponent, Natives::UAIGoalComponent_RegisterForGoalDetectionIndex + 2))
    {
        return;
    }
    FActiveAIAssignments& Assignments = ActiveAIAssignmentsOf(this);
    if (Assignments.Contains(GoalComponent))
    {
        return;
    }
    FActiveAIAssignment Assignment{};
    FAIAssignmentInfo::StaticStruct()->InitializeStruct(&Assignment);
    Natives::AFortAIGoalManager_UpdateGoal(this, GoalComponent, &Assignment);
    Assignments.Add(GoalComponent, Assignment);

    // Core's, for the match log: the first registrations, by what they are of.
    static int32_t Lines = 0;
    if (Lines < 20)
    {
        ++Lines;
        AActor* const Owner = GoalComponent->GetOwner();
        UE_LOG(LogFortAI, Log, TEXT("AFortAIGoalManager: %s takes goals (%d components do)"), Owner ? *reinterpret_cast<UObject*>(Owner)->GetName() : *GoalComponent->GetName(), Assignments.Num());
    }
#endif
}

void AFortAIGoalManager::UnregisterGoalComponent(UAIGoalComponent* GoalComponent)
{
#if WITH_SERVER_CODE
    if (!IsFolded())
    {
        return;
    }
    FActiveAIAssignments& Assignments = ActiveAIAssignmentsOf(this);
    FActiveAIAssignment* const Assignment = Assignments.Find(GoalComponent);
    if (!Assignment)
    {
        return;
    }
    UWorld* const World = GetWorld();
    Natives::FAIAssignmentInfo_Clear(Assignment, GoalComponent, World ? World->GetTimeSeconds() : 0.0f);
    FAIAssignmentInfo::StaticStruct()->DestroyStruct(Assignment);
    Assignments.Remove(GoalComponent);
    reinterpret_cast<TArray<UObject*>*>(reinterpret_cast<uint8_t*>(this) + Natives::AFortAIGoalManager_PendingGoalUpdates)->RemoveSingle(GoalComponent);
#endif
}

TArray<UObject*>* AFortAIGoalManager::AssignmentListOf(const FFortAIAssignmentIdentifier& Identifier, UFortAIEncounterInfo* EncounterInfo)
{
    const EAssignmentType Type = Identifier.AssignmentType;
    if (Type == EAssignmentType::GetEncounter())
    {
        return EncounterInfo ? &static_cast<TArray<UObject*>&>(EncounterInfo->EncounterAssignments) : nullptr;
    }
    return Type == EAssignmentType::GetWorld() ? &static_cast<TArray<UObject*>&>(WorldAssignments) : Type == EAssignmentType::GetEnemy() ? &static_cast<TArray<UObject*>&>(WorldEnemyAssignments) : nullptr;
}

// 15.50 0x1FD48D0.
UObject* AFortAIGoalManager::FindAssignmentInList(const FFortAIAssignmentIdentifier& Identifier, const TArray<UObject*>& Assignments)
{
    const EAssignmentType Type = Identifier.AssignmentType;
    const FGameplayTagContainer& Tags = Identifier.AssignmentGameplayTags;
    for (UObject* const Object : Assignments)
    {
        if (!Object)
        {
            continue;
        }
        const FFortAIAssignmentIdentifier& Other = static_cast<UFortAIAssignment*>(Object)->AssignmentIdentifier;
        const FGameplayTagContainer& OtherTags = Other.AssignmentGameplayTags;
        bool bSameTags = Tags.Num() == OtherTags.Num();
        for (int32_t Index = 0; bSameTags && Index < Tags.GameplayTags.Num(); ++Index)
        {
            bSameTags = OtherTags.GameplayTags.Contains(Tags.GameplayTags[Index]);
        }
        if (bSameTags && static_cast<EAssignmentType>(Other.AssignmentType) == Type
            && (Type == EAssignmentType::GetEncounter() || static_cast<EFortTeam>(Other.AssignmentTeam) == static_cast<EFortTeam>(Identifier.AssignmentTeam)))
        {
            return Object;
        }
    }
    return nullptr;
}

// 15.50 0x1F78FB0.
UObject* AFortAIGoalManager::CreateAssignment(const FFortAIAssignmentIdentifier& Identifier, UFortAIEncounterInfo* EncounterInfo, UFortAIAssignmentSettings* AssignmentSettings, UClass* GoalProvider)
{
    UFortAIAssignment* const Assignment = NewObject<UFortAIAssignment>(reinterpret_cast<UObject*>(this), UFortAIAssignment::StaticClass());
    if (!Assignment)
    {
        return nullptr;
    }
    Assignment->AssignmentSettings = reinterpret_cast<UObject*>(AssignmentSettings);
    FFortAIAssignmentIdentifier& NewIdentifier = Assignment->AssignmentIdentifier;
    FFortAIAssignmentIdentifier::StaticStruct()->CopyScriptStruct(&NewIdentifier, &Identifier);
    if (GoalProvider && UFortAIAssignment::HasGoalProvider())
    {
        UFortAIGoalProvider* const Provider = NewObject<UFortAIGoalProvider>(Assignment, GoalProvider);
        Assignment->GoalProvider = Provider;
        if (Provider)
        {
            Provider->EncounterInfo = EncounterInfo;
            Provider->InitializeGoalProvider(GetWorld(), Assignment);
        }
    }
    return Assignment;
}

UObject* AFortAIGoalManager::FindOrCreateAssignment(const FFortAIAssignmentIdentifier& Identifier, UFortAIEncounterInfo* EncounterInfo, UFortAIAssignmentSettings* AssignmentSettings, UClass* GoalProvider, EAssignmentCreationResult& OutResult)
{
    OutResult = EAssignmentCreationResult::GetAssignmentNotFoundOrCreated();
    TArray<UObject*>* const Assignments = AssignmentListOf(Identifier, EncounterInfo);
    if (!Assignments)
    {
        return nullptr;
    }
    if (UObject* const Found = FindAssignmentInList(Identifier, *Assignments))
    {
        OutResult = EAssignmentCreationResult::GetAssignmentFound();
        return Found;
    }
    UObject* const Assignment = AssignmentSettings ? CreateAssignment(Identifier, EncounterInfo, AssignmentSettings, GoalProvider) : nullptr;
    if (Assignment)
    {
        Assignments->Add(Assignment);
        OutResult = EAssignmentCreationResult::GetAssignmentCreated();
        UE_LOG(LogFortAI, Log, TEXT("AFortAIGoalManager: created %s (%s) with %s, goal provider %s"), *Assignment->GetName(), *static_cast<EAssignmentType>(Identifier.AssignmentType).ToString(), *Named(reinterpret_cast<UObject*>(AssignmentSettings)),
            *Named(GoalProvider));
    }
    return Assignment;
}

void AFortAIGoalManager::AddGoalsToWorldAssignment(const UObject* WorldContextObject, const FFortAIAssignmentIdentifier& AssignmentIdentifier, const TStructArray<FFortAIGoalInfo>& GoalInfos)
{
    for (int32_t Index = 0; Index < GoalInfos.Num(); ++Index)
    {
        AddGoalToWorldAssignment(WorldContextObject, AssignmentIdentifier, GoalInfos[Index]);
    }
}

void AFortAIGoalManager::RemoveGoalsFromWorldAssignment(const UObject* WorldContextObject, const FFortAIAssignmentIdentifier& AssignmentIdentifier, const TStructArray<FFortAIGoalInfo>& GoalInfos)
{
    for (int32_t Index = 0; Index < GoalInfos.Num(); ++Index)
    {
        RemoveGoalFromWorldAssignment(WorldContextObject, AssignmentIdentifier, GoalInfos[Index]);
    }
}

void AFortAIGoalManager::AddGoalToWorldAssignment(const UObject* WorldContextObject, const FFortAIAssignmentIdentifier& AssignmentIdentifier, const FFortAIGoalInfo& GoalInfo)
{
#if WITH_SERVER_CODE
    AFortAIGoalManager* const GoalManager = static_cast<EAssignmentType>(AssignmentIdentifier.AssignmentType) == EAssignmentType::GetWorld() ? GetCurrent(WorldContextObject) : nullptr;
    if (UFortAIAssignment* const Assignment = GoalManager ? static_cast<UFortAIAssignment*>(FindAssignmentInList(AssignmentIdentifier, GoalManager->WorldAssignments)) : nullptr)
    {
        Assignment->AddGoal(GoalInfo);
    }
#endif
}

void AFortAIGoalManager::RemoveGoalFromWorldAssignment(const UObject* WorldContextObject, const FFortAIAssignmentIdentifier& AssignmentIdentifier, const FFortAIGoalInfo& GoalInfo)
{
#if WITH_SERVER_CODE
    AFortAIGoalManager* const GoalManager = static_cast<EAssignmentType>(AssignmentIdentifier.AssignmentType) == EAssignmentType::GetWorld() ? GetCurrent(WorldContextObject) : nullptr;
    if (UFortAIAssignment* const Assignment = GoalManager ? static_cast<UFortAIAssignment*>(FindAssignmentInList(AssignmentIdentifier, GoalManager->WorldAssignments)) : nullptr)
    {
        Assignment->RemoveGoal(GoalInfo);
    }
#endif
}

EAssignmentCreationResult AFortAIGoalManager::CreateWorldAssignment(const UObject* WorldContextObject, FFortAIAssignmentIdentifier& WorldAssignmentIdentifier, UFortAIAssignmentSettings* AssignmentSettings, UClass* GoalProvider)
{
    EAssignmentCreationResult Result = EAssignmentCreationResult::GetAssignmentNotFoundOrCreated();
#if WITH_SERVER_CODE
    WorldAssignmentIdentifier.AssignmentType = EAssignmentType::GetWorld();
    if (AFortAIGoalManager* const GoalManager = GetCurrent(WorldContextObject))
    {
        GoalManager->FindOrCreateAssignment(WorldAssignmentIdentifier, nullptr, AssignmentSettings, GoalProvider, Result);
    }
#endif
    return Result;
}

// 15.50 0x1FEAC70, for the World type.
void AFortAIGoalManager::RemoveWorldAssignment(const UObject* WorldContextObject, FFortAIAssignmentIdentifier& AssignmentIdentifier)
{
#if WITH_SERVER_CODE
    AssignmentIdentifier.AssignmentType = EAssignmentType::GetWorld();
    AFortAIGoalManager* const GoalManager = GetCurrent(WorldContextObject);
    TArray<UObject*>* const Assignments = GoalManager ? GoalManager->AssignmentListOf(AssignmentIdentifier, nullptr) : nullptr;
    if (UObject* const Assignment = Assignments ? FindAssignmentInList(AssignmentIdentifier, *Assignments) : nullptr)
    {
        Assignment->MarkPendingKill();
        Assignments->RemoveSingle(Assignment);
    }
#endif
}

template <typename T>
static T& Parm(Reflection::FParams& Params, const wchar_t* Name)
{
    return *static_cast<T*>(Params.GetSteppedAddress(Name));
}

DEFINE_FUNCTION(AFortAIGoalManager::execAddGoalToWorldAssignment)
{
    Reflection::FParams Params(StaticFunction_AddGoalToWorldAssignment(), true);
    Params.Step(TheStack);
    AddGoalToWorldAssignment(Parm<UObject*>(Params, L"WorldContextObject"), Parm<FFortAIAssignmentIdentifier>(Params, L"AssignmentIdentifier"), Parm<FFortAIGoalInfo>(Params, L"GoalInfo"));
}

DEFINE_FUNCTION(AFortAIGoalManager::execAddGoalsToWorldAssignment)
{
    Reflection::FParams Params(StaticFunction_AddGoalsToWorldAssignment(), true);
    Params.Step(TheStack);
    AddGoalsToWorldAssignment(Parm<UObject*>(Params, L"WorldContextObject"), Parm<FFortAIAssignmentIdentifier>(Params, L"AssignmentIdentifier"), Parm<TStructArray<FFortAIGoalInfo>>(Params, L"GoalInfos"));
}

DEFINE_FUNCTION(AFortAIGoalManager::execRemoveGoalFromWorldAssignment)
{
    Reflection::FParams Params(StaticFunction_RemoveGoalFromWorldAssignment(), true);
    Params.Step(TheStack);
    RemoveGoalFromWorldAssignment(Parm<UObject*>(Params, L"WorldContextObject"), Parm<FFortAIAssignmentIdentifier>(Params, L"AssignmentIdentifier"), Parm<FFortAIGoalInfo>(Params, L"GoalInfo"));
}

DEFINE_FUNCTION(AFortAIGoalManager::execRemoveGoalsFromWorldAssignment)
{
    Reflection::FParams Params(StaticFunction_RemoveGoalsFromWorldAssignment(), true);
    Params.Step(TheStack);
    RemoveGoalsFromWorldAssignment(Parm<UObject*>(Params, L"WorldContextObject"), Parm<FFortAIAssignmentIdentifier>(Params, L"AssignmentIdentifier"), Parm<TStructArray<FFortAIGoalInfo>>(Params, L"GoalInfos"));
}

DEFINE_FUNCTION(AFortAIGoalManager::execCreateWorldAssignment)
{
    Reflection::FParams Params(StaticFunction_CreateWorldAssignment(), true);
    Params.Step(TheStack);
    FFortAIAssignmentIdentifier& Identifier = Parm<FFortAIAssignmentIdentifier>(Params, L"WorldAssignmentIdentifier");
    const EAssignmentCreationResult Result = CreateWorldAssignment(Parm<UObject*>(Params, L"WorldContextObject"), Identifier, Parm<UFortAIAssignmentSettings*>(Params, L"AssignmentSettings"), Parm<UClass*>(Params, L"GoalProvider"));
    FFortAIAssignmentIdentifier::StaticStruct()->CopyScriptStruct(Params.GetSteppedAddress(L"AssignmentIdentifier"), &Identifier);
    *static_cast<uint8_t*>(Params.GetSteppedAddress(L"CreationResult")) = Result;
}

DEFINE_FUNCTION(AFortAIGoalManager::execRemoveWorldAssignment)
{
    Reflection::FParams Params(StaticFunction_RemoveWorldAssignment(), true);
    Params.Step(TheStack);
    RemoveWorldAssignment(Parm<UObject*>(Params, L"WorldContextObject"), Parm<FFortAIAssignmentIdentifier>(Params, L"AssignmentIdentifier"));
}

UObject* AFortAIGoalManager::FindAssignment(const FFortAIAssignmentIdentifier& Identifier, UObject* EncounterInfo)
{
    if (IsFolded())
    {
        TArray<UObject*>* const Assignments = AssignmentListOf(Identifier, Cast<UFortAIEncounterInfo>(EncounterInfo));
        return Assignments ? FindAssignmentInList(Identifier, *Assignments) : nullptr;
    }
    if (!Natives::AFortAIGoalManager_FindAssignmentInList)
    {
        return nullptr;
    }

    const EAssignmentType Type = Identifier.AssignmentType;
    const uint8_t TypeValue = static_cast<uint8_t>(Type);
    if (Type == EAssignmentType::GetEncounter())
    {
        UFortAIEncounterInfo* Encounter = Cast<UFortAIEncounterInfo>(EncounterInfo);
        if (!Encounter)
        {
            return nullptr;
        }
        TArray<UObject*>& Assignments = Encounter->EncounterAssignments;
        return Natives::AFortAIGoalManager_FindAssignmentInList(this, &Identifier, &Assignments, TypeValue - 1);
    }
    if (Type == EAssignmentType::GetWorld())
    {
        TArray<UObject*>& Assignments = WorldAssignments;
        return Natives::AFortAIGoalManager_FindAssignmentInList(this, &Identifier, &Assignments, TypeValue - 2);
    }
    if (Type == EAssignmentType::GetEnemy())
    {
        TArray<UObject*>& Assignments = WorldEnemyAssignments;
        return Natives::AFortAIGoalManager_FindAssignmentInList(this, &Identifier, &Assignments, TypeValue - 2);
    }
    return nullptr;
}

UObject* AFortAIGoalManager::FindOrCreateAssignmentForAI(const FFortAIAssignmentIdentifier& Identifier, AFortAIController* AI, UFortAIAssignmentSettings* OptionalAssignmentSettings, UClass* OptionalGoalProvider)
{
    const EAssignmentType Type = Identifier.AssignmentType;
    UObject* const EncounterInfo = Type == EAssignmentType::GetEncounter() ? AI->GetEncounterInfo() : nullptr;
    if ((!Natives::AFortAIGoalManager_FindOrCreateAssignment && !IsFolded()) || !Member_DefaultEncounterAssignmentSettings.IsAvailable() || !Member_DefaultEnemyAssignmentSettings.IsAvailable())
    {
        return FindAssignment(Identifier, EncounterInfo);
    }

    UFortAIAssignmentSettings* Settings = OptionalAssignmentSettings;
    if (!Settings)
    {
        Settings = Type == EAssignmentType::GetEnemy() ? DefaultEnemyAssignmentSettings : DefaultEncounterAssignmentSettings;
    }
    if (IsFolded())
    {
        EAssignmentCreationResult Result = EAssignmentCreationResult::GetAssignmentNotFoundOrCreated();
        return FindOrCreateAssignment(Identifier, Cast<UFortAIEncounterInfo>(EncounterInfo), Settings, OptionalGoalProvider, Result);
    }
    uint8_t CreationResult = 0;
    return Natives::AFortAIGoalManager_FindOrCreateAssignment(reinterpret_cast<UObject*>(this), reinterpret_cast<UObject*>(static_cast<AController*>(AI)), &Identifier, EncounterInfo,
        reinterpret_cast<UObject*>(Settings), &OptionalGoalProvider, &CreationResult);
}

void AFortAIGoalManager::HookCallSites()
{
    UObject* GoalManagerDefault = StaticClass()->GetDefaultObject(false);
    UObject* DirectorDefault = AFortAIDirector::StaticClass()->GetDefaultObject(false);
    void** GoalManagerVTable = GoalManagerDefault ? *reinterpret_cast<void***>(GoalManagerDefault) : nullptr;
    void** DirectorVTable = DirectorDefault ? *reinterpret_cast<void***>(DirectorDefault) : nullptr;

    uintptr_t Stub = 0;
    // Finder's API (std::vector out parameters), kept by rule.
    std::vector<uint8_t*> DirectorCalls;
    std::vector<uint8_t*> EncounterCalls;
    const std::vector<uint8_t*> GoalManagerCalls = Finder::GoalManagerGetCurrentCalls(GoalManagerVTable, DirectorVTable, StaticClass()->GetPropertiesSize(), AFortAIDirector::StaticClass()->GetPropertiesSize(), AActor::StaticClass()->GetPropertiesSize(), Natives::UObject_GetWorldIndex, UFortAIEncounterInfo::EncounterAssignmentsOffset(), Stub, DirectorCalls, EncounterCalls);
    const auto DefaultVTable = [](UClass* Class) -> void**
    {
        UObject* const Default = Class ? Class->GetDefaultObject(false) : nullptr;
        return Default ? *reinterpret_cast<void***>(Default) : nullptr;
    };
    if (!Stub && UFortAIAssignment::GoalsOffset() >= 0 && FAIAssignmentInfo::StaticStruct() && FAIAssignmentInfo::StaticStruct()->GetStructureSize() == sizeof(FActiveAIAssignment)
        && Finder::ResolveFoldedGoalManagerLive(GoalManagerVTable, DefaultVTable(AActor::StaticClass()), DefaultVTable(UAIGoalComponent::StaticClass()), DefaultVTable(UActorComponent::StaticClass()), CombinedQueriesOffset(),
            FAIAssignmentInfo::WaitingForQueryResponseOffset()))
    {
        Natives::UFortAIAssignment_Goals = UFortAIAssignment::GoalsOffset();
        UFortAIEncounterInfo::HookEncounterAssignments();
        UAIGoalComponent::HookVTables();
        return;
    }
    // Read before the calls are redirected: the encounter's CreateEncounterAssignment asks for the goal manager first.
    UFunction* const CreateEncounterAssignment = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortAIEncounterInfo:CreateEncounterAssignment");
    bEncounterSettingsFolded = Stub && CreateEncounterAssignment && !Finder::FirstCallInImplementation(CreateEncounterAssignment, Stub);
    for (uint8_t* Call : GoalManagerCalls)
    {
        if (Hooks::RedirectCall(L"AFortAIGoalManager::GetCurrent", Call, reinterpret_cast<void*>(&AFortAIGoalManager::GetCurrent)))
        {
            Natives::AFortAIGoalManager_GetCurrentCalls.push_back(Call);
        }
    }
    // 5.0+: the encounter's primary assignment lookup (FindAssignment inlined), which its spawn queries' contexts use.
    for (uint8_t* Call : EncounterCalls)
    {
        if (Hooks::RedirectCall(L"AFortAIGoalManager::GetCurrent (encounter assignments)", Call, reinterpret_cast<void*>(&AFortAIGoalManager::GetCurrentForEncounterAssignments)))
        {
            Natives::AFortAIGoalManager_GetCurrentCalls.push_back(Call);
        }
    }
    // What tells a goal manager user the compiler kept apart from one it folded past GetCurrent (Finder::IsFoldedGoalManagerUser).
    Natives::AFortAIGoalManager_GetCurrentStub = Stub;
    for (uint8_t* Call : DirectorCalls)
    {
        Hooks::RedirectCall(L"AFortAIDirector::GetCurrent", Call, reinterpret_cast<void*>(&AFortAIDirector::GetCurrent));
    }

    // Query tests that skip every item without their manager (21.40 UFortQueryTest_GoalMarkedByPlayer::RunTest
    // 0x153458180, UFortQueryTest_GoalWithinTetheredBounds::RunTest 0x15345A7B0, UFortQueryTest_HasNearbyEncounterGoals::
    // RunTest 0x15345B060): Defenders ignored the target their player marked and the reach of their post, and patrols
    // started and ended beside encounter goals.
    for (const wchar_t* TestPath : { L"/Script/FortniteGame.FortQueryTest_GoalMarkedByPlayer", L"/Script/FortniteGame.FortQueryTest_GoalWithinTetheredBounds" })
    {
        if (uint8_t* Call = Finder::FortQueryTestGetCurrentCall(TestPath))
        {
            Hooks::RedirectCall(L"UFortQueryTest::RunTest AFortAIGoalManager::GetCurrent", Call, reinterpret_cast<void*>(&AFortAIGoalManager::GetCurrent));
        }
    }
    if (uint8_t* Call = Finder::FortQueryTestGetCurrentCall(L"/Script/FortniteGame.FortQueryTest_HasNearbyEncounterGoals"))
    {
        Hooks::RedirectCall(L"UFortQueryTest_HasNearbyEncounterGoals::RunTest AFortAIDirector::GetCurrent", Call, reinterpret_cast<void*>(&AFortAIDirector::GetCurrent));
    }

    for (const wchar_t* FunctionPath : {
             L"/Script/FortniteGame.FortMission:AddGoalToEncounterAssignment",
             L"/Script/FortniteGame.FortMission:AddGoalsToEncounterAssignment",
             L"/Script/FortniteGame.FortMission:CreateEncounterAssignment",
             L"/Script/FortniteGame.FortMission:FindGoalLocationsForEncounterAssignment",
             L"/Script/FortniteGame.FortMission:RemoveGoalFromEncounterAssignment",
             L"/Script/FortniteGame.FortMission:RemoveGoalsFromEncounterAssignment" })
    {
        UFunction* Function = FindObject<UFunction>(nullptr, FunctionPath);
        uint8_t* Call = Stub && Function ? Finder::FirstCallInImplementation(Function, Stub) : nullptr;
        if (Call && Hooks::RedirectCall(L"AFortAIGoalManager::GetCurrent", Call, reinterpret_cast<void*>(&AFortAIGoalManager::GetCurrent)))
        {
            Natives::AFortAIGoalManager_GetCurrentCalls.push_back(Call);
        }
    }

    Finder::ResolveGoalManagerLive();
}
