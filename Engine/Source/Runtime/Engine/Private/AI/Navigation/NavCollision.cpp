#include "pch.h"
#include "AI/Navigation/NavCollision.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Engine/StaticMesh.h"
#include "Finder.h"
#include "HAL/PlatformTime.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Packed.h"
#include "Templates/Tuple.h"
#include "UObject/Class.h"
#include "UObject/UObjectArray.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"

DEFINE_LOG_CATEGORY_STATIC(LogNavigation, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogNavigation)

// `test byte ptr [reg+Offset], Mask`, with or without a REX prefix: the code reading one bool member.
static bool TestsByteMember(uintptr_t Instruction, int32_t Offset, uint8_t Mask)
{
    const uint8_t* Code = reinterpret_cast<const uint8_t*>(Instruction);
    if (Code[0] >= 0x40 && Code[0] <= 0x4F)
    {
        ++Code;
    }
    const uint8_t ModRM = Code[1];
    if (Code[0] != 0xF6 || (ModRM & 0x38) != 0 || (ModRM & 7) == 4)
    {
        return false;
    }
    switch (ModRM >> 6)
    {
    case 1:
        return static_cast<int8_t>(Code[2]) == Offset && Code[3] == Mask;
    case 2:
        return *reinterpret_cast<const int32_t*>(Code + 2) == Offset && Code[6] == Mask;
    default:
        return false;
    }
}

// UNavCollision::PostInitProperties's slot (7.00 and 6.31: 8): the first of the class default's virtuals that reads
// bCreateOnClient, which it does right after its Super call and its class default test. -2 until looked for.
static int32_t PostInitPropertiesIndex = -2;

UNavCollisionBase* UNavCollisionBase::ConstructNew(UObject& Outer)
{
    return UNavCollision::ConstructNew(Outer);
}

void UNavCollisionBase::Setup(UBodySetup* BodySetup)
{
    const int32_t Index = UStaticMesh::NavCollisionSetupIndex();
    if (Index >= 0 && BodySetup)
    {
        using FSetup = void (*)(UNavCollisionBase*, UBodySetup*);
        reinterpret_cast<FSetup>((*reinterpret_cast<void* const* const*>(this))[Index])(this, BodySetup);
    }
}

UNavCollisionBase* UNavCollision::ConstructNew(UObject& Outer)
{
    UClass* Class = StaticClass();
    return Class ? NewObject<UNavCollisionBase>(&Outer, Class) : nullptr;
}

void UNavCollision::PostInitProperties()
{
    if (PostInitPropertiesIndex >= 0)
    {
        using FPostInitProperties = void (*)(UNavCollision*);
        reinterpret_cast<FPostInitProperties>((*reinterpret_cast<void* const* const*>(this))[PostInitPropertiesIndex])(this);
    }
}

// GatherCollision and GetCookedData aren't virtual or reflected: HookGetCookedData finds them.
static void (*GatherCollisionNative)(UNavCollision*) = nullptr;
static FByteBulkData* (*GetCookedDataNative)(UNavCollision*, FName) = nullptr;

void UNavCollision::GatherCollision()
{
    if (GatherCollisionNative)
    {
        GatherCollisionNative(this);
    }
}

FByteBulkData* UNavCollision::GetCookedDataCall(UNavCollision* This, FName Format)
{
    FByteBulkData* const CookedData = GetCookedDataNative(This, Format);
    if (!CookedData)
    {
        // Setup reads the data returned into the collision; with none it leaves the collision as gathered.
        This->GatherCollision();
    }
    return CookedData;
}

bool UNavCollision::HookGetCookedData(UNavCollision* Default)
{
    const int32_t SetupIndex = UStaticMesh::NavCollisionSetupIndex();
    const uintptr_t Setup = SetupIndex >= 0 ? reinterpret_cast<uintptr_t>((*reinterpret_cast<void* const* const*>(Default))[SetupIndex]) : 0;
    // Setup's first two direct calls: ClearCollision, then GetCookedData (4.1 to 14.00; CL 14211474: Setup 0x5192110,
    // ClearCollision 0x5174580, GetCookedData 0x517F410).
    const auto SetupCalls = Setup ? Finder::DecodedDirectCalls(Setup) : std::vector<std::pair<uintptr_t, uintptr_t>>();
    if (SetupCalls.size() < 2)
    {
        UE_LOG(LogNavigation, Warning, TEXT("Finder: UNavCollision::GetCookedData not found (UNavCollision::Setup's second call): static meshes' navigation collision stays empty"));
        return false;
    }
    const uintptr_t ClearCollision = SetupCalls[0].second;
    const auto [GetCookedDataSite, GetCookedData] = SetupCalls[1];
    // ClearCollision's only other caller is GatherCollision, whose first call it is.
    uintptr_t Gather = 0;
    int32_t Callers = 0;
    for (const uintptr_t Call : Finder::CallsTo(ClearCollision, false))
    {
        for (const uintptr_t Owner : Finder::OwningFunctions(Call))
        {
            if (Owner != Setup && Owner != Gather)
            {
                Gather = Owner;
                ++Callers;
            }
        }
    }
    const auto GatherCalls = Callers == 1 ? Finder::DecodedDirectCalls(Gather) : std::vector<std::pair<uintptr_t, uintptr_t>>();
    if (GatherCalls.empty() || GatherCalls[0].second != ClearCollision)
    {
        UE_LOG(LogNavigation, Warning, TEXT("Finder: UNavCollision::GatherCollision not found (%d other callers of ClearCollision +0x%llX): static meshes' navigation collision stays empty"),
            Callers, ClearCollision - Finder::ImageBase());
        return false;
    }
    GatherCollisionNative = reinterpret_cast<void (*)(UNavCollision*)>(Gather);
    GetCookedDataNative = reinterpret_cast<FByteBulkData* (*)(UNavCollision*, FName)>(GetCookedData);
    UE_LOG(LogNavigation, Log, TEXT("Finder: UNavCollision::GatherCollision is +0x%llX, GetCookedData +0x%llX"), Gather - Finder::ImageBase(), GetCookedData - Finder::ImageBase());
    return Hooks::RedirectCall(L"UNavCollision::Setup -> GetCookedData", reinterpret_cast<uint8_t*>(GetCookedDataSite), reinterpret_cast<void*>(&GetCookedDataCall));
}

// The garbage collector doesn't scan the objects of the disregard-for-GC pool, nor those of a cluster (a level's static
// actors with their meshes): what one of them references has to be there before the pool closes or the cluster is made, as a
// collision made in PostLoad is. One made here is kept by the root set instead. A freed one is still called by
// UStaticMeshComponent::GetNavigationData (16.00 0x5C2EEDB: a match ended there, at a river's spline mesh).
static void CreateNavCollisionFor(UStaticMesh* Mesh)
{
    Mesh->CreateNavCollision();
    if (UNavCollisionBase* const Collision = Mesh->NavCollision)
    {
        Collision->AddToRoot();
    }
}

void UNavCollision::ReplaceCollected()
{
    if (!bCreatedOnServer)
    {
        return;
    }
    // The meshes first: a mesh that loads meanwhile has a collision made after the walk below began.
    TArray<TPair<UStaticMesh*, UNavCollisionBase*>> Meshes;
    for (TObjectIterator<UStaticMesh> It; It; ++It)
    {
        if (UNavCollisionBase* const Collision = It->NavCollision)
        {
            Meshes.Emplace(*It, Collision);
        }
    }
    TSet<UNavCollisionBase*> Alive;
    for (TObjectIterator<UNavCollisionBase> It; It; ++It)
    {
        Alive.Add(*It);
    }
    int32_t Collected = 0;
    int32_t InPool = 0;
    int32_t InCluster = 0;
    FString First;
    for (const TPair<UStaticMesh*, UNavCollisionBase*>& Entry : Meshes)
    {
        if (Alive.Contains(Entry.Value))
        {
            continue;
        }
        UStaticMesh* const Mesh = Entry.Key;
        const int32_t Index = static_cast<int32_t>(Mesh->GetUniqueID());
        const FUObjectItem* const Item = Natives::GUObjectArray->IndexToObject(Index);
        InPool += Natives::GUObjectArray->IsDisregardForGC(Index) ? 1 : 0;
        InCluster += Item && Item->ClusterRootIndex != 0 ? 1 : 0;
        First = Collected++ ? First : Mesh->GetName();
        Mesh->NavCollision = nullptr;
        CreateNavCollisionFor(Mesh);
    }
    if (Collected)
    {
        UE_LOG(LogNavigation, Warning, TEXT("UNavCollision: %d of %d static meshes' navigation collision had been garbage collected, they got new ones (first %s; %d meshes in the disregard-for-GC pool, %d in a cluster)"), Collected, Meshes.Num(), *First, InPool, InCluster);
    }
    else
    {
        UE_LOG(LogNavigation, Log, TEXT("UNavCollision: %d static meshes have their navigation collision, none was garbage collected"), Meshes.Num());
    }
}

void UNavCollision::CreateOnServer()
{
    // Once: Save the World and 8.30+ Battle Royale at boot, older Creative once its playlist has loaded.
    static bool bTried = false;
    if (bTried)
    {
        return;
    }
    bTried = true;
    UClass* Class = StaticClass();
    UNavCollision* Default = Class && Member_bCreateOnClient.IsAvailable() ? static_cast<UNavCollision*>(Class->GetDefaultObject()) : nullptr;
    if (!Default)
    {
        UE_LOG(LogNavigation, Log, TEXT("UNavCollision: no bCreateOnClient on this build, static meshes keep the navigation collision they load with"));
        return;
    }

    const bool bWasCreateOnClient = Default->bCreateOnClient;
    if (!bWasCreateOnClient)
    {
        if (PostInitPropertiesIndex == -2)
        {
            PostInitPropertiesIndex = -1;
            const int32_t Offset = Member_bCreateOnClient.GetOffsetChecked();
            const uint8_t Mask = Member_bCreateOnClient.GetFieldMask();
            void* const* VTable = *reinterpret_cast<void* const* const*>(Default);
            for (int32_t Slot = 0; Slot < 24 && PostInitPropertiesIndex < 0; ++Slot)
            {
                const uintptr_t Function = reinterpret_cast<uintptr_t>(VTable[Slot]);
                if (Function && Finder::TraceFind(Function, 24, [&](uintptr_t Instruction) { return TestsByteMember(Instruction, Offset, Mask); }))
                {
                    PostInitPropertiesIndex = Slot;
                    UE_LOG(LogNavigation, Log, TEXT("Finder: UNavCollision::PostInitProperties is slot 0x%X (+0x%llX)"), Slot, Function - Finder::ImageBase());
                }
            }
        }
        if (PostInitPropertiesIndex < 0)
        {
            UE_LOG(LogNavigation, Error, TEXT("Finder: UNavCollision::PostInitProperties not found (the virtual reading bCreateOnClient): static meshes get no navigation collision, so Save the World's navmeshes have nothing to build on"));
            return;
        }
        Default->bCreateOnClient = true;
        Default->PostInitProperties();
    }

    // 13.00 (CL-13649278) and later. The functions are found from 4.1 on, but what older builds' navmeshes become with the
    // geometry hasn't been seen: they wait for a start of one of them.
    bGatheredOnServer = Packed::Changelist() >= 13649278 && HookGetCookedData(Default);
    const double GatherStart = FPlatformTime::Seconds();

    int32_t Meshes = 0;
    int32_t Had = 0;
    int32_t Created = 0;
    int32_t InPool = 0;
    int32_t InCluster = 0;
    for (TObjectIterator<UStaticMesh> It; It; ++It)
    {
        UStaticMesh* Mesh = *It;
        if (Mesh->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
        {
            continue;
        }
        ++Meshes;
        if (Mesh->NavCollision)
        {
            ++Had;
            continue;
        }
        CreateNavCollisionFor(Mesh);
        if (Mesh->NavCollision)
        {
            const int32_t Index = static_cast<int32_t>(Mesh->GetUniqueID());
            const FUObjectItem* const Item = Natives::GUObjectArray->IndexToObject(Index);
            ++Created;
            InPool += Natives::GUObjectArray->IsDisregardForGC(Index) ? 1 : 0;
            InCluster += Item && Item->ClusterRootIndex != 0 ? 1 : 0;
        }
    }
    bCreatedOnServer = true;
    UE_LOG(LogNavigation, Log, TEXT("UNavCollision: static meshes get their navigation collision on this server (bCreateOnClient %s); of the %d loaded, %d had one, %d got one now (%s, %.0f ms), kept from the garbage collector, which doesn't look into %d of the meshes in its pool and %d in clusters"),
        bWasCreateOnClient ? TEXT("was on") : TEXT("turned on and the class default's PostInitProperties run again"), Meshes, Had, Created,
        bGatheredOnServer ? TEXT("with its geometry") : TEXT("empty"), (FPlatformTime::Seconds() - GatherStart) * 1000.0, InPool, InCluster);
}
