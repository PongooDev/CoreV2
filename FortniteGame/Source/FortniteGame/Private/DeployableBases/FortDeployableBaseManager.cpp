#include "pch.h"
#include "DeployableBases/FortDeployableBaseManager.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortGameModeZone.h"
#include "Log.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/ObjectMacros.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

// The byte patterns and Finder's results (std::vector) and the std::find/any_of scans over them are Finder code, kept by rule.
#include <algorithm>
#include <initializer_list>
#include <vector>

bool AFortDeployableBaseManager::WorldInitializedBit(int32_t& OutOffset, uint8_t& OutMask)
{
    if (!Member_bWorldInitialized.IsAvailable())
    {
        return false;
    }
    // The offset first: the mask is only read with it (CoreV2 finder pitfall 2).
    const int32_t Offset = Member_bWorldInitialized.GetOffsetChecked();
    const uint8_t Mask = Member_bWorldInitialized.GetFieldMask();
    if (Offset <= 0 || !Mask)
    {
        return false;
    }
    OutOffset = Offset;
    OutMask = Mask;
    return true;
}

AFortDeployableBaseManager* AFortDeployableBaseManager::GetCurrent(UObject* WorldContextObject)
{
    Reflection::FParams Params(StaticFunction_GetCurrent());
    Params.Set(L"WorldContextObject", WorldContextObject);
    return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<AFortDeployableBaseManager*>(L"ReturnValue") : nullptr;
}

ADeployableBasePlot* AFortDeployableBaseManager::GetDeployableBasePlotFromLocation(const FVector& Location) const
{
    Reflection::FParams Params(StaticFunction_GetDeployableBasePlotFromLocation());
    Params.Set(L"Location", Location);
    return Params.Call(const_cast<AFortDeployableBaseManager*>(this)) ? Params.Take<ADeployableBasePlot*>(L"ReturnValue") : nullptr;
}

namespace
{
    class AFortPlacementActorHorde : public AActor
    {
        DefineUnrealClass(AFortPlacementActor, FortniteGame)

    public:
        DefineUProperty(FGameplayTagContainer, StaticGameplayTags)
    };

    const UProperty* FindProperty(const UObject* Object, const wchar_t* Name, EClassCastFlags Kind)
    {
        const UClass* Class = Object ? Object->GetClass() : nullptr;
        const UProperty* Property = Class ? Class->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
        return Property && Property->GetClass()->HasAnyCastFlag(Kind) ? Property : nullptr;
    }

    // The game state's AFortGameStateDeployableBase::DeployableBaseManager, or null outside a deployable base zone.
    AFortDeployableBaseManager* ManagerOf(UWorld* World, bool& bOutDeployableBaseZone)
    {
        UObject* GameState = World ? reinterpret_cast<UObject*>(World->GetGameState()) : nullptr;
        const UProperty* Property = FindProperty(GameState, L"DeployableBaseManager", CASTCLASS_UObjectProperty);
        bOutDeployableBaseZone = Property != nullptr;
        return Property ? *Property->ContainerPtrToValuePtr<AFortDeployableBaseManager*>(GameState) : nullptr;
    }

    FString NameOf(const UObject* Object)
    {
        return Object ? Object->GetName() : FString(L"none");
    }

    int32_t PlotPlacementActors(UWorld* World)
    {
        const FGameplayTag PlotTag{ FName(L"PlacementActor.DeployableBasePlot", FNAME_Find) };
        int32_t Count = 0;
        for (TObjectIterator<AFortPlacementActorHorde> It; PlotTag.IsValid() && It; ++It)
        {
            const FGameplayTagContainer& Tags = It->StaticGameplayTags;
            Count += It->GetWorld() == World && Tags.HasTag(PlotTag) ? 1 : 0;
        }
        return Count;
    }

}

void AFortDeployableBaseManager::LogWorldInitialization(AFortGameModeZone* GameMode)
{
#if WITH_SERVER_CODE
    UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
    bool bDeployableBaseZone = false;
    AFortDeployableBaseManager* Manager = ManagerOf(World, bDeployableBaseZone);
    if (!bDeployableBaseZone)
    {
        return;
    }

    // Before AFortGameModeDeployableBase's own FinishWorldInitialization, which hands over to the manager
    // (FinishWorldInitialization below).
    const int32_t Placements = PlotPlacementActors(World);
    if (!Manager)
    {
        Log::Error(L"Horde: {} has no deployable base manager at world initialization ({} plot placement actor(s))", *GameMode->GetName(), Placements);
    }
    else
    {
        FDeployableBaseArray& Array = Manager->DeployableBaseArray;
        TStructArray<FDeployableBaseInstance>& Plots = Array.DeployableBases;
        TStructArray<FPendingDeployableBaseUser>& Pending = Manager->PendingUsers;
        const int32_t Expected = Manager->NumExpectedPlots;
        Log::Info(L"Horde: {} finishing world initialization: manager {}, item {}, plot class {}, unlocks {}, {} plot(s) of {} expected, {} PlacementActor.DeployableBasePlot placement actor(s), {} player(s) waiting",
            *GameMode->GetName(), *Manager->GetName(), *NameOf(static_cast<UObject*>(Manager->DeployableBaseItemDefinition)),
            *NameOf(static_cast<UClass*>(Manager->DeployableBasePlotClass)), *NameOf(static_cast<UFortDeployableBaseSkillTreeUnlocks*>(Manager->SupportedSkillTreeBasedUnlocks)),
            Plots.Num(), Expected, Placements, Pending.Num());
    }
    // What follows is logged where the game itself runs it, not watched: the manager's plots and waiting players in
    // OnWorldInitialized, the mission's status in AFortMissionManager::OnMissionStatusChange, a tier's start, a won wave
    // and a tier's end in UFortDeployableBaseLibrary's restored natives (stripped from 5.0; 11.20 CL-10297577 execs
    // 0x20A1170, 0x209FD70, 0x209F0E0 call the empty stub 0x44C000), and the wave's WaveComplete in the quest manager
    // (AFortMission::OnWaveCompleted 0x19AF9B0, intact). A wave's start and the storm shields' radius reset are the
    // mission blueprint's own, with no native to log from.
#endif
}

namespace
{
    // The manager's world initialization (5.0 CL-4204761 0xDCCC80), which AFortGameModeDeployableBase's
    // FinishWorldInitialization (0xDF33F0: GetCurrent, then a tail jump) runs, and the build's natives its successful
    // path calls: OnDeployableBasePlotsSpawned's broadcast (lea rcx, [this+OnDeployableBasePlotsSpawned]; xor edx, edx;
    // call), then, for each pending player, giving them a plot (0xDBC350), finishing their join (0xDAFF60) or kicking
    // them with "Operation: Block Party failed to materialize" (0xDC7940).
    struct FWorldInitializationNatives
    {
        uintptr_t WorldInitialization = 0;
        uint32_t PlotsSpawnedOffset = 0;
        void (*BroadcastPlotsSpawned)(void* Delegate, void* Params) = nullptr;
        bool (*AssignPlot)(AFortDeployableBaseManager* Manager, FPendingDeployableBaseUser* PendingUser) = nullptr;
        void (*CompletePendingUser)(AFortDeployableBaseManager* Manager, int32_t Index) = nullptr;
        void (*KickPendingUser)(AFortDeployableBaseManager* Manager, int32_t Index) = nullptr;
    };

    FWorldInitializationNatives WorldInitializationNatives;

    uint8_t CodeByte(uintptr_t Address)
    {
        return *reinterpret_cast<const uint8_t*>(Address);
    }

    bool ContainsBytes(uintptr_t Begin, uintptr_t End, std::initializer_list<int32_t> Pattern)
    {
        for (uintptr_t Site = Begin; Site + Pattern.size() <= End; ++Site)
        {
            size_t Matched = 0;
            for (const int32_t Expected : Pattern)
            {
                if (Expected >= 0 && CodeByte(Site + Matched) != static_cast<uint8_t>(Expected))
                {
                    break;
                }
                ++Matched;
            }
            if (Matched == Pattern.size())
            {
                return true;
            }
        }
        return false;
    }

    bool ResolveWorldInitializationNatives(void* GameModeFinish)
    {
        // Nothing else is added to Resolved below, so the reference Natives stays valid.
        static TMap<void*, FWorldInitializationNatives> Resolved;
        if (const FWorldInitializationNatives* Known = Resolved.Find(GameModeFinish))
        {
            WorldInitializationNatives = *Known;
            return WorldInitializationNatives.KickPendingUser != nullptr;
        }
        FWorldInitializationNatives& Natives = Resolved.Add(GameModeFinish, FWorldInitializationNatives());

        // The game mode's FinishWorldInitialization: a short call to GetCurrent, then a jmp to the manager's. 5.21
        // (CL-4288479 0xE004D0) calls the manager's when there is one (0xDE0350) and jumps to Super's after, so the
        // target taken is the first call or jump whose body sets bWorldInitialized: or dword ptr [this+550h], 2. 7.00
        // (CL-4629139) has the member at +0x558, so its reflected offset and bit are used where the build has them.
        int32_t InitializedOffset = 0x550;
        uint8_t InitializedMask = 0x02;
        if (!AFortDeployableBaseManager::WorldInitializedBit(InitializedOffset, InitializedMask))
        {
            InitializedOffset = 0x550;
            InitializedMask = 0x02;
        }
        const auto SetsWorldInitialized = [InitializedOffset, InitializedMask](uintptr_t Function)
        {
            const uintptr_t FunctionEnd = Function ? Finder::FunctionEnd(Function) : 0;
            return FunctionEnd && ContainsBytes(Function, FunctionEnd, { 0x83, -1, InitializedOffset & 0xFF, (InitializedOffset >> 8) & 0xFF, (InitializedOffset >> 16) & 0xFF,
                (InitializedOffset >> 24) & 0xFF, InitializedMask });
        };
        const uintptr_t Finish = reinterpret_cast<uintptr_t>(GameModeFinish);
        const uintptr_t FinishEnd = Finish ? Finder::FunctionEnd(Finish) : 0;
        for (uintptr_t Site = Finish; FinishEnd > Finish && FinishEnd - Finish <= 0x40 && Site + 5 <= FinishEnd && !Natives.WorldInitialization; ++Site)
        {
            const uintptr_t Target = CodeByte(Site) == 0xE9 || CodeByte(Site) == 0xE8 ? Finder::RelativeTarget(Site, 1, 5) : 0;
            Natives.WorldInitialization = Target && Finder::FunctionStart(Target) == Target && SetsWorldInitialized(Target) ? Target : 0;
        }
        // 10.10 (CL-7955722 0x1B18B40, 0x57 bytes) calls Super's first and finds the manager through two calls before it
        // calls the manager's (0x1B18B85 -> 0x1B2C640). 12.10 (CL-11883027 0x2331C60) is 0x8F bytes: the manager's call is
        // at 0x2331CD5 (-> 0x23430D0), before the tail jump to Super's. 3.5.2 (CL-4008490 0xBC14F0, 0x4D bytes) calls Super's
        // first and tail jumps to the manager's (0xBC1532 -> 0xBD1E60).
        for (uintptr_t Site = Finish; FinishEnd > Finish && FinishEnd - Finish <= 0xC0 && Site + 5 <= FinishEnd && !Natives.WorldInitialization; ++Site)
        {
            const uintptr_t Target = CodeByte(Site) == 0xE8 || CodeByte(Site) == 0xE9 ? Finder::RelativeTarget(Site, 1, 5) : 0;
            Natives.WorldInitialization = Target && Finder::FunctionStart(Target) == Target && SetsWorldInitialized(Target) ? Target : 0;
        }
        const uintptr_t Begin = Natives.WorldInitialization;
        const uintptr_t End = Begin ? Finder::FunctionEnd(Begin) : 0;
        if (!End)
        {
            Log::Error(L"Finder: AFortDeployableBaseManager world initialization not found (game mode's FinishWorldInitialization +0x{:X})", Finish ? Finish - Finder::ImageBase() : 0);
            Natives = {};
            return false;
        }

        // lea rcx, [reg+disp32]; [xor edx, edx;] call: the plots spawned broadcast.
        uintptr_t BroadcastSite = 0;
        for (uintptr_t Site = Begin; Site + 12 <= End && !BroadcastSite; ++Site)
        {
            if (CodeByte(Site) != 0x48 || CodeByte(Site + 1) != 0x8D || (CodeByte(Site + 2) & 0xF8) != 0x88)
            {
                continue;
            }
            const uintptr_t Next = Site + 7 + (CodeByte(Site + 7) == 0x33 && CodeByte(Site + 8) == 0xD2 ? 2 : 0);
            if (CodeByte(Next) == 0xE8)
            {
                Natives.PlotsSpawnedOffset = *reinterpret_cast<const uint32_t*>(Site + 3);
                BroadcastSite = Next;
            }
        }
        // Only where the plot spawn before the check is stripped: a call to a stub with the world. 3.0-3.5 make the spawn
        // and the plot check one function the world initialization calls (3.3 CL-3942182 0xBA02D0 -> 0xBAB280, 3.5.2
        // 0xBD1E60 -> 0xBDDE20), whose spawn is the stub call with the world (3.5.2 0xBDDE7F); on these packed builds the
        // stub is a jump chain to xor eax, eax and a return written as lea rsp, [rsp+8]; jmp [rsp-8] (0x28A5ED0 ->
        // 0x28A5EC9 -> 0x3239C5).
        const auto IsStub = [](uintptr_t Function)
        {
            const uintptr_t Body = Finder::Unthunk(Function);
            return Finder::IsStubFunction(Function) || Finder::IsStubFunction(Body)
                || Finder::BodyIs(Body, { 0x33, 0xC0, 0x48, 0x8D, 0x64, 0x24, 0x08, 0xFF, 0x64, 0x24, 0xF8 })
                || Finder::BodyIs(Body, { 0x32, 0xC0, 0x48, 0x8D, 0x64, 0x24, 0x08, 0xFF, 0x64, 0x24, 0xF8 });
        };
        bool bStripped = false;
        for (const auto& [Site, Target] : BroadcastSite ? Finder::DirectCalls(Begin, BroadcastSite) : std::vector<std::pair<uintptr_t, uintptr_t>>())
        {
            bStripped = bStripped || IsStub(Target);
            const uintptr_t TargetEnd = !bStripped && Finder::FunctionStart(Target) == Target ? Finder::FunctionEnd(Target) : 0;
            for (const auto& [InnerSite, Inner] : TargetEnd > Target && TargetEnd - Target <= 0x100 ? Finder::DirectCalls(Target, TargetEnd) : std::vector<std::pair<uintptr_t, uintptr_t>>())
            {
                bStripped = bStripped || IsStub(Inner);
            }
        }
        if (!bStripped)
        {
            Log::Info(L"Finder: AFortDeployableBaseManager world initialization +0x{:X} isn't stripped, the build's own runs", Begin - Finder::ImageBase());
            Natives = {};
            return false;
        }
        std::vector<uintptr_t> Targets;
        for (const auto& [Site, Target] : BroadcastSite ? Finder::DirectCalls(BroadcastSite, End) : std::vector<std::pair<uintptr_t, uintptr_t>>())
        {
            if (std::find(Targets.begin(), Targets.end(), Target) == Targets.end())
            {
                Targets.push_back(Target);
            }
        }
        // Targets[0] is the broadcast; the pending players' loop calls the other three in this order.
        const uintptr_t Kick = Targets.size() >= 4 ? Targets[3] : 0;
        const uintptr_t KickEnd = Kick ? Finder::FunctionEnd(Kick) : 0;
        const std::vector<uintptr_t> KickNames = Kick ? Finder::StringRefs(L"KickPendingPlayerError") : std::vector<uintptr_t>();
        const bool bKickNamed = std::any_of(KickNames.begin(), KickNames.end(), [Kick, KickEnd](uintptr_t Reference) { return Reference >= Kick && Reference < KickEnd; });
        const UProperty* Delegate = FindProperty(AFortDeployableBaseManager::StaticClass()->GetDefaultObject(false), L"OnDeployableBasePlotsSpawned", CASTCLASS_UMulticastDelegateProperty);
        if (!Delegate || Natives.PlotsSpawnedOffset != static_cast<uint32_t>(Delegate->GetOffset_ForInternal()) || !bKickNamed)
        {
            Log::Error(L"Finder: AFortDeployableBaseManager world initialization natives not decoded (+0x{:X}, delegate +0x{:X}, {} callee(s), kick named {})", Begin - Finder::ImageBase(),
                Natives.PlotsSpawnedOffset, Targets.size(), bKickNamed);
            Natives = {};
            return false;
        }
        Natives.BroadcastPlotsSpawned = reinterpret_cast<decltype(Natives.BroadcastPlotsSpawned)>(Targets[0]);
        Natives.AssignPlot = reinterpret_cast<decltype(Natives.AssignPlot)>(Targets[1]);
        Natives.CompletePendingUser = reinterpret_cast<decltype(Natives.CompletePendingUser)>(Targets[2]);
        Natives.KickPendingUser = reinterpret_cast<decltype(Natives.KickPendingUser)>(Kick);
        Log::Info(L"Finder: AFortDeployableBaseManager world initialization +0x{:X} (plots spawned broadcast +0x{:X}, assign plot +0x{:X}, complete +0x{:X}, kick +0x{:X})",
            Begin - Finder::ImageBase(), Targets[0] - Finder::ImageBase(), Targets[1] - Finder::ImageBase(), Targets[2] - Finder::ImageBase(), Kick - Finder::ImageBase());
        WorldInitializationNatives = Natives;
        return true;
    }
}

int32_t AFortDeployableBaseManager::SpawnDeployableBasePlots(UWorld* World)
{
    UClass* PlotClass = DeployableBasePlotClass;
    FDeployableBaseArray& Array = DeployableBaseArray;
    TStructArray<FDeployableBaseInstance>& Plots = Array.DeployableBases;
    const FGameplayTag PlotTag{ FName(L"PlacementActor.DeployableBasePlot", FNAME_Find) };
    int32_t Spawned = 0;
    for (TObjectIterator<AFortPlacementActorHorde> It; World && PlotClass && PlotTag.IsValid() && It; ++It)
    {
        const FGameplayTagContainer& Tags = It->StaticGameplayTags;
        if (It->GetWorld() != World || It->IsPendingKill() || !Tags.HasTag(PlotTag))
        {
            continue;
        }
        const FTransform Transform = It->GetTransform();
        FActorSpawnParameters Parameters;
        Parameters.Owner = this;
        Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        AActor* Plot = World->SpawnActor(PlotClass, &Transform, Parameters);
        if (!Plot)
        {
            Log::Error(L"Horde: {} failed to spawn at {}", *PlotClass->GetName(), *It->GetName());
            continue;
        }
        FDeployableBaseInstance& Instance = Plots.AddDefaulted();
        Instance.DeployableBase = reinterpret_cast<ADeployableBasePlot*>(Plot);
        Array.MarkItemDirty(Instance);
        ++Spawned;
        Log::Info(L"Horde: plot {} spawned at {}", *Plot->GetName(), *It->GetName());
    }
    return Spawned;
}

void AFortDeployableBaseManager::OnWorldInitialized()
{
    FDeployableBaseArray& Array = DeployableBaseArray;
    TStructArray<FDeployableBaseInstance>& Plots = Array.DeployableBases;
    if (Plots.Num() == 0)
    {
        SpawnDeployableBasePlots(GetWorld());
    }
    TStructArray<FPendingDeployableBaseUser>& Pending = PendingUsers;
    Log::Info(L"Horde: deployable base manager world initialization: {} plot(s) of {} expected, {} player(s) waiting", Plots.Num(), static_cast<int32_t>(NumExpectedPlots), Pending.Num());

    WorldInitializationNatives.BroadcastPlotsSpawned(reinterpret_cast<uint8_t*>(this) + WorldInitializationNatives.PlotsSpawnedOffset, nullptr);
    for (int32_t Index = Pending.Num() - 1; Index >= 0; --Index)
    {
        if (static_cast<ADeployableBasePlot*>(Pending[Index].BasePlot))
        {
            continue;
        }
        if (WorldInitializationNatives.AssignPlot(this, &Pending[Index]))
        {
            if (static_cast<UObject*>(Pending[Index].BaseRecord) && static_cast<ADeployableBasePlot*>(Pending[Index].BasePlot))
            {
                Log::Info(L"Horde: a waiting player got their plot");
                WorldInitializationNatives.CompletePendingUser(this, Index);
            }
        }
        else
        {
            Log::Warning(L"Horde: no free plot for a waiting player, who is kicked");
            WorldInitializationNatives.KickPendingUser(this, Index);
        }
    }
    bWorldInitialized = true;
}

bool AFortDeployableBaseManager::ResolveWorldInitialization(void* GameModeFinish)
{
    return ResolveWorldInitializationNatives(GameModeFinish);
}

bool AFortDeployableBaseManager::FinishWorldInitialization(AFortGameModeZone* GameMode, void* GameModeFinish)
{
#if WITH_SERVER_CODE
    UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
    bool bDeployableBaseZone = false;
    AFortDeployableBaseManager* Manager = ManagerOf(World, bDeployableBaseZone);
    UClass* PlotBase = Manager ? FindObject<UClass>(nullptr, L"/Script/FortniteGame.DeployableBasePlot") : nullptr;
    UClass* PlotClass = Manager ? static_cast<UClass*>(Manager->DeployableBasePlotClass) : nullptr;
    if (!PlotBase || !PlotClass || !PlotClass->IsChildOf(PlotBase) || !ResolveWorldInitializationNatives(GameModeFinish))
    {
        return false;
    }
    Manager->OnWorldInitialized();
    return true;
#else
    return false;
#endif
}
