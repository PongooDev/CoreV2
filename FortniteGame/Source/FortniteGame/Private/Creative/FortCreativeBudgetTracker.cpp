#include "pch.h"
#include "Creative/FortVolume.h"
#include "Natives.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "UObject/UnrealType.h"

static const UProperty* ArrayInner(const UStruct* Struct, const wchar_t* Name)
{
    const UProperty* Property = Struct ? Struct->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    return Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UArrayProperty) ? static_cast<const UArrayProperty*>(Property)->Inner : nullptr;
}

bool FFortCreativeBudgetTracker::HasSoftAssetInstances()
{
    const UProperty* Inner = ArrayInner(StaticReflectionOwner(), L"AssetInstances");
    return Inner && (Inner->GetClass()->HasAnyCastFlag(CASTCLASS_UAssetObjectProperty) || Inner->GetClass()->HasAnyCastFlag(CASTCLASS_UAssetClassProperty));
}

bool FFortCreativeBudgetTracker::HasHashedAssetInstances()
{
    const UProperty* Inner = ArrayInner(StaticReflectionOwner(), L"AssetInstances");
    return Inner && Inner->GetClass()->HasAnyCastFlag(CASTCLASS_UUInt32Property);
}

bool FFortCreativeBudgetTracker::CanAddActor(AActor* NewActor) const
{
    TArray<AActor*> NewActors;
    NewActors.Add(NewActor);
    return CanAddActors(NewActors);
}

bool FFortCreativeBudgetTracker::CanAddActors(const TArray<AActor*>& NewActors) const
{
    // The build's own body reads Creative.Budget.Enabled first.
    if (!Natives::FFortCreativeBudgetTracker_CanAddActors)
    {
        return Natives::bFortCreativeBudgetCutOut;
    }
    if (Natives::bFortCreativeBudgetCanAddActorsTakesKey)
    {
        // 12.00: AFortVolume's check passes a 12-byte value and a pointer around the actors; the budget check reads
        // neither, so they go zeroed.
        struct FUnusedKey
        {
            int32_t Values[3] = {};
        };
        using FCanAddActorsKeyed = bool (*)(const FFortCreativeBudgetTracker*, const FUnusedKey*, const TArray<AActor*>*, void*);
        const FUnusedKey Key;
        return reinterpret_cast<FCanAddActorsKeyed>(Natives::FFortCreativeBudgetTracker_CanAddActors)(this, &Key, &NewActors, nullptr);
    }
    using FCanAddActors = bool (*)(const FFortCreativeBudgetTracker*, const TArray<AActor*>*);
    return reinterpret_cast<FCanAddActors>(Natives::FFortCreativeBudgetTracker_CanAddActors)(this, &NewActors);
}

// The build's own helpers (Finder::ResolveCreativeBudgetTrackingLive). Both asset maps have one element layout and the soft
// path's hash, so the build looks both up with one FindId (12.21 0x15E97C0) and adds with one Emplace (0x1CDCC60).

static int32_t CostUsedByActors(const FFortCreativeBudgetTracker* Tracker, AActor* Actor, uint8_t Category, bool bRemoving, FFortCreativeAssetCountMap* OutDependencies)
{
    // CostUsedByActors(Actors, Category, bOnlyNewAssets, bRemoving, OutDependencies) (12.21 0x1CE8550): an asset already on
    // the island (AssetToInstances, AssetInstances) costs nothing more with bOnlyNewAssets.
    using FCostUsedByActors = int32_t (*)(const FFortCreativeBudgetTracker*, const TArray<AActor*>*, uint8_t, bool, bool, FFortCreativeAssetCountMap*);
    TArray<AActor*> Actors;
    Actors.Add(Actor);
    return reinterpret_cast<FCostUsedByActors>(Natives::FFortCreativeBudgetTracker_CostUsedByActors)(Tracker, &Actors, Category, true, bRemoving, OutDependencies);
}

static int32_t FindAssetId(FFortCreativeAssetCountMap& Map, const FSoftObjectPtr& Key)
{
    using FFindId = int32_t* (*)(FFortCreativeAssetCountMap*, int32_t*, const FSoftObjectPtr*);
    int32_t Id = -1;
    reinterpret_cast<FFindId>(Natives::FortCreativeAssetCountMap_FindId)(&Map, &Id, &Key);
    return Id;
}

static int32_t* FindAssetCount(FFortCreativeAssetCountMap& Map, const FSoftObjectPtr& Key)
{
    const int32_t Id = FindAssetId(Map, Key);
    return Id == -1 ? nullptr : &reinterpret_cast<FFortCreativeAssetCountMap::ElementSetType&>(Map)[FSetElementId(Id)].Value;
}

static void AddAssetCount(FFortCreativeAssetCountMap& Map, const FSoftObjectPtr& Key, int32_t Count)
{
    if (int32_t* Existing = FindAssetCount(Map, Key))
    {
        *Existing += Count;
        return;
    }
    struct FPairInitializer
    {
        const FSoftObjectPtr* Key;
        const int32_t* Value;
    };
    using FEmplace = void* (*)(FFortCreativeAssetCountMap*, int32_t*, const FPairInitializer*, bool*);
    const FPairInitializer Pair{ &Key, &Count };
    int32_t Id = -1;
    reinterpret_cast<FEmplace>(Natives::FortCreativeAssetCountMap_Emplace)(&Map, &Id, &Pair, nullptr);
}

static bool IsSameAsset(const FSoftObjectPtr& A, const FSoftObjectPtr& B)
{
    return A.ObjectID.AssetPathName == B.ObjectID.AssetPathName && A.ObjectID.SubPathString == B.ObjectID.SubPathString;
}

// A dependency in the cost table's entry (16.00 0x464DDB8 copies them out, 0x40 bytes each; CostUsedByAssets 0x464C3BC reads
// the asset at +0x10 and the cost at +0x38).
struct FCreativeAssetDependencyCost
{
    FString Name;
    FSoftObjectPtr Asset;
    int32_t Cost = 0;
};

// What CostUsedByActors gave out as OutDependencies before 16.00: each dependency of the actor's class, counted, unless the
// class is on the island already.
static void FindNewDependencies(FFortCreativeBudgetTracker& Tracker, const FSoftObjectPtr& Asset, FFortCreativeAssetCountMap& OutDependencies)
{
    static_assert(sizeof(FCreativeAssetDependencyCost) == 0x40);
    if (FindAssetId(Tracker.AssetToInstances(), Asset) != -1)
    {
        return;
    }
    using FFindAssetCost = bool (*)(const FSoftObjectPtr*, int32_t*, TArray<FCreativeAssetDependencyCost>*, uint8_t);
    int32_t Cost = 0;
    TArray<FCreativeAssetDependencyCost> Dependencies;
    if (reinterpret_cast<FFindAssetCost>(Natives::FFortCreativeBudgetTracker_FindAssetCost)(&Asset, &Cost, &Dependencies, 0))
    {
        for (const FCreativeAssetDependencyCost& Dependency : Dependencies)
        {
            AddAssetCount(OutDependencies, Dependency.Asset, 1);
        }
    }
}

// TSoftClassPtr<AActor>(Actor->GetClass()), as CostUsedByActors makes it.
static FSoftObjectPtr ActorAsset(const AActor* Actor)
{
    FSoftObjectPtr Asset;
    Asset.WeakPtr = FWeakObjectPtr(Actor->GetClass());
    Asset.ObjectID.AssetPathName = FName(*Actor->GetClass()->GetPathName());
    return Asset;
}

// 13.00's AssetInstances element: GetTypeHash(FSoftObjectPath::ToString()) (0x336AC80 writes "Path:SubPath", or the path
// alone; the hash is FCrc::Strihash_DEPRECATED, 0x9050F0), what CostUsedByAssets compares with bOnlyNewAssets.
static uint32_t AssetInstanceHash(const FSoftObjectPtr& Asset)
{
    FString Path = Asset.ObjectID.AssetPathName.ToString();
    if (!Asset.ObjectID.SubPathString.IsEmpty())
    {
        Path += L':';
        Path += Asset.ObjectID.SubPathString;
    }
    return GetTypeHash(Path);
}

// Creative.Budget.Enabled (default 1; CanAddActors reads it first).
static int32_t CreativeBudgetEnabled()
{
    static IConsoleVariable* const Variable = IConsoleManager::Get().FindConsoleVariable(L"Creative.Budget.Enabled");
    return Variable ? Variable->GetInt() : 1;
}

bool FFortCreativeBudgetTracker::AddActorInternal(AActor* Actor)
{
    if (CreativeBudgetEnabled() == 0)
    {
        return true;
    }
    TArray<AActor*>& Instances = InstanceActors();
    if (!Actor || Instances.Contains(Actor))
    {
        return false;
    }
    TStructArray<FFortCreativeBudget>& BudgetList = GetMember_Budgets();
    for (int32_t Index = 0; Index < BudgetList.Num(); ++Index)
    {
        FFortCreativeBudget& Budget = BudgetList[Index];
        FFortCreativeAssetCountMap Dependencies;
        const uint8_t Category = Budget.Category;
        Budget.UsedBudget = Budget.UsedBudget + CostUsedByActors(this, Actor, Category, false, &Dependencies);
        if (Category == 0 && Natives::FFortCreativeBudgetTracker_FindAssetCost)
        {
            FindNewDependencies(*this, ActorAsset(Actor), Dependencies);
        }
        if (Category == 0)
        {
            for (const auto& Dependency : Dependencies)
            {
                AddAssetCount(UsedAssetDependencies(), Dependency.Key, Dependency.Value);
            }
        }
    }

    const FSoftObjectPtr Asset = ActorAsset(Actor);
    if (int32_t* Count = FindAssetCount(AssetToInstances(), Asset))
    {
        ++*Count;
    }
    else
    {
        AddAssetCount(AssetToInstances(), Asset, 1);
        static const bool bHashedInstances = HasHashedAssetInstances();
        if (bHashedInstances)
        {
            AssetInstanceHashes().Add(AssetInstanceHash(Asset));
        }
        else
        {
            GetMember_AssetInstances().Add(Asset);
        }
    }
    Instances.Add(Actor);
    // 11.50 also counts the actor into its uniform grid (tracker +0x80) and logs the budget stats; neither feeds the bar.
    return true;
}

void FFortCreativeBudgetTracker::RemoveActorInternal(AActor* Actor)
{
    TArray<AActor*>& Instances = InstanceActors();
    const int32_t InstanceIndex = Actor ? Instances.Find(Actor) : -1;
    if (CreativeBudgetEnabled() != 1 || InstanceIndex == -1)
    {
        return;
    }
    Instances.RemoveAt(InstanceIndex);

    // The class's count first, so the class's own cost goes with its last instance.
    const FSoftObjectPtr Asset = ActorAsset(Actor);
    if (int32_t* Count = FindAssetCount(AssetToInstances(), Asset))
    {
        if (*Count <= 1)
        {
            reinterpret_cast<FFortCreativeAssetCountMap::ElementSetType&>(AssetToInstances()).Remove(FSetElementId(FindAssetId(AssetToInstances(), Asset)));
            static const bool bHashedInstances = HasHashedAssetInstances();
            if (bHashedInstances)
            {
                TArray<uint32_t>& Hashes = AssetInstanceHashes();
                const uint32_t Hash = AssetInstanceHash(Asset);
                for (int32_t Index = Hashes.Num() - 1; Index >= 0; --Index)
                {
                    if (Hashes[Index] == Hash)
                    {
                        Hashes.RemoveAt(Index);
                    }
                }
            }
            else
            {
                TArray<FSoftObjectPtr>& Instanced = GetMember_AssetInstances();
                for (int32_t Index = Instanced.Num() - 1; Index >= 0; --Index)
                {
                    if (IsSameAsset(Instanced[Index], Asset))
                    {
                        Instanced.RemoveAt(Index);
                    }
                }
            }
        }
        else
        {
            --*Count;
        }
    }

    TStructArray<FFortCreativeBudget>& BudgetList = GetMember_Budgets();
    for (int32_t Index = 0; Index < BudgetList.Num(); ++Index)
    {
        FFortCreativeBudget& Budget = BudgetList[Index];
        FFortCreativeAssetCountMap Dependencies;
        const uint8_t Category = Budget.Category;
        if (Natives::FFortCreativeBudgetTracker_FindAssetCost)
        {
            // 16.00's CostUsedByActors can't be told of a removal, which leaves out the dependencies other assets still use:
            // with this actor's taken out of UsedAssetDependencies first, adding it again costs the same.
            if (Category == 0)
            {
                FindNewDependencies(*this, Asset, Dependencies);
                for (const auto& Dependency : Dependencies)
                {
                    if (int32_t* Used = FindAssetCount(UsedAssetDependencies(), Dependency.Key))
                    {
                        *Used -= Dependency.Value;
                    }
                }
            }
            Budget.UsedBudget = Budget.UsedBudget - CostUsedByActors(this, Actor, Category, false, nullptr);
            continue;
        }
        Budget.UsedBudget = Budget.UsedBudget - CostUsedByActors(this, Actor, Category, true, &Dependencies);
        if (Category == 0)
        {
            for (const auto& Dependency : Dependencies)
            {
                if (int32_t* Used = FindAssetCount(UsedAssetDependencies(), Dependency.Key))
                {
                    *Used -= Dependency.Value;
                }
            }
        }
    }
}
