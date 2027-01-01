#include "pch.h"
#include "Athena/LivingWorld/FortAthenaLivingWorldVolume.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPoiVolume.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Athena/LivingWorld/FortAthenaLivingWorldManager.h"
#include "Athena/LivingWorld/FortAthenaPatrolPathPointProvider.h"
#include "BlueprintGameplayTagLibrary.h"
#include "Building/BuildingActor.h"
#include "Building/BuildingFoundation.h"
#include "Components/BrushComponent.h"
#include "Engine/World.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "EnvironmentQuery/EnvQueryInstanceBlueprintWrapper.h"
#include "EnvironmentQuery/EnvQueryManager.h"
#include "Finder.h"
#include "Hooks.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Natives.h"
#include "Math/BoxSphereBounds.h"
#include "PhysicsEngine/BodySetup.h"
#include "Quests/FortQuestIndicatorData.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogLivingWorld, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogLivingWorld)

static void (*BeginPlayOG)(AFortAthenaLivingWorldVolume* This) = nullptr;

// The build's OnEnvQueryFinished: keeps the points and lets the result go.
static void (*OnEnvQueryFinishedOG)(AFortAthenaLivingWorldVolume* This, void* Result) = nullptr;

// Where the build has the volume's half stripped (16.00).
static FNativeFuncPtr OnCurrentPlaylistLoadedOG = nullptr;
static UFunction* OnEnvQueryFinishedFunction = nullptr;
static ptrdiff_t InterfaceOffset = 0;

// How deep the water must be for a shark: over the 200 its pawn sinks to at most (NPC_Pawn_SpicySake_Parent_C's
// SurfaceSwimmingWaterControlParams, target 160), with its body below that. Lakes are 384 deep in the middle.
static constexpr float MinWaterDepth = 300.0f;
// The query's own grid (Default.Lager.EQS.PointInVolume.GenerateToVolumeBounds.Water.Generator.SpaceBetween).
static constexpr float WaterPointSpacing = 2500.0f;

TArray<FVector>& AFortAthenaLivingWorldVolume::GetValidPoints() const
{
    return *reinterpret_cast<TArray<FVector>*>(reinterpret_cast<uint8_t*>(const_cast<AFortAthenaLivingWorldVolume*>(this)) + GetValidPointsOffset());
}

int32_t AFortAthenaLivingWorldVolume::GetValidPointsOffset()
{
    return Member_CachedGameState.IsAvailable() ? Member_CachedGameState.GetOffsetChecked() + static_cast<int32_t>(sizeof(UObject*))
                                                : Member_WaterLevelIndexMax.GetOffsetChecked() + FScalableFloat::StaticStruct()->GetPropertiesSize();
}

// Up to 14.00 every volume is a shark's; 14.10 has some on the ground, whose query is on the default navmesh. 16.00's for the
// woods is Lager_EQS_PointInVolume_GenerateToVolumeBounds_ForestExcludeWater.
bool AFortAthenaLivingWorldVolume::IsForWater() const
{
    const UObject* const Query = Member_DeactivationTagsQuery.IsAvailable() && Member_EnvironmentQuery.IsAvailable() ? reinterpret_cast<const UObject*>(EnvironmentQuery) : nullptr;
    return !Query || (Query->GetName().Contains(L"Water") && !Query->GetName().Contains(L"ExcludeWater"));
}

// Whether a POI volume is there during one of the levels from Min to Max (-1: no limit). One without events always is.
static bool IsPlacedDuring(const AFortPoiVolume* PoiVolume, int32_t Min, int32_t Max)
{
    const TArray<FString> Events = PoiVolume->EventsEnabledDuring;
    if (Events.Num() == 0)
    {
        return true;
    }
    return Events.ContainsByPredicate([Min, Max](const FString& Event)
    {
        if (Event.Len() != 3 || !Event.Contains(L"WL"))
        {
            return false;
        }
        const int32_t Level = (*Event)[2] - L'0';
        return (Min < 0 || Level >= Min) && (Max < 0 || Level <= Max);
    });
}

// A tag's last part, with its dot (".RiskyReels").
static FString LastPart(const FGameplayTag& Tag)
{
    const FString Name = Tag.TagName.ToString();
    int32_t Dot = INDEX_NONE;
    return Name.FindLastChar(TEXT('.'), Dot) ? FString(*Name + Dot) : Name;
}

// Whether the POI volume is of the place Tags name: the tag itself, or its last part, since a place's volumes don't all
// say whether it is a named one (13.00: the living world's POI.RiskyReels, the POI volume's UnnamedPOI.RiskyReels).
static bool IsOfPlace(const AFortPoiVolume* PoiVolume, const FGameplayTagContainer& Tags)
{
    const FGameplayTagContainer& Locations = PoiVolume->LocationTags;
    return Locations.HasAny(Tags) || Locations.GameplayTags.ContainsByPredicate([&Tags](const FGameplayTag& Location)
    {
        const FString Name = Location.TagName.ToString();
        return Name.Contains(L"POI.") && Tags.GameplayTags.ContainsByPredicate([&](const FGameplayTag& Tag) { return LastPart(Tag).Equals(LastPart(Location), ESearchCase::IgnoreCase); });
    });
}

// The plot's streaming box on the map, if its level's name has Part between underscores; else an invalid box.
static FBox GetPlotBox(const ABuildingFoundation* Foundation, const FString& Part)
{
    const FBox Local = Foundation->StreamingBoundingBox;
    // The asset's name, with the instance's number after it once streamed ("/Temp/.../Athena_POI_City_001_43").
    const FName Level = Foundation->LevelToStream;
    const FString LevelName = Level.ToString() + L"_";
    FBox Plot;
    if (!Local.IsValid || !LevelName.Contains(*(L"_" + Part + L"_")))
    {
        return Plot;
    }
    const FTransform Transform = Foundation->GetTransform();
    for (int32_t Corner = 0; Corner < 8; ++Corner)
    {
        Plot += Transform.TransformPosition(FVector((Corner & 1) ? Local.Max.X : Local.Min.X, (Corner & 2) ? Local.Max.Y : Local.Min.Y, (Corner & 4) ? Local.Max.Z : Local.Min.Z));
    }
    return Plot;
}

// The plot inside Place whose level the volume's name ends on after the place's (13.00: OilRigIslands_Garbage3_7 and
// Apollo_POI_Garbage3, whose foundation streams it at Rickety Rig), as its streaming box on the map.
static FBox FindOwnPlot(const FString& VolumeName, const FBox& Place, const TArray<ABuildingFoundation*>& Foundations)
{
    // FortAthenaLivingWorldVolume, from 13.20 perhaps "new", the place, its part, the water levels.
    TArray<FString> Parts;
    for (FString Rest = VolumeName, Part; Rest.Split(L"_", &Part, &Rest);)
    {
        Parts.Add(Part);
    }
    const int32_t FirstPart = Parts.Num() > 1 && Parts[1].Equals(L"new", ESearchCase::IgnoreCase) ? 3 : 2;
    for (int32_t Part = FirstPart; Part < Parts.Num(); ++Part)
    {
        if (Parts[Part].Len() < 2)
        {
            continue;
        }
        for (ABuildingFoundation* const Foundation : Foundations)
        {
            const FVector Location = Foundation->GetTransform().GetLocation();
            if (Location.X < Place.Min.X || Location.X > Place.Max.X || Location.Y < Place.Min.Y || Location.Y > Place.Max.Y)
            {
                continue;
            }
            const FBox Plot = GetPlotBox(Foundation, Parts[Part]);
            if (Plot.IsValid)
            {
                return Plot;
            }
        }
    }
    return FBox();
}

// A place without any POI volume in the build: the plot whose level has the tag's last part for a name (13.20's
// UnNamedPOI.SirenIsland, Apollo_POI_SirenIsland), else the ground round the tag's row of the quest location table
// or, where that is wrong, where 12.61's POI volume stood (UnnamedPOI.PipePerson on 13.00 to 13.30). FindWaterPoints takes
// the water beside it.
static FBox FindPlaceWithoutPoiVolume(const FGameplayTagContainer& Tags, const TArray<ABuildingFoundation*>& Foundations)
{
    for (const FGameplayTag& Tag : Tags.GameplayTags)
    {
        const FString Part = LastPart(Tag).Mid(1);
        for (const ABuildingFoundation* const Foundation : Foundations)
        {
            const FBox Plot = Part.Len() > 2 ? GetPlotBox(Foundation, Part) : FBox();
            if (Plot.IsValid)
            {
                return Plot;
            }
        }
    }
    if (!UFortQuestIndicatorData::IsAvailable() || !UFortQuestIndicatorData::HasQuestTagToLocationDataTable())
    {
        return FBox();
    }
    for (TObjectIterator<UFortQuestIndicatorData> It; It; ++It)
    {
        UDataTable* const Table = It->QuestTagToLocationDataTable;
        if (!Table || static_cast<UScriptStruct*>(Table->RowStruct) != FFortQuestTagToLocationDataRow::StaticStruct())
        {
            continue;
        }
        for (const TPair<FName, uint8_t*>& Row : Table->GetRowMap())
        {
            if (Row.Value && Tags.GameplayTags.ContainsByPredicate([&Row](const FGameplayTag& Tag) { return Tag.TagName == Row.Key; }))
            {
                FVector Location = reinterpret_cast<const FFortQuestTagToLocationDataRow*>(Row.Value)->WorldLocation;
                // PipePerson's row is on a mountain, 60,000 from where the pipe man stood, by a river. Its areas are for every
                // water level by their names (..._PipePerson_7-0); at the row there is no water, and 13.00's shark came up 9,400 away.
                AFortPoiVolume::FindSeason12Location(Tags, Location, Location);
                const FVector Around(WaterPointSpacing, WaterPointSpacing, WaterPointSpacing);
                return FBox(Location - Around, Location + Around);
            }
        }
    }
    return FBox();
}

static FBox Union(const FBox& A, const FBox& B)
{
    return !A.IsValid ? B : !B.IsValid ? A
        : FBox(FVector(FMath::Min(A.Min.X, B.Min.X), FMath::Min(A.Min.Y, B.Min.Y), FMath::Min(A.Min.Z, B.Min.Z)), FVector(FMath::Max(A.Max.X, B.Max.X), FMath::Max(A.Max.Y, B.Max.Y), FMath::Max(A.Max.Z, B.Max.Z)));
}

// The middle of the ground heights seen from above in Box.
static float GetGroundHeight(const AFortAthenaLivingWorldVolume* Volume, const FBox& Box)
{
    constexpr int32_t Steps = 7;
    TArray<float> Heights;
    for (int32_t Index = 0; Index < Steps * Steps; ++Index)
    {
        const float X = Box.Min.X + (Box.Max.X - Box.Min.X) * ((Index % Steps) + 0.5f) / Steps;
        const float Y = Box.Min.Y + (Box.Max.Y - Box.Min.Y) * ((Index / Steps) + 0.5f) / Steps;
        FVector Ground;
        if (UKismetSystemLibrary::LineTraceSingle(reinterpret_cast<UObject*>(const_cast<AFortAthenaLivingWorldVolume*>(Volume)), FVector(X, Y, 50000.0f), FVector(X, Y, -50000.0f), 0, false, false, Ground))
        {
            int32_t At = 0;
            while (At < Heights.Num() && Heights[At] < Ground.Z)
            {
                ++At;
            }
            Heights.Insert(Ground.Z, At);
        }
    }
    return Heights.Num() > 0 ? Heights[Heights.Num() / 2] : Box.GetCenter().Z;
}

static bool HasTagWith(const FGameplayTagContainer& Tags, const wchar_t* Text)
{
    return Tags.GameplayTags.ContainsByPredicate([Text](const FGameplayTag& Tag) { return Tag.TagName.ToString().Contains(Text); });
}

// 16.00's wildlife areas have tags for a kind of country (Athena.AI.SpawnLocation.World.Forest, Farm, Rivers), not a place. Their
// level (Apollo_Terrain_Lager_Irwin) keeps each one's default 100 unit brush but no root and no component, its LevelBounds only
// holds the patrol points, no other data names them, and 15.50 doesn't have them. So their names say where they are
// (FortAthenaLivingWorldVolume_Irwin_SouthWestForest, _MidSouthForest, _CentralFarm, _HollyHedges, _AllRivers). Best guess: a
// named place and as much again round it; the farm land's own POI volume; else that side of the island (north is +X, east +Y),
// wide, because RemovePointsOutsideCountry leaves only its woods; else the whole island.
static FBox GetCountryBox(const AFortAthenaLivingWorldVolume* Volume, const TArray<AFortPoiVolume*>& PoiVolumes)
{
    const FString VolumeName = Volume->GetName();
    int32_t Underscore = INDEX_NONE;
    if (!VolumeName.FindLastChar(TEXT('_'), Underscore))
    {
        return FBox();
    }
    const FString Area(*VolumeName + Underscore + 1);
    FBox Island;
    FBox Place;
    FBox FarmLand;
    for (const AFortPoiVolume* const PoiVolume : PoiVolumes)
    {
        const FBox Box = PoiVolume->GetShapeBox();
        if (!Box.IsValid)
        {
            continue;
        }
        const FGameplayTagContainer& Locations = PoiVolume->LocationTags;
        // The biomes' volumes reach over the sea, and one is the warmup island's.
        if (HasTagWith(Locations, L"Athena.Location.Biome."))
        {
            FarmLand = HasTagWith(Locations, L"Biome.Farmland") ? Union(FarmLand, Box) : FarmLand;
            continue;
        }
        if (!HasTagWith(Locations, L"POI."))
        {
            continue;
        }
        Island = Union(Island, Box);
        // Craggy Cliffs' (FortPoiVolume_Named_CraggyCliffs) has the tag Athena.Location.POI.BeachyBluffs.
        const FString PoiName = PoiVolume->GetName();
        if (PoiName.EndsWith(*(FString(L"_Named_") + Area)))
        {
            Place = Union(Place, Box);
        }
    }
    if (!Island.IsValid)
    {
        return FBox();
    }
    const FVector IslandSize = Island.Max - Island.Min;
    FBox Box = Island;
    if (Place.IsValid)
    {
        const FVector Extent = Place.Max - Place.Min;
        Box = FBox(Place.GetCenter() - Extent, Place.GetCenter() + Extent);
    }
    else if (Area.Contains(L"Farm") && FarmLand.IsValid)
    {
        Box = FarmLand;
    }
    else if (!Area.StartsWith(L"All"))
    {
        const float NorthSouth = Area.Contains(L"North") ? 1.0f : Area.Contains(L"South") ? -1.0f : 0.0f;
        const float EastWest = Area.Contains(L"East") ? 1.0f : Area.Contains(L"West") ? -1.0f : 0.0f;
        const bool bMid = Area.StartsWith(L"Mid");
        const bool bCorner = NorthSouth != 0.0f && EastWest != 0.0f;
        if (NorthSouth == 0.0f && EastWest == 0.0f && !Area.StartsWith(L"Central"))
        {
            return FBox();
        }
        // In parts of the island from its middle: a corner is its quarter, a side the outer third by the middle third, Mid the
        // part of a side next to the middle.
        const float From = bMid || bCorner ? 0.0f : 1.0f / 6.0f;
        const float To = bMid ? 1.0f / 3.0f : 0.5f;
        const auto SetAxis = [&](float Direction, float Center, float Size, float& Min, float& Max)
        {
            const float Near = Direction == 0.0f ? -1.0f / 6.0f : Direction * From;
            const float Far = Direction == 0.0f ? 1.0f / 6.0f : Direction * To;
            Min = Center + Size * FMath::Min(Near, Far);
            Max = Center + Size * FMath::Max(Near, Far);
        };
        SetAxis(NorthSouth, Island.GetCenter().X, IslandSize.X, Box.Min.X, Box.Max.X);
        SetAxis(EastWest, Island.GetCenter().Y, IslandSize.Y, Box.Min.Y, Box.Max.Y);
    }
    // The query's grid lies at the volume's height and looks 3000 up and down for the navmesh.
    const float Ground = GetGroundHeight(Volume, Box);
    constexpr float HalfHeight = 5000.0f;
    Box.Min.Z = Ground - HalfHeight;
    Box.Max.Z = Ground + HalfHeight;
    return Box;
}

// The island's trees by squares of the distance at which one counts.
struct FIslandTrees
{
    static constexpr float Reach = 4000.0f;
    static constexpr int32_t Side = 80;

    struct FTree
    {
        FVector Location;
        bool bOfTheWoods;
    };

    FIslandTrees()
    {
        for (int32_t Index = 0; Index < Side * Side; ++Index)
        {
            Squares.Add(TArray<FTree>());
        }
    }

    static int32_t GetSquare(float Coordinate)
    {
        return FMath::Clamp(static_cast<int32_t>(FMath::FloorToFloat(Coordinate / Reach)) + Side / 2, 0, Side - 1);
    }

    void Gather(const UWorld* World)
    {
        for (TArray<FTree>& Square : Squares)
        {
            Square.Empty();
        }
        Num = 0;
        static const FGameplayTag Tree(FName(L"Building.Type.Prop.Athena.Quest.Tree"));
        for (TObjectIterator<ABuildingActor> It; It; ++It)
        {
            const FGameplayTagContainer& Tags = It->StaticGameplayTags;
            if (!Tags.GameplayTags.Contains(Tree) || It->GetWorld() != World)
            {
                continue;
            }
            const FVector Location = It->GetTransform().GetLocation();
            const FString ClassName = It->GetClass()->GetName();
            Squares[GetSquare(Location.X) * Side + GetSquare(Location.Y)].Add({ Location, !ClassName.Contains(L"Swamp") && !ClassName.Contains(L"Palm") && !ClassName.Contains(L"Coconut") });
            ++Num;
        }
    }

    // 16.00's streamed levels: a wood has 10 to 30 trees in 100 m by 100 m, about half of that round a point's 40 m.
    bool IsInTheWoods(const FVector& Point) const
    {
        constexpr int32_t MinTrees = 3;
        int32_t Woods = 0;
        int32_t Others = 0;
        const int32_t CenterX = GetSquare(Point.X);
        const int32_t CenterY = GetSquare(Point.Y);
        for (int32_t X = FMath::Max(0, CenterX - 1); X <= FMath::Min(Side - 1, CenterX + 1); ++X)
        {
            for (int32_t Y = FMath::Max(0, CenterY - 1); Y <= FMath::Min(Side - 1, CenterY + 1); ++Y)
            {
                for (const FTree& Tree : Squares[X * Side + Y])
                {
                    const FVector Offset = Tree.Location - Point;
                    if (Offset.X * Offset.X + Offset.Y * Offset.Y <= Reach * Reach)
                    {
                        ++(Tree.bOfTheWoods ? Woods : Others);
                    }
                }
            }
        }
        return Woods >= MinTrees && Woods > Others;
    }

    TArray<TArray<FTree>> Squares;
    int32_t Num = 0;
};

FBox AFortAthenaLivingWorldVolume::GetPlaceBox(const TArray<AFortPoiVolume*>& PoiVolumes, const TArray<ABuildingFoundation*>& Foundations) const
{
    if (ChecksActorDensity())
    {
        if (HasTagWith(FiltersTags, L"SpawnLocation.World."))
        {
            return GetCountryBox(this, PoiVolumes);
        }
    }
    const int32_t Min = static_cast<int32_t>(WaterLevelIndexMin.GetValueAtLevel(0.0f));
    const int32_t Max = static_cast<int32_t>(WaterLevelIndexMax.GetValueAtLevel(0.0f));
    TArray<AFortPoiVolume*> OfPlace;
    for (AFortPoiVolume* const PoiVolume : PoiVolumes)
    {
        if (IsOfPlace(PoiVolume, FiltersTags))
        {
            OfPlace.Add(PoiVolume);
        }
    }
    if (OfPlace.Num() == 0)
    {
        return FindPlaceWithoutPoiVolume(FiltersTags, Foundations);
    }
    // Under water the place has no POI volume, but it still has its sharks (13.20's FlopperPond_7-6 and CrashedAirplane_7-6
    // are for levels 6 and 7, their POI volumes for 0 to 5): then the volumes of its other levels.
    const bool bDuring = OfPlace.ContainsByPredicate([Min, Max](const AFortPoiVolume* PoiVolume) { return IsPlacedDuring(PoiVolume, Min, Max); });
    FBox Place;
    for (AFortPoiVolume* const PoiVolume : OfPlace)
    {
        if (bDuring && !IsPlacedDuring(PoiVolume, Min, Max))
        {
            continue;
        }
        const FBox Box = PoiVolume->GetShapeBox();
        if (Box.IsValid)
        {
            Place = Union(Place, Box);
        }
    }
    if (!Place.IsValid)
    {
        return Place;
    }
    // A place with several volumes names each for its side (ShadowAgency_N_7-0, _E_, _S_, _W_; LazyLakeIsland_E_7-0, _W_): that half
    // of the place, and the water beyond it (north is +X, east +Y).
    const FString Name = GetName();
    const FBox OwnPlot = FindOwnPlot(Name, Place, Foundations);
    if (OwnPlot.IsValid)
    {
        return OwnPlot;
    }
    const FVector Middle = Place.GetCenter();
    const FVector Beyond(WaterPointSpacing, WaterPointSpacing, 0.0f);
    const FBox Grown(Place.Min - Beyond, Place.Max + Beyond);
    if (Name.Contains(L"_N_"))
    {
        return FBox(FVector(Middle.X, Place.Min.Y, Place.Min.Z), Grown.Max);
    }
    if (Name.Contains(L"_S_"))
    {
        return FBox(Grown.Min, FVector(Middle.X, Place.Max.Y, Place.Max.Z));
    }
    if (Name.Contains(L"_E_"))
    {
        return FBox(FVector(Place.Min.X, Middle.Y, Place.Min.Z), Grown.Max);
    }
    if (Name.Contains(L"_W_"))
    {
        return FBox(Grown.Min, FVector(Place.Max.X, Middle.Y, Place.Max.Z));
    }
    return Place;
}

bool AFortAthenaLivingWorldVolume::RestoreBrush(const TArray<AFortPoiVolume*>& PoiVolumes, const TArray<ABuildingFoundation*>& Foundations)
{
#if WITH_SERVER_CODE
    if (BrushComponent)
    {
        return true;
    }
    const FBox Box = GetPlaceBox(PoiVolumes, Foundations);
    UBrushComponent* const Component = Box.IsValid
        ? NewObject<UBrushComponent>(reinterpret_cast<UObject*>(this), UBrushComponent::StaticClass(), FName(L"BrushComponent0")) : nullptr;
    UBodySetup* const BodySetup = Component ? NewObject<UBodySetup>(Component, UBodySetup::StaticClass()) : nullptr;
    if (!BodySetup)
    {
        return false;
    }
    // AVolume::GetBounds, whose size the query's grid takes, asks the component's CalcBounds, which measures the body
    // setup's shapes where they lie (as for the POI volumes, FortPoiVolume.cpp's InitPoiBody). Unregistered: no physics.
    const FVector Size = Box.Max - Box.Min;
    FKBoxElem& Elem = BodySetup->AggGeom.BoxElems.AddDefaulted();
    // AVolume's brush is its root, and the cooked levels keep neither (both references are saved as null). From 14.10 it is
    // the root again: the ground query's grid lies around the volume's location, and IsEnabled (0x12B91B0) measures the storm
    // circle from it, the world's origin without a root.
    const bool bRoot = Member_CachedGameState.IsAvailable();
    Elem.Center = bRoot ? FVector(0.0f, 0.0f, 0.0f) : Box.GetCenter();
    Elem.X = Size.X;
    Elem.Y = Size.Y;
    Elem.Z = Size.Z;
    Component->BrushBodySetup = BodySetup;
    if (bRoot)
    {
        // A static component whose actor is initialized refuses every move.
        Component->SetMobility(EComponentMobility::Movable);
        FTransform Place;
        Place.Translation = Box.GetCenter();
        Component->SetWorldTransform(Place);
        RootComponent = Component;
    }
    Component->GetBounds() = FBoxSphereBounds(Box);
    BrushComponent = Component;
    return true;
#else
    return false;
#endif
}

// The trace type (ETraceTypeQuery) of the channel water bodies block, UWaterRuntimeSettings' CollisionChannelForWaterTraces
// (13.00 ECC_GameTraceChannel15, FCC_Trace_WaterVolume). The engine maps trace types to channels in channel order,
// Visibility and Camera first (UCollisionProfile::LoadProfileConfig). 0xFF where the build has none.
static uint8_t WaterTraceType()
{
    const auto Property = [](const UStruct* Owner, const wchar_t* Name) { return Owner ? Owner->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr; };
    UClass* const SettingsClass = FindObject<UClass>(nullptr, L"/Script/Water.WaterRuntimeSettings");
    UClass* const ProfileClass = FindObject<UClass>(nullptr, L"/Script/Engine.CollisionProfile");
    UScriptStruct* const SetupStruct = FindObject<UScriptStruct>(nullptr, L"/Script/Engine.CustomChannelSetup");
    const UProperty* const WaterChannel = Property(SettingsClass, L"CollisionChannelForWaterTraces");
    const UProperty* const Responses = Property(ProfileClass, L"DefaultChannelResponses");
    const UProperty* const Channel = Property(SetupStruct, L"Channel");
    const UBoolProperty* const TraceType = static_cast<const UBoolProperty*>(Property(SetupStruct, L"bTraceType"));
    if (!WaterChannel || !Responses || !Channel || !TraceType)
    {
        return 0xFF;
    }
    const uint8_t Wanted = *(reinterpret_cast<const uint8_t*>(SettingsClass->GetDefaultObject()) + WaterChannel->GetOffset_ForInternal());
    // The array's bytes: its elements are SetupStruct's, which Core doesn't declare.
    const TArray<uint8_t>& Setups = *reinterpret_cast<const TArray<uint8_t>*>(reinterpret_cast<const uint8_t*>(ProfileClass->GetDefaultObject()) + Responses->GetOffset_ForInternal());
    int32_t Before = 0;
    bool bFound = false;
    for (int32_t Index = 0; Index < Setups.Num(); ++Index)
    {
        const uint8_t* const Setup = Setups.GetData() + static_cast<ptrdiff_t>(Index) * SetupStruct->GetStructureSize();
        const uint8_t Value = *(Setup + Channel->GetOffset_ForInternal());
        if (TraceType->GetPropertyValue_InContainer(Setup))
        {
            Before += Value < Wanted ? 1 : 0;
            bFound |= Value == Wanted;
        }
    }
    return bFound ? static_cast<uint8_t>(2 + Before) : 0xFF;
}

void AFortAthenaLivingWorldVolume::FindWaterPoints(TArray<FVector>& OutPoints) const
{
#if WITH_SERVER_CODE
    static const uint8_t WaterType = WaterTraceType();
    UPrimitiveComponent* const Component = GetBrushComponent();
    if (!Component || WaterType == 0xFF)
    {
        return;
    }
    const FBoxSphereBounds& Bounds = Component->GetBounds();
    UObject* const Context = reinterpret_cast<UObject*>(const_cast<AFortAthenaLivingWorldVolume*>(this));
    constexpr float Above = 50000.0f;
    // The volume's own water first; a POI box is drawn around its buildings, so then the water beside it, more finely.
    for (const TPair<float, float>& Pass : { TPair<float, float>{ 0.0f, WaterPointSpacing }, TPair<float, float>{ WaterPointSpacing, WaterPointSpacing * 0.5f },
             TPair<float, float>{ WaterPointSpacing * 3.0f, WaterPointSpacing * 0.5f } })
    {
        const float Spacing = Pass.Value;
        const float ExtentX = Bounds.BoxExtent.X + Pass.Key;
        const float ExtentY = Bounds.BoxExtent.Y + Pass.Key;
        for (float X = -ExtentX + Spacing * 0.5f; X < ExtentX; X += Spacing)
        {
            for (float Y = -ExtentY + Spacing * 0.5f; Y < ExtentY; Y += Spacing)
            {
                const FVector Top(Bounds.Origin.X + X, Bounds.Origin.Y + Y, Bounds.Origin.Z + Above);
                const FVector Bottom(Top.X, Top.Y, Bounds.Origin.Z - Above);
                FVector Surface;
                FVector Ground;
                // Open water: nothing over it (the first thing seen from above is the bed), and deep enough.
                if (UKismetSystemLibrary::LineTraceSingle(Context, Top, Bottom, WaterType, false, false, Surface)
                    && (!UKismetSystemLibrary::LineTraceSingle(Context, Top, Bottom, 0, false, false, Ground) || Surface.Z - Ground.Z >= MinWaterDepth))
                {
                    OutPoints.Add(Surface);
                }
            }
        }
        if (OutPoints.Num() > 0)
        {
            // One body of water: the surface most points share. A stray one far below it (13.00's Authority at WL7: -2352
            // under a sea at -1213) is the bottom of a hole in the sea's collision.
            float Shared = 0.0f;
            int32_t Most = 0;
            for (const FVector& Point : OutPoints)
            {
                int32_t Same = 0;
                for (const FVector& Other : OutPoints)
                {
                    Same += FMath::Abs(Other.Z - Point.Z) < 100.0f ? 1 : 0;
                }
                if (Same > Most)
                {
                    Most = Same;
                    Shared = Point.Z;
                }
            }
            for (int32_t Index = OutPoints.Num() - 1; Index >= 0; --Index)
            {
                if (FMath::Abs(OutPoints[Index].Z - Shared) >= 100.0f)
                {
                    OutPoints.RemoveAt(Index);
                }
            }
            return;
        }
    }
#endif
}

void AFortAthenaLivingWorldVolume::BeginPlay()
{
    BeginPlayOG(this);
#if WITH_SERVER_CODE
    // As the path provider's intact BeginPlay does (14.10 0x12B7D00); the volume's is stripped.
    if (Member_CachedGameState.IsAvailable())
    {
        UWorld* const World = GetWorld();
        CachedGameState = World ? reinterpret_cast<UObject*>(World->GetGameState()) : nullptr;
    }
    if (UFortAthenaLivingWorldManager* const Manager = UFortAthenaLivingWorldManager::Get(this))
    {
        Manager->HandleVolumeBeganPlay();
    }
#endif
}

void AFortAthenaLivingWorldVolume::BeginPlayHK(AFortAthenaLivingWorldVolume* This)
{
    This->BeginPlay();
}

void AFortAthenaLivingWorldVolume::OnEnvQueryFinished(void* Result)
{
#if WITH_SERVER_CODE
    TArray<FVector>& Points = GetValidPoints();
    const TArray<FVector> Earlier = IsForWater() ? TArray<FVector>() : Points;
    Points.Empty();
    OnEnvQueryFinishedOG(this, Result);
    KeepPoints(Earlier);
#endif
}

void AFortAthenaLivingWorldVolume::RemovePointsOutsideCountry(TArray<FVector>& Points) const
{
#if WITH_SERVER_CODE
    // The rivers' query takes its points from the shores themselves.
    if (!ChecksActorDensity() || Points.Num() == 0 || !HasTagWith(FiltersTags, L"SpawnLocation.World.") || HasTagWith(FiltersTags, L"World.Rivers"))
    {
        return;
    }
    static FIslandTrees Trees;
    static FWeakObjectPtr TreesWorld;
    static float TreesTime = 0.0f;
    UWorld* const World = GetWorld();
    const bool bForest = HasTagWith(FiltersTags, L"World.Forest");
    // The areas' searches end one after the other, and again once more of the island is there.
    if (bForest && (TreesWorld.Get() != reinterpret_cast<UObject*>(World) || Trees.Num == 0 || World->GetTimeSeconds() > TreesTime + 10.0f))
    {
        Trees.Gather(World);
        TreesWorld = FWeakObjectPtr(reinterpret_cast<UObject*>(World));
        TreesTime = World->GetTimeSeconds();
    }
    // The query leaves water out by the navmesh's areas; this is for a sea bed the navmesh takes for land.
    static const uint8_t WaterType = WaterTraceType();
    UObject* const Context = reinterpret_cast<UObject*>(const_cast<AFortAthenaLivingWorldVolume*>(this));
    const int32_t Found = Points.Num();
    TArray<FVector> Kept;
    int32_t UnderWater = 0;
    for (const FVector& Point : Points)
    {
        if (bForest && Trees.Num > 0 && !Trees.IsInTheWoods(Point))
        {
            continue;
        }
        FVector Surface;
        if (WaterType != 0xFF && UKismetSystemLibrary::LineTraceSingle(Context, Point + FVector(0.0f, 0.0f, 50000.0f), Point, WaterType, false, false, Surface) && Surface.Z > Point.Z + 50.0f)
        {
            ++UnderWater;
            continue;
        }
        Kept.Add(Point);
    }
    Points = Kept;
    UE_LOG(LogLivingWorld, Log, TEXT("Living world: %s keeps %d of %d points (%d under water, %d trees on the island)"), *GetName(), Points.Num(), Found, UnderWater, bForest ? Trees.Num : 0);
#endif
}

void AFortAthenaLivingWorldVolume::KeepPoints(const TArray<FVector>& Earlier)
{
#if WITH_SERVER_CODE
    // The query's points need a water navmesh, which the build's world may not have.
    TArray<FVector>& Points = GetValidPoints();
    const bool bForWater = IsForWater();
    // One on the ground searches more than once (SearchGroundVolumes), and an earlier search may end after a later one.
    if (Points.Num() < Earlier.Num())
    {
        Points = Earlier;
    }
    // 16.00's areas of the whole island search as the warmup begins, when the only tiles are the bots' own. Three points in one
    // forest took all the match's wolves and boars there. Such a part waits: the areas search again once the island is built.
    UFortAthenaLivingWorldManager* const LivingWorld = !bForWater && ChecksActorDensity() && HasTagWith(FiltersTags, L"SpawnLocation.World.") ? UFortAthenaLivingWorldManager::Get(this) : nullptr;
    if (LivingWorld && LivingWorld->IsIslandNavigationPending())
    {
        UE_LOG(LogLivingWorld, Log, TEXT("Living world: %s leaves its %d points until the island's navmesh is built"), *GetName(), Points.Num());
        Points.Empty();
        return;
    }
    RemovePointsOutsideCountry(Points);
    const bool bFromQuery = Points.Num() > 0;
    if (!bFromQuery && bForWater)
    {
        FindWaterPoints(Points);
    }
    const FBoxSphereBounds Bounds = BrushComponent ? BrushComponent->GetBounds() : FBoxSphereBounds();
    UE_LOG(LogLivingWorld, Log, TEXT("Living world: %s at (%.0f, %.0f, %.0f), %.0f x %.0f: %d %s points %s"), *GetName(), Bounds.Origin.X, Bounds.Origin.Y, Bounds.Origin.Z,
        Bounds.BoxExtent.X * 2.0f, Bounds.BoxExtent.Y * 2.0f, Points.Num(), bForWater ? L"water" : L"ground",
        bFromQuery ? L"from its query" : bForWater ? L"from the water itself (its query found none)" : L"(its query found none)");
    // The stripped call: 13.00's ends in the GetWorld() that led to the game state's manager.
    if (UFortAthenaLivingWorldManager* const Manager = Points.Num() > 0 ? UFortAthenaLivingWorldManager::Get(this) : nullptr)
    {
        Manager->LivingWorldManagerRegisterPointProvider(reinterpret_cast<UObject*>(this));
    }
#endif
}

void AFortAthenaLivingWorldVolume::OnPointProviderRegistered(AActor* PointProvider)
{
#if WITH_SERVER_CODE
    // The build's (14.10 0x12B9C80) asks the same and only logs the answer: it ends in the GetWorld() that led to the
    // manager, with the unregistering stripped.
    AFortAthenaPatrolPathPointProvider* const PathProvider = Cast<AFortAthenaPatrolPathPointProvider>(reinterpret_cast<UObject*>(PointProvider));
    if (!PathProvider || !BrushComponent || !Member_DeactivationTagsQuery.IsAvailable() || !Member_DeactivationTagsRange.IsAvailable()
        || DeactivationTagsQuery.IsEmpty() || !UBlueprintGameplayTagLibrary::DoesContainerMatchTagQuery(PathProvider->FiltersTags, DeactivationTagsQuery))
    {
        return;
    }
    const FVector Offset = PointProvider->GetTransform().GetLocation() - BrushComponent->GetBounds().Origin;
    const float Distance = FMath::Sqrt(Offset.X * Offset.X + Offset.Y * Offset.Y);
    if (Distance < DeactivationTagsRange)
    {
        UE_LOG(LogLivingWorld, Log, TEXT("Living world: %s has no creatures, %.0f from %s"), *GetName(), Distance, *PointProvider->GetName());
        if (UFortAthenaLivingWorldManager* const Manager = UFortAthenaLivingWorldManager::Get(this))
        {
            Manager->LivingWorldManagerUnregisterPointProvider(reinterpret_cast<UObject*>(this));
        }
    }
#endif
}

bool AFortAthenaLivingWorldVolume::IsEnabled(const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter)
{
    // Before 14.10 a registered volume always is a place (0x12B91B0 asks for its points and the storm circle).
    if (!Member_CachedGameState.IsAvailable())
    {
        return true;
    }
    static UClass* const InterfaceClass = FindObject<UClass>(nullptr, L"/Script/LagerRuntime.FortAthenaLivingWorldPointProviderInterface");
    static UFunction* const Function = InterfaceClass ? InterfaceClass->FindFunctionByName(FName(L"IsEnabled", FNAME_Find)) : nullptr;
    Reflection::FParams Params(Function, true);
    FFortAthenaLivingWorldPointProviderFilterRules::Set(Params, { PointFilter.bOnlyInSafeZone, PointFilter.bCheckForActorDensity && ChecksActorDensity() });
    return Function && Params.Call(reinterpret_cast<UObject*>(this)) && Params.Take<bool>(L"ReturnValue");
}

bool AFortAthenaLivingWorldVolume::ChecksActorDensity()
{
    return OnEnvQueryFinishedFunction != nullptr;
}

void AFortAthenaLivingWorldVolume::RunEQS()
{
#if WITH_SERVER_CODE
    // 15.50's (0xD85E00) asks first whether the water level is between WaterLevelIndexMin and Max, which no volume of 16.00 sets.
    UEnvQuery* const Query = BrushComponent && OnEnvQueryFinishedFunction ? static_cast<UEnvQuery*>(EnvironmentQuery) : nullptr;
    if (!Query)
    {
        // The map's own: 16.00's *_CULL_* volumes have none.
        UE_LOG(LogLivingWorld, Log, TEXT("Living world: %s has no query"), *GetName());
        return;
    }
    UEnvQueryInstanceBlueprintWrapper* const Instance = UEnvQueryManager::RunEQSQuery(reinterpret_cast<UObject*>(this), Query, reinterpret_cast<UObject*>(this), EEnvQueryRunMode::AllMatching, nullptr);
    if (!Instance || UEnvQueryManager::IsQueryRunning(Instance) == TOptional<bool>(false))
    {
        UE_LOG(LogLivingWorld, Warning, TEXT("Living world: %s's query didn't start"), *GetName());
        return;
    }
    Instance->SetNamedParam(FName(L"SimpleGrid.GridSize"), BrushComponent->GetBounds().SphereRadius);
    FMulticastScriptDelegate& Finished = Instance->OnQueryFinishedEvent;
    Finished.AddUniqueDynamic(reinterpret_cast<UObject*>(this), OnEnvQueryFinishedFunction->GetFName());
#endif
}

DEFINE_FUNCTION(AFortAthenaLivingWorldVolume::execOnCurrentPlaylistLoaded)
{
    // The build's takes the parameters and asks for the world.
    OnCurrentPlaylistLoadedOG(Context, TheStack, RESULT_PARAM);
    reinterpret_cast<AFortAthenaLivingWorldVolume*>(Context)->RunEQS();
}

DEFINE_FUNCTION(AFortAthenaLivingWorldVolume::execOnEnvQueryFinished)
{
    P_GET_OBJECT(UEnvQueryInstanceBlueprintWrapper, QueryInstance);
    P_GET_PROPERTY(UByteProperty, QueryStatus);
    P_FINISH;
    P_NATIVE_BEGIN;
    AFortAthenaLivingWorldVolume* const Volume = reinterpret_cast<AFortAthenaLivingWorldVolume*>(Context);
    TArray<FVector>& Points = Volume->GetValidPoints();
    const TArray<FVector> Earlier = Volume->IsForWater() ? TArray<FVector>() : Points;
    Points = QueryInstance ? QueryInstance->GetResultsAsLocations() : TArray<FVector>();
    Volume->KeepPoints(Earlier);
    P_NATIVE_END;
}

TArray<FVector> AFortAthenaLivingWorldVolume::GetFilteredPoints(const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter, bool bOnlyFirst) const
{
    TArray<FVector> Filtered;
#if WITH_SERVER_CODE
    const AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(static_cast<UObject*>(CachedGameState));
    AFortSafeZoneIndicator* const SafeZone = PointFilter.bOnlyInSafeZone && GameState && AFortGameStateAthena::HasSafeZoneIndicator() ? GameState->SafeZoneIndicator : nullptr;
    const FVector SafeZoneCenter = SafeZone ? SafeZone->GetSafeZoneCenter() : FVector();
    const float SafeZoneRadius = SafeZone ? static_cast<float>(SafeZone->Radius) : 0.0f;
    const UFortAthenaLivingWorldManager* const Manager = PointFilter.bCheckForActorDensity ? UFortAthenaLivingWorldManager::Get(this) : nullptr;
    for (const FVector& Point : GetValidPoints())
    {
        const FVector Offset = Point - SafeZoneCenter;
        if ((SafeZone && Offset.X * Offset.X + Offset.Y * Offset.Y > SafeZoneRadius * SafeZoneRadius) || (Manager && !Manager->HasRoomForActorDensity(Point)))
        {
            continue;
        }
        Filtered.Add(Point);
        if (bOnlyFirst)
        {
            break;
        }
    }
#endif
    return Filtered;
}

// 15.50's (0xD85A80) takes the storm circle against the volume as a whole and 21.40's caches the answer; the density is 21.40's
// IsPointWithinDensityRules.
bool AFortAthenaLivingWorldVolume::IsEnabled_Implementation(const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter) const
{
    return GetFilteredPoints(PointFilter, true).Num() > 0;
}

bool AFortAthenaLivingWorldVolume::GetValidLocation_Implementation(const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter, FVector& OutPosition, FRotator& OutRotation) const
{
    const TArray<FVector> Points = GetFilteredPoints(PointFilter, false);
    if (Points.Num() == 0)
    {
        return false;
    }
    OutPosition = Points[FMath::RandRange(0, Points.Num() - 1)];
    OutRotation = GetTransform().Rotation.Rotator();
    return true;
}

bool AFortAthenaLivingWorldVolume::IsEnabledHK(void* Interface, const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter)
{
    return reinterpret_cast<const AFortAthenaLivingWorldVolume*>(static_cast<uint8_t*>(Interface) - InterfaceOffset)->IsEnabled_Implementation(PointFilter);
}

// ActorDensityComputationRadius goes into the density grid nothing fills; Core counts by SpawnedPawns.
bool AFortAthenaLivingWorldVolume::GetValidLocationHK(void* Interface, const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter, float ActorDensityComputationRadius, FVector& OutPosition, FRotator& OutRotation)
{
    return reinterpret_cast<const AFortAthenaLivingWorldVolume*>(static_cast<uint8_t*>(Interface) - InterfaceOffset)->GetValidLocation_Implementation(PointFilter, OutPosition, OutRotation);
}

// 16.00: whether the build's volume is a shell, and if so Core's half in its place.
bool AFortAthenaLivingWorldVolume::HookStrippedNatives()
{
#if WITH_SERVER_CODE
    UClass* const InterfaceClass = FindObject<UClass>(nullptr, L"/Script/LagerRuntime.FortAthenaLivingWorldPointProviderInterface");
    UFunction* const IsEnabledFunction = InterfaceClass ? InterfaceClass->FindFunctionByName(FName(L"IsEnabled", FNAME_Find)) : nullptr;
    UFunction* const GetValidLocationFunction = InterfaceClass ? InterfaceClass->FindFunctionByName(FName(L"GetValidLocation", FNAME_Find)) : nullptr;
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    // The new parameter tells its signature from the earlier ones.
    if (!Member_CachedGameState.IsAvailable() || !Default || !IsEnabledFunction || !GetValidLocationFunction || !Reflection::FParams(GetValidLocationFunction).Has(L"ActorDensityComputationRadius")
        || !Natives::UObject_GetInterfaceAddress)
    {
        return false;
    }
    uint8_t* const Interface = static_cast<uint8_t*>(Natives::UObject_GetInterfaceAddress(Default, InterfaceClass));
    const int32_t IsEnabledSlot = Interface ? Finder::InterfaceImplementationIndex(IsEnabledFunction) : -1;
    const int32_t GetValidLocationSlot = Interface ? Finder::InterfaceImplementationIndex(GetValidLocationFunction) : -1;
    if (IsEnabledSlot < 0 || GetValidLocationSlot < 0)
    {
        return false;
    }
    // Stripped they only ask for the points, the game state and the world and answer false (0x3979B38, 0x397A9D4: 0x58 and 0x63 bytes).
    void** const VTable = *reinterpret_cast<void***>(Interface);
    const auto IsStripped = [VTable](int32_t Slot)
    {
        const uintptr_t Body = reinterpret_cast<uintptr_t>(VTable[Slot]);
        return Finder::FunctionEnd(Body) - Body < 0x80;
    };
    const UFunction* const Signature = IsStripped(IsEnabledSlot) && IsStripped(GetValidLocationSlot) && Finder::ResolveClassFunctionMap() && UEnvQueryInstanceBlueprintWrapper::HasOnQueryFinishedEvent()
        ? UEnvQueryInstanceBlueprintWrapper::GetQueryFinishedSignature() : nullptr;
    OnEnvQueryFinishedFunction = Signature ? StaticClass()->AddNativeFunction(L"OnEnvQueryFinished", &execOnEnvQueryFinished, Signature) : nullptr;
    if (!OnEnvQueryFinishedFunction)
    {
        return false;
    }
    InterfaceOffset = Interface - reinterpret_cast<uint8_t*>(Default);
    void* Previous = nullptr;
    Hooks::SwapVTable(L"AFortAthenaLivingWorldVolume::IsEnabled", VTable, IsEnabledSlot, reinterpret_cast<void*>(&IsEnabledHK), &Previous);
    Hooks::SwapVTable(L"AFortAthenaLivingWorldVolume::GetValidLocation", VTable, GetValidLocationSlot, reinterpret_cast<void*>(&GetValidLocationHK), &Previous);
    UFunction* const PlaylistLoaded = FindStaticFunction_OnCurrentPlaylistLoaded();
    OnCurrentPlaylistLoadedOG = PlaylistLoaded->GetNativeFunc();
    PlaylistLoaded->SetNativeFunc(&execOnCurrentPlaylistLoaded);
    UE_LOG(LogLivingWorld, Log, TEXT("Finder: AFortAthenaLivingWorldVolume's query, GetValidLocation (interface slot %d) and IsEnabled (%d) are stripped, restored"), GetValidLocationSlot, IsEnabledSlot);
    return true;
#else
    return false;
#endif
}

void AFortAthenaLivingWorldVolume::OnEnvQueryFinishedHK(AFortAthenaLivingWorldVolume* This, void* Result)
{
    This->OnEnvQueryFinished(Result);
}

bool AFortAthenaLivingWorldVolume::HookNatives()
{
#if WITH_SERVER_CODE
    if (OnEnvQueryFinishedOG || OnEnvQueryFinishedFunction)
    {
        return true;
    }
    UFunction* const PlaylistLoaded = StaticClass() ? FindStaticFunction_OnCurrentPlaylistLoaded() : nullptr;
    if (!PlaylistLoaded || !Member_FiltersTags.IsAvailable() || !Member_WaterLevelIndexMin.IsAvailable() || !Member_WaterLevelIndexMax.IsAvailable() || !FScalableFloat::StaticStruct())
    {
        return false;
    }
    const int32_t Points = GetValidPointsOffset();
    if (Points + static_cast<int32_t>(sizeof(TArray<FVector>)) > StaticClass()->GetPropertiesSize())
    {
        return false;
    }
    const auto HookBeginPlay = []()
    {
        if (UObject* const Default = Natives::AActor_BeginPlayIndex >= 0 ? StaticClass()->GetDefaultObject(false) : nullptr)
        {
            Hooks::SwapVTable(L"AFortAthenaLivingWorldVolume::BeginPlay", *reinterpret_cast<void***>(Default), Natives::AActor_BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK), reinterpret_cast<void**>(&BeginPlayOG));
        }
        else
        {
            UE_LOG(LogLivingWorld, Warning, TEXT("Finder: AActor's BeginPlay slot isn't found, so living world volumes whose level streams in after the playlist has loaded stay without a place"));
        }
    };
    if (HookStrippedNatives())
    {
        HookBeginPlay();
        return true;
    }
    // OnCurrentPlaylistLoaded's body (13.00 0xFFFF8008C9385290) binds OnEnvQueryFinished into the query's delegate with a
    // lea: the one function it takes the address of that starts on the points (13.00: lea rbx, [rcx+2C8h] at +0x2A;
    // 14.10, where it takes the volume's location first: lea rbx, [rcx+320h] at +0x7A).
    const uintptr_t Within = Member_CachedGameState.IsAvailable() ? 0x100 : 0x40;
    uint8_t* Lea = nullptr;
    uintptr_t Bound = 0;
    int32_t Matches = 0;
    for (const auto& [Call, Body] : Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(PlaylistLoaded->GetNativeFunc())))
    {
        for (const auto& [Site, Target] : Finder::DecodedAddressesTaken(Body))
        {
            if (Target < Finder::TextBegin() || Target >= Finder::TextEnd() || Finder::FunctionStart(Target) != Target)
            {
                continue;
            }
            for (uintptr_t Code = Target; Code < Target + Within; ++Code)
            {
                const uint8_t* const Bytes = reinterpret_cast<const uint8_t*>(Code);
                if (Bytes[0] == 0x48 && Bytes[1] == 0x8D && (Bytes[2] & 0xC7) == 0x81 && *reinterpret_cast<const int32_t*>(Bytes + 3) == Points)
                {
                    Lea = reinterpret_cast<uint8_t*>(Site);
                    Bound = Target;
                    ++Matches;
                    break;
                }
            }
        }
    }
    if (Matches != 1)
    {
        UE_LOG(LogLivingWorld, Error, TEXT("Finder: AFortAthenaLivingWorldVolume::OnEnvQueryFinished not found (%d matches, points +0x%X), so the living world has no places"), Matches, Points);
        return false;
    }
    if (!Hooks::RedirectAddress(L"AFortAthenaLivingWorldVolume::OnEnvQueryFinished", Lea, reinterpret_cast<void*>(&OnEnvQueryFinishedHK)))
    {
        return false;
    }
    OnEnvQueryFinishedOG = reinterpret_cast<decltype(OnEnvQueryFinishedOG)>(Bound);
    HookBeginPlay();
    return true;
#else
    return false;
#endif
}
